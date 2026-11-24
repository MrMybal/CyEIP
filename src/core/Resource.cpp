#include <cyeip/Resource.h>

#include "Sha256.h"

#include <fstream>
#include <mutex>
#include <system_error>

namespace cyeip {

struct Resource::State {
    std::filesystem::path path;
    std::vector<char> bytes;
    bool memory = false;
    std::uint64_t size = 0;
    std::string mime;
    std::string name;
    mutable std::once_flag digestOnce;
    mutable std::string digest;
};

Resource::Resource() = default;
Resource::Resource(std::shared_ptr<State> state) : state_(std::move(state)) {}

Result<Resource> Resource::fromFile(const std::filesystem::path &path, std::string mime) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec)
        return Error{ErrorCode::invalidArgument, "cannot read file " + path.string() + ": " + ec.message()};
    auto state = std::make_shared<State>();
    state->path = path;
    state->size = size;
    state->mime = std::move(mime);
    state->name = path.filename().string();
    return Resource(std::move(state));
}

Resource Resource::fromBytes(std::vector<char> bytes, std::string mime, std::string name) {
    auto state = std::make_shared<State>();
    state->size = bytes.size();
    state->bytes = std::move(bytes);
    state->memory = true;
    state->mime = std::move(mime);
    state->name = std::move(name);
    return Resource(std::move(state));
}

Resource Resource::fromRef(const ResourceRef &ref, std::filesystem::path localPath) {
    auto state = std::make_shared<State>();
    state->path = std::move(localPath);
    state->size = ref.size;
    state->mime = ref.mime;
    state->name = ref.name;
    if (!ref.digest.empty())
        std::call_once(state->digestOnce, [&] { state->digest = ref.digest; });
    return Resource(std::move(state));
}

bool Resource::empty() const {
    return !state_;
}
bool Resource::inMemory() const {
    return state_ && state_->memory;
}
bool Resource::available() const {
    if (!state_)
        return false;
    if (state_->memory)
        return true;
    std::error_code ec;
    return !state_->path.empty() && std::filesystem::is_regular_file(state_->path, ec);
}

const std::filesystem::path &Resource::localPath() const {
    static const std::filesystem::path none;
    return state_ ? state_->path : none;
}
std::span<const char> Resource::bytes() const {
    if (!state_ || !state_->memory)
        return {};
    return state_->bytes;
}
std::uint64_t Resource::size() const {
    return state_ ? state_->size : 0;
}
const std::string &Resource::mime() const {
    static const std::string none;
    return state_ ? state_->mime : none;
}
const std::string &Resource::name() const {
    static const std::string none;
    return state_ ? state_->name : none;
}

const std::string &Resource::digest() const {
    static const std::string none;
    if (!state_)
        return none;
    std::call_once(state_->digestOnce, [this] {
        if (state_->memory) {
            state_->digest = sha256Digest(state_->bytes);
        } else {
            auto digest = sha256DigestOfFile(state_->path);
            state_->digest = digest ? digest.value() : std::string();
        }
    });
    return state_->digest;
}

ResourceRef Resource::ref() const {
    if (!state_)
        return {};
    return ResourceRef{digest(), state_->size, state_->mime, state_->name};
}

Result<std::vector<char>> Resource::readAll() const {
    if (!state_)
        return Error{ErrorCode::invalidArgument, "empty resource"};
    if (state_->memory)
        return state_->bytes;
    std::ifstream in(state_->path, std::ios::binary);
    if (!in)
        return Error{ErrorCode::invalidArgument, "cannot open " + state_->path.string()};
    std::vector<char> data(static_cast<std::size_t>(state_->size));
    in.read(data.data(), static_cast<std::streamsize>(data.size()));
    data.resize(static_cast<std::size_t>(in.gcount()));
    return data;
}

Result<std::size_t> Resource::read(std::uint64_t offset, std::span<char> out) const {
    if (!state_)
        return Error{ErrorCode::invalidArgument, "empty resource"};
    if (offset >= state_->size)
        return std::size_t{0};
    const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(out.size(), state_->size - offset));
    if (state_->memory) {
        std::copy_n(state_->bytes.data() + offset, count, out.data());
        return count;
    }
    std::ifstream in(state_->path, std::ios::binary);
    if (!in)
        return Error{ErrorCode::invalidArgument, "cannot open " + state_->path.string()};
    in.seekg(static_cast<std::streamoff>(offset));
    in.read(out.data(), static_cast<std::streamsize>(count));
    return static_cast<std::size_t>(in.gcount());
}

Result<void> Resource::saveTo(const std::filesystem::path &path) const {
    if (!state_)
        return Error{ErrorCode::invalidArgument, "empty resource"};
    std::error_code ec;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), ec);
    if (!state_->memory) {
        std::filesystem::copy_file(state_->path, path, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
            return Error{ErrorCode::providerError, "cannot copy to " + path.string() + ": " + ec.message()};
        return {};
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return Error{ErrorCode::providerError, "cannot write " + path.string()};
    out.write(state_->bytes.data(), static_cast<std::streamsize>(state_->bytes.size()));
    return {};
}

bool operator==(const Resource &a, const Resource &b) {
    if (a.state_ == b.state_)
        return true;
    if (!a.state_ || !b.state_)
        return false;
    return a.size() == b.size() && a.digest() == b.digest();
}

std::string sha256Digest(std::span<const char> data) {
    detail::Sha256 h;
    h.update(data.data(), data.size());
    return "sha256:" + h.finishHex();
}

Result<std::string> sha256DigestOfFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return Error{ErrorCode::invalidArgument, "cannot open " + path.string()};
    detail::Sha256 h;
    std::vector<char> buffer(1 << 16);
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        h.update(buffer.data(), static_cast<std::size_t>(in.gcount()));
    }
    return "sha256:" + h.finishHex();
}

namespace detail {

namespace {
thread_local ResourceCodecContext *tlsContext = nullptr;
}

ResourceCodecContext *currentResourceContext() {
    return tlsContext;
}

ScopedResourceContext::ScopedResourceContext(ResourceCodecContext *context) : previous_(tlsContext) {
    tlsContext = context;
}
ScopedResourceContext::~ScopedResourceContext() {
    tlsContext = previous_;
}

} // namespace detail
} // namespace cyeip
