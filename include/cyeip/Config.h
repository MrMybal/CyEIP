#pragma once

// JSON configuration (docs/DESIGN.md, section 9):
//
//   {
//     "cyeip": 1,
//     "peers":    { "colab-1": { "url": "wss://...", "token": "env:CYEIP_TOKEN" } },
//     "services": { "ollama":  { "adapter": "openai", "baseUrl": "http://localhost:11434/v1" } },
//     "capabilities": { "llm.chat": { "provider": "peer:colab-1", "fallback": ["service:ollama", "local"] } },
//     "groups":   { "llm": ["llm.load", "llm.chat"] },
//     "default":  { "provider": "local" }
//   }
//
// Peer and service sections are kept as generic JSON and parsed by the module
// that owns them, so an application's own providers can read their own fields.

#include <cyeip/Error.h>
#include <cyeip/Export.h>

#include <rfl.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace cyeip {

struct RouteConfig {
    std::string provider = "local";
    std::vector<std::string> fallback;
};

struct Config {
    int cyeip = 1;
    std::map<std::string, rfl::Generic> peers;
    std::map<std::string, rfl::Generic> services;
    std::map<std::string, RouteConfig> capabilities;
    std::map<std::string, std::vector<std::string>> groups;
    rfl::Rename<"default", RouteConfig> defaultRoute;

    CYEIP_API static Result<Config> parse(const std::string &json);
    CYEIP_API static Result<Config> load(const std::filesystem::path &path);
    CYEIP_API std::string toJson() const;
};

// Parses a section kept as generic JSON into a module's own struct.
template <class T> Result<T> parseSection(const rfl::Generic &section) {
    try {
        auto result = rfl::from_generic<T, rfl::DefaultIfMissing>(section);
        if (!result)
            return Error{ErrorCode::invalidArgument, std::string("invalid configuration: ") + result.error().what()};
        return std::move(*result);
    } catch (const std::exception &e) {
        return Error{ErrorCode::invalidArgument, std::string("invalid configuration: ") + e.what()};
    }
}

} // namespace cyeip
