#include <cyeip/Std.h>

namespace cyeip::standard {

const ModuleInfo &moduleInfo() {
    static const ModuleInfo info{"Std", "Optional standard capabilities (llm.chat)", "M3", true};
    return info;
}

} // namespace cyeip::standard
