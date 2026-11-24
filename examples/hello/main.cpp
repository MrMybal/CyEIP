// Prints the CyEIP version and the modules linked into this program.
// Later milestones grow this into the reference CLI example (local, peer, service).

#include <cyeip/CyEIP.h>

#include <cstdio>

int main() {
    const auto version = cyeip::libraryVersionString();
    std::printf("CyEIP %.*s, protocol %u\n", static_cast<int>(version.size()), version.data(),
                static_cast<unsigned>(cyeip::protocolVersion()));
    for (const cyeip::ModuleInfo *module : cyeip::linkedModules()) {
        std::printf("  %-7.*s %-11s %.*s\n", static_cast<int>(module->name.size()), module->name.data(),
                    module->implemented ? "ready" : "placeholder", static_cast<int>(module->summary.size()),
                    module->summary.data());
    }
    return 0;
}
