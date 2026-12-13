#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cloud_sync::json {

/*
 * Minimal JSON document used for GitHub responses and the mod's own metadata files.
 *
 * Objects keep insertion order, which keeps manifest.json stable in git. Numbers are stored as
 * int64 when the literal is an integer and as double otherwise. Parsing is strict: trailing data,
 * invalid escapes, lone surrogates and excessive nesting are rejected.
 */
class Value {
public:
    enum class Type {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    using Array = std::vector<Value>;
    using Member = std::pair<std::string, Value>;
    using Object = std::vector<Member>;

    Value() = default;
    Value(std::nullptr_t) {}
    explicit Value(bool value) : m_type{Type::Bool}, m_bool{value} {}
    explicit Value(int value) : m_type{Type::Number}, m_integer{true}, m_int{value} {}
    explicit Value(int64_t value) : m_type{Type::Number}, m_integer{true}, m_int{value} {}
    explicit Value(double value) : m_type{Type::Number}, m_number{value} {}
    explicit Value(std::string value) : m_type{Type::String}, m_string{std::move(value)} {}
    explicit Value(std::string_view value) : m_type{Type::String}, m_string{value} {}
    explicit Value(const char* value) : m_type{Type::String}, m_string{value != nullptr ? value : ""} {}

    static Value array();
    static Value object();

    Type type() const { return m_type; }
    bool is_null() const { return m_type == Type::Null; }
    bool is_bool() const { return m_type == Type::Bool; }
    bool is_number() const { return m_type == Type::Number; }
    bool is_string() const { return m_type == Type::String; }
    bool is_array() const { return m_type == Type::Array; }
    bool is_object() const { return m_type == Type::Object; }

    bool as_bool(bool fallback = false) const;
    /* True when the parsed number literal was an integer that fits in int64. */
    bool is_integer() const { return m_type == Type::Number && m_integer; }
    int64_t as_int(int64_t fallback = 0) const;
    double as_double(double fallback = 0.0) const;
    const std::string& as_string() const;

    const Array& items() const;
    const Object& members() const;
    Array& items();
    Object& members();

    const Value* find(std::string_view key) const;
    Value* find(std::string_view key);

    /* Replaces an existing member or appends a new one. Converts the value into an object. */
    void set(std::string key, Value value);
    /* Appends to an array. Converts the value into an array. */
    void push(Value value);

    std::string dump() const;

    static bool parse(std::string_view text, Value& out, std::string* error);

private:
    Type m_type = Type::Null;
    bool m_bool = false;
    bool m_integer = false;
    int64_t m_int = 0;
    double m_number = 0.0;
    std::string m_string;
    Array m_array;
    Object m_object;
};

} // namespace cloud_sync::json
