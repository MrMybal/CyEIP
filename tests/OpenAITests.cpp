// The OpenAI-compatible adapter against a local fake server (no network access).

#include "Check.h"

#include <cyeip/CyEIP.h>

#include <boost/asio.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>

#include <atomic>
#include <thread>

using namespace std::chrono_literals;
namespace asio = boost::asio;
namespace http = boost::beast::http;
using tcp = asio::ip::tcp;

namespace {

// Serves one request per connection with a canned response, and records the request.
class FakeServer {
public:
    FakeServer(unsigned status, std::string body, std::string contentType = "text/event-stream")
        : acceptor_(io_, tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0)), status_(status),
          body_(std::move(body)), contentType_(std::move(contentType)) {
        thread_ = std::thread([this] { serve(); });
    }
    ~FakeServer() {
        stop_ = true;
        // Closing the acceptor from another thread does not wake a blocking accept() on
        // Linux: connect once instead, so that serve() sees stop_ and returns.
        boost::system::error_code ec;
        {
            asio::io_context io;
            tcp::socket waker(io);
            waker.connect(acceptor_.local_endpoint(ec), ec);
        }
        if (thread_.joinable())
            thread_.join();
        acceptor_.close(ec);
    }
    std::uint16_t port() const { return acceptor_.local_endpoint().port(); }
    std::string lastBody() {
        std::lock_guard lock(mutex_);
        return lastBody_;
    }
    std::string lastAuth() {
        std::lock_guard lock(mutex_);
        return lastAuth_;
    }
    std::string lastTarget() {
        std::lock_guard lock(mutex_);
        return lastTarget_;
    }

private:
    void serve() {
        while (!stop_) {
            boost::system::error_code ec;
            tcp::socket socket(io_);
            acceptor_.accept(socket, ec);
            if (ec)
                return;
            boost::beast::flat_buffer buffer;
            http::request<http::string_body> req;
            http::read(socket, buffer, req, ec);
            if (ec)
                continue;
            {
                std::lock_guard lock(mutex_);
                lastBody_ = req.body();
                lastAuth_ = std::string(req[http::field::authorization]);
                lastTarget_ = std::string(req.target());
            }
            http::response<http::string_body> res{static_cast<http::status>(status_), 11};
            res.set(http::field::content_type, contentType_);
            res.body() = body_;
            res.prepare_payload();
            http::write(socket, res, ec);
            socket.shutdown(tcp::socket::shutdown_both, ec);
        }
    }

    asio::io_context io_;
    tcp::acceptor acceptor_;
    unsigned status_;
    std::string body_, contentType_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::string lastBody_, lastAuth_, lastTarget_;
};

cyeip::RuntimeOptions quiet() {
    cyeip::RuntimeOptions o;
    o.appId = "cyeip.tests";
    o.log = [](cyeip::LogLevel, std::string_view) {};
    return o;
}

const char *sse = "data: {\"model\":\"fake-1\",\"choices\":[{\"delta\":{\"role\":\"assistant\"}}]}\n\n"
                  "data: {\"choices\":[{\"delta\":{\"content\":\"Bon\"}}]}\n\n"
                  "data: {\"choices\":[{\"delta\":{\"content\":\"jour\"}}]}\n\n"
                  "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
                  "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":7,\"completion_tokens\":2}}\n\n"
                  "data: [DONE]\n\n";

} // namespace

CYEIP_TEST(openai_streaming_chat) {
    FakeServer server(200, sse);
    cyeip::Runtime rt(quiet());
    cyeip::adapters::openai::Options o;
    o.baseUrl = "http://127.0.0.1:" + std::to_string(server.port()) + "/v1/";
    o.apiKey = "sk-test";
    o.model = "fake-1";
    cyeip::adapters::openai::addService(rt, "fake", o);
    rt.setRoute("llm.chat", {"service:fake", {}});

    cyeip::llm::ChatRequest req;
    req.messages = {{"system", "Réponds en français."}, {"user", "Dis \"bonjour\"\n"}};
    req.params.maxTokens = 16;
    req.extra["seed"] = "42";
    req.extra["user"] = "someone";
    std::string streamed;
    auto job = rt.start<cyeip::llm::Chat>(req);
    job.onChunk([&](const cyeip::llm::ChatChunk &c) { streamed += c.text; });
    auto result = job.wait(10s);
    CYEIP_CHECK(result.ok());
    if (!result.ok())
        return;
    CYEIP_CHECK(streamed == "Bonjour");
    CYEIP_CHECK(result->text == "Bonjour");
    CYEIP_CHECK(result->finishReason == "stop");
    CYEIP_CHECK(result->model == "fake-1");
    CYEIP_CHECK(result->usage.promptTokens == 7 && result->usage.completionTokens == 2);
    CYEIP_CHECK(job.provider() == "service:fake");
    CYEIP_CHECK(server.lastTarget() == "/v1/chat/completions");
    CYEIP_CHECK(server.lastAuth() == "Bearer sk-test");
    const auto body = server.lastBody();
    CYEIP_CHECK(body.find("\"stream\":true") != std::string::npos);
    CYEIP_CHECK(body.find("\"max_tokens\":16") != std::string::npos);
    CYEIP_CHECK(body.find("\"seed\":42") != std::string::npos);
    CYEIP_CHECK(body.find("\"user\":\"someone\"") != std::string::npos);
    CYEIP_CHECK(body.find("Dis \\\"bonjour\\\"\\n") != std::string::npos);
}

CYEIP_TEST(openai_http_errors_are_normalized) {
    FakeServer server(401, "{\"error\":{\"message\":\"Invalid API key\"}}", "application/json");
    cyeip::Runtime rt(quiet());
    cyeip::adapters::openai::Options o;
    o.baseUrl = "http://127.0.0.1:" + std::to_string(server.port()) + "/v1";
    o.model = "m";
    cyeip::adapters::openai::addService(rt, "fake", o);
    rt.provide<cyeip::llm::Chat>([](const cyeip::llm::ChatRequest &, cyeip::Emitter<cyeip::llm::Chat> &out) {
        out.chunk({"local"});
        return cyeip::llm::ChatResult{"local", "stop", "local-model", {}};
    });
    // Without fallback: the error reaches the application.
    auto failed = rt.start<cyeip::llm::Chat>({{{"user", "x"}}, {}, {}}, {"service:fake"}).wait(10s);
    CYEIP_CHECK(!failed.ok() && failed.error().code == cyeip::ErrorCode::unauthenticated);
    CYEIP_CHECK(!failed.ok() && failed.error().message.find("Invalid API key") != std::string::npos);
    // With fallback: unauthenticated lets the router try the next provider.
    rt.setRoute("llm.chat", {"service:fake", {"local"}});
    auto job = rt.start<cyeip::llm::Chat>({{{"user", "x"}}, {}, {}});
    auto ok = job.wait(10s);
    CYEIP_CHECK(ok.ok() && ok->text == "local");
    CYEIP_CHECK(job.provider() == "local");
}

CYEIP_TEST(openai_from_configuration) {
    FakeServer server(200, sse);
    cyeip::Runtime rt(quiet());
    cyeip::adapters::openai::install(rt);
    auto config = cyeip::Config::parse(R"({
        "services": { "ollama": { "adapter": "openai", "baseUrl": "http://127.0.0.1:)" +
                                       std::to_string(server.port()) + R"(/v1", "model": "llama" } },
        "capabilities": { "llm.chat": { "provider": "service:ollama" } }
    })");
    CYEIP_CHECK(config.ok());
    CYEIP_CHECK(config.ok() && rt.configure(*config).ok());
    CYEIP_CHECK(rt.resolve("llm.chat") == "service:ollama");
    auto r = rt.start<cyeip::llm::Chat>({{{"user", "x"}}, {}, {}}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "Bonjour");
    CYEIP_CHECK(server.lastBody().find("\"model\":\"llama\"") != std::string::npos);
}

CYEIP_TEST(openai_unreachable_is_unavailable) {
    cyeip::Runtime rt(quiet());
    cyeip::adapters::openai::Options o;
    o.baseUrl = "http://127.0.0.1:1/v1";
    o.model = "m";
    cyeip::adapters::openai::addService(rt, "down", o);
    auto r = rt.start<cyeip::llm::Chat>({{{"user", "x"}}, {}, {}}, {"service:down"}).wait(10s);
    CYEIP_CHECK(!r.ok() && r.error().code == cyeip::ErrorCode::unavailable);
}
