#pragma once

// The runtime (docs/DESIGN.md, section 6): capability registry, providers,
// routing with fallback, job events and configuration. One per application.
//
//   cyeip::Runtime rt{{.appId = "cy.monapp", .appVersion = "1.2.0"}};
//   rt.provide<monapp::Separate>([&](const auto &req, auto &out) { return engine.separate(req, out); });
//   auto job = rt.start<monapp::Separate>(request);
//   // each frame: rt.poll();

#include <cyeip/Codec.h>
#include <cyeip/Config.h>
#include <cyeip/Connection.h>
#include <cyeip/Job.h>
#include <cyeip/Provider.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace cyeip {

enum class LogLevel : std::uint8_t { debug, info, warning, error };
using LogHandler = std::function<void(LogLevel, std::string_view)>;

struct RuntimeOptions {
    std::string appId = "app";        // identifies the application to hosts ("cy.monapp")
    std::string appVersion = "0.0.0";
    unsigned workerThreads = 0;        // local provider pool; 0 = hardware concurrency (at least 2)
    std::filesystem::path workDirectory; // job outputs and host cache; default: system temp
    LogHandler log;                    // default: warnings and errors on stderr
    // Resolves configuration secrets; default: "env:NAME" reads the environment.
    std::function<std::optional<std::string>(std::string_view)> secretResolver;
};

struct ProvideOptions {
    unsigned concurrency = 0; // simultaneous jobs for this capability; 0 = limited by the pool
    bool expose = true;       // a Host may expose it (never for Placement::localOnly)
};

// The application's own engine, running handlers on a worker pool.
class CYEIP_API LocalProvider final : public Provider {
public:
    using Handler = std::function<void(detail::JobCore &)>;

    explicit LocalProvider(unsigned threads);
    ~LocalProvider() override;

    void add(const CapabilityBinding &binding, Handler handler, ProvideOptions options);
    bool has(std::string_view capability) const;
    // Capabilities a host may expose (registered, expose = true, not localOnly).
    std::vector<const CapabilityBinding *> exposable() const;

    std::string label() const override { return "local"; }
    ProviderStatus status() const override;
    Support supports(const CapabilityBinding &capability) const override;
    void start(std::shared_ptr<detail::JobCore> job) override;
    void shutdown() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class CYEIP_API Runtime {
public:
    using ProviderFactory = std::function<Result<std::shared_ptr<Provider>>(
        Runtime &, const std::string &name, const rfl::Generic &section)>;

    explicit Runtime(RuntimeOptions options = {});
    ~Runtime();
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    const RuntimeOptions &options() const;

    // --- capabilities -------------------------------------------------------------------
    template <CapabilityTraits C> void declare() { declare(bindingOf<C>()); }
    void declare(const CapabilityBinding &binding);
    const CapabilityBinding *binding(std::string_view name) const;

    // Registers the local implementation of C. The handler runs on a worker thread:
    //   Result<C::Result> handler(const C::Request &, Emitter<C> &)   or
    //   C::Result         handler(const C::Request &, Emitter<C> &)
    template <CapabilityTraits C, class Handler> void provide(Handler handler, ProvideOptions options = {}) {
        declare<C>();
        local().add(
            bindingOf<C>(),
            [h = std::move(handler)](detail::JobCore &core) mutable {
                const auto &request = std::any_cast<const typename C::Request &>(core.request());
                Emitter<C> emitter(core);
                using Returned = std::invoke_result_t<Handler &, const typename C::Request &, Emitter<C> &>;
                if constexpr (std::is_same_v<Returned, Result<typename C::Result>>) {
                    auto outcome = h(request, emitter);
                    if (outcome)
                        core.complete(std::any(std::move(outcome).value()));
                    else
                        core.fail(outcome.error());
                } else {
                    static_assert(std::is_convertible_v<Returned, typename C::Result>,
                                  "a handler returns C::Result or cyeip::Result<C::Result>");
                    core.complete(std::any(typename C::Result(h(request, emitter))));
                }
            },
            options);
    }

    template <CapabilityTraits C> Job<C> start(typename C::Request request, StartOptions options = {}) {
        declare<C>();
        return Job<C>(startErased(bindingOf<C>(), std::any(std::move(request)), std::move(options)));
    }
    std::shared_ptr<detail::JobCore> startErased(const CapabilityBinding &binding, std::any request,
                                                 StartOptions options = {});

    // --- providers ----------------------------------------------------------------------
    LocalProvider &local();
    void addProvider(std::shared_ptr<Provider> provider); // replaces a provider with the same label
    bool removeProvider(std::string_view label);
    std::shared_ptr<Provider> provider(std::string_view label) const;
    std::vector<std::shared_ptr<Provider>> providers() const;

    // --- routing ------------------------------------------------------------------------
    // Route of a capability or of a group (docs/DESIGN.md, section 6.3).
    void setRoute(const std::string &capabilityOrGroup, RouteConfig route);
    void setDefaultRoute(RouteConfig route);
    RouteConfig route(std::string_view capability) const;
    // Label of the provider that would run the capability now, empty if none.
    std::string resolve(std::string_view capability) const;
    ProviderStatus status(std::string_view capability) const;

    // --- configuration ------------------------------------------------------------------
    // kind: "peer" for peers, the "adapter" field for services ("openai").
    void registerProviderFactory(const std::string &kind, ProviderFactory factory);
    Result<void> configure(const Config &config);
    Result<void> configureFromFile(const std::filesystem::path &path);
    const Config &config() const;
    // "env:NAME" -> value of NAME; other strings unchanged; nullopt when missing.
    std::optional<std::string> resolveSecret(std::string_view value) const;

    // --- events -------------------------------------------------------------------------
    // Runs pending job and connection events on the calling thread. Call once per frame.
    std::size_t poll();
    // Same, waiting up to timeout for the first event (CLI loops).
    std::size_t pollFor(std::chrono::milliseconds timeout);
    // Runs events through the application's own event loop instead of poll().
    void setDispatcher(std::function<void(std::function<void()>)> dispatcher);
    std::shared_ptr<detail::EventQueue> events() const;

    void onConnection(std::function<void(const ConnectionEvent &)> listener);
    // Used by providers and hosts: queues a connection event for the application thread.
    void publish(ConnectionEvent event);

    // --- utilities ----------------------------------------------------------------------
    void log(LogLevel level, std::string_view message) const;
    std::filesystem::path workDirectory() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cyeip
