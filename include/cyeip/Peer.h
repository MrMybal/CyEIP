#pragma once

// CyEIP::Peer: the "peer:<name>" provider, which runs jobs on the same application
// started as a host on another machine (docs/DESIGN.md, sections 5.3, 11 and 13.1).
//
//   cyeip::peer::PeerOptions o;
//   o.url = "wss://xxxx.trycloudflare.com";   // direct or tunnel
//   // o.relay = "wss://relay.example.com"; o.room = "...";   // relay
//   // o.listen = "0.0.0.0:7777";                              // reverse: the host connects to us
//   o.token = "...";
//   auto &colab = cyeip::peer::addPeer(rt, "colab-1", o);  // connects in the background
//   rt.setRoute("monapp.separate", {"peer:colab-1", {"local"}});

#include <cyeip/Net.h>
#include <cyeip/Runtime.h>

#include <memory>
#include <string>

namespace cyeip::peer {

CYEIP_API const ModuleInfo &moduleInfo();

struct PeerOptions {
    // Exactly one way to reach the host:
    std::string url;    // ws:// or wss:// (direct, or the public address of a tunnel)
    std::string relay;  // wss:// address of a cyeip-relay ...
    std::string room;   // ... and the room the host registered
    bool endToEnd = true; // relay only: encrypt end to end with a key bound to the token
    std::string listen; // reverse connection: "0.0.0.0:7777", the host dials in with --connect-to

    std::string token;              // access token checked by the host
    std::string fingerprint;        // pins the host (or relay) certificate: "sha256:AB:CD:..."
    std::string caFile;             // extra trusted CA bundle
    bool insecureSkipVerify = false; // tests only

    // Reverse connection: TLS served to the dialing host.
    bool tls = true;
    std::string certFile, keyFile; // empty = self-signed in certDirectory
    std::string certDirectory;     // default: net::defaultCertificateDirectory(appId)/peer-<name>

    bool autoConnect = true;
    std::uint32_t connectWaitMs = 10000;   // how long a job waits for a connection in progress
    std::uint32_t handshakeTimeoutMs = 15000;
    std::uint32_t reconnectMaxMs = 30000;
    std::uint32_t pingIntervalMs = 5000;
};

class CYEIP_API Peer final : public Provider {
public:
    Peer(Runtime &runtime, std::string name, PeerOptions options);
    ~Peer() override;

    const std::string &name() const;
    const PeerOptions &options() const;

    // Asynchronous; reconnects automatically until disconnect() or a final failure.
    void connect();
    void disconnect();
    ConnectionStatus connection() const;
    // Self-signed certificate fingerprint served in reverse mode (to pin on the host).
    std::string fingerprint() const;
    // Port waited on in reverse mode, 0 otherwise or before connect().
    std::uint16_t listeningPort() const;

    std::string label() const override;
    ProviderStatus status() const override;
    Support supports(const CapabilityBinding &capability) const override;
    void start(std::shared_ptr<detail::JobCore> job) override;
    void shutdown() override;

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

// Creates the peer, registers it as "peer:<name>" and connects if autoConnect.
CYEIP_API Peer &addPeer(Runtime &runtime, const std::string &name, PeerOptions options);
// Lets Runtime::configure() create peers from the "peers" section.
CYEIP_API void install(Runtime &runtime);
CYEIP_API Result<PeerOptions> parseOptions(Runtime &runtime, const rfl::Generic &section);

} // namespace cyeip::peer
