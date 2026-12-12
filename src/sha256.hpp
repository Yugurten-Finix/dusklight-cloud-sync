#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace cloud_sync {

using Sha256Digest = std::array<uint8_t, 32>;

/* Lowercase hex encoding of arbitrary bytes. */
std::string to_hex(std::span<const uint8_t> bytes);

/* Streaming SHA-256 (FIPS 180-4). */
class Sha256 {
public:
    Sha256();

    void update(const void* data, size_t size);
    void update(std::span<const uint8_t> data);

    /* Finalizes the digest. The object must not be updated afterwards. */
    Sha256Digest finish();

private:
    void transform(const uint8_t* block);

    std::array<uint32_t, 8> m_state;
    std::array<uint8_t, 64> m_buffer{};
    uint64_t m_total = 0;
    size_t m_buffered = 0;
};

Sha256Digest sha256(std::span<const uint8_t> data);
std::string sha256_hex(std::span<const uint8_t> data);

} // namespace cloud_sync
