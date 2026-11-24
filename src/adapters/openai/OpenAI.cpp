// OpenAI-compatible chat adapter: POST /chat/completions with "stream": true and
// Server-Sent Events, mapped to llm.chat chunks.

#include <cyeip/adapters/OpenAI.h>

#include "../../net/Internal.h"

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include <rfl/json.hpp>

#include <atomic>
#include <mutex>
#include <set>
#include <thread>

namespace cyeip::adapters::openai {

const ModuleInfo &moduleInfo() {
    static const ModuleInfo info{"OpenAI", "Service adapter for OpenAI-compatible APIs", "M3", true};
    return info;
}

// Wire types of the OpenAI API (named namespace: reflection needs types with linkage).
namespace wire {

struct Delta {
    std::optional<std::string> content;
};
struct Choice {
    Delta delta;
    std::optional<std::string> finish_reason;
};
struct UsageJson {
    int prompt_tokens = 0;
    int completion_tokens = 0;
};
struct StreamEvent {
    std::vector<Choice> choices;
    std::optional<UsageJson> usage;
    std::optional<std::string> model;
};
struct ErrorDetail {
    std::string message;
};
struct ErrorBody {
    std::optional<ErrorDetail> error;
};

} // namespace wire

namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = boost::asio::ssl;
using tcp = asio::ip::tcp;

// --- JSON helpers -----------------------------------------------------------------------

void appendEscaped(std::string &out, std::string_view text) {
    out += '"';
    for (char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    out += '"';
}

bool looksLikeJson(const std::string &v) {
    if (v.empty())
        return false;
    if (v == "true" || v == "false" || v == "null")
        return true;
    const char c = v.front();
    if (c == '{' || c == '[' || c == '"')
        return rfl::json::read<rfl::Generic>(v).has_value();
    char *end = nullptr;
    std::strtod(v.c_str(), &end);
    return end && *end == '\0';
}

std::string requestBody(const llm::ChatRequest &req, const std::string &defaultModel) {
    std::string out = "{\"model\":";
    appendEscaped(out, req.params.model.empty() ? defaultModel : req.params.model);
    out += ",\"stream\":true,\"stream_options\":{\"include_usage\":true},\"messages\":[";
    for (std::size_t i = 0; i < req.messages.size(); ++i) {
        if (i)
            out += ',';
        out += "{\"role\":";
        appendEscaped(out, req.messages[i].role);
        out += ",\"content\":";
        appendEscaped(out, req.messages[i].content);
        out += '}';
    }
    out += "],\"temperature\":" + std::to_string(req.params.temperature);
    out += ",\"top_p\":" + std::to_string(req.params.topP);
    if (req.params.maxTokens > 0)
        out += ",\"max_tokens\":" + std::to_string(req.params.maxTokens);
    if (!req.params.stop.empty()) {
        out += ",\"stop\":[";
        for (std::size_t i = 0; i < req.params.stop.size(); ++i) {
            if (i)
                out += ',';
            appendEscaped(out, req.params.stop[i]);
        }
        out += ']';
    }
    for (const auto &[key, value] : req.extra) {
        if (key == "model" || key == "messages" || key == "stream")
            continue;
        out += ',';
        appendEscaped(out, key);
        out += ':';
        if (looksLikeJson(value))
            out += value;
        else
            appendEscaped(out, value);
    }
    out += '}';
    return out;
}

ErrorCode codeForStatus(unsigned status) {
    switch (status) {
    case 400: case 413: case 422: return ErrorCode::invalidArgument;
    case 401: return ErrorCode::unauthenticated;
    case 403: return ErrorCode::permissionDenied;
    case 404: return ErrorCode::notFound;
    case 408: case 504: return ErrorCode::timeout;
    case 429: return ErrorCode::resourceExhausted;
    case 502: case 503: return ErrorCode::unavailable;
    default: return ErrorCode::providerError;
    }
}

// Splits an SSE stream into "data:" payloads.
class SseParser {
public:
    template <class F> void feed(std::string_view data, F &&onData) {
        buffer_ += data;
        std::size_t pos;
        while ((pos = buffer_.find('\n')) != std::string::npos) {
            std::string line = buffer_.substr(0, pos);
            buffer_.erase(0, pos + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.rfind("data:", 0) == 0) {
                std::string_view payload(line);
                payload.remove_prefix(5);
                while (!payload.empty() && payload.front() == ' ')
                    payload.remove_prefix(1);
                onData(payload);
            }
        }
    }

private:
    std::string buffer_;
};

} // namespace

struct Service::Impl : std::enable_shared_from_this<Service::Impl> {
    Runtime &rt;
    std::string name;
    std::string label;
    Options options;
    net::Url url;
    std::string basePath;
    std::optional<Error> configError;

    std::mutex mutex;
    std::set<std::shared_ptr<asio::io_context>> active;
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<Worker> workers;
    bool stopped = false;

    Impl(Runtime &r, std::string n, Options o) : rt(r), name(std::move(n)), label("service:" + name), options(std::move(o)) {
        auto parsed = net::parseUrl(options.baseUrl);
        if (!parsed) {
            configError = parsed.error();
            return;
        }
        url = *parsed;
        basePath = url.path;
        while (!basePath.empty() && basePath.back() == '/')
            basePath.pop_back();
    }

    void run(std::shared_ptr<detail::JobCore> job) {
        auto io = std::make_shared<asio::io_context>(1);
        {
            std::lock_guard lock(mutex);
            if (stopped) {
                job->fail(Error{ErrorCode::unavailable, "service stopped", label});
                return;
            }
            active.insert(io);
        }
        std::weak_ptr<asio::io_context> weakIo = io;
        job->setCancelHandler([weakIo] {
            if (auto i = weakIo.lock())
                i->stop();
        });
        asio::co_spawn(*io, exchange(job), [job, label = label](std::exception_ptr e) {
            if (!e)
                return;
            try {
                std::rethrow_exception(e);
            } catch (const boost::system::system_error &se) {
                job->fail(net::detail::toError(se.code(), "request failed"));
            } catch (const std::exception &ex) {
                job->fail(Error{ErrorCode::providerError, ex.what(), label});
            }
        });
        asio::steady_timer deadline(*io, std::chrono::milliseconds(options.timeoutMs));
        deadline.async_wait([io, job, label = label](const boost::system::error_code &ec) {
            if (!ec) {
                job->fail(Error{ErrorCode::timeout, "the service did not answer in time", label});
                io->stop();
            }
        });
        io->run();
        if (!job->terminated())
            job->fail(Error{job->cancelRequested() ? ErrorCode::cancelled : ErrorCode::providerError,
                            job->cancelRequested() ? "job cancelled" : "request interrupted", label});
        std::lock_guard lock(mutex);
        active.erase(io);
    }

    asio::awaitable<void> exchange(std::shared_ptr<detail::JobCore> job) {
        const auto &request = std::any_cast<const llm::ChatRequest &>(job->request());
        if (request.params.model.empty() && options.model.empty()) {
            job->fail(Error{ErrorCode::invalidArgument, "no model: set it in the request or in the service options", label});
            co_return;
        }
        auto ex = co_await asio::this_coro::executor;
        tcp::resolver resolver(ex);
        auto endpoints = co_await resolver.async_resolve(url.host, std::to_string(url.port), asio::use_awaitable);

        http::request<http::string_body> req{http::verb::post, basePath + "/chat/completions", 11};
        req.set(http::field::host, url.host);
        req.set(http::field::user_agent, std::string("cyeip/") + std::string(libraryVersionString()));
        req.set(http::field::content_type, "application/json");
        req.set(http::field::accept, "text/event-stream");
        if (!options.apiKey.empty())
            req.set(http::field::authorization, "Bearer " + options.apiKey);
        for (const auto &[k, v] : options.headers)
            req.set(k, v);
        req.body() = requestBody(request, options.model);
        req.prepare_payload();

        if (url.secure) {
            net::ClientTls tls;
            tls.caFile = options.caFile;
            tls.insecureSkipVerify = options.insecureSkipVerify;
            auto ctx = net::detail::makeClientContext(tls);
            if (!ctx) {
                job->fail(ctx.error());
                co_return;
            }
            beast::ssl_stream<beast::tcp_stream> stream(ex, **ctx);
            if (!SSL_set_tlsext_host_name(stream.native_handle(), url.host.c_str()))
                throw std::runtime_error("cannot set the TLS server name");
            if (!options.insecureSkipVerify)
                stream.set_verify_callback(ssl::host_name_verification(url.host));
            co_await beast::get_lowest_layer(stream).async_connect(endpoints, asio::use_awaitable);
            co_await stream.async_handshake(ssl::stream_base::client, asio::use_awaitable);
            co_await talk(stream, req, job);
        } else {
            beast::tcp_stream stream(ex);
            co_await stream.async_connect(endpoints, asio::use_awaitable);
            co_await talk(stream, req, job);
        }
    }

    template <class Stream>
    asio::awaitable<void> talk(Stream &stream, http::request<http::string_body> &req, std::shared_ptr<detail::JobCore> job) {
        co_await http::async_write(stream, req, asio::use_awaitable);
        beast::flat_buffer buffer;
        http::response_parser<http::buffer_body> parser;
        parser.body_limit(boost::none);
        co_await http::async_read_header(stream, buffer, parser, asio::use_awaitable);
        const unsigned status = parser.get().result_int();
        job->setRunning(label);

        llm::ChatResult result;
        SseParser sse;
        std::string errorBody;
        bool done = false;
        char chunk[8192];
        while (!parser.is_done()) {
            parser.get().body().data = chunk;
            parser.get().body().size = sizeof(chunk);
            auto [ec, n] = co_await http::async_read(stream, buffer, parser, asio::as_tuple(asio::use_awaitable));
            if (ec == http::error::need_buffer)
                ec = {};
            if (ec && ec != http::error::end_of_stream)
                throw boost::system::system_error(ec);
            const std::size_t got = sizeof(chunk) - parser.get().body().size;
            const std::string_view data(chunk, got);
            if (status != 200) {
                if (errorBody.size() < 65536)
                    errorBody.append(data);
                if (ec)
                    break;
                continue;
            }
            sse.feed(data, [&](std::string_view payload) {
                if (payload == "[DONE]") {
                    done = true;
                    return;
                }
                auto event = rfl::json::read<wire::StreamEvent, rfl::DefaultIfMissing>(std::string(payload));
                if (!event)
                    return;
                if (event->model)
                    result.model = *event->model;
                if (event->usage) {
                    result.usage.promptTokens = event->usage->prompt_tokens;
                    result.usage.completionTokens = event->usage->completion_tokens;
                }
                for (const auto &choice : event->choices) {
                    if (choice.delta.content && !choice.delta.content->empty()) {
                        result.text += *choice.delta.content;
                        job->emitChunk(std::any(llm::ChatChunk{*choice.delta.content}));
                    }
                    if (choice.finish_reason)
                        result.finishReason = *choice.finish_reason;
                }
            });
            if (ec || done)
                break;
        }
        if (status != 200) {
            std::string message = "HTTP " + std::to_string(status);
            auto parsed = rfl::json::read<wire::ErrorBody, rfl::DefaultIfMissing>(errorBody);
            if (parsed && parsed->error && !parsed->error->message.empty())
                message += ": " + parsed->error->message;
            else if (!errorBody.empty())
                message += ": " + errorBody.substr(0, 300);
            job->fail(Error{codeForStatus(status), message, label});
            co_return;
        }
        if (result.finishReason.empty())
            result.finishReason = "stop";
        job->complete(std::any(std::move(result)));
        beast::error_code ignored;
        beast::get_lowest_layer(stream).socket().shutdown(tcp::socket::shutdown_both, ignored);
    }
};

Service::Service(Runtime &runtime, std::string name, Options options)
    : impl_(std::make_shared<Impl>(runtime, std::move(name), std::move(options))) {}

Service::~Service() {
    shutdown();
}

std::string Service::label() const {
    return impl_->label;
}

ProviderStatus Service::status() const {
    ProviderStatus s;
    s.label = impl_->label;
    s.available = !impl_->configError.has_value();
    s.summary = impl_->configError ? impl_->label + ": " + impl_->configError->describe()
                                   : impl_->label + ": " + impl_->options.baseUrl +
                                         (impl_->options.model.empty() ? "" : " (" + impl_->options.model + ")");
    return s;
}

Support Service::supports(const CapabilityBinding &capability) const {
    if (impl_->configError)
        return Support::notReady;
    if (capability.name != llm::Chat::name)
        return Support::no;
    if (capability.version.major != llm::Chat::version.major || capability.type != typeid(llm::Chat))
        return Support::incompatibleVersion;
    return Support::yes;
}

void Service::start(std::shared_ptr<detail::JobCore> job) {
    auto impl = impl_;
    std::lock_guard lock(impl->mutex);
    if (impl->stopped) {
        job->fail(Error{ErrorCode::unavailable, "service stopped", impl->label});
        return;
    }
    // Each request runs its own small event loop; finished threads are joined here.
    for (auto it = impl->workers.begin(); it != impl->workers.end();) {
        if (it->done->load()) {
            it->thread.join();
            it = impl->workers.erase(it);
        } else {
            ++it;
        }
    }
    auto done = std::make_shared<std::atomic<bool>>(false);
    impl->workers.push_back({std::thread([impl, job, done] {
                                 impl->run(job);
                                 done->store(true);
                             }),
                             done});
}

void Service::shutdown() {
    std::vector<Impl::Worker> workers;
    {
        std::lock_guard lock(impl_->mutex);
        impl_->stopped = true;
        for (auto &io : impl_->active)
            io->stop();
        workers.swap(impl_->workers);
    }
    for (auto &w : workers)
        if (w.thread.joinable())
            w.thread.join();
}

Service &addService(Runtime &runtime, const std::string &name, Options options) {
    auto service = std::make_shared<Service>(runtime, name, std::move(options));
    Service &ref = *service;
    runtime.declare<llm::Chat>();
    runtime.addProvider(service);
    return ref;
}

void install(Runtime &runtime) {
    runtime.declare<llm::Chat>();
    runtime.registerProviderFactory(
        "openai", [](Runtime &rt, const std::string &name, const rfl::Generic &section)
                      -> Result<std::shared_ptr<Provider>> {
            auto parsed = parseSection<Options>(section);
            if (!parsed)
                return parsed.error();
            Options o = std::move(parsed).value();
            for (std::string *secret : {&o.apiKey, &o.baseUrl}) {
                if (secret->empty())
                    continue;
                auto value = rt.resolveSecret(*secret);
                if (!value)
                    return Error{ErrorCode::invalidArgument, "secret '" + *secret + "' is not set"};
                *secret = *value;
            }
            auto url = net::parseUrl(o.baseUrl);
            if (!url)
                return url.error();
            return std::shared_ptr<Provider>(std::make_shared<Service>(rt, name, std::move(o)));
        });
}

} // namespace cyeip::adapters::openai
