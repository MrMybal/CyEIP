#pragma once

// Umbrella header: includes every module linked through CyEIP::CyEIP.
// CMake defines CYEIP_HAS_<MODULE>=1 for each enabled module.

#include <cyeip/Core.h>

#if defined(CYEIP_HAS_STD)
#include <cyeip/Std.h>
#endif
#if defined(CYEIP_HAS_NET)
#include <cyeip/Net.h>
#endif
#if defined(CYEIP_HAS_PEER)
#include <cyeip/Peer.h>
#endif
#if defined(CYEIP_HAS_HOST)
#include <cyeip/Host.h>
#endif
#if defined(CYEIP_HAS_OPENAI)
#include <cyeip/adapters/OpenAI.h>
#endif
#if defined(CYEIP_HAS_CLI)
#include <cyeip/Cli.h>
#endif

#include <vector>

namespace cyeip {

// Modules linked into this program, in the canonical order.
inline std::vector<const ModuleInfo *> linkedModules() {
    std::vector<const ModuleInfo *> modules{&core::moduleInfo()};
#if defined(CYEIP_HAS_STD)
    modules.push_back(&standard::moduleInfo());
#endif
#if defined(CYEIP_HAS_NET)
    modules.push_back(&net::moduleInfo());
#endif
#if defined(CYEIP_HAS_PEER)
    modules.push_back(&peer::moduleInfo());
#endif
#if defined(CYEIP_HAS_HOST)
    modules.push_back(&host::moduleInfo());
#endif
#if defined(CYEIP_HAS_OPENAI)
    modules.push_back(&adapters::openai::moduleInfo());
#endif
#if defined(CYEIP_HAS_CLI)
    modules.push_back(&cli::moduleInfo());
#endif
    return modules;
}

// Lets Runtime::configure() create every provider kind linked into this program
// ("peers" and the "services" adapters).
inline void installAll([[maybe_unused]] Runtime &runtime) {
#if defined(CYEIP_HAS_PEER)
    peer::install(runtime);
#endif
#if defined(CYEIP_HAS_OPENAI)
    adapters::openai::install(runtime);
#endif
}

} // namespace cyeip
