#pragma once

// Jobs (docs/DESIGN.md, section 7). A job is one execution of a capability. The
// provider side (any thread) reports chunks, progress and the outcome to a JobCore;
// the application side reads it through the typed Job<C> handle. Events are
// delivered on the application thread by Runtime::poll() or by a dispatcher.

#include <cyeip/Capability.h>
#include <cyeip/Codec.h>
#include <cyeip/Error.h>
#include <cyeip/Export.h>

#include <any>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace cyeip {

enum class JobState : std::uint8_t { pending, preparing, running, completed, failed, cancelled };

CYEIP_API std::string_view toString(JobState state);

struct Progress {
    float fraction = -1.0f; // 0..1, or < 0 when unknown
    std::string stage;
    std::string message;
};

struct StartOptions {
    std::string provider;     // force a provider label ("local", "peer:colab-1"), bypassing routing
    bool cancelOnDrop = false; // cancel the job when the last Job handle is destroyed
};

namespace detail {

// Thread-safe queue of closures run on the application thread.
class CYEIP_API EventQueue {
public:
    void post(std::function<void()> fn);
    std::size_t drain();
    // Waits up to timeout for at least one event, then drains. Returns the number run.
    std::size_t waitAndDrain(std::chrono::milliseconds timeout);
    void setDispatcher(std::function<void(std::function<void()>)> dispatcher);

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> pending_;
    std::function<void(std::function<void()>)> dispatcher_;
};

class CYEIP_API JobCore : public std::enable_shared_from_this<JobCore> {
public:
    JobCore(std::uint64_t id, const CapabilityBinding &binding, std::any request, StartOptions options,
            std::shared_ptr<EventQueue> events, std::filesystem::path workRoot);
    ~JobCore();

    std::uint64_t id() const { return id_; }
    const CapabilityBinding &binding() const { return binding_; }
    const std::any &request() const { return request_; }
    const StartOptions &options() const { return options_; }

    // --- application side: state as delivered to the application thread --------------
    JobState state() const;
    bool finished() const;
    Progress progress() const;
    std::string provider() const;
    std::optional<Error> error() const;
    std::optional<std::any> result() const;

    void cancel();
    bool cancelRequested() const { return cancelRequested_.load(); }
    bool pushInput(std::any input); // false once input is closed or the job finished
    void closeInput();

    void setChunkCallback(std::function<void(const std::any &)> fn);
    void setProgressCallback(std::function<void(const Progress &)> fn);
    void setDoneCallback(std::function<void(const JobCore &)> fn);
    std::vector<std::any> takeChunks(); // chunks delivered while no chunk callback was set
    // Runs queued events on the calling thread until the job finishes or timeout expires.
    bool wait(std::chrono::milliseconds timeout);

    // --- provider side: any thread ------------------------------------------------------
    void setPreparing();
    void setRunning(const std::string &providerLabel);
    void emitChunk(std::any chunk);
    void emitProgress(Progress progress);
    void complete(std::any result);
    void fail(Error error);
    bool terminated() const { return terminated_.load(); } // outcome reported by the provider

    // Blocks until an input arrives (value), the input is closed or the job is cancelled (nullopt).
    std::optional<std::any> nextInput();
    std::optional<std::any> tryPopInput();
    bool inputClosed() const;
    // Called (on the pushing thread) whenever the application pushes or closes input.
    void setInputHandler(std::function<void()> fn);
    // Called once when the application cancels the job.
    void setCancelHandler(std::function<void()> fn);

    // A private directory for files produced by this job, created on demand.
    std::filesystem::path outputDirectory();

    // --- routing (runtime) -------------------------------------------------------------
    // Returns true when the job was restarted on another provider.
    void setRetryHandler(std::function<bool(const Error &)> fn);

private:
    void post(std::function<void()> fn);

    const std::uint64_t id_;
    const CapabilityBinding &binding_;
    const std::any request_;
    const StartOptions options_;
    std::shared_ptr<EventQueue> events_;
    std::filesystem::path workRoot_;

    mutable std::mutex mutex_;
    std::condition_variable inputCv_;
    // delivered (application thread) view
    JobState state_ = JobState::pending;
    Progress progress_;
    std::string provider_;
    std::optional<Error> error_;
    std::optional<std::any> result_;
    std::vector<std::any> buffered_;
    std::function<void(const std::any &)> onChunk_;
    std::function<void(const Progress &)> onProgress_;
    std::function<void(const JobCore &)> onDone_;
    // provider view
    std::deque<std::any> inputs_;
    bool inputClosed_ = false;
    std::function<void()> inputHandler_;
    std::function<void()> cancelHandler_;
    std::function<bool(const Error &)> retryHandler_;
    std::filesystem::path outputDir_;
    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> terminated_{false};
    std::atomic<bool> eventsEmitted_{false};
    std::atomic<bool> doneDelivered_{false};
};

} // namespace detail

// Typed handle on a job, returned by Runtime::start<C>(). Cheap to copy.
template <CapabilityTraits C> class Job {
public:
    using Request = typename C::Request;
    using ResultType = typename C::Result;
    using Chunk = ChunkOf<C>;
    using Input = InputOf<C>;

    Job() = default;
    explicit Job(std::shared_ptr<detail::JobCore> core) : core_(std::move(core)) {
        if (core_ && core_->options().cancelOnDrop)
            guard_ = std::shared_ptr<void>(nullptr, [c = core_](void *) {
                if (!c->finished())
                    c->cancel();
            });
    }

    bool valid() const { return core_ != nullptr; }
    std::uint64_t id() const { return core_->id(); }

    Job &onChunk(std::function<void(const Chunk &)> fn)
        requires(hasChunks(C::shape))
    {
        core_->setChunkCallback([fn = std::move(fn)](const std::any &a) { fn(std::any_cast<const Chunk &>(a)); });
        return *this;
    }
    Job &onProgress(std::function<void(const Progress &)> fn) {
        core_->setProgressCallback(std::move(fn));
        return *this;
    }
    Job &onDone(std::function<void(const Result<ResultType> &)> fn) {
        core_->setDoneCallback([fn = std::move(fn)](const detail::JobCore &core) { fn(outcome(core)); });
        return *this;
    }

    JobState state() const { return core_->state(); }
    bool running() const {
        const auto s = state();
        return s == JobState::pending || s == JobState::preparing || s == JobState::running;
    }
    bool finished() const { return core_->finished(); }
    Progress progress() const { return core_->progress(); }
    std::string provider() const { return core_->provider(); }
    std::optional<Error> error() const { return core_->error(); }

    void cancel() { core_->cancel(); }

    bool send(Input input)
        requires(hasInputs(C::shape))
    {
        return core_->pushInput(std::any(std::move(input)));
    }
    void closeInput()
        requires(hasInputs(C::shape))
    {
        core_->closeInput();
    }

    // Chunks delivered by poll() while no onChunk callback was set (immediate-mode UIs).
    std::vector<Chunk> takeChunks()
        requires(hasChunks(C::shape))
    {
        std::vector<Chunk> out;
        for (auto &a : core_->takeChunks())
            out.push_back(std::any_cast<Chunk &&>(std::move(a)));
        return out;
    }

    // The outcome once finished, nullopt before.
    std::optional<Result<ResultType>> result() const {
        if (!core_->finished())
            return std::nullopt;
        return outcome(*core_);
    }

    // Runs queued events on this thread until the job finishes (CLI use). Callbacks fire here.
    Result<ResultType> wait(std::chrono::milliseconds timeout = std::chrono::milliseconds::max()) {
        if (!core_->wait(timeout))
            return Error{ErrorCode::timeout, "job did not finish in time"};
        return outcome(*core_);
    }

    std::shared_ptr<detail::JobCore> core() const { return core_; }

private:
    static Result<ResultType> outcome(const detail::JobCore &core) {
        if (auto err = core.error())
            return *err;
        auto value = core.result();
        if (!value)
            return Error{ErrorCode::internal, "job finished without a result"};
        return std::any_cast<ResultType>(std::move(*value));
    }

    std::shared_ptr<detail::JobCore> core_;
    std::shared_ptr<void> guard_;
};

// Given to a local provider handler: report chunks and progress, read inputs.
template <CapabilityTraits C> class Emitter {
public:
    using Chunk = ChunkOf<C>;
    using Input = InputOf<C>;

    explicit Emitter(detail::JobCore &core) : core_(core) {}

    void chunk(Chunk value)
        requires(hasChunks(C::shape))
    {
        core_.emitChunk(std::any(std::move(value)));
    }
    void progress(float fraction, std::string stage = {}, std::string message = {}) {
        core_.emitProgress(Progress{fraction, std::move(stage), std::move(message)});
    }
    bool cancelled() const { return core_.cancelRequested(); }

    // Next input, or nullopt once the input is closed or the job is cancelled. Blocks.
    std::optional<Input> nextInput()
        requires(hasInputs(C::shape))
    {
        auto value = core_.nextInput();
        if (!value)
            return std::nullopt;
        return std::any_cast<Input>(std::move(*value));
    }

    // Path for a file produced by the job, in a private directory of this job.
    std::filesystem::path outputPath(const std::string &fileName) { return core_.outputDirectory() / fileName; }

    std::uint64_t jobId() const { return core_.id(); }

private:
    detail::JobCore &core_;
};

} // namespace cyeip
