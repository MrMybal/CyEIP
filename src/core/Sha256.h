#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace cyeip::detail {

class Sha256 {
public:
    Sha256();
    void update(const void *data, std::size_t size);
    std::array<std::uint8_t, 32> finish();
    std::string finishHex();

private:
    void transform(const std::uint8_t *block);
    std::uint32_t state_[8];
    std::uint8_t buffer_[64];
    std::size_t used_ = 0;
    std::uint64_t total_ = 0;
};

} // namespace cyeip::detail
