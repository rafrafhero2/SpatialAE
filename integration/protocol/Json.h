#pragma once

// Minimal JSON for the SpatialAe <-> After Effects protocol.
//
// Standard C++ only (no Qt, no Windows): the same code runs inside the SpatialAe
// application and inside the AEGP plug-in, where Qt must not be loaded.
// Parsing is strict (RFC 8259), bounded in depth and size, and never throws.

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spatialae::ipc {

class Json
{
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json, std::less<>>;

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : m_type(Type::Bool), m_bool(b) {}
    Json(int n) : m_type(Type::Number), m_number(n) {}
    Json(std::int64_t n) : m_type(Type::Number), m_number(static_cast<double>(n)) {}
    Json(double n) : m_type(Type::Number), m_number(n) {}
    Json(const char *s) : m_type(Type::String), m_string(s) {}
    Json(std::string s) : m_type(Type::String), m_string(std::move(s)) {}
    Json(std::string_view s) : m_type(Type::String), m_string(s) {}
    Json(Array a) : m_type(Type::Array), m_array(std::make_shared<Array>(std::move(a))) {}
    Json(Object o) : m_type(Type::Object), m_object(std::make_shared<Object>(std::move(o))) {}

    [[nodiscard]] Type type() const { return m_type; }
    [[nodiscard]] bool isNull() const { return m_type == Type::Null; }
    [[nodiscard]] bool isBool() const { return m_type == Type::Bool; }
    [[nodiscard]] bool isNumber() const { return m_type == Type::Number; }
    [[nodiscard]] bool isString() const { return m_type == Type::String; }
    [[nodiscard]] bool isArray() const { return m_type == Type::Array; }
    [[nodiscard]] bool isObject() const { return m_type == Type::Object; }

    [[nodiscard]] bool asBool(bool fallback = false) const { return isBool() ? m_bool : fallback; }
    [[nodiscard]] double asNumber(double fallback = 0.0) const { return isNumber() ? m_number : fallback; }
    [[nodiscard]] const std::string &asString() const;
    [[nodiscard]] const Array &asArray() const;
    [[nodiscard]] const Object &asObject() const;

    // An integer in [min, max] when this is a number with no fractional part.
    [[nodiscard]] std::optional<std::int64_t> asInteger(std::int64_t min, std::int64_t max) const;

    // Object member, or a shared null value when absent / not an object.
    [[nodiscard]] const Json &operator[](std::string_view key) const;
    [[nodiscard]] bool contains(std::string_view key) const;
    // Sets a member, turning a null value into an object first.
    Json &set(std::string key, Json value);

    // Compact UTF-8 text. Non-finite numbers are written as null.
    [[nodiscard]] std::string dump() const;

    bool operator==(const Json &other) const;

private:
    void dumpTo(std::string &out) const;

    Type m_type = Type::Null;
    bool m_bool = false;
    double m_number = 0.0;
    std::string m_string;
    std::shared_ptr<Array> m_array;   // shared, immutable after construction
    std::shared_ptr<Object> m_object; // (set() copies before writing)
};

struct JsonParseLimits
{
    std::size_t maxDepth = 32;
    std::size_t maxStringBytes = 64 * 1024;
    std::size_t maxElements = 100000; // values in the whole document
};

struct JsonParseResult
{
    std::optional<Json> value;
    std::string error; // empty on success; includes the byte offset
};

// Parses one JSON document (whitespace allowed around it). Rejects invalid
// UTF-8, unpaired surrogates, duplicate object keys and anything past limits.
JsonParseResult parseJson(std::string_view text, const JsonParseLimits &limits = {});

} // namespace spatialae::ipc
