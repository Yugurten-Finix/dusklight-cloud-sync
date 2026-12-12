#include "base64.hpp"

namespace cloud_sync {
namespace {

constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr char kPadding = '=';

int decode_symbol(char symbol) {
    if (symbol >= 'A' && symbol <= 'Z') {
        return symbol - 'A';
    }
    if (symbol >= 'a' && symbol <= 'z') {
        return symbol - 'a' + 26;
    }
    if (symbol >= '0' && symbol <= '9') {
        return symbol - '0' + 52;
    }
    if (symbol == '+') {
        return 62;
    }
    if (symbol == '/') {
        return 63;
    }
    return -1;
}

bool is_space(char symbol) {
    return symbol == ' ' || symbol == '\t' || symbol == '\r' || symbol == '\n';
}

} // namespace

std::string base64_encode(std::span<const uint8_t> data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);

    size_t i = 0;
    for (; i + 3 <= data.size(); i += 3) {
        const uint32_t chunk = (static_cast<uint32_t>(data[i]) << 16) |
                               (static_cast<uint32_t>(data[i + 1]) << 8) |
                               static_cast<uint32_t>(data[i + 2]);
        out.push_back(kAlphabet[(chunk >> 18) & 0x3fu]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3fu]);
        out.push_back(kAlphabet[(chunk >> 6) & 0x3fu]);
        out.push_back(kAlphabet[chunk & 0x3fu]);
    }

    const size_t remaining = data.size() - i;
    if (remaining == 1) {
        const uint32_t chunk = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(kAlphabet[(chunk >> 18) & 0x3fu]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3fu]);
        out.push_back(kPadding);
        out.push_back(kPadding);
    } else if (remaining == 2) {
        const uint32_t chunk =
            (static_cast<uint32_t>(data[i]) << 16) | (static_cast<uint32_t>(data[i + 1]) << 8);
        out.push_back(kAlphabet[(chunk >> 18) & 0x3fu]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3fu]);
        out.push_back(kAlphabet[(chunk >> 6) & 0x3fu]);
        out.push_back(kPadding);
    }
    return out;
}

std::string base64_encode(std::string_view text) {
    return base64_encode(std::span<const uint8_t>{
        reinterpret_cast<const uint8_t*>(text.data()), text.size()});
}

bool base64_decode(std::string_view text, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(text.size() / 4 * 3);

    uint32_t accumulator = 0;
    int bits = 0;
    size_t symbols = 0;
    size_t padding = 0;

    for (const char symbol : text) {
        if (is_space(symbol)) {
            continue;
        }
        if (symbol == kPadding) {
            ++padding;
            continue;
        }
        if (padding != 0) {
            /* Data after padding is never valid. */
            return false;
        }
        const int value = decode_symbol(symbol);
        if (value < 0) {
            return false;
        }
        accumulator = (accumulator << 6) | static_cast<uint32_t>(value);
        bits += 6;
        ++symbols;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xffu));
        }
    }

    if (padding > 2) {
        return false;
    }
    if (symbols % 4 == 1) {
        return false;
    }
    if (padding == 1 && symbols % 4 != 3) {
        return false;
    }
    if (padding == 2 && symbols % 4 != 2) {
        return false;
    }
    if (bits > 0 && (accumulator & ((1u << bits) - 1u)) != 0) {
        return false;
    }
    return true;
}

} // namespace cloud_sync
