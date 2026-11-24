#pragma once

// CyEIP::Core: library version and module description.
// The runtime, capabilities, jobs and the local provider arrive in milestone M1.

#include <cyeip/Export.h>
#include <cyeip/Version.h>

#include <cstdint>
#include <string_view>

namespace cyeip {

// Version of the CyEIP library itself (not the version of a capability).
struct LibraryVersion {
    std::uint32_t major = 0, minor = 0, patch = 0;
};

CYEIP_API LibraryVersion libraryVersion();
CYEIP_API std::string_view libraryVersionString();
// Network protocol version spoken by this build.
CYEIP_API std::uint32_t protocolVersion();

// Static description of a compiled module.
struct ModuleInfo {
    std::string_view name;      // "Core", "Net", ...
    std::string_view summary;   // one line, English
    std::string_view milestone; // roadmap milestone that delivers the module's features
    bool implemented = false;   // false while the module is a placeholder
};

namespace core {
CYEIP_API const ModuleInfo &moduleInfo();
} // namespace core

} // namespace cyeip

#include <cyeip/Capability.h>
#include <cyeip/Codec.h>
#include <cyeip/Config.h>
#include <cyeip/Connection.h>
#include <cyeip/Error.h>
#include <cyeip/Job.h>
#include <cyeip/Provider.h>
#include <cyeip/Resource.h>
#include <cyeip/Runtime.h>
