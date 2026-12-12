#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cloud_sync {

/* Standard padded Base64 (RFC 4648 alphabet). */
std::string base64_encode(std::span<const uint8_t> data);
std::string base64_encode(std::string_view text);

/*
 * Strict decoder: rejects characters outside the alphabet, misplaced padding and non-canonical
 * trailing bits. ASCII whitespace is ignored so wrapped payloads can be decoded too.
 */
bool base64_decode(std::string_view text, std::vector<uint8_t>& out);

} // namespace cloud_sync
