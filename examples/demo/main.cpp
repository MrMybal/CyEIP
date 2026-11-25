// cyeip-demo: one application, three ways to run its heavy work.
//
//   cyeip-demo generate "a prompt"                     local engine
//   cyeip-demo --serve --listen 0.0.0.0:7777           this machine becomes a host (prints token + fingerprint)
//   cyeip-demo --remote wss://pc:7777 --fingerprint sha256:.. --token .. generate "a prompt"
//   cyeip-demo --relay wss://relay:8443 --room .. --token .. wordcount notes.txt
//   cyeip-demo chat "hello" --service http://localhost:11434/v1 --model llama3.2   (llm.chat via OpenAI-compatible API)
//
// The capabilities are declared by the application itself: CyEIP knows none of them.

#include <cyeip/CyEIP.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

namespace demo {

// demo.generate: a fake model that streams words, like an LLM would.
struct GenerateRequest {
    std::string prompt;
    int words = 12;
    int delayMs = 80;
};
struct GenerateChunk {
    std::string text;
};
struct GenerateResult {
    int words = 0;
    std::string machine; // where it ran
};
struct Generate {
    static constexpr std::string_view name = "demo.generate";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::serverStream;
    using Request = GenerateRequest;
    using Chunk = GenerateChunk;
    using Result = GenerateResult;
};

// demo.wordcount: a file goes to the engine, a report file comes back.
struct WordCountRequest {
    cyeip::Resource file;
};
struct WordCountResult {
    std::uint64_t words = 0;
    std::uint64_t lines = 0;
    cyeip::Resource report;
};
struct WordCount {
    static constexpr std::string_view name = "demo.wordcount";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    using Request = WordCountRequest;
    using Result = WordCountResult;
};

// demo.where: reads local settings; never runs remotely.
struct WhereRequest {};
struct WhereResult {
    std::string machine;
};
struct Where {
    static constexpr std::string_view name = "demo.where";
    static constexpr cyeip::Version version = {1, 0};
    static constexpr cyeip::Shape shape = cyeip::Shape::unary;
    static constexpr cyeip::Placement placement = cyeip::Placement::localOnly;
    using Request = WhereRequest;
    using Result = WhereResult;
};

std::string machineName() {
    return cyeip::describe(cyeip::currentMachine());
}

void registerEngine(cyeip::Runtime &rt) {
    rt.provide<Generate>([](const GenerateRequest &req, cyeip::Emitter<Generate> &out) {
        static const char *vocabulary[] = {"the", "engine", "streams", "tokens", "from", "far", "away",
                                           "while", "the", "interface", "stays", "local"};
        GenerateResult result{0, machineName()};
        for (int i = 0; i < req.words && !out.cancelled(); ++i) {
            out.chunk({std::string(i ? " " : "") + vocabulary[(static_cast<std::size_t>(i) + req.prompt.size()) % 12]});
            out.progress(static_cast<float>(i + 1) / static_cast<float>(req.words), "generating");
            ++result.words;
            std::this_thread::sleep_for(std::chrono::milliseconds(req.delayMs));
        }
        return result;
    });
    rt.provide<WordCount>([](const WordCountRequest &req, cyeip::Emitter<WordCount> &out)
                              -> cyeip::Result<WordCountResult> {
        auto data = req.file.readAll();
        if (!data)
            return data.error();
        WordCountResult r;
        bool inWord = false;
        for (char c : *data) {
            if (c == '\n')
                ++r.lines;
            const bool space = std::isspace(static_cast<unsigned char>(c)) != 0;
            if (!space && !inWord)
                ++r.words;
            inWord = !space;
        }
        const auto path = out.outputPath("report.txt");
        std::ofstream(path) << req.file.name() << ": " << r.words << " words, " << r.lines << " lines, counted on "
                            << machineName() << "\n";
        auto report = cyeip::Resource::fromFile(path, "text/plain");
        if (!report)
            return report.error();
        r.report = *report;
        return r;
    });
    rt.provide<Where>([](const WhereRequest &, cyeip::Emitter<Where> &) { return WhereResult{machineName()}; });
}

int usage() {
    std::fprintf(stderr, "usage: cyeip-demo [CyEIP options] <command>\n"
                         "commands:\n"
                         "  generate <prompt> [words]   stream words from the engine (default 12, 80 ms each)\n"
                         "  wordcount <file>     send a file to the engine, get a report file back\n"
                         "  where                local-only capability (never remote)\n"
                         "  chat <message> --service <url> --model <name> [--api-key-env VAR]\n"
                         "                       llm.chat through an OpenAI-compatible API (Ollama, OpenAI...)\n"
                         "  status               show which provider would run each capability\n\n%s",
                 cyeip::cli::usage().c_str());
    return 2;
}

} // namespace demo

int main(int argc, char **argv) {
    auto cli = cyeip::cli::parse(argc, argv);
    if (!cli) {
        std::fprintf(stderr, "cyeip-demo: %s\n", cli.error().message.c_str());
        return 2;
    }
    if (cli->help)
        return demo::usage();

    cyeip::RuntimeOptions options;
    options.appId = "cyeip.demo";
    options.appVersion = std::string(cyeip::libraryVersionString());
    cyeip::Runtime rt(options);
    demo::registerEngine(rt);
    cyeip::installAll(rt);
    cyeip::cli::Reporter reporter(rt, stderr, cli->verbose);
    if (auto applied = cyeip::cli::apply(rt, *cli); !applied) {
        std::fprintf(stderr, "cyeip-demo: %s\n", applied.error().describe().c_str());
        return 2;
    }
    if (cli->serve)
        return cyeip::cli::serve(rt, *cli);

    auto &args = cli->args;
    if (args.empty() || args[0] == "--help" || args[0] == "-h")
        return demo::usage();
    const std::string command = args[0];

    if (command == "generate") {
        demo::GenerateRequest request;
        request.prompt = args.size() > 1 ? args[1] : "hello";
        if (args.size() > 2) {
            const long words = std::strtol(args[2].c_str(), nullptr, 10);
            if (words <= 0 || words > 100000)
                return demo::usage();
            request.words = static_cast<int>(words);
        }
        auto job = rt.start<demo::Generate>(request);
        job.onChunk([](const demo::GenerateChunk &c) {
            std::fputs(c.text.c_str(), stdout);
            std::fflush(stdout);
        });
        auto result = job.wait();
        std::printf("\n");
        if (!result) {
            std::fprintf(stderr, "cyeip-demo: %s\n", result.error().describe().c_str());
            return 1;
        }
        std::fprintf(stderr, "[demo] %d words by %s on %s\n", result->words, job.provider().c_str(),
                     result->machine.c_str());
        return 0;
    }
    if (command == "wordcount") {
        if (args.size() < 2)
            return demo::usage();
        auto file = cyeip::Resource::fromFile(args[1], "text/plain");
        if (!file) {
            std::fprintf(stderr, "cyeip-demo: %s\n", file.error().message.c_str());
            return 1;
        }
        auto job = rt.start<demo::WordCount>({*file});
        job.onProgress([](const cyeip::Progress &p) {
            if (!p.stage.empty())
                std::fprintf(stderr, "[demo] %s %s\n", p.stage.c_str(), p.message.c_str());
        });
        auto result = job.wait();
        if (!result) {
            std::fprintf(stderr, "cyeip-demo: %s\n", result.error().describe().c_str());
            return 1;
        }
        auto report = result->report.readAll();
        std::printf("%llu words, %llu lines (by %s)\n", static_cast<unsigned long long>(result->words),
                    static_cast<unsigned long long>(result->lines), job.provider().c_str());
        if (report)
            std::printf("report (%s): %.*s", result->report.localPath().string().c_str(),
                        static_cast<int>(report->size()), report->data());
        return 0;
    }
    if (command == "where") {
        auto result = rt.start<demo::Where>({}).wait();
        if (!result)
            return 1;
        std::printf("%s\n", result->machine.c_str());
        return 0;
    }
    if (command == "chat") {
        std::string message = args.size() > 1 ? args[1] : "Hello!";
        std::string service, model, keyEnv;
        for (std::size_t i = 2; i + 1 < args.size(); i += 2) {
            if (args[i] == "--service")
                service = args[i + 1];
            else if (args[i] == "--model")
                model = args[i + 1];
            else if (args[i] == "--api-key-env")
                keyEnv = args[i + 1];
        }
        if (!service.empty()) {
            cyeip::adapters::openai::Options o;
            o.baseUrl = service;
            o.model = model;
            if (!keyEnv.empty())
                o.apiKey = rt.resolveSecret("env:" + keyEnv).value_or("");
            cyeip::adapters::openai::addService(rt, "chat", o);
            rt.setRoute("llm.chat", {"service:chat", {}});
        }
        cyeip::llm::ChatRequest req;
        req.messages = {{"user", message}};
        auto job = rt.start<cyeip::llm::Chat>(req);
        job.onChunk([](const cyeip::llm::ChatChunk &c) {
            std::fputs(c.text.c_str(), stdout);
            std::fflush(stdout);
        });
        auto result = job.wait();
        std::printf("\n");
        if (!result) {
            std::fprintf(stderr, "cyeip-demo: %s\n", result.error().describe().c_str());
            return 1;
        }
        std::fprintf(stderr, "[demo] %s via %s, %d+%d tokens\n", result->model.c_str(), job.provider().c_str(),
                     result->usage.promptTokens, result->usage.completionTokens);
        return 0;
    }
    if (command == "status") {
        // Give a configured peer a moment to connect.
        rt.pollFor(std::chrono::milliseconds(1500));
        rt.poll();
        for (const char *cap : {"demo.generate", "demo.wordcount", "demo.where"}) {
            const auto label = rt.resolve(cap);
            std::printf("%-16s -> %s\n", cap, label.empty() ? "(none)" : label.c_str());
        }
        for (const auto &p : rt.providers())
            std::printf("provider %s\n", p->status().summary.c_str());
        return 0;
    }
    return demo::usage();
}
