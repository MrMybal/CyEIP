#pragma once

// CyEIP::Host: exposes the application's local capabilities to remote clients
// (docs/DESIGN.md, sections 11, 12 and 13). The host is the application itself,
// started with --serve on Windows, Linux or macOS.
//
//   cyeip::host::HostOptions o;
//   o.listen = "0.0.0.0:7777";            // TLS with a self-signed certificate by default
//   // o.connectTo = "wss://my-pc:7777";  // reverse connection
//   // o.relay = "wss://relay"; o.room = "...";
//   cyeip::host::Host host(rt, o);
//   if (auto started = host.start(); !started) { ... }
//   host.run();                            // until stop() or Ctrl+C (with cyeip::cli)

#include <cyeip/Net.h>
#include <cyeip/Runtime.h>

#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cyeip::host {

CYEIP_API const ModuleInfo &moduleInfo();

struct Limits {
    std::uint32_t maxClients = 8;
    std::uint32_t maxJobsPerClient = 16;
    std::uint64_t maxFrameBytes = net::defaultMaxFrameBytes;
    std::uint64_t maxResourceBytes = 4ull * 1024 * 1024 * 1024;  // one uploaded resource
    std::uint64_t maxCacheBytes = 16ull * 1024 * 1024 * 1024;    // whole cache, oldest files evicted
    std::uint32_t handshakeTimeoutMs = 15000;
};

struct HostOptions {
    // Ways to be reached (any combination):
    bool listenEnabled = true;
    std::string listen = "127.0.0.1:7777";
    std::string connectTo; // reverse connection to a client that listens
    std::string relay;     // register on a relay ...
    std::string room;      // ... in this room (generated when empty)
    std::string relayKey;  // access key of the relay, if it requires one
    bool endToEnd = true;  // encrypt relayed sessions end to end (the relay sees only ciphertext)

    std::string token;          // generated when empty
    bool requireToken = true;

    // TLS of the listening socket.
    bool tls = true;
    std::string certFile, keyFile; // empty = self-signed in certDirectory (stable fingerprint)
    std::string certDirectory;     // default: per-user configuration directory
    bool insecure = false;         // allow plain WebSocket on a non-loopback address

    // Outgoing connections (connectTo, relay).
    std::string fingerprint;
    std::string caFile;
    bool insecureSkipVerify = false;

    std::vector<std::string> expose; // capabilities to expose; empty = all exposable
    std::uint32_t resumeGraceMs = 60000; // keep a disconnected session (and its jobs) this long; 0 = never
    Limits limits;
    std::map<std::string, std::string> machineExtra; // "gpu": "Tesla T4", ...
};

class CYEIP_API Host {
public:
    Host(Runtime &runtime, HostOptions options);
    ~Host();
    Host(const Host &) = delete;
    Host &operator=(const Host &) = delete;

    Result<void> start();
    void stop();
    // Blocks, delivering runtime events, until stop() or *stopFlag becomes true.
    int run(const std::atomic<bool> *stopFlag = nullptr);
    bool running() const;

    const std::string &token() const;
    const std::string &room() const;
    std::string fingerprint() const; // of the listening certificate, empty without TLS
    std::uint16_t port() const;      // listening port, 0 when not listening
    std::vector<std::string> exposed() const;
    std::size_t clients() const;
    // Human-readable lines describing how to reach this host (for the command line).
    std::vector<std::string> describe() const;

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

// Default directory for host certificates: per user, per application.
CYEIP_API std::string defaultCertificateDirectory(const std::string &appId);

} // namespace cyeip::host
