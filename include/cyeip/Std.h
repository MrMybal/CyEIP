#pragma once

// CyEIP::Std: optional standard capabilities (docs/DESIGN.md, section 4.6).
// Their only purpose is to share contracts with the bundled service adapters;
// an application is free to declare its own capabilities instead.

#include <cyeip/Core.h>

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cyeip::standard {
CYEIP_API const ModuleInfo &moduleInfo();
} // namespace cyeip::standard

namespace cyeip::llm {

struct Message {
    std::string role; // "system", "user", "assistant"
    std::string content;
};

struct ChatParams {
    std::string model;          // empty = the provider's default model
    float temperature = 0.7f;
    float topP = 1.0f;
    int maxTokens = 0;          // 0 = provider default
    std::vector<std::string> stop;
};

struct ChatRequest {
    std::vector<Message> messages;
    ChatParams params;
    // Provider-specific options passed through unchanged. Values are JSON text
    // ("0.5", "true", "\"text\"") or plain strings.
    std::map<std::string, std::string> extra;
};

struct ChatChunk {
    std::string text;
};

struct Usage {
    int promptTokens = 0;
    int completionTokens = 0;
};

struct ChatResult {
    std::string text;         // the whole answer
    std::string finishReason; // "stop", "length", ...
    std::string model;
    Usage usage;
};

// Streams an answer token by token.
struct Chat {
    static constexpr std::string_view name = "llm.chat";
    static constexpr Version version = {1, 0};
    static constexpr Shape shape = Shape::serverStream;
    using Request = ChatRequest;
    using Chunk = ChatChunk;
    using Result = ChatResult;
};

} // namespace cyeip::llm
