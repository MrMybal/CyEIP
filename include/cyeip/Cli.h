#pragma once

// CyEIP::Cli: the same command-line options in every application
// (docs/DESIGN.md, sections 9.1 and 13.1), readable connection reports and the
// host loop.
//
//   int main(int argc, char **argv) {
//       auto cli = cyeip::cli::parse(argc, argv);           // CyEIP options; the rest stays in cli->args
//       if (!cli) { std::fprintf(stderr, "%s\n", cli.error().message.c_str()); return 2; }
//       cyeip::Runtime rt({.appId = "cy.monapp", .appVersion = "1.0"});
//       registerCapabilities(rt);
//       cyeip::cli::Reporter reporter(rt);                  // prints connection events
//       if (auto applied = cyeip::cli::apply(rt, *cli); !applied) { ... }
//       if (cli->serve) return cyeip::cli::serve(rt, *cli); // host mode until Ctrl+C
//       return runApp(rt, cli->args);
//   }

#include <cyeip/Host.h>
#include <cyeip/Peer.h>
#include <cyeip/Runtime.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

namespace cyeip::cli {

CYEIP_API const ModuleInfo &moduleInfo();

struct Options {
    bool help = false;
    bool verbose = false;
    std::string configFile; // --cyeip-config

    bool serve = false;     // --serve: run as a host
    host::HostOptions host;

    // Client side: one peer created from the command line, used before the local engine.
    bool hasPeer = false;
    std::string peerName = "remote";
    peer::PeerOptions peer;

    std::vector<std::string> args; // arguments CyEIP did not recognize, in order
};

// Recognizes the CyEIP options and keeps the others in Options::args.
// The token may also come from the CYEIP_TOKEN environment variable.
CYEIP_API Result<Options> parse(int argc, char **argv);
CYEIP_API Result<Options> parse(const std::vector<std::string> &arguments);
// Help text for the CyEIP options.
CYEIP_API std::string usage();

// Loads --cyeip-config and adds the peer given on the command line, routed before "local".
CYEIP_API Result<void> apply(Runtime &runtime, const Options &options);

// Starts a host, prints how to reach it and runs until Ctrl+C. Returns the exit code.
CYEIP_API int serve(Runtime &runtime, const Options &options);

// Prints connection events ("[cyeip] peer:remote: connected to ...") on stderr.
class CYEIP_API Reporter {
public:
    explicit Reporter(Runtime &runtime, std::FILE *out = stderr, bool verbose = false);
    void line(const std::string &text) const;

private:
    std::FILE *out_;
    bool verbose_;
};

// Sets flag when the process receives Ctrl+C (SIGINT) or SIGTERM.
CYEIP_API void stopOnInterrupt(std::atomic<bool> &flag);

} // namespace cyeip::cli
