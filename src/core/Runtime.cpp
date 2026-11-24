#include <cyeip/Runtime.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <random>
#include <shared_mutex>
#include <system_error>

namespace cyeip {

namespace {

struct ServiceAdapterField {
    std::string adapter;
};

std::filesystem::path defaultWorkDirectory() {
    std::error_code ec;
    auto base = std::filesystem::temp_directory_path(ec);
    if (ec)
        base = std::filesystem::current_path();
    std::random_device rd;
    return base / ("cyeip-" + std::to_string(rd()));
}

std::optional<std::string> defaultSecret(std::string_view value) {
    if (value.rfind("env:", 0) == 0) {
        const std::string name(value.substr(4));
#if defined(_MSC_VER)
        char *buffer = nullptr;
        std::size_t size = 0;
        if (_dupenv_s(&buffer, &size, name.c_str()) != 0 || !buffer)
            return std::nullopt;
        std::string out(buffer);
        std::free(buffer);
        return out;
#else
        const char *env = std::getenv(name.c_str());
        if (!env)
            return std::nullopt;
        return std::string(env);
#endif
    }
    return std::string(value);
}

void defaultLog(LogLevel level, std::string_view message) {
    if (level < LogLevel::warning)
        return;
    std::fprintf(stderr, "[cyeip] %s: %.*s\n", level == LogLevel::error ? "error" : "warning",
                 static_cast<int>(message.size()), message.data());
}

} // namespace

struct Runtime::Impl {
    RuntimeOptions options;
    std::shared_ptr<detail::EventQueue> events = std::make_shared<detail::EventQueue>();
    std::shared_ptr<LocalProvider> local;

    mutable std::shared_mutex mutex;
    std::map<std::string, const CapabilityBinding *, std::less<>> bindings;
    std::map<std::string, std::shared_ptr<Provider>, std::less<>> providers;
    std::map<std::string, RouteConfig, std::less<>> routes;
    std::map<std::string, std::string, std::less<>> groupOf; // capability -> group
    RouteConfig defaultRoute;
    std::map<std::string, ProviderFactory> factories;
    Config config;

    std::mutex listenersMutex;
    std::vector<std::function<void(const ConnectionEvent &)>> listeners;
    std::atomic<std::uint64_t> nextJobId{1};
};

Runtime::Runtime(RuntimeOptions options) : impl_(std::make_unique<Impl>()) {
    impl_->options = std::move(options);
    if (!impl_->options.log)
        impl_->options.log = &defaultLog;
    if (!impl_->options.secretResolver)
        impl_->options.secretResolver = &defaultSecret;
    if (impl_->options.workDirectory.empty())
        impl_->options.workDirectory = defaultWorkDirectory();
    impl_->local = std::make_shared<LocalProvider>(impl_->options.workerThreads);
    impl_->providers.emplace("local", impl_->local);
}

Runtime::~Runtime() {
    std::vector<std::shared_ptr<Provider>> all;
    {
        std::unique_lock lock(impl_->mutex);
        for (auto &[label, p] : impl_->providers)
            all.push_back(p);
    }
    for (auto &p : all)
        if (p != impl_->local)
            p->shutdown();
    impl_->local->shutdown();
    impl_->events->drain();
    std::error_code ec;
    std::filesystem::remove_all(impl_->options.workDirectory, ec);
}

const RuntimeOptions &Runtime::options() const {
    return impl_->options;
}

void Runtime::declare(const CapabilityBinding &binding) {
    std::unique_lock lock(impl_->mutex);
    impl_->bindings[binding.name] = &binding;
}

const CapabilityBinding *Runtime::binding(std::string_view name) const {
    std::shared_lock lock(impl_->mutex);
    auto it = impl_->bindings.find(name);
    return it == impl_->bindings.end() ? nullptr : it->second;
}

LocalProvider &Runtime::local() {
    return *impl_->local;
}

void Runtime::addProvider(std::shared_ptr<Provider> provider) {
    std::shared_ptr<Provider> replaced;
    {
        std::unique_lock lock(impl_->mutex);
        auto &slot = impl_->providers[provider->label()];
        replaced = std::move(slot);
        slot = std::move(provider);
    }
    if (replaced && replaced != impl_->local)
        replaced->shutdown();
}

bool Runtime::removeProvider(std::string_view label) {
    if (label == "local")
        return false;
    std::shared_ptr<Provider> removed;
    {
        std::unique_lock lock(impl_->mutex);
        auto it = impl_->providers.find(label);
        if (it == impl_->providers.end())
            return false;
        removed = std::move(it->second);
        impl_->providers.erase(it);
    }
    removed->shutdown();
    return true;
}

std::shared_ptr<Provider> Runtime::provider(std::string_view label) const {
    std::shared_lock lock(impl_->mutex);
    auto it = impl_->providers.find(label);
    return it == impl_->providers.end() ? nullptr : it->second;
}

std::vector<std::shared_ptr<Provider>> Runtime::providers() const {
    std::shared_lock lock(impl_->mutex);
    std::vector<std::shared_ptr<Provider>> out;
    for (const auto &[label, p] : impl_->providers)
        out.push_back(p);
    return out;
}

void Runtime::setRoute(const std::string &capabilityOrGroup, RouteConfig route) {
    std::unique_lock lock(impl_->mutex);
    impl_->routes[capabilityOrGroup] = std::move(route);
}

void Runtime::setDefaultRoute(RouteConfig route) {
    std::unique_lock lock(impl_->mutex);
    impl_->defaultRoute = std::move(route);
}

RouteConfig Runtime::route(std::string_view capability) const {
    std::shared_lock lock(impl_->mutex);
    if (auto it = impl_->routes.find(capability); it != impl_->routes.end())
        return it->second;
    if (auto g = impl_->groupOf.find(capability); g != impl_->groupOf.end())
        if (auto it = impl_->routes.find(g->second); it != impl_->routes.end())
            return it->second;
    return impl_->defaultRoute;
}

namespace {

std::vector<std::string> candidatesFor(const Runtime &rt, const CapabilityBinding &binding, const StartOptions &options) {
    std::vector<std::string> labels;
    if (!options.provider.empty()) {
        labels.push_back(options.provider);
    } else {
        auto r = rt.route(binding.name);
        labels.push_back(r.provider);
        for (auto &f : r.fallback)
            labels.push_back(f);
    }
    std::vector<std::string> out;
    for (auto &label : labels) {
        if (binding.placement == Placement::localOnly && label != "local")
            continue;
        if (binding.placement == Placement::remoteOnly && label == "local")
            continue;
        if (std::find(out.begin(), out.end(), label) == out.end())
            out.push_back(label);
    }
    if (out.empty() && binding.placement == Placement::localOnly)
        out.push_back("local");
    return out;
}

std::string_view supportText(Support s) {
    switch (s) {
    case Support::no: return "does not implement it";
    case Support::incompatibleVersion: return "has an incompatible version";
    case Support::notReady: return "is not ready";
    default: return "supports it";
    }
}

} // namespace

std::string Runtime::resolve(std::string_view capability) const {
    const CapabilityBinding *b = binding(capability);
    if (!b)
        return {};
    for (const auto &label : candidatesFor(*this, *b, {})) {
        auto p = provider(label);
        if (p && p->supports(*b) == Support::yes)
            return label;
    }
    return {};
}

ProviderStatus Runtime::status(std::string_view capability) const {
    const CapabilityBinding *b = binding(capability);
    if (b) {
        for (const auto &label : candidatesFor(*this, *b, {})) {
            auto p = provider(label);
            if (p && p->supports(*b) == Support::yes)
                return p->status();
        }
    }
    ProviderStatus s;
    s.summary = "no provider available for " + std::string(capability);
    return s;
}

std::shared_ptr<detail::JobCore> Runtime::startErased(const CapabilityBinding &binding, std::any request,
                                                      StartOptions options) {
    declare(binding);
    const std::uint64_t id = impl_->nextJobId++;
    auto job = std::make_shared<detail::JobCore>(id, binding, std::move(request), options, impl_->events,
                                                 impl_->options.workDirectory / "jobs");
    auto candidates = std::make_shared<std::vector<std::string>>(candidatesFor(*this, binding, options));
    auto index = std::make_shared<std::size_t>(0);
    auto reasons = std::make_shared<std::string>();
    std::weak_ptr<detail::JobCore> weak = job;

    // Starts the job on the first usable provider from *index; false when none is left.
    auto tryFrom = std::make_shared<std::function<bool()>>();
    *tryFrom = [this, candidates, index, reasons, weak]() -> bool {
        auto core = weak.lock();
        if (!core)
            return true;
        while (*index < candidates->size()) {
            const std::string label = (*candidates)[(*index)++];
            auto p = provider(label);
            if (!p) {
                *reasons += (reasons->empty() ? "" : "; ") + label + " is not configured";
                continue;
            }
            const Support s = p->supports(core->binding());
            if (s != Support::yes) {
                *reasons += (reasons->empty() ? "" : "; ") + label + " " + std::string(supportText(s));
                continue;
            }
            p->start(core);
            return true;
        }
        return false;
    };

    job->setRetryHandler([this, tryFrom, reasons, weak](const Error &error) -> bool {
        *reasons += (reasons->empty() ? "" : "; ") + error.describe();
        log(LogLevel::info, "falling back after " + error.describe());
        if ((*tryFrom)())
            return true;
        if (auto core = weak.lock())
            core->setRetryHandler(nullptr);
        return false;
    });

    if (!(*tryFrom)()) {
        job->setRetryHandler(nullptr);
        job->fail(Error{ErrorCode::unavailable,
                        "no provider can run " + binding.name + (reasons->empty() ? "" : " (" + *reasons + ")")});
    }
    return job;
}

void Runtime::registerProviderFactory(const std::string &kind, ProviderFactory factory) {
    std::unique_lock lock(impl_->mutex);
    impl_->factories[kind] = std::move(factory);
}

Result<void> Runtime::configure(const Config &config) {
    std::map<std::string, ProviderFactory> factories;
    {
        std::shared_lock lock(impl_->mutex);
        factories = impl_->factories;
    }
    for (const auto &[name, section] : config.peers) {
        auto it = factories.find("peer");
        if (it == factories.end())
            return Error{ErrorCode::notFound, "peer '" + name + "' configured but CyEIP::Peer is not installed"};
        auto provider = it->second(*this, name, section);
        if (!provider)
            return Error{provider.error().code, "peer '" + name + "': " + provider.error().message};
        addProvider(std::move(provider).value());
    }
    for (const auto &[name, section] : config.services) {
        auto adapter = parseSection<ServiceAdapterField>(section);
        if (!adapter || adapter->adapter.empty())
            return Error{ErrorCode::invalidArgument, "service '" + name + "' has no \"adapter\" field"};
        auto it = factories.find(adapter->adapter);
        if (it == factories.end())
            return Error{ErrorCode::notFound,
                         "service '" + name + "': adapter '" + adapter->adapter + "' is not installed"};
        auto provider = it->second(*this, name, section);
        if (!provider)
            return Error{provider.error().code, "service '" + name + "': " + provider.error().message};
        addProvider(std::move(provider).value());
    }
    {
        std::unique_lock lock(impl_->mutex);
        impl_->routes.clear();
        impl_->groupOf.clear();
        for (const auto &[name, route] : config.capabilities)
            impl_->routes[name] = route;
        for (const auto &[group, members] : config.groups)
            for (const auto &member : members)
                impl_->groupOf[member] = group;
        impl_->defaultRoute = config.defaultRoute.value();
        impl_->config = config;
    }
    return {};
}

Result<void> Runtime::configureFromFile(const std::filesystem::path &path) {
    auto config = Config::load(path);
    if (!config)
        return config.error();
    return configure(*config);
}

const Config &Runtime::config() const {
    return impl_->config;
}

std::optional<std::string> Runtime::resolveSecret(std::string_view value) const {
    return impl_->options.secretResolver(value);
}

std::size_t Runtime::poll() {
    return impl_->events->drain();
}

std::size_t Runtime::pollFor(std::chrono::milliseconds timeout) {
    return impl_->events->waitAndDrain(timeout);
}

void Runtime::setDispatcher(std::function<void(std::function<void()>)> dispatcher) {
    impl_->events->setDispatcher(std::move(dispatcher));
}

std::shared_ptr<detail::EventQueue> Runtime::events() const {
    return impl_->events;
}

void Runtime::onConnection(std::function<void(const ConnectionEvent &)> listener) {
    std::lock_guard lock(impl_->listenersMutex);
    impl_->listeners.push_back(std::move(listener));
}

void Runtime::publish(ConnectionEvent event) {
    // Shown by the application (cli::Reporter or its own UI); the log only keeps a trace.
    log(LogLevel::info, describe(event));
    Impl *impl = impl_.get();
    impl_->events->post([impl, event = std::move(event)] {
        std::vector<std::function<void(const ConnectionEvent &)>> listeners;
        {
            std::lock_guard lock(impl->listenersMutex);
            listeners = impl->listeners;
        }
        for (auto &l : listeners)
            l(event);
    });
}

void Runtime::log(LogLevel level, std::string_view message) const {
    impl_->options.log(level, message);
}

std::filesystem::path Runtime::workDirectory() const {
    return impl_->options.workDirectory;
}

} // namespace cyeip
