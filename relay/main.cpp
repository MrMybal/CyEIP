// cyeip-relay: pairs clients and hosts that cannot reach each other directly
// (docs/DESIGN.md, section 11.3). Run it on a machine reachable from the internet.
//
//   cyeip-relay --listen 0.0.0.0:8443 --key <relay access key>
//   cyeip-relay --listen 0.0.0.0:8443 --tls-cert fullchain.pem --tls-key privkey.pem

#include <cyeip/Net.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <string>
#include <thread>

namespace {

std::atomic<bool> stopRequested{false};
extern "C" void onSignal(int) {
    stopRequested = true;
}

void logLine(const std::string &text) {
    const std::time_t now = std::time(nullptr);
    char stamp[32];
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &tm);
    std::fprintf(stderr, "%s cyeip-relay: %s\n", stamp, text.c_str());
    std::fflush(stderr);
}

const char *usageText = R"(usage: cyeip-relay [options]
  --listen <addr>        listen address (default 0.0.0.0:8443)
  --key <key>            access key required from hosts (recommended)
  --tls-cert <pem>       certificate chain (for example from Let's Encrypt)
  --tls-key <pem>        private key of the certificate
  --cert-dir <dir>       keep a self-signed certificate here when no --tls-cert is given (default: ./cyeip-relay-tls)
  --no-tls               plain WebSocket (only behind a TLS reverse proxy or a tunnel)
  --max-rooms <n>        default 256
  --max-sessions <n>     clients per room, default 16
  --version, --help
)";

} // namespace

int main(int argc, char **argv) {
    cyeip::net::RelayServerOptions options;
    options.tls.certDirectory = "cyeip-relay-tls";
    options.tls.commonName = "cyeip-relay";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "cyeip-relay: %s needs a value\n", arg.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--version") {
            const auto v = cyeip::libraryVersionString();
            std::printf("cyeip-relay %.*s (protocol %u)\n", static_cast<int>(v.size()), v.data(),
                        static_cast<unsigned>(cyeip::protocolVersion()));
            return 0;
        } else if (arg == "--help" || arg == "-h") {
            std::printf("%s", usageText);
            return 0;
        } else if (arg == "--listen") {
            options.listen = next();
        } else if (arg == "--key") {
            options.key = next();
        } else if (arg == "--tls-cert") {
            options.tls.certFile = next();
        } else if (arg == "--tls-key") {
            options.tls.keyFile = next();
        } else if (arg == "--cert-dir") {
            options.tls.certDirectory = next();
        } else if (arg == "--no-tls") {
            options.tls.enabled = false;
        } else if (arg == "--max-rooms") {
            options.maxRooms = static_cast<std::uint32_t>(std::stoul(next()));
        } else if (arg == "--max-sessions") {
            options.maxSessionsPerRoom = static_cast<std::uint32_t>(std::stoul(next()));
        } else {
            std::fprintf(stderr, "cyeip-relay: unknown option %s\n%s", arg.c_str(), usageText);
            return 2;
        }
    }

    std::string fingerprint;
    if (options.tls.enabled) {
        if (options.tls.certFile.empty()) {
            auto files = cyeip::net::ensureSelfSignedCertificate(options.tls.certDirectory, options.tls.commonName);
            if (!files) {
                logLine("cannot create a certificate: " + files.error().describe());
                return 1;
            }
            options.tls.certFile = files->certFile;
            options.tls.keyFile = files->keyFile;
            fingerprint = files->fingerprint;
        } else {
            auto fp = cyeip::net::certificateFingerprint(options.tls.certFile);
            if (fp)
                fingerprint = *fp;
        }
    }

    cyeip::net::IoThread io;
    auto server = cyeip::net::RelayServer::start(io, options, logLine);
    if (!server) {
        logLine("cannot start: " + server.error().describe());
        return 1;
    }
    logLine("listening on " + (*server)->address() + (options.tls.enabled ? " (TLS)" : " (no TLS)"));
    if (!fingerprint.empty())
        logLine("certificate fingerprint: " + fingerprint);
    if (options.key.empty())
        logLine("warning: no --key, any host may register a room");
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    while (!stopRequested)
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    logLine("stopping");
    (*server)->stop();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    io.stop();
    return 0;
}
