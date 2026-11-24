// libFuzzer target: application payloads (requests, chunks, results decoded by a
// host or a client) and the JSON configuration.

#include <cyeip/Core.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fuzzcaps {

struct Inner {
    std::string text;
    std::vector<double> values;
    std::optional<int> maybe;
};

// A request shape with every kind of field an application may use.
struct Request {
    std::string name;
    std::int64_t count = 0;
    float ratio = 0;
    bool flag = false;
    std::vector<std::string> tags;
    std::map<std::string, std::string> extra;
    std::vector<Inner> items;
    std::optional<Inner> nested;
    cyeip::Resource file;
};

} // namespace fuzzcaps

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) {
    const std::span<const char> bytes(reinterpret_cast<const char *>(data), size);
    auto request = cyeip::decode<fuzzcaps::Request>(bytes);
    if (request) {
        auto again = cyeip::encode(*request);
        if (!again)
            __builtin_trap();
        auto twice = cyeip::decode<fuzzcaps::Request>(*again);
        if (!twice || twice->name != request->name || twice->tags != request->tags)
            __builtin_trap();
    }
    (void)cyeip::Config::parse(std::string(bytes.begin(), bytes.end()));
    return 0;
}
