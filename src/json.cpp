#include "json.hpp"

#include <fmt/format.h>

#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <system_error>

namespace cloud_sync::json {
namespace {

constexpr int kMaxDepth = 64;

void append_utf8(std::string& out, uint32_t code) {
    if (code <= 0x7F) {
        out.push_back(static_cast<char>(code));
    } else if (code <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else if (code <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
}

class Parser {
public:
    Parser(std::string_view text, std::string* error) : m_text{text}, m_error{error} {}

    bool parse(Value& out) {
        skip_whitespace();
        if (!parse_value(out, 0)) {
            return false;
        }
        skip_whitespace();
        if (m_pos != m_text.size()) {
            return fail("unexpected trailing data");
        }
        return true;
    }

private:
    bool fail(std::string message) {
        if (m_error != nullptr && m_error->empty()) {
            *m_error = fmt::format("{} at byte {}", message, m_pos);
        }
        return false;
    }

    bool eof() const { return m_pos >= m_text.size(); }
    char peek() const { return m_text[m_pos]; }

    void skip_whitespace() {
        while (!eof()) {
            const char c = peek();
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                break;
            }
            ++m_pos;
        }
    }

    bool parse_value(Value& out, int depth) {
        if (depth > kMaxDepth) {
            return fail("nesting is too deep");
        }
        if (eof()) {
            return fail("unexpected end of input");
        }

        switch (peek()) {
        case 'n':
            if (!consume("null")) {
                return false;
            }
            out = Value{};
            return true;
        case 't':
            if (!consume("true")) {
                return false;
            }
            out = Value{true};
            return true;
        case 'f':
            if (!consume("false")) {
                return false;
            }
            out = Value{false};
            return true;
        case '"': {
            std::string text;
            if (!parse_string(text)) {
                return false;
            }
            out = Value{std::move(text)};
            return true;
        }
        case '[':
            return parse_array(out, depth);
        case '{':
            return parse_object(out, depth);
        default:
            return parse_number(out);
        }
    }

    bool consume(std::string_view literal) {
        if (m_text.substr(m_pos, literal.size()) != literal) {
            return fail("invalid literal");
        }
        m_pos += literal.size();
        return true;
    }

    bool parse_array(Value& out, int depth) {
        ++m_pos; /* '[' */
        out = Value::array();
        skip_whitespace();
        if (!eof() && peek() == ']') {
            ++m_pos;
            return true;
        }

        while (true) {
            skip_whitespace();
            Value item;
            if (!parse_value(item, depth + 1)) {
                return false;
            }
            out.push(std::move(item));
            skip_whitespace();
            if (eof()) {
                return fail("unterminated array");
            }
            const char c = peek();
            ++m_pos;
            if (c == ']') {
                return true;
            }
            if (c != ',') {
                return fail("expected ',' or ']'");
            }
        }
    }

    bool parse_object(Value& out, int depth) {
        ++m_pos; /* '{' */
        out = Value::object();
        skip_whitespace();
        if (!eof() && peek() == '}') {
            ++m_pos;
            return true;
        }

        while (true) {
            skip_whitespace();
            if (eof() || peek() != '"') {
                return fail("expected an object key");
            }
            std::string key;
            if (!parse_string(key)) {
                return false;
            }
            skip_whitespace();
            if (eof() || peek() != ':') {
                return fail("expected ':'");
            }
            ++m_pos;
            skip_whitespace();

            Value value;
            if (!parse_value(value, depth + 1)) {
                return false;
            }
            out.set(std::move(key), std::move(value));

            skip_whitespace();
            if (eof()) {
                return fail("unterminated object");
            }
            const char c = peek();
            ++m_pos;
            if (c == '}') {
                return true;
            }
            if (c != ',') {
                return fail("expected ',' or '}'");
            }
        }
    }

    bool parse_hex4(uint32_t& out) {
        if (m_text.size() - m_pos < 4) {
            return fail("truncated unicode escape");
        }
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_text[m_pos++];
            value <<= 4;
            if (c >= '0' && c <= '9') {
                value |= static_cast<uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<uint32_t>(c - 'A' + 10);
            } else {
                return fail("invalid unicode escape");
            }
        }
        out = value;
        return true;
    }

    bool parse_string(std::string& out) {
        ++m_pos; /* opening quote */
        out.clear();
        while (!eof()) {
            const char c = m_text[m_pos++];
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return fail("control character in string");
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (eof()) {
                return fail("truncated escape");
            }
            const char escape = m_text[m_pos++];
            switch (escape) {
            case '"':
            case '\\':
            case '/':
                out.push_back(escape);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                uint32_t code = 0;
                if (!parse_hex4(code)) {
                    return false;
                }
                if (code >= 0xD800 && code <= 0xDBFF) {
                    if (m_text.substr(m_pos, 2) != "\\u") {
                        return fail("unpaired high surrogate");
                    }
                    m_pos += 2;
                    uint32_t low = 0;
                    if (!parse_hex4(low)) {
                        return false;
                    }
                    if (low < 0xDC00 || low > 0xDFFF) {
                        return fail("invalid low surrogate");
                    }
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                } else if (code >= 0xDC00 && code <= 0xDFFF) {
                    return fail("unpaired low surrogate");
                }
                append_utf8(out, code);
                break;
            }
            default:
                return fail("invalid escape");
            }
        }
        return fail("unterminated string");
    }

    bool parse_number(Value& out) {
        const size_t start = m_pos;
        if (!eof() && peek() == '-') {
            ++m_pos;
        }
        if (eof()) {
            return fail("invalid number");
        }
        if (peek() == '0') {
            ++m_pos;
        } else if (peek() >= '1' && peek() <= '9') {
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++m_pos;
            }
        } else {
            return fail("invalid value");
        }

        bool integer = true;
        if (!eof() && peek() == '.') {
            integer = false;
            ++m_pos;
            if (eof() || peek() < '0' || peek() > '9') {
                return fail("invalid fraction");
            }
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++m_pos;
            }
        }
        if (!eof() && (peek() == 'e' || peek() == 'E')) {
            integer = false;
            ++m_pos;
            if (!eof() && (peek() == '+' || peek() == '-')) {
                ++m_pos;
            }
            if (eof() || peek() < '0' || peek() > '9') {
                return fail("invalid exponent");
            }
            while (!eof() && peek() >= '0' && peek() <= '9') {
                ++m_pos;
            }
        }

        const std::string token{m_text.substr(start, m_pos - start)};
        if (integer) {
            int64_t value = 0;
            const auto result =
                std::from_chars(token.data(), token.data() + token.size(), value);
            if (result.ec == std::errc{} && result.ptr == token.data() + token.size()) {
                out = Value{value};
                return true;
            }
        }

        /* Apple platforms only expose floating-point from_chars in newer system libraries, so use
         * the classic locale with a stream instead. The scanner already validated the grammar. */
        double value = 0.0;
        std::istringstream stream{token};
        stream.imbue(std::locale::classic());
        stream >> value;
        if (stream.fail() || !stream.eof() || !std::isfinite(value)) {
            return fail("number is out of range");
        }
        out = Value{value};
        return true;
    }

    std::string_view m_text;
    std::string* m_error = nullptr;
    size_t m_pos = 0;
};

void dump_string(std::string& out, std::string_view text) {
    out.push_back('"');
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += fmt::format("\\u{:04x}", static_cast<unsigned>(c));
            } else {
                out.push_back(c);
            }
            break;
        }
    }
    out.push_back('"');
}

void dump_value(std::string& out, const Value& value) {
    switch (value.type()) {
    case Value::Type::Null:
        out += "null";
        break;
    case Value::Type::Bool:
        out += value.as_bool() ? "true" : "false";
        break;
    case Value::Type::Number:
        if (value.is_integer()) {
            out += std::to_string(value.as_int());
        } else {
            out += fmt::format("{}", value.as_double());
        }
        break;
    case Value::Type::String:
        dump_string(out, value.as_string());
        break;
    case Value::Type::Array: {
        out.push_back('[');
        bool first = true;
        for (const auto& item : value.items()) {
            if (!first) {
                out.push_back(',');
            }
            first = false;
            dump_value(out, item);
        }
        out.push_back(']');
        break;
    }
    case Value::Type::Object: {
        out.push_back('{');
        bool first = true;
        for (const auto& member : value.members()) {
            if (!first) {
                out.push_back(',');
            }
            first = false;
            dump_string(out, member.first);
            out.push_back(':');
            dump_value(out, member.second);
        }
        out.push_back('}');
        break;
    }
    }
}

} // namespace

Value Value::array() {
    Value value;
    value.m_type = Type::Array;
    return value;
}

Value Value::object() {
    Value value;
    value.m_type = Type::Object;
    return value;
}

bool Value::as_bool(bool fallback) const {
    return m_type == Type::Bool ? m_bool : fallback;
}

int64_t Value::as_int(int64_t fallback) const {
    return m_type == Type::Number && m_integer ? m_int : fallback;
}

double Value::as_double(double fallback) const {
    if (m_type != Type::Number) {
        return fallback;
    }
    return m_integer ? static_cast<double>(m_int) : m_number;
}

const std::string& Value::as_string() const {
    static const std::string kEmpty;
    return m_type == Type::String ? m_string : kEmpty;
}

const Value::Array& Value::items() const {
    static const Array kEmpty;
    return m_type == Type::Array ? m_array : kEmpty;
}

const Value::Object& Value::members() const {
    static const Object kEmpty;
    return m_type == Type::Object ? m_object : kEmpty;
}

Value::Array& Value::items() {
    if (m_type != Type::Array) {
        *this = array();
    }
    return m_array;
}

Value::Object& Value::members() {
    if (m_type != Type::Object) {
        *this = object();
    }
    return m_object;
}

const Value* Value::find(std::string_view key) const {
    for (const auto& member : m_object) {
        if (member.first == key) {
            return &member.second;
        }
    }
    return nullptr;
}

Value* Value::find(std::string_view key) {
    for (auto& member : m_object) {
        if (member.first == key) {
            return &member.second;
        }
    }
    return nullptr;
}

void Value::set(std::string key, Value value) {
    if (m_type != Type::Object) {
        *this = object();
    }
    for (auto& member : m_object) {
        if (member.first == key) {
            member.second = std::move(value);
            return;
        }
    }
    m_object.emplace_back(std::move(key), std::move(value));
}

void Value::push(Value value) {
    if (m_type != Type::Array) {
        *this = array();
    }
    m_array.push_back(std::move(value));
}

std::string Value::dump() const {
    std::string out;
    dump_value(out, *this);
    return out;
}

bool Value::parse(std::string_view text, Value& out, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    Parser parser{text, error};
    Value parsed;
    if (!parser.parse(parsed)) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

} // namespace cloud_sync::json
