#include <cyeip/Runtime.h>

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace cyeip {

struct LocalProvider::Impl {
    struct Entry {
        const CapabilityBinding *binding = nullptr;
        Handler handler;
        ProvideOptions options;
        unsigned active = 0;
        std::deque<std::shared_ptr<detail::JobCore>> waiting;
    };

    std::mutex mutex;
    std::condition_variable cv;
    std::map<std::string, Entry, std::less<>> entries;
    std::deque<std::pair<std::string, std::shared_ptr<detail::JobCore>>> ready;
    std::vector<std::thread> workers;
    bool stopping = false;

    void run() {
        for (;;) {
            std::pair<std::string, std::shared_ptr<detail::JobCore>> item;
            Handler handler;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return stopping || !ready.empty(); });
                if (stopping && ready.empty())
                    return;
                item = std::move(ready.front());
                ready.pop_front();
                handler = entries[item.first].handler;
            }
            execute(handler, *item.second);
            finish(item.first);
        }
    }

    static void execute(const Handler &handler, detail::JobCore &job) {
        if (job.cancelRequested()) {
            job.fail(Error{ErrorCode::cancelled, "job cancelled", "local"});
            return;
        }
        job.setRunning("local");
        try {
            handler(job);
            if (!job.terminated())
                job.fail(Error{ErrorCode::internal, "handler returned without an outcome", "local"});
        } catch (const std::exception &e) {
            job.fail(Error{ErrorCode::providerError, e.what(), "local"});
        } catch (...) {
            job.fail(Error{ErrorCode::providerError, "unknown exception", "local"});
        }
    }

    void finish(const std::string &name) {
        std::lock_guard lock(mutex);
        auto &entry = entries[name];
        --entry.active;
        if (!entry.waiting.empty()) {
            ++entry.active;
            ready.emplace_back(name, std::move(entry.waiting.front()));
            entry.waiting.pop_front();
            cv.notify_one();
        }
    }
};

LocalProvider::LocalProvider(unsigned threads) : impl_(std::make_unique<Impl>()) {
    if (threads == 0)
        threads = std::max(2u, std::thread::hardware_concurrency());
    for (unsigned i = 0; i < threads; ++i)
        impl_->workers.emplace_back([this] { impl_->run(); });
}

LocalProvider::~LocalProvider() {
    shutdown();
}

void LocalProvider::shutdown() {
    std::deque<std::shared_ptr<detail::JobCore>> dropped;
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->stopping)
            return;
        impl_->stopping = true;
        for (auto &[name, entry] : impl_->entries)
            for (auto &job : entry.waiting)
                dropped.push_back(job);
        for (auto &[name, entry] : impl_->entries)
            entry.waiting.clear();
        for (auto &item : impl_->ready)
            item.second->cancel();
    }
    for (auto &job : dropped)
        job->fail(Error{ErrorCode::cancelled, "runtime shut down", "local"});
    impl_->cv.notify_all();
    for (auto &worker : impl_->workers)
        if (worker.joinable())
            worker.join();
}

void LocalProvider::add(const CapabilityBinding &binding, Handler handler, ProvideOptions options) {
    std::lock_guard lock(impl_->mutex);
    auto &entry = impl_->entries[binding.name];
    entry.binding = &binding;
    entry.handler = std::move(handler);
    entry.options = options;
}

bool LocalProvider::has(std::string_view capability) const {
    std::lock_guard lock(impl_->mutex);
    return impl_->entries.find(capability) != impl_->entries.end();
}

std::vector<const CapabilityBinding *> LocalProvider::exposable() const {
    std::lock_guard lock(impl_->mutex);
    std::vector<const CapabilityBinding *> out;
    for (const auto &[name, entry] : impl_->entries)
        if (entry.options.expose && entry.binding->placement != Placement::localOnly)
            out.push_back(entry.binding);
    return out;
}

ProviderStatus LocalProvider::status() const {
    std::lock_guard lock(impl_->mutex);
    ProviderStatus s;
    s.label = "local";
    s.available = !impl_->stopping;
    s.summary = "local engine, " + std::to_string(impl_->entries.size()) + " capabilities";
    return s;
}

Support LocalProvider::supports(const CapabilityBinding &capability) const {
    if (capability.placement == Placement::remoteOnly)
        return Support::no;
    std::lock_guard lock(impl_->mutex);
    auto it = impl_->entries.find(capability.name);
    if (it == impl_->entries.end())
        return Support::no;
    if (it->second.binding->version.major != capability.version.major)
        return Support::incompatibleVersion;
    return Support::yes;
}

void LocalProvider::start(std::shared_ptr<detail::JobCore> job) {
    bool stopped = false;
    {
        std::lock_guard lock(impl_->mutex);
        auto it = impl_->entries.find(job->binding().name);
        if (impl_->stopping) {
            stopped = true;
        } else if (it == impl_->entries.end()) {
            // checked by supports(); reported below without holding the lock
        } else {
            auto &entry = it->second;
            if (entry.options.concurrency != 0 && entry.active >= entry.options.concurrency) {
                entry.waiting.push_back(std::move(job));
                return;
            }
            ++entry.active;
            impl_->ready.emplace_back(job->binding().name, std::move(job));
            impl_->cv.notify_one();
            return;
        }
    }
    if (stopped)
        job->fail(Error{ErrorCode::unavailable, "runtime shutting down", "local"});
    else
        job->fail(Error{ErrorCode::notFound, "no local implementation of " + job->binding().name, "local"});
}

} // namespace cyeip
