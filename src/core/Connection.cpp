#include <cyeip/Connection.h>

#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#else
#include <unistd.h>
#endif

namespace cyeip {

std::string_view toString(ConnectionState state) {
    switch (state) {
    case ConnectionState::disconnected: return "disconnected";
    case ConnectionState::listening: return "listening";
    case ConnectionState::connecting: return "connecting";
    case ConnectionState::authenticating: return "authenticating";
    case ConnectionState::connected: return "connected";
    case ConnectionState::reconnecting: return "reconnecting";
    case ConnectionState::failed: return "failed";
    }
    return "disconnected";
}

MachineInfo currentMachine() {
    MachineInfo m;
#if defined(_WIN32)
    m.os = "windows";
#elif defined(__APPLE__)
    m.os = "macos";
#elif defined(__linux__)
    m.os = "linux";
#else
    m.os = "unknown";
#endif
#if defined(_M_X64) || defined(__x86_64__)
    m.arch = "x64";
#elif defined(_M_ARM64) || defined(__aarch64__) || defined(__arm64__)
    m.arch = "arm64";
#elif defined(_M_IX86) || defined(__i386__)
    m.arch = "x86";
#else
    m.arch = "unknown";
#endif
    m.cpuCores = std::thread::hardware_concurrency();
#if defined(_WIN32)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status))
        m.memoryMB = status.ullTotalPhys / (1024 * 1024);
#elif defined(__APPLE__)
    std::uint64_t bytes = 0;
    std::size_t len = sizeof(bytes);
    if (sysctlbyname("hw.memsize", &bytes, &len, nullptr, 0) == 0)
        m.memoryMB = bytes / (1024 * 1024);
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageSize > 0)
        m.memoryMB = static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(pageSize) / (1024 * 1024);
#endif
    return m;
}

std::string describe(const MachineInfo &machine) {
    std::string out = machine.os + "-" + machine.arch;
    std::string details;
    auto add = [&](const std::string &part) {
        if (!details.empty())
            details += ", ";
        details += part;
    };
    if (machine.cpuCores)
        add(std::to_string(machine.cpuCores) + " cores");
    if (machine.memoryMB)
        add(std::to_string(machine.memoryMB) + " MB");
    for (const auto &[key, value] : machine.extra)
        add(key + ": " + value);
    if (!details.empty())
        out += " (" + details + ")";
    return out;
}

std::string describe(const ConnectionEvent &event) {
    const auto &s = event.status;
    std::string out = event.source + ": ";
    // Events about a client of a host carry their own sentence.
    if (s.endpoint.empty() && !s.remote && !event.message.empty() &&
        (s.state == ConnectionState::connected || s.state == ConnectionState::disconnected))
        return out + event.message;
    switch (s.state) {
    case ConnectionState::connected:
        if (s.remote) {
            out += "connected to " + s.remote->app + " " + s.remote->appVersion + " on " + describe(s.remote->machine);
        } else {
            out += "connected";
        }
        if (s.latencyMs >= 0)
            out += ", " + std::to_string(s.latencyMs) + " ms";
        break;
    case ConnectionState::reconnecting:
        out += "connection lost, reconnecting";
        if (s.attempt)
            out += " (attempt " + std::to_string(s.attempt) + ")";
        break;
    default:
        out += std::string(toString(s.state));
        if (!s.endpoint.empty())
            out += (s.state == ConnectionState::listening ? " on " : " to ") + s.endpoint;
        break;
    }
    if (!event.message.empty())
        out += " - " + event.message;
    if (s.lastError && (s.state == ConnectionState::failed || s.state == ConnectionState::reconnecting))
        out += " [" + s.lastError->describe() + "]";
    return out;
}

} // namespace cyeip
