// Integration reference: replace TextEngine and NumericEngine with application engines.
// The text engine is an echo demonstration, not an AI model. NumericEngine computes real RMS values.
#include <cyeip/CyEIP.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace reference {

struct TransformRequest {
    cyeip::Resource samples;
    double gain = 1.0;
};
struct TransformResult {
    std::uint64_t samples = 0;
    double rms = 0;
    cyeip::Resource output;
};
struct Transform {
    static constexpr std::string_view name = "engine-reference.transform";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = TransformRequest;
    using Result = TransformResult;
};

// These engine interfaces use ordinary application types, not transport objects.
class TextEngine {
  public:
    std::string generate(const std::string &prompt, const std::function<bool(std::string_view)> &emit) {
        std::istringstream words("Demo engine: " + prompt);
        std::string word, text;
        while (words >> word) {
            const std::string piece = (text.empty() ? "" : " ") + word;
            if (!emit(piece))
                break;
            text += piece;
        }
        return text;
    }
};

class NumericEngine {
  public:
    struct Summary {
        std::uint64_t samples = 0;
        double rms = 0;
    };

    Summary transform(std::istream &input, std::ostream &output, double gain,
                      const std::function<bool()> &cancelled,
                      const std::function<void(std::uint64_t)> &progress) {
        Summary summary;
        double sample = 0, squares = 0;
        output << std::setprecision(17);
        while (input >> sample) {
            if (cancelled())
                return summary;
            const double value = sample * gain;
            squares += value * value;
            if (!std::isfinite(value) || !std::isfinite(squares))
                throw std::runtime_error("sample magnitude exceeds the supported range");
            output << value << '\n';
            if (!output)
                throw std::runtime_error("cannot write transformed samples");
            ++summary.samples;
            if (summary.samples % 256 == 0)
                progress(summary.samples);
        }
        if (!input.eof())
            throw std::runtime_error("input must contain whitespace-separated finite numbers");
        if (summary.samples == 0)
            throw std::runtime_error("input contains no samples");
        summary.rms = std::sqrt(squares / static_cast<double>(summary.samples));
        progress(summary.samples);
        return summary;
    }
};

struct Engines {
    // Shared across capabilities: per-capability concurrency alone cannot protect one GPU.
    std::mutex device;
    TextEngine text;
    NumericEngine numeric;
};

void installEngines(cyeip::Runtime &runtime, std::shared_ptr<Engines> engines) {
    runtime.provide<cyeip::llm::Chat>(
        [engines](const cyeip::llm::ChatRequest &request,
                  cyeip::Emitter<cyeip::llm::Chat> &out) -> cyeip::Result<cyeip::llm::ChatResult> {
            if (request.messages.empty() || request.messages.back().role != "user")
                return cyeip::Error{cyeip::ErrorCode::invalidArgument,
                                    "the demo requires a final user message"};
            std::lock_guard lock(engines->device);
            if (out.cancelled())
                return cyeip::Error{cyeip::ErrorCode::cancelled, "generation cancelled"};
            out.progress(-1.0f, "generation", "demo-text echo engine");
            auto text =
                engines->text.generate(request.messages.back().content, [&out](std::string_view piece) {
                    if (out.cancelled())
                        return false;
                    out.chunk({std::string(piece)});
                    return true;
                });
            if (out.cancelled())
                return cyeip::Error{cyeip::ErrorCode::cancelled, "generation cancelled"};
            return cyeip::llm::ChatResult{std::move(text), "stop", "demo-text", {}};
        },
        {.concurrency = 1});

    runtime.provide<Transform>(
        [engines](const TransformRequest &request,
                  cyeip::Emitter<Transform> &out) -> cyeip::Result<TransformResult> {
            if (!std::isfinite(request.gain))
                return cyeip::Error{cyeip::ErrorCode::invalidArgument, "gain must be finite"};
            std::lock_guard lock(engines->device);
            if (out.cancelled())
                return cyeip::Error{cyeip::ErrorCode::cancelled, "calculation cancelled"};
            auto inputPath = request.samples.localPath();
            if (inputPath.empty()) {
                inputPath = out.outputPath("input.txt");
                auto saved = request.samples.saveTo(inputPath);
                if (!saved)
                    return saved.error();
            }
            std::ifstream input(inputPath);
            if (!input)
                return cyeip::Error{cyeip::ErrorCode::invalidArgument, "cannot read input samples"};
            const auto outputPath = out.outputPath("transformed.txt");
            NumericEngine::Summary summary;
            {
                std::ofstream output(outputPath);
                if (!output)
                    return cyeip::Error{cyeip::ErrorCode::providerError, "cannot create output samples"};
                out.progress(-1.0f, "calculation");
                summary = engines->numeric.transform(
                    input, output, request.gain, [&out] { return out.cancelled(); },
                    [&out](std::uint64_t count) {
                        out.progress(-1.0f, "calculation", std::to_string(count) + " samples");
                    });
                output.flush();
                if (!output)
                    return cyeip::Error{cyeip::ErrorCode::providerError, "cannot flush output samples"};
            }
            if (out.cancelled())
                return cyeip::Error{cyeip::ErrorCode::cancelled, "calculation cancelled"};
            auto output = cyeip::Resource::fromFile(outputPath, "text/plain");
            if (!output)
                return output.error();
            return TransformResult{summary.samples, summary.rms, *output};
        },
        {.concurrency = 1});
}

int usage(int code) {
    std::fputs("usage: cyeip-engine-reference [CyEIP options] <command>\n"
               "  chat <message>                 demo-text locally, peer or configured llm.chat service\n"
               "  compute <input> <output> [gain] transform numeric samples and report RMS\n"
               "  --serve                        expose both capabilities until Ctrl+C\n\n",
               stdout);
    std::fputs(cyeip::cli::usage().c_str(), stdout);
    return code;
}

} // namespace reference

int main(int argc, char **argv) {
    auto options = cyeip::cli::parse(argc, argv);
    if (!options) {
        std::fprintf(stderr, "%s\n", options.error().describe().c_str());
        return 2;
    }
    const auto &args = options->args;
    if (options->help || (!args.empty() && (args[0] == "--help" || args[0] == "-h")))
        return reference::usage(0);

    auto engines = std::make_shared<reference::Engines>();
    cyeip::RuntimeOptions runtimeOptions;
    runtimeOptions.appId = "cyeip.engine-reference";
    runtimeOptions.appVersion = "1.0.0";
    runtimeOptions.workerThreads = 2;
    cyeip::Runtime runtime(runtimeOptions);
    reference::installEngines(runtime, engines);
    cyeip::installAll(runtime);
    cyeip::cli::Reporter reporter(runtime, stderr, options->verbose);
    if (auto applied = cyeip::cli::apply(runtime, *options); !applied) {
        std::fprintf(stderr, "%s\n", applied.error().describe().c_str());
        return 2;
    }
    if (options->serve)
        return cyeip::cli::serve(runtime, *options);
    if (args.empty())
        return reference::usage(0);

    if (args[0] == "chat" && args.size() == 2) {
        cyeip::llm::ChatRequest request;
        request.messages = {{"user", args[1]}};
        auto job = runtime.start<cyeip::llm::Chat>(request);
        job.onChunk([](const cyeip::llm::ChatChunk &chunk) {
            std::fputs(chunk.text.c_str(), stdout);
            std::fflush(stdout);
        });
        auto result = job.wait();
        std::fputc('\n', stdout);
        std::fflush(stdout);
        if (!result) {
            std::fprintf(stderr, "%s\n", result.error().describe().c_str());
            return 1;
        }
        std::fprintf(stderr, "model=%s provider=%s\n", result->model.c_str(), job.provider().c_str());
        return 0;
    }
    if (args[0] == "compute" && (args.size() == 3 || args.size() == 4)) {
        double gain = 1.0;
        if (args.size() == 4) {
            char *end = nullptr;
            gain = std::strtod(args[3].c_str(), &end);
            if (end == args[3].c_str() || *end != '\0' || !std::isfinite(gain))
                return reference::usage(2);
        }
        auto input = cyeip::Resource::fromFile(args[1], "text/plain");
        if (!input) {
            std::fprintf(stderr, "%s\n", input.error().describe().c_str());
            return 1;
        }
        auto job = runtime.start<reference::Transform>({*input, gain});
        job.onProgress([](const cyeip::Progress &progress) {
            if (!progress.message.empty())
                std::fprintf(stderr, "%s\n", progress.message.c_str());
        });
        auto result = job.wait();
        if (!result) {
            std::fprintf(stderr, "%s\n", result.error().describe().c_str());
            return 1;
        }
        if (auto saved = result->output.saveTo(args[2]); !saved) {
            std::fprintf(stderr, "%s\n", saved.error().describe().c_str());
            return 1;
        }
        std::printf("samples=%llu rms=%.12g provider=%s\n", static_cast<unsigned long long>(result->samples),
                    result->rms, job.provider().c_str());
        return 0;
    }
    return reference::usage(2);
}
