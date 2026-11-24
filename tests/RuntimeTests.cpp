#include "Check.h"
#include "TestCapabilities.h"

#include <cyeip/CyEIP.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <thread>

using namespace std::chrono_literals;
using namespace testcaps;

namespace {

cyeip::RuntimeOptions quietOptions() {
    cyeip::RuntimeOptions o;
    o.appId = "cyeip.tests";
    o.appVersion = "1.0.0";
    o.workerThreads = 4;
    o.log = [](cyeip::LogLevel, std::string_view) {};
    return o;
}

void provideAll(cyeip::Runtime &rt) {
    rt.provide<Upper>([](const UpperRequest &req, cyeip::Emitter<Upper> &) {
        UpperResult r{req.text};
        std::transform(r.text.begin(), r.text.end(), r.text.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return r;
    });
    rt.provide<Count>([](const CountRequest &req, cyeip::Emitter<Count> &out) -> cyeip::Result<CountResult> {
        int i = 0;
        for (; i < req.count; ++i) {
            if (out.cancelled())
                break;
            out.chunk({req.prefix + std::to_string(i), i});
            out.progress(static_cast<float>(i + 1) / static_cast<float>(req.count));
            if (req.delayMs)
                std::this_thread::sleep_for(std::chrono::milliseconds(req.delayMs));
        }
        return CountResult{i};
    });
    rt.provide<Echo>([](const EchoRequest &req, cyeip::Emitter<Echo> &out) {
        EchoResult r;
        while (auto input = out.nextInput()) {
            ++r.received;
            out.chunk({req.tag + ":" + input->text});
        }
        return r;
    });
}

} // namespace

CYEIP_TEST(runtime_unary_local) {
    cyeip::Runtime rt(quietOptions());
    provideAll(rt);
    auto job = rt.start<Upper>({"hello"});
    auto result = job.wait(5s);
    CYEIP_CHECK(result.ok());
    CYEIP_CHECK(result.ok() && result->text == "HELLO");
    CYEIP_CHECK(job.state() == cyeip::JobState::completed);
    CYEIP_CHECK(job.provider() == "local");
}

CYEIP_TEST(runtime_stream_callbacks_in_order) {
    cyeip::Runtime rt(quietOptions());
    provideAll(rt);
    std::vector<std::string> received;
    bool done = false;
    auto job = rt.start<Count>({5, 0, "t"});
    job.onChunk([&](const CountChunk &c) { received.push_back(c.text); })
        .onDone([&](const cyeip::Result<CountResult> &r) { done = r.ok() && r->emitted == 5; });
    auto result = job.wait(5s);
    CYEIP_CHECK(result.ok());
    CYEIP_CHECK(done);
    CYEIP_CHECK(received.size() == 5);
    CYEIP_CHECK(!received.empty() && received.front() == "t0" && received.back() == "t4");
    CYEIP_CHECK(job.progress().fraction == 1.0f);
}

CYEIP_TEST(runtime_stream_immediate_mode) {
    cyeip::Runtime rt(quietOptions());
    provideAll(rt);
    auto job = rt.start<Count>({4});
    std::vector<CountChunk> all;
    for (int i = 0; i < 200 && !job.finished(); ++i) {
        rt.pollFor(10ms);
        for (auto &c : job.takeChunks())
            all.push_back(c);
    }
    rt.poll();
    for (auto &c : job.takeChunks())
        all.push_back(c);
    CYEIP_CHECK(job.finished());
    CYEIP_CHECK(all.size() == 4);
}

CYEIP_TEST(runtime_bidi_inputs) {
    cyeip::Runtime rt(quietOptions());
    provideAll(rt);
    std::vector<std::string> echoes;
    auto job = rt.start<Echo>({"e"});
    job.onChunk([&](const EchoChunk &c) { echoes.push_back(c.text); });
    CYEIP_CHECK(job.send({"a"}));
    CYEIP_CHECK(job.send({"b"}));
    job.closeInput();
    CYEIP_CHECK(!job.send({"late"}));
    auto result = job.wait(5s);
    CYEIP_CHECK(result.ok() && result->received == 2);
    CYEIP_CHECK(echoes.size() == 2 && echoes[0] == "e:a" && echoes[1] == "e:b");
}

CYEIP_TEST(runtime_cancel_stream) {
    cyeip::Runtime rt(quietOptions());
    provideAll(rt);
    auto job = rt.start<Count>({1000, 5});
    std::this_thread::sleep_for(30ms);
    job.cancel();
    auto result = job.wait(5s);
    CYEIP_CHECK(!result.ok());
    CYEIP_CHECK(!result.ok() && result.error().code == cyeip::ErrorCode::cancelled);
    CYEIP_CHECK(job.state() == cyeip::JobState::cancelled);
}

CYEIP_TEST(runtime_handler_exception_is_provider_error) {
    cyeip::Runtime rt(quietOptions());
    rt.provide<Upper>([](const UpperRequest &, cyeip::Emitter<Upper> &) -> UpperResult {
        throw std::runtime_error("engine exploded");
    });
    auto result = rt.start<Upper>({"x"}).wait(5s);
    CYEIP_CHECK(!result.ok() && result.error().code == cyeip::ErrorCode::providerError);
    CYEIP_CHECK(!result.ok() && result.error().message == "engine exploded");
}

CYEIP_TEST(runtime_unknown_capability_unavailable) {
    cyeip::Runtime rt(quietOptions());
    auto result = rt.start<Upper>({"x"}).wait(5s);
    CYEIP_CHECK(!result.ok() && result.error().code == cyeip::ErrorCode::unavailable);
}

namespace {
// A provider that always refuses, to exercise the fallback chain.
class RefusingProvider : public cyeip::Provider {
public:
    explicit RefusingProvider(std::string label, cyeip::ErrorCode code) : label_(std::move(label)), code_(code) {}
    std::string label() const override { return label_; }
    cyeip::ProviderStatus status() const override { return {label_, true, "refuses everything", {}}; }
    cyeip::Support supports(const cyeip::CapabilityBinding &) const override { return cyeip::Support::yes; }
    void start(std::shared_ptr<cyeip::detail::JobCore> job) override {
        ++started;
        std::thread([job, this] { job->fail(cyeip::Error{code_, "refused", label_}); }).detach();
    }
    std::atomic<int> started{0};

private:
    std::string label_;
    cyeip::ErrorCode code_;
};
} // namespace

CYEIP_TEST(runtime_fallback_to_local) {
    cyeip::Runtime rt(quietOptions());
    provideAll(rt);
    auto remote = std::make_shared<RefusingProvider>("peer:down", cyeip::ErrorCode::unavailable);
    rt.addProvider(remote);
    rt.setRoute("test.upper", {"peer:down", {"local"}});
    auto job = rt.start<Upper>({"fallback"});
    auto result = job.wait(5s);
    CYEIP_CHECK(result.ok() && result->text == "FALLBACK");
    CYEIP_CHECK(job.provider() == "local");
    CYEIP_CHECK(remote->started == 1);
}

CYEIP_TEST(runtime_no_fallback_on_provider_error) {
    cyeip::Runtime rt(quietOptions());
    provideAll(rt);
    rt.addProvider(std::make_shared<RefusingProvider>("peer:broken", cyeip::ErrorCode::providerError));
    rt.setRoute("test.upper", {"peer:broken", {"local"}});
    auto result = rt.start<Upper>({"x"}).wait(5s);
    CYEIP_CHECK(!result.ok() && result.error().code == cyeip::ErrorCode::providerError);
}

CYEIP_TEST(runtime_local_only_never_routed_remote) {
    cyeip::Runtime rt(quietOptions());
    auto remote = std::make_shared<RefusingProvider>("peer:x", cyeip::ErrorCode::unavailable);
    rt.addProvider(remote);
    rt.setDefaultRoute({"peer:x", {}});
    rt.provide<LocalSecret>([](const SecretRequest &, cyeip::Emitter<LocalSecret> &) { return SecretResult{true}; });
    auto result = rt.start<LocalSecret>({"/x"}).wait(5s);
    CYEIP_CHECK(result.ok() && result->exists);
    CYEIP_CHECK(remote->started == 0);
    CYEIP_CHECK(rt.local().exposable().size() == 0);
}

CYEIP_TEST(runtime_concurrency_limit) {
    cyeip::Runtime rt(quietOptions());
    std::atomic<int> active{0}, peak{0};
    cyeip::ProvideOptions one;
    one.concurrency = 1;
    rt.provide<Upper>(
        [&](const UpperRequest &req, cyeip::Emitter<Upper> &) {
            const int now = ++active;
            peak = std::max(peak.load(), now);
            std::this_thread::sleep_for(20ms);
            --active;
            return UpperResult{req.text};
        },
        one);
    std::vector<cyeip::Job<Upper>> jobs;
    for (int i = 0; i < 4; ++i)
        jobs.push_back(rt.start<Upper>({std::to_string(i)}));
    for (auto &j : jobs)
        CYEIP_CHECK(j.wait(5s).ok());
    CYEIP_CHECK(peak == 1);
}

CYEIP_TEST(codec_roundtrip_and_tolerance) {
    CountRequest in{7, 3, "abc"};
    auto bytes = cyeip::encode(in);
    CYEIP_CHECK(bytes.ok());
    auto out = cyeip::decode<CountRequest>(*bytes);
    CYEIP_CHECK(out.ok() && out->count == 7 && out->delayMs == 3 && out->prefix == "abc");
    // A newer sender with an extra field, an older one missing fields.
    struct Newer {
        int count = 2;
        std::string prefix = "p";
        double extra = 1.5;
    };
    auto newer = cyeip::decode<CountRequest>(*cyeip::encode(Newer{}));
    CYEIP_CHECK(newer.ok() && newer->count == 2 && newer->prefix == "p" && newer->delayMs == 0);
    const char garbage[] = {static_cast<char>(0xc1 - 256), static_cast<char>(-1), 0};
    CYEIP_CHECK(!cyeip::decode<CountRequest>(std::span<const char>(garbage, 3)).ok());
    CYEIP_CHECK(!cyeip::decode<CountRequest>(std::span<const char>()).ok());
}

CYEIP_TEST(sha256_known_vectors) {
    CYEIP_CHECK(cyeip::sha256Digest(std::span<const char>("abc", 3)) ==
                "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CYEIP_CHECK(cyeip::sha256Digest(std::span<const char>()) ==
                "sha256:e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    std::string million(1000000, 'a');
    CYEIP_CHECK(cyeip::sha256Digest(million) ==
                "sha256:cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

CYEIP_TEST(resource_file_and_memory) {
    const auto path = std::filesystem::temp_directory_path() / "cyeip-test-resource.bin";
    {
        std::ofstream f(path, std::ios::binary);
        f << "abc";
    }
    auto file = cyeip::Resource::fromFile(path, "text/plain");
    CYEIP_CHECK(file.ok());
    CYEIP_CHECK(file.ok() && file->size() == 3 && file->name() == "cyeip-test-resource.bin");
    auto memory = cyeip::Resource::fromBytes({'a', 'b', 'c'}, "text/plain", "m");
    CYEIP_CHECK(file.ok() && file->digest() == memory.digest());
    CYEIP_CHECK(file.ok() && *file == memory);
    char buffer[2];
    auto n = memory.read(1, buffer);
    CYEIP_CHECK(n.ok() && *n == 2 && buffer[0] == 'b');
    CYEIP_CHECK(!cyeip::Resource::fromFile(path.string() + ".missing").ok());
    std::filesystem::remove(path);
}

CYEIP_TEST(config_parse_routes_and_groups) {
    auto config = cyeip::Config::parse(R"({
        "cyeip": 1,
        "capabilities": { "llm": { "provider": "peer:gpu", "fallback": ["local"] } },
        "groups": { "llm": ["test.upper"] },
        "default": { "provider": "local" },
        "unknownField": true
    })");
    CYEIP_CHECK(config.ok());
    if (!config.ok())
        return;
    cyeip::Runtime rt(quietOptions());
    CYEIP_CHECK(rt.configure(*config).ok());
    CYEIP_CHECK(rt.route("test.upper").provider == "peer:gpu");
    CYEIP_CHECK(rt.route("test.count").provider == "local");
    provideAll(rt);
    CYEIP_CHECK(rt.resolve("test.upper") == "local"); // peer:gpu is not configured
    CYEIP_CHECK(!cyeip::Config::parse(R"({"cyeip": 2})").ok());
    CYEIP_CHECK(!cyeip::Config::parse("{ not json").ok());
}

CYEIP_TEST(config_peer_without_module_is_reported) {
    auto config = cyeip::Config::parse(R"({"peers": {"gpu": {"url": "wss://x"}}})");
    CYEIP_CHECK(config.ok());
    cyeip::Runtime rt(quietOptions());
    auto applied = rt.configure(*config);
    CYEIP_CHECK(!applied.ok() && applied.error().code == cyeip::ErrorCode::notFound);
}

CYEIP_TEST(secret_resolution) {
    cyeip::Runtime rt(quietOptions());
    CYEIP_CHECK(rt.resolveSecret("plain") == std::optional<std::string>("plain"));
    CYEIP_CHECK(!rt.resolveSecret("env:CYEIP_SURELY_NOT_DEFINED_42").has_value());
}

CYEIP_TEST(connection_event_description) {
    cyeip::ConnectionEvent e;
    e.source = "peer:colab";
    e.status.state = cyeip::ConnectionState::connected;
    e.status.latencyMs = 42;
    cyeip::RemoteInfo remote;
    remote.app = "monapp";
    remote.appVersion = "1.2";
    remote.machine.os = "linux";
    remote.machine.arch = "x64";
    remote.machine.cpuCores = 2;
    remote.machine.extra["gpu"] = "T4";
    e.status.remote = remote;
    const auto text = cyeip::describe(e);
    CYEIP_CHECK(text == "peer:colab: connected to monapp 1.2 on linux-x64 (2 cores, gpu: T4), 42 ms");
}
