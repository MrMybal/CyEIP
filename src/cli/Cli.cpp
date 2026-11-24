#include <cyeip/Cli.h>

#include <csignal>
#include <cstdlib>
#include <sstream>

namespace cyeip::cli {

const ModuleInfo &moduleInfo() {
    static const ModuleInfo info{"Cli", "Common command-line options, reports and host loop", "M5", true};
    return info;
}

namespace {

std::string envValue(const char *name) {
#if defined(_MSC_VER)
    char *buffer = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&buffer, &size, name) != 0 || !buffer)
        return {};
    std::string out(buffer);
    std::free(buffer);
    return out;
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

std::vector<std::string> split(const std::string &list) {
    std::vector<std::string> out;
    std::stringstream ss(list);
    std::string item;
    while (std::getline(ss, item, ','))
        if (!item.empty())
            out.push_back(item);
    return out;
}

std::atomic<bool> *interruptFlag = nullptr;

extern "C" void onSignal(int) {
    if (interruptFlag)
        interruptFlag->store(true);
}

} // namespace

std::string usage() {
    return R"(CyEIP options:
  Client (use a remote host for the heavy work, the local engine as fallback):
    --remote <url>            wss://host:7777, or the https:// address of a tunnel
    --relay <url> --room <id> join a host registered on a cyeip-relay
    --wait-host <addr>        reverse connection: wait on addr (0.0.0.0:7777) for the host
    --peer-name <name>        name of that peer (default: remote)
    --token <token>           access token (or the CYEIP_TOKEN environment variable)
    --fingerprint <sha256>    pin the certificate of a self-signed host or relay
    --ca-file <pem>           extra trusted certificate authorities
  Host (run this application as a server for other machines):
    --serve                   run as a host until Ctrl+C
    --listen <addr>           listen address (default 127.0.0.1:7777)
    --no-listen               do not listen (with --connect-to or --relay)
    --connect-to <url>        reverse connection: dial a client started with --wait-host
    --relay <url>             register on a relay (room generated unless --room)
    --relay-key <key>         access key required by the relay
    --no-tls                  plain WebSocket (loopback only, e.g. behind a tunnel)
    --insecure                allow --no-tls on a non-loopback address
    --tls-cert <pem> --tls-key <pem>   certificate (default: self-signed, stable fingerprint)
    --cert-dir <dir>          where the self-signed certificate is kept
    --expose <a,b>            capabilities to expose (default: all that may be)
    --machine <key=value>     extra machine information shown to clients (gpu=Tesla T4)
  Both:
    --cyeip-config <file>     JSON configuration (peers, services, routes)
    --verbose                 report every connection event
)";
}

Result<Options> parse(int argc, char **argv) {
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i)
        arguments.emplace_back(argv[i]);
    return parse(arguments);
}

Result<Options> parse(const std::vector<std::string> &arguments) {
    Options o;
    std::string relay, room, token, fingerprint, caFile;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string &a = arguments[i];
        auto value = [&](std::string &out) -> Result<void> {
            if (i + 1 >= arguments.size())
                return Error{ErrorCode::invalidArgument, a + " needs a value"};
            out = arguments[++i];
            return {};
        };
        Result<void> r;
        if (a == "--serve") {
            o.serve = true;
        } else if (a == "--help-cyeip") {
            o.help = true;
        } else if (a == "--verbose") {
            o.verbose = true;
        } else if (a == "--cyeip-config") {
            r = value(o.configFile);
        } else if (a == "--remote") {
            r = value(o.peer.url);
            o.hasPeer = true;
        } else if (a == "--wait-host") {
            r = value(o.peer.listen);
            o.hasPeer = true;
        } else if (a == "--peer-name") {
            r = value(o.peerName);
        } else if (a == "--relay") {
            r = value(relay);
        } else if (a == "--room") {
            r = value(room);
        } else if (a == "--relay-key") {
            r = value(o.host.relayKey);
        } else if (a == "--token") {
            r = value(token);
        } else if (a == "--fingerprint") {
            r = value(fingerprint);
        } else if (a == "--ca-file") {
            r = value(caFile);
        } else if (a == "--listen") {
            r = value(o.host.listen);
        } else if (a == "--no-listen") {
            o.host.listenEnabled = false;
        } else if (a == "--connect-to") {
            r = value(o.host.connectTo);
        } else if (a == "--no-tls") {
            o.host.tls = false;
            o.peer.tls = false;
        } else if (a == "--insecure") {
            o.host.insecure = true;
        } else if (a == "--tls-cert") {
            r = value(o.host.certFile);
            o.peer.certFile = o.host.certFile;
        } else if (a == "--tls-key") {
            r = value(o.host.keyFile);
            o.peer.keyFile = o.host.keyFile;
        } else if (a == "--cert-dir") {
            r = value(o.host.certDirectory);
            o.peer.certDirectory = o.host.certDirectory;
        } else if (a == "--expose") {
            std::string list;
            r = value(list);
            o.host.expose = split(list);
        } else if (a == "--machine") {
            std::string kv;
            r = value(kv);
            const auto eq = kv.find('=');
            if (r && (eq == std::string::npos || eq == 0))
                r = Error{ErrorCode::invalidArgument, "--machine expects key=value"};
            else if (r)
                o.host.machineExtra[kv.substr(0, eq)] = kv.substr(eq + 1);
        } else {
            o.args.push_back(a);
        }
        if (!r)
            return r.error();
    }
    if (token.empty())
        token = envValue("CYEIP_TOKEN");
    o.host.token = token;
    o.peer.token = token;
    o.host.fingerprint = fingerprint;
    o.peer.fingerprint = fingerprint;
    o.host.caFile = caFile;
    o.peer.caFile = caFile;
    if (!relay.empty()) {
        if (o.serve) {
            o.host.relay = relay;
            o.host.room = room;
        } else {
            o.peer.relay = relay;
            o.peer.room = room;
            o.hasPeer = true;
            if (room.empty())
                return Error{ErrorCode::invalidArgument, "--relay needs --room on the client side"};
        }
    }
    if (o.hasPeer && !o.serve) {
        const int modes = int(!o.peer.url.empty()) + int(!o.peer.relay.empty()) + int(!o.peer.listen.empty());
        if (modes != 1)
            return Error{ErrorCode::invalidArgument, "use only one of --remote, --relay or --wait-host"};
    }
    if (o.serve && o.hasPeer)
        return Error{ErrorCode::invalidArgument, "--remote and --wait-host are client options; --serve runs a host"};
    return o;
}

Result<void> apply(Runtime &runtime, const Options &options) {
    peer::install(runtime);
    if (!options.configFile.empty()) {
        auto configured = runtime.configureFromFile(options.configFile);
        if (!configured)
            return configured;
    }
    if (options.hasPeer && !options.serve) {
        peer::addPeer(runtime, options.peerName, options.peer);
        RouteConfig route;
        route.provider = "peer:" + options.peerName;
        route.fallback = {"local"};
        runtime.setDefaultRoute(route);
    }
    return {};
}

int serve(Runtime &runtime, const Options &options) {
    host::Host host(runtime, options.host);
    auto started = host.start();
    if (!started) {
        std::fprintf(stderr, "[cyeip] host: cannot start: %s\n", started.error().describe().c_str());
        return 1;
    }
    for (const auto &line : host.describe())
        std::fprintf(stderr, "[cyeip] host: %s\n", line.c_str());
    std::fprintf(stderr, "[cyeip] host: press Ctrl+C to stop\n");
    std::atomic<bool> stop{false};
    stopOnInterrupt(stop);
    const int code = host.run(&stop);
    std::fprintf(stderr, "[cyeip] host: stopped\n");
    return code;
}

Reporter::Reporter(Runtime &runtime, std::FILE *out, bool verbose) : out_(out), verbose_(verbose) {
    runtime.onConnection([this](const ConnectionEvent &e) {
        // Without --verbose, intermediate states are skipped: only what the user acts on.
        if (!verbose_ && (e.status.state == ConnectionState::authenticating))
            return;
        line(describe(e));
    });
}

void Reporter::line(const std::string &text) const {
    std::fprintf(out_, "[cyeip] %s\n", text.c_str());
    std::fflush(out_);
}

void stopOnInterrupt(std::atomic<bool> &flag) {
    interruptFlag = &flag;
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
}

} // namespace cyeip::cli
