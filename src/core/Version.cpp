#include <cyeip/Core.h>

namespace cyeip {

LibraryVersion libraryVersion() {
    return {CYEIP_VERSION_MAJOR, CYEIP_VERSION_MINOR, CYEIP_VERSION_PATCH};
}

std::string_view libraryVersionString() {
    return CYEIP_VERSION_STRING;
}

std::uint32_t protocolVersion() {
    return CYEIP_PROTOCOL_VERSION;
}

} // namespace cyeip
