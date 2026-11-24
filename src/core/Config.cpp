#include <cyeip/Config.h>

#include <rfl/json.hpp>

#include <fstream>
#include <sstream>

namespace cyeip {

Result<Config> Config::parse(const std::string &json) {
    try {
        auto result = rfl::json::read<Config, rfl::DefaultIfMissing>(json);
        if (!result)
            return Error{ErrorCode::invalidArgument, std::string("invalid configuration: ") + result.error().what()};
        if (result->cyeip != 1)
            return Error{ErrorCode::versionMismatch,
                         "unsupported configuration version " + std::to_string(result->cyeip) + " (expected 1)"};
        return std::move(*result);
    } catch (const std::exception &e) {
        return Error{ErrorCode::invalidArgument, std::string("invalid configuration: ") + e.what()};
    }
}

Result<Config> Config::load(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return Error{ErrorCode::notFound, "cannot open configuration " + path.string()};
    std::stringstream buffer;
    buffer << in.rdbuf();
    auto config = parse(buffer.str());
    if (!config)
        return Error{config.error().code, path.string() + ": " + config.error().message};
    return config;
}

std::string Config::toJson() const {
    return rfl::json::write(*this, rfl::json::pretty);
}

} // namespace cyeip
