#pragma once

// A provider runs jobs for one or more capabilities (docs/DESIGN.md, section 5):
// "local" (the application's engine), "peer:<name>" (the same application on a
// remote host) or "service:<name>" (an external API). Applications may write
// their own providers by implementing this interface.

#include <cyeip/Codec.h>
#include <cyeip/Connection.h>
#include <cyeip/Job.h>

#include <memory>
#include <optional>
#include <string>

namespace cyeip {

enum class Support : std::uint8_t {
    yes,
    no,                  // the provider does not implement this capability
    incompatibleVersion, // same name, different major version
    notReady,            // implemented but cannot run now (not connected)
};

struct ProviderStatus {
    std::string label;
    bool available = false;
    std::string summary; // one line, English
    std::optional<ConnectionStatus> connection;
};

class Provider {
public:
    virtual ~Provider() = default;
    // "local", "peer:<name>", "service:<name>": used by routes and in job.provider().
    virtual std::string label() const = 0;
    virtual ProviderStatus status() const = 0;
    virtual Support supports(const CapabilityBinding &capability) const = 0;
    // Must not block. Report the outcome on the job (complete / fail), from any thread.
    virtual void start(std::shared_ptr<detail::JobCore> job) = 0;
    // Called by the runtime before destruction: stop threads, close connections.
    virtual void shutdown() {}
};

} // namespace cyeip
