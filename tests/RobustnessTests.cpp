// Deterministic robustness tests, run by every check: corrupted frames, payloads
// and configurations, and a live host and relay flooded with invalid messages.
// The libFuzzer targets in fuzz/ explore the same surfaces without a time limit.

#include "Check.h"
#include "TestCapabilities.h"

#include <cyeip/CyEIP.h>

#include <atomic>
#include <future>
#include <random>
#include <thread>

using namespace std::chrono_literals;
using namespace testcaps;

namespace {

cyeip::RuntimeOptions quiet() {
    cyeip::RuntimeOptions o;
    o.appId = "cyeip.tests";
    o.appVersion = "1.0.0";
    o.log = [](cyeip::LogLevel, std::string_view) {};
    return o;
}

cyeip::Bytes randomBytes(std::mt19937 &rng, std::size_t maxSize) {
    std::uniform_int_distribution<std::size_t> size(0, maxSize);
    std::uniform_int_distribution<int> byte(0, 255);
    cyeip::Bytes out(size(rng));
    for (auto &b : out)
        b = static_cast<char>(byte(rng) - 128);
    return out;
}

// Flips, inserts and removes bytes of a valid message.
cyeip::Bytes mutate(std::mt19937 &rng, cyeip::Bytes data) {
    std::uniform_int_distribution<int> op(0, 3);
    std::uniform_int_distribution<int> byte(0, 255);
    const int rounds = 1 + static_cast<int>(rng() % 4);
    for (int r = 0; r < rounds; ++r) {
        const std::size_t at = data.empty() ? 0 : rng() % data.size();
        switch (op(rng)) {
        case 0:
            if (!data.empty())
                data[at] = static_cast<char>(byte(rng) - 128);
            break;
        case 1:
            data.insert(data.begin() + static_cast<std::ptrdiff_t>(at), static_cast<char>(byte(rng) - 128));
            break;
        case 2:
            if (!data.empty())
                data.erase(data.begin() + static_cast<std::ptrdiff_t>(at));
            break;
        default:
            data.resize(at);
            break;
        }
    }
    return data;
}

const cyeip::net::MessageType allTypes[] = {
    cyeip::net::MessageType::hello, cyeip::net::MessageType::welcome, cyeip::net::MessageType::reject,
    cyeip::net::MessageType::call, cyeip::net::MessageType::input, cyeip::net::MessageType::inputEnd,
    cyeip::net::MessageType::cancel, cyeip::net::MessageType::accepted, cyeip::net::MessageType::chunk,
    cyeip::net::MessageType::progress, cyeip::net::MessageType::result, cyeip::net::MessageType::error,
    cyeip::net::MessageType::blobHave, cyeip::net::MessageType::blobHaveReply, cyeip::net::MessageType::blobPut,
    cyeip::net::MessageType::blobStored, cyeip::net::MessageType::blobGet, cyeip::net::MessageType::blobData,
    cyeip::net::MessageType::ping, cyeip::net::MessageType::pong, cyeip::net::MessageType::ack,
    cyeip::net::MessageType::bye, cyeip::net::MessageType::relayHost, cyeip::net::MessageType::relayJoin,
    cyeip::net::MessageType::relayAccept, cyeip::net::MessageType::secureInit};

bool waitFor(cyeip::Runtime &rt, const std::function<bool()> &condition, std::chrono::milliseconds timeout = 10s) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end) {
        if (condition())
            return true;
        rt.pollFor(20ms);
    }
    return condition();
}

std::shared_ptr<cyeip::net::Connection> rawConnect(cyeip::net::IoThread &io, std::uint16_t port) {
    auto url = cyeip::net::parseUrl("ws://127.0.0.1:" + std::to_string(port));
    std::promise<std::shared_ptr<cyeip::net::Connection>> done;
    auto future = done.get_future();
    cyeip::net::connect(io, *url, {}, [&done](cyeip::Result<std::shared_ptr<cyeip::net::Connection>> r) {
        done.set_value(r ? *r : nullptr);
    });
    if (future.wait_for(10s) != std::future_status::ready)
        return nullptr;
    return future.get();
}

} // namespace

CYEIP_TEST(robust_frames_and_metadata) {
    std::mt19937 rng(1234);
    const auto valid = cyeip::net::encodeFrame(cyeip::net::makeFrame(
        cyeip::net::MessageType::call, 7, cyeip::net::CallMeta{"test.upper", 1, 0, {"sha256:00"}}, cyeip::Bytes(40, 'x')));
    int decoded = 0;
    for (int i = 0; i < 20000; ++i) {
        const auto bytes = (i % 2) ? randomBytes(rng, 300) : mutate(rng, valid);
        auto frame = cyeip::net::decodeFrame(bytes);
        if (!frame)
            continue;
        ++decoded;
        (void)cyeip::net::readMeta<cyeip::net::HelloMeta>(*frame);
        (void)cyeip::net::readMeta<cyeip::net::CallMeta>(*frame);
        (void)cyeip::net::readMeta<cyeip::net::BlobChunkMeta>(*frame);
        (void)cyeip::net::readMeta<cyeip::net::WelcomeMeta>(*frame);
        (void)cyeip::net::readMeta<cyeip::net::ResultMeta>(*frame);
        auto back = cyeip::net::decodeFrame(cyeip::net::encodeFrame(*frame));
        CYEIP_CHECK(back.ok() && back->payload == frame->payload && back->meta == frame->meta);
    }
    CYEIP_CHECK(decoded > 100); // the mutations do reach the metadata decoders
}

CYEIP_TEST(robust_msgpack_allocation_bomb) {
    // map(1) { "capability": array32 announcing 0xaa746573 elements } in a few bytes.
    const unsigned char bomb[] = {0x81, 0xaa, 'c', 'a', 'p', 'a', 'b', 'i', 'l', 'i', 't', 'y',
                                  0xdd, 0xaa, 0x74, 0x65, 0x73, 0x01};
    const std::span<const char> bytes(reinterpret_cast<const char *>(bomb), sizeof(bomb));
    CYEIP_CHECK(!cyeip::detail::validMsgpack(bytes));
    CYEIP_CHECK(!cyeip::decode<cyeip::net::CallMeta>(bytes).ok());
    // Too deep, trailing bytes, truncated string.
    std::vector<char> deep(40, static_cast<char>(0x91));
    deep.push_back(0x01);
    CYEIP_CHECK(!cyeip::detail::validMsgpack(deep));
    const char trailing[] = {0x01, 0x02};
    CYEIP_CHECK(!cyeip::detail::validMsgpack(std::span<const char>(trailing, 2)));
    const char truncated[] = {static_cast<char>(0xa5), 'a', 'b'};
    CYEIP_CHECK(!cyeip::detail::validMsgpack(std::span<const char>(truncated, 3)));
    // Valid encodings still pass.
    CYEIP_CHECK(cyeip::detail::validMsgpack(*cyeip::encode(cyeip::net::WelcomeMeta{})));
    CYEIP_CHECK(cyeip::detail::validMsgpack(*cyeip::encode(FileRequest{cyeip::Resource::fromBytes({'x'}), "s"})));
}

CYEIP_TEST(robust_payloads_and_configuration) {
    std::mt19937 rng(42);
    FileRequest request{cyeip::Resource::fromBytes({'a', 'b'}, "text/plain", "f"), "suffix"};
    const auto valid = *cyeip::encode(request);
    const auto validCount = *cyeip::encode(CountRequest{5, 1, "p"});
    for (int i = 0; i < 20000; ++i) {
        (void)cyeip::decode<FileRequest>(mutate(rng, valid));
        (void)cyeip::decode<CountRequest>(mutate(rng, validCount));
        (void)cyeip::decode<EchoInput>(randomBytes(rng, 64));
    }
    const std::string config = R"({"cyeip":1,"peers":{"a":{"url":"wss://x","token":"t"}},
        "capabilities":{"x":{"provider":"peer:a","fallback":["local"]}},"default":{"provider":"local"}})";
    const cyeip::Bytes configBytes(config.begin(), config.end());
    for (int i = 0; i < 5000; ++i) {
        auto m = mutate(rng, configBytes);
        (void)cyeip::Config::parse(std::string(m.begin(), m.end()));
    }
    CYEIP_CHECK(cyeip::Config::parse(config).ok());
}

CYEIP_TEST(robust_host_survives_hostile_client) {
    cyeip::Runtime hostRt(quiet());
    hostRt.provide<Upper>([](const UpperRequest &r, cyeip::Emitter<Upper> &) { return UpperResult{r.text + "!"}; });
    hostRt.provide<Echo>([](const EchoRequest &, cyeip::Emitter<Echo> &out) {
        EchoResult r;
        while (out.nextInput())
            ++r.received;
        return r;
    });
    cyeip::host::HostOptions ho;
    ho.listen = "127.0.0.1:0";
    ho.tls = false;
    ho.token = "tok";
    ho.limits.handshakeTimeoutMs = 2000;
    cyeip::host::Host host(hostRt, ho);
    CYEIP_CHECK(host.start().ok());
    cyeip::net::IoThread io;
    std::mt19937 rng(7);

    // 1. Garbage before HELLO: the host closes the connection.
    for (int c = 0; c < 5; ++c) {
        auto conn = rawConnect(io, host.port());
        CYEIP_CHECK(conn != nullptr);
        if (!conn)
            return;
        std::atomic<bool> closed{false};
        conn->start([](cyeip::Bytes &&) {}, [&](const cyeip::Error &) { closed = true; });
        conn->send(randomBytes(rng, 200));
        CYEIP_CHECK(waitFor(hostRt, [&] { return closed.load(); }, 5s));
    }

    // 2. An authenticated client sending thousands of corrupted frames.
    auto conn = rawConnect(io, host.port());
    CYEIP_CHECK(conn != nullptr);
    if (!conn)
        return;
    std::atomic<int> replies{0};
    std::atomic<bool> closed{false};
    conn->start([&](cyeip::Bytes &&) { ++replies; }, [&](const cyeip::Error &) { closed = true; });
    cyeip::net::HelloMeta hello;
    hello.app = "cyeip.tests";
    hello.token = "tok";
    conn->sendFrame(cyeip::net::makeFrame(cyeip::net::MessageType::hello, 0, hello));
    CYEIP_CHECK(waitFor(hostRt, [&] { return replies.load() > 0; }, 5s)); // WELCOME
    const auto validCall = cyeip::net::encodeFrame(cyeip::net::makeFrame(
        cyeip::net::MessageType::call, 1, cyeip::net::CallMeta{"test.upper", 1, 0, {}}, *cyeip::encode(UpperRequest{"x"})));
    for (int i = 0; i < 3000 && !closed; ++i) {
        cyeip::net::Frame f;
        f.type = allTypes[rng() % std::size(allTypes)];
        f.job = rng() % 8;
        f.meta = randomBytes(rng, 48);
        f.payload = randomBytes(rng, 64);
        if (i % 3 == 0)
            conn->send(mutate(rng, validCall));
        else if (i % 7 == 0)
            conn->sendFrame(cyeip::net::makeFrame(cyeip::net::MessageType::blobPut, rng() % 4,
                                                  cyeip::net::BlobChunkMeta{"sha256:" + std::string(64, 'a'), rng(),
                                                                            rng()},
                                                  randomBytes(rng, 32)));
        else
            conn->sendFrame(f);
    }
    std::this_thread::sleep_for(300ms);
    conn->close();

    // 3. The host still serves a normal client.
    cyeip::Runtime rt(quiet());
    cyeip::peer::PeerOptions po;
    po.url = "ws://127.0.0.1:" + std::to_string(host.port());
    po.token = "tok";
    auto &peer = cyeip::peer::addPeer(rt, "ok", po);
    CYEIP_CHECK(waitFor(rt, [&] { return peer.connection().state == cyeip::ConnectionState::connected; }));
    auto r = rt.start<Upper>({"still alive"}, {"peer:ok"}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "still alive!");
}

CYEIP_TEST(robust_relay_survives_garbage) {
    cyeip::net::IoThread io;
    cyeip::net::RelayServerOptions ro;
    ro.listen = "127.0.0.1:0";
    ro.tls.enabled = false;
    auto relay = cyeip::net::RelayServer::start(io, ro);
    CYEIP_CHECK(relay.ok());
    if (!relay.ok())
        return;
    std::mt19937 rng(99);
    for (int c = 0; c < 20; ++c) {
        auto conn = rawConnect(io, (*relay)->port());
        if (!conn)
            continue;
        conn->start([](cyeip::Bytes &&) {}, [](const cyeip::Error &) {});
        if (c % 2) {
            conn->send(randomBytes(rng, 100));
        } else {
            cyeip::net::Frame f;
            f.type = allTypes[rng() % std::size(allTypes)];
            f.meta = randomBytes(rng, 40);
            conn->sendFrame(f);
        }
    }
    std::this_thread::sleep_for(300ms);
    CYEIP_CHECK((*relay)->rooms() == 0);

    // Normal pairing still works.
    cyeip::Runtime hostRt(quiet());
    hostRt.provide<Upper>([](const UpperRequest &r, cyeip::Emitter<Upper> &) { return UpperResult{r.text}; });
    cyeip::host::HostOptions ho;
    ho.listenEnabled = false;
    ho.relay = "ws://127.0.0.1:" + std::to_string((*relay)->port());
    ho.token = "tok";
    cyeip::host::Host host(hostRt, ho);
    CYEIP_CHECK(host.start().ok());
    CYEIP_CHECK(waitFor(hostRt, [&] { return (*relay)->rooms() == 1; }));
    cyeip::Runtime rt(quiet());
    cyeip::peer::PeerOptions po;
    po.relay = ho.relay;
    po.room = host.room();
    po.token = "tok";
    auto &peer = cyeip::peer::addPeer(rt, "via", po);
    CYEIP_CHECK(waitFor(rt, [&] { return peer.connection().state == cyeip::ConnectionState::connected; }));
    auto r = rt.start<Upper>({"ok"}, {"peer:via"}).wait(10s);
    CYEIP_CHECK(r.ok() && r->text == "ok");
    (*relay)->stop();
}
