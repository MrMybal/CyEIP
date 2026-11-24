// libFuzzer target: everything a remote peer controls before authentication and
// after it — frames, every metadata structure, relay and handshake messages.
//
//   cmake --preset windows-clang-fuzz && cmake --build --preset windows-clang-fuzz-release
//   build/windows-clang-fuzz/fuzz/Release/cyeip-fuzz-frame -max_total_time=60

#include <cyeip/Net.h>

#include <cstddef>
#include <cstdint>

namespace {

template <class Meta> void tryMeta(const cyeip::net::Frame &frame) {
    auto meta = cyeip::net::readMeta<Meta>(frame);
    if (meta) {
        // Re-encoding a decoded structure must always work.
        auto again = cyeip::encode(*meta);
        (void)again;
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) {
    const std::span<const char> bytes(reinterpret_cast<const char *>(data), size);
    using namespace cyeip::net;

    // Raw metadata, as if it followed a valid header.
    Frame raw;
    raw.meta.assign(bytes.begin(), bytes.end());
    tryMeta<HelloMeta>(raw);
    tryMeta<WelcomeMeta>(raw);
    tryMeta<CallMeta>(raw);
    tryMeta<ResultMeta>(raw);
    tryMeta<ChunkMeta>(raw);

    auto frame = decodeFrame(bytes);
    if (!frame)
        return 0;
    switch (frame->type) {
    case MessageType::hello: tryMeta<HelloMeta>(*frame); break;
    case MessageType::welcome: tryMeta<WelcomeMeta>(*frame); break;
    case MessageType::reject:
    case MessageType::error:
    case MessageType::relayError: {
        auto meta = readMeta<ErrorMeta>(*frame);
        if (meta)
            (void)toError(*meta);
        break;
    }
    case MessageType::call: tryMeta<CallMeta>(*frame); break;
    case MessageType::accepted: tryMeta<AcceptedMeta>(*frame); break;
    case MessageType::chunk: tryMeta<ChunkMeta>(*frame); break;
    case MessageType::progress: tryMeta<ProgressMeta>(*frame); break;
    case MessageType::result: tryMeta<ResultMeta>(*frame); break;
    case MessageType::blobHave:
    case MessageType::blobHaveReply: tryMeta<BlobListMeta>(*frame); break;
    case MessageType::blobPut:
    case MessageType::blobData: tryMeta<BlobChunkMeta>(*frame); break;
    case MessageType::blobStored: tryMeta<BlobStoredMeta>(*frame); break;
    case MessageType::blobGet: tryMeta<BlobGetMeta>(*frame); break;
    case MessageType::ping:
    case MessageType::pong: tryMeta<PingMeta>(*frame); break;
    case MessageType::ack: tryMeta<AckMeta>(*frame); break;
    case MessageType::bye: tryMeta<ByeMeta>(*frame); break;
    case MessageType::relayHost: tryMeta<RelayHostMeta>(*frame); break;
    case MessageType::relayIncoming: tryMeta<RelayIncomingMeta>(*frame); break;
    case MessageType::relayAccept: tryMeta<RelayAcceptMeta>(*frame); break;
    case MessageType::relayJoin: tryMeta<RelayJoinMeta>(*frame); break;
    default: break;
    }
    // Round trip of whatever decoded.
    auto encoded = encodeFrame(*frame);
    auto back = decodeFrame(encoded);
    if (!back || back->type != frame->type || back->job != frame->job || back->meta != frame->meta ||
        back->payload != frame->payload)
        __builtin_trap();
    return 0;
}
