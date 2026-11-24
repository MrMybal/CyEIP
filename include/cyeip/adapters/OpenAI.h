#pragma once

// CyEIP::OpenAI: "service:<name>" provider for OpenAI-compatible chat APIs
// (OpenAI, Ollama, LM Studio, vLLM, llama.cpp server...). Implements llm.chat
// with streaming (docs/DESIGN.md, section 5.4).
//
//   cyeip::adapters::openai::Options o;
//   o.baseUrl = "http://localhost:11434/v1";   // Ollama
//   o.model = "llama3.2";
//   cyeip::adapters::openai::addService(rt, "ollama", o);
//   rt.setRoute("llm.chat", {"peer:colab-1", {"service:ollama", "local"}});
//
// Configuration: "services": { "ollama": { "adapter": "openai", "baseUrl": "...", "apiKey": "env:KEY" } }

#include <cyeip/Net.h>
#include <cyeip/Runtime.h>
#include <cyeip/Std.h>

#include <map>
#include <memory>
#include <string>

namespace cyeip::adapters::openai {

CYEIP_API const ModuleInfo &moduleInfo();

struct Options {
    std::string adapter = "openai";
    std::string baseUrl = "https://api.openai.com/v1";
    std::string apiKey;                        // sent as "Authorization: Bearer ..."
    std::string model;                         // used when the request names none
    std::map<std::string, std::string> headers; // extra HTTP headers
    std::uint32_t timeoutMs = 120000;          // whole request
    std::string caFile;
    bool insecureSkipVerify = false;
};

class CYEIP_API Service final : public Provider {
public:
    Service(Runtime &runtime, std::string name, Options options);
    ~Service() override;

    std::string label() const override;
    ProviderStatus status() const override;
    Support supports(const CapabilityBinding &capability) const override;
    void start(std::shared_ptr<detail::JobCore> job) override;
    void shutdown() override;

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

CYEIP_API Service &addService(Runtime &runtime, const std::string &name, Options options);
// Lets Runtime::configure() create services with "adapter": "openai".
CYEIP_API void install(Runtime &runtime);

} // namespace cyeip::adapters::openai
