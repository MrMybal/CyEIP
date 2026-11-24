#include <cyeip/Core.h>

namespace cyeip::core {

const ModuleInfo &moduleInfo() {
    static const ModuleInfo info{"Core", "Runtime, capabilities, routing, jobs and local provider", "M1", true};
    return info;
}

} // namespace cyeip::core
