#include "Check.h"

#include <cyeip/CyEIP.h>

#include <string>
#include <string_view>

CYEIP_TEST(core_version_matches_cmake_project) {
    const auto version = cyeip::libraryVersion();
    const std::string expected = std::to_string(version.major) + "." + std::to_string(version.minor) + "." +
                                 std::to_string(version.patch);
    CYEIP_CHECK(cyeip::libraryVersionString() == expected);
    CYEIP_CHECK(cyeip::libraryVersionString() == std::string_view{CYEIP_EXPECTED_VERSION});
}

CYEIP_TEST(core_protocol_version_is_one) {
    CYEIP_CHECK(cyeip::protocolVersion() == 1u);
}

CYEIP_TEST(linked_modules_match_enabled_modules) {
    const auto modules = cyeip::linkedModules();
    CYEIP_CHECK(modules.size() == static_cast<std::size_t>(CYEIP_EXPECTED_MODULE_COUNT));
    CYEIP_CHECK(!modules.empty() && modules.front()->name == "Core");
    for (const cyeip::ModuleInfo *module : modules) {
        CYEIP_CHECK(!module->name.empty());
        CYEIP_CHECK(!module->summary.empty());
        CYEIP_CHECK(!module->milestone.empty());
    }
}
