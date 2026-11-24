#include <cyeip/Job.h>

#include <system_error>

namespace cyeip {

std::string_view toString(JobState state) {
    switch (state) {
    case JobState::pending: return "pending";
    case JobState::preparing: return "preparing";
    case JobState::running: return "running";
    case JobState::completed: return "completed";
    case JobState::failed: return "failed";
    case JobState::cancelled: return "cancelled";
    }
    return "pending";
}

namespace detail {

// ---------------------------------------------------------------------------------------
// EventQueue
// ---------------------------------------------------------------------------------------

void EventQueue::post(std::function<void()> fn) {
    std::function<void(std::function<void()>)> dispatcher;
    {
        std::lock_guard lock(mutex_);
        dispatcher = dispatcher_;
        if (!dispatcher)
            pending_.push_back(std::move(fn));
    }
    if (dispatcher)
        dispatcher(std::move(fn));
    else
        cv_.notify_all();
}

std::size_t EventQueue::drain() {
    std::deque<std::function<void()>> batch;
    {
        std::lock_guard lock(mutex_);
        batch.swap(pending_);
    }
    for (auto &fn : batch)
        fn();
    return batch.size();
}

std::size_t EventQueue::waitAndDrain(std::chrono::milliseconds timeout) {
    {
        std::unique_lock lock(mutex_);
        if (pending_.empty()) {
            if (timeout == std::chrono::milliseconds::max())
                cv_.wait(lock, [&] { return !pending_.empty(); });
            else
                cv_.wait_for(lock, timeout, [&] { return !pending_.empty(); });
        }
    }
    return drain();
}

void EventQueue::setDispatcher(std::function<void(std::function<void()>)> dispatcher) {
    std::deque<std::function<void()>> leftover;
    {
        std::lock_guard lock(mutex_);
        dispatcher_ = std::move(dispatcher);
        if (dispatcher_)
            leftover.swap(pending_);
    }
    for (auto &fn : leftover)
        dispatcher_(std::move(fn));
}

// ---------------------------------------------------------------------------------------
// JobCore
// ---------------------------------------------------------------------------------------

JobCore::JobCore(std::uint64_t id, const CapabilityBinding &binding, std::any request, StartOptions options,
                 std::shared_ptr<EventQueue> events, std::filesystem::path workRoot)
    : id_(id), binding_(binding), request_(std::move(request)), options_(std::move(options)),
      events_(std::move(events)), workRoot_(std::move(workRoot)) {}

JobCore::~JobCore() = default;

void JobCore::post(std::function<void()> fn) {
    events_->post([self = shared_from_this(), fn = std::move(fn)] { fn(); });
}

JobState JobCore::state() const {
    std::lock_guard lock(mutex_);
    return state_;
}
bool JobCore::finished() const {
    const auto s = state();
    return s == JobState::completed || s == JobState::failed || s == JobState::cancelled;
}
Progress JobCore::progress() const {
    std::lock_guard lock(mutex_);
    return progress_;
}
std::string JobCore::provider() const {
    std::lock_guard lock(mutex_);
    return provider_;
}
std::optional<Error> JobCore::error() const {
    std::lock_guard lock(mutex_);
    return error_;
}
std::optional<std::any> JobCore::result() const {
    std::lock_guard lock(mutex_);
    return result_;
}

void JobCore::cancel() {
    if (cancelRequested_.exchange(true))
        return;
    std::function<void()> handler;
    {
        std::lock_guard lock(mutex_);
        handler = cancelHandler_;
    }
    inputCv_.notify_all();
    if (handler)
        handler();
}

bool JobCore::pushInput(std::any input) {
    std::function<void()> handler;
    {
        std::lock_guard lock(mutex_);
        if (inputClosed_ || terminated_.load())
            return false;
        inputs_.push_back(std::move(input));
        handler = inputHandler_;
    }
    inputCv_.notify_all();
    if (handler)
        handler();
    return true;
}

void JobCore::closeInput() {
    std::function<void()> handler;
    {
        std::lock_guard lock(mutex_);
        if (inputClosed_)
            return;
        inputClosed_ = true;
        handler = inputHandler_;
    }
    inputCv_.notify_all();
    if (handler)
        handler();
}

void JobCore::setChunkCallback(std::function<void(const std::any &)> fn) {
    std::lock_guard lock(mutex_);
    onChunk_ = std::move(fn);
}
void JobCore::setProgressCallback(std::function<void(const Progress &)> fn) {
    std::lock_guard lock(mutex_);
    onProgress_ = std::move(fn);
}
void JobCore::setDoneCallback(std::function<void(const JobCore &)> fn) {
    bool alreadyDone = false;
    {
        std::lock_guard lock(mutex_);
        onDone_ = std::move(fn);
        alreadyDone = doneDelivered_.load();
    }
    // A callback set after completion still fires, on the next poll.
    if (alreadyDone)
        post([this] {
            std::function<void(const JobCore &)> cb;
            {
                std::lock_guard lock(mutex_);
                cb = onDone_;
            }
            if (cb)
                cb(*this);
        });
}

std::vector<std::any> JobCore::takeChunks() {
    std::lock_guard lock(mutex_);
    std::vector<std::any> out;
    out.swap(buffered_);
    return out;
}

bool JobCore::wait(std::chrono::milliseconds timeout) {
    const auto deadline = timeout == std::chrono::milliseconds::max()
                              ? std::chrono::steady_clock::time_point::max()
                              : std::chrono::steady_clock::now() + timeout;
    while (!finished()) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline)
            return false;
        const auto slice = std::min<std::chrono::steady_clock::duration>(deadline - now, std::chrono::milliseconds(50));
        events_->waitAndDrain(std::chrono::duration_cast<std::chrono::milliseconds>(slice));
    }
    events_->drain();
    return true;
}

void JobCore::setPreparing() {
    post([this] {
        std::lock_guard lock(mutex_);
        if (state_ == JobState::pending)
            state_ = JobState::preparing;
    });
}

void JobCore::setRunning(const std::string &providerLabel) {
    post([this, providerLabel] {
        std::lock_guard lock(mutex_);
        provider_ = providerLabel;
        if (state_ == JobState::pending || state_ == JobState::preparing)
            state_ = JobState::running;
    });
}

void JobCore::emitChunk(std::any chunk) {
    if (terminated_.load())
        return;
    eventsEmitted_ = true;
    post([this, chunk = std::move(chunk)]() mutable {
        std::function<void(const std::any &)> cb;
        {
            std::lock_guard lock(mutex_);
            if (state_ == JobState::pending || state_ == JobState::preparing)
                state_ = JobState::running;
            cb = onChunk_;
            if (!cb)
                buffered_.push_back(std::move(chunk));
        }
        if (cb)
            cb(chunk);
    });
}

void JobCore::emitProgress(Progress progress) {
    if (terminated_.load())
        return;
    eventsEmitted_ = true;
    post([this, progress = std::move(progress)] {
        std::function<void(const Progress &)> cb;
        {
            std::lock_guard lock(mutex_);
            progress_ = progress;
            cb = onProgress_;
        }
        if (cb)
            cb(progress);
    });
}

void JobCore::complete(std::any result) {
    if (cancelRequested_.load()) {
        fail(Error{ErrorCode::cancelled, "job cancelled"});
        return;
    }
    if (terminated_.exchange(true))
        return;
    inputCv_.notify_all();
    post([this, result = std::move(result)]() mutable {
        std::function<void(const JobCore &)> cb;
        {
            std::lock_guard lock(mutex_);
            result_ = std::move(result);
            state_ = JobState::completed;
            if (progress_.fraction >= 0)
                progress_.fraction = 1.0f;
            cb = onDone_;
            doneDelivered_ = true;
        }
        if (cb)
            cb(*this);
    });
}

void JobCore::fail(Error error) {
    if (terminated_.load())
        return;
    if (error.code != ErrorCode::cancelled && !cancelRequested_.load() && !eventsEmitted_.load() &&
        allowsFallback(error.code)) {
        std::function<bool(const Error &)> retry;
        {
            std::lock_guard lock(mutex_);
            retry = retryHandler_;
        }
        if (retry && retry(error))
            return;
    }
    if (terminated_.exchange(true))
        return;
    if (cancelRequested_.load() && error.code != ErrorCode::cancelled)
        error = Error{ErrorCode::cancelled, "job cancelled", error.provider};
    inputCv_.notify_all();
    post([this, error = std::move(error)] {
        std::function<void(const JobCore &)> cb;
        {
            std::lock_guard lock(mutex_);
            error_ = error;
            state_ = error.code == ErrorCode::cancelled ? JobState::cancelled : JobState::failed;
            if (provider_.empty())
                provider_ = error.provider;
            cb = onDone_;
            doneDelivered_ = true;
        }
        if (cb)
            cb(*this);
    });
}

std::optional<std::any> JobCore::nextInput() {
    std::unique_lock lock(mutex_);
    inputCv_.wait(lock, [&] { return !inputs_.empty() || inputClosed_ || cancelRequested_.load() || terminated_.load(); });
    if (cancelRequested_.load() || inputs_.empty())
        return std::nullopt;
    auto value = std::move(inputs_.front());
    inputs_.pop_front();
    return value;
}

std::optional<std::any> JobCore::tryPopInput() {
    std::lock_guard lock(mutex_);
    if (inputs_.empty())
        return std::nullopt;
    auto value = std::move(inputs_.front());
    inputs_.pop_front();
    return value;
}

bool JobCore::inputClosed() const {
    std::lock_guard lock(mutex_);
    return inputClosed_;
}

void JobCore::setInputHandler(std::function<void()> fn) {
    std::lock_guard lock(mutex_);
    inputHandler_ = std::move(fn);
}

void JobCore::setCancelHandler(std::function<void()> fn) {
    bool call = false;
    {
        std::lock_guard lock(mutex_);
        cancelHandler_ = fn;
        call = cancelRequested_.load();
    }
    if (call && fn)
        fn();
}

void JobCore::setRetryHandler(std::function<bool(const Error &)> fn) {
    std::lock_guard lock(mutex_);
    retryHandler_ = std::move(fn);
}

std::filesystem::path JobCore::outputDirectory() {
    std::lock_guard lock(mutex_);
    if (outputDir_.empty()) {
        outputDir_ = workRoot_ / ("job-" + std::to_string(id_));
        std::error_code ec;
        std::filesystem::create_directories(outputDir_, ec);
    }
    return outputDir_;
}

} // namespace detail
} // namespace cyeip
