// Structural validation of msgpack before msgpack-c decodes it.
//
// msgpack-c allocates the elements of an array or a map from the count written in
// its header. Without this check, a 60-byte message announcing 2^32 elements makes
// it allocate tens of gigabytes. Here every announced length must fit in the bytes
// that follow, the nesting is bounded and so is the total number of elements.

#include <cyeip/Codec.h>

#include <vector>

namespace cyeip::detail {

bool validMsgpack(std::span<const char> data, std::size_t maxElements, std::size_t maxDepth) {
    const auto *p = reinterpret_cast<const unsigned char *>(data.data());
    const std::size_t size = data.size();
    std::size_t pos = 0;
    std::size_t elements = 0;
    // Objects still expected at each nesting level; the top level expects one object.
    std::vector<std::uint64_t> pending{1};

    auto need = [&](std::size_t n) { return n <= size - pos; };
    auto readBE = [&](std::size_t n) -> std::uint64_t {
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < n; ++i)
            v = (v << 8) | p[pos + i];
        pos += n;
        return v;
    };
    // Skips a payload of len bytes after its header.
    auto skip = [&](std::uint64_t len) {
        if (len > size - pos)
            return false;
        pos += static_cast<std::size_t>(len);
        return true;
    };
    // A container of count objects: each needs at least one byte.
    auto open = [&](std::uint64_t count) {
        if (count > size - pos || (elements += static_cast<std::size_t>(count)) > maxElements)
            return false;
        if (count == 0)
            return true;
        if (pending.size() > maxDepth)
            return false;
        pending.push_back(count);
        return true;
    };

    while (!pending.empty()) {
        if (pending.back() == 0) {
            pending.pop_back();
            continue;
        }
        --pending.back();
        if (pos >= size)
            return false;
        const unsigned char b = p[pos++];
        bool ok = true;
        if (b <= 0x7f || b >= 0xe0 || b == 0xc0 || b == 0xc2 || b == 0xc3) {
            // fixint, nil, booleans
        } else if (b >= 0x80 && b <= 0x8f) {
            ok = open(2ull * (b & 0x0f));
        } else if (b >= 0x90 && b <= 0x9f) {
            ok = open(b & 0x0f);
        } else if (b >= 0xa0 && b <= 0xbf) {
            ok = skip(b & 0x1f);
        } else {
            switch (b) {
            case 0xc4: ok = need(1) && skip(readBE(1)); break;            // bin 8
            case 0xc5: ok = need(2) && skip(readBE(2)); break;            // bin 16
            case 0xc6: ok = need(4) && skip(readBE(4)); break;            // bin 32
            case 0xc7: case 0xc8: case 0xc9: {                            // ext 8/16/32: length, type, data
                const std::size_t lengthBytes = b == 0xc7 ? 1 : b == 0xc8 ? 2 : 4;
                if (!need(lengthBytes + 1)) {
                    ok = false;
                    break;
                }
                const std::uint64_t len = readBE(lengthBytes);
                ++pos; // ext type
                ok = skip(len);
                break;
            }
            case 0xca: ok = skip(4); break;                               // float 32
            case 0xcb: ok = skip(8); break;                               // float 64
            case 0xcc: case 0xd0: ok = skip(1); break;                    // (u)int 8
            case 0xcd: case 0xd1: ok = skip(2); break;                    // (u)int 16
            case 0xce: case 0xd2: ok = skip(4); break;                    // (u)int 32
            case 0xcf: case 0xd3: ok = skip(8); break;                    // (u)int 64
            case 0xd4: ok = skip(2); break;                               // fixext 1
            case 0xd5: ok = skip(3); break;                               // fixext 2
            case 0xd6: ok = skip(5); break;                               // fixext 4
            case 0xd7: ok = skip(9); break;                               // fixext 8
            case 0xd8: ok = skip(17); break;                              // fixext 16
            case 0xd9: ok = need(1) && skip(readBE(1)); break;            // str 8
            case 0xda: ok = need(2) && skip(readBE(2)); break;            // str 16
            case 0xdb: ok = need(4) && skip(readBE(4)); break;            // str 32
            case 0xdc: ok = need(2) && open(readBE(2)); break;            // array 16
            case 0xdd: ok = need(4) && open(readBE(4)); break;            // array 32
            case 0xde: ok = need(2) && open(2 * readBE(2)); break;        // map 16
            case 0xdf: ok = need(4) && open(2 * readBE(4)); break;        // map 32
            default: ok = false; break;                                   // 0xc1 is never used
            }
        }
        if (!ok)
            return false;
    }
    return pos == size; // exactly one object, nothing after it
}

} // namespace cyeip::detail
