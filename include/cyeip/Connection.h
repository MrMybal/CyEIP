#pragma once

// Connection states and events reported to the application and the command line
// (docs/DESIGN.md, section 13.1). Produced by CyEIP::Peer and CyEIP::Host,
// delivered by Runtime::poll() like job events.

#include <cyeip/Error.h>
#include <cyeip/Export.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cyeip {

enum class ConnectionState : std::uint8_t {
    disconnected,   // no connection requested
    listening,      // waiting for the other side to connect (host, or reverse connection)
    connecting,     // resolving, TCP, TLS, relay pairing
    authenticating, // HELLO sent, waiting for WELCOME
    connected,      // ready
    reconnecting,   // connection lost, retrying after a delay
    failed,         // given up: token refused, other application, version or certificate mismatch
};

CYEIP_API std::string_view toString(ConnectionState state);

// Description of a machine, sent by a host in WELCOME.
struct MachineInfo {
    std::string os;   // "windows", "linux", "macos"
    std::string arch; // "x64", "arm64"
    std::uint32_t cpuCores = 0;
    std::uint64_t memoryMB = 0;
    std::map<std::string, std::string> extra; // supplied by the application: "gpu", "vramMB", ...
};

CYEIP_API MachineInfo currentMachine();

struct RemoteCapability {
    std::string name;
    std::uint16_t major = 1;
    std::uint16_t minor = 0;
    std::string shape;
};

struct RemoteInfo {
    std::string app;
    std::string appVersion;
    std::uint32_t protocol = 0;
    MachineInfo machine;
    std::vector<RemoteCapability> capabilities;
};

struct ConnectionStatus {
    ConnectionState state = ConnectionState::disconnected;
    std::string endpoint;                // "wss://host:7777", "relay wss://relay/... room abcd…", "listening on 0.0.0.0:7777"
    std::optional<RemoteInfo> remote;    // set while connected
    std::int32_t latencyMs = -1;         // last PING round trip, -1 when unknown
    std::uint32_t attempt = 0;           // reconnection attempt number
    std::optional<Error> lastError;      // why the last attempt failed
};

struct ConnectionEvent {
    std::string source; // "peer:colab-1", "host", "host:client 3"
    ConnectionStatus status;
    std::string message; // English, one line
};

// "colab-1: connected to monapp 1.2.0 on linux-x64 (2 cores, 12976 MB, gpu: T4), 48 ms"
CYEIP_API std::string describe(const ConnectionEvent &event);
CYEIP_API std::string describe(const MachineInfo &machine);

} // namespace cyeip
