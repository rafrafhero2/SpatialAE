#include "Json.h"

#include <charconv>
#include <cmath>
#include <cstdio>

namespace spatialae::ipc {

namespace {

const Json kNull;
const std::string kEmptyString;
const Json::Array kEmptyArray;
const Json::Object kEmptyObject;

void appendUtf8(std::string &out, std::uint32_t cp)
{
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

void dumpString(std::string &out, const std::string &s)
{
    out += '"';
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out += ch; // UTF-8 passes through
            }
        }
    }
    out += '"';
}

class Parser
{
public:
    Parser(std::string_view text, const JsonParseLimits &limits) : m_text(text), m_limits(limits) {}

    JsonParseResult run()
    {
        JsonParseResult result;
        skipSpace();
        Json value;
        if (!parseValue(value, 0))
            return fail();
        skipSpace();
        if (m_pos != m_text.size()) {
            m_error = "unexpected data after the document";
            return fail();
        }
        result.value = std::move(value);
        return result;
    }

private:
    JsonParseResult fail()
    {
        JsonParseResult r;
        r.error = m_error + " at byte " + std::to_string(m_pos);
        return r;
    }

    bool error(const char *message)
    {
        if (m_error.empty())
            m_error = message;
        return false;
    }

    void skipSpace()
    {
        while (m_pos < m_text.size()) {
            const char c = m_text[m_pos];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
                break;
            ++m_pos;
        }
    }

    bool literal(std::string_view word)
    {
        if (m_text.substr(m_pos, word.size()) != word)
            return error("invalid literal");
        m_pos += word.size();
        return true;
    }

    bool parseValue(Json &out, std::size_t depth)
    {
        if (++m_elements > m_limits.maxElements)
            return error("too many values");
        if (m_pos >= m_text.size())
            return error("unexpected end of input");
        switch (m_text[m_pos]) {
        case 'n':
            out = Json();
            return literal("null");
        case 't':
            out = Json(true);
            return literal("true");
        case 'f':
            out = Json(false);
            return literal("false");
        case '"': {
            std::string s;
            if (!parseString(s))
                return false;
            out = Json(std::move(s));
            return true;
        }
        case '[': return parseArray(out, depth);
        case '{': return parseObject(out, depth);
        default: return parseNumber(out);
        }
    }

    bool parseArray(Json &out, std::size_t depth)
    {
        if (depth + 1 > m_limits.maxDepth)
            return error("nesting too deep");
        ++m_pos; // [
        Json::Array items;
        skipSpace();
        if (m_pos < m_text.size() && m_text[m_pos] == ']') {
            ++m_pos;
            out = Json(std::move(items));
            return true;
        }
        for (;;) {
            skipSpace();
            Json item;
            if (!parseValue(item, depth + 1))
                return false;
            items.push_back(std::move(item));
            skipSpace();
            if (m_pos >= m_text.size())
                return error("unterminated array");
            const char c = m_text[m_pos++];
            if (c == ']')
                break;
            if (c != ',')
                return error("expected ',' or ']'");
        }
        out = Json(std::move(items));
        return true;
    }

    bool parseObject(Json &out, std::size_t depth)
    {
        if (depth + 1 > m_limits.maxDepth)
            return error("nesting too deep");
        ++m_pos; // {
        Json::Object members;
        skipSpace();
        if (m_pos < m_text.size() && m_text[m_pos] == '}') {
            ++m_pos;
            out = Json(std::move(members));
            return true;
        }
        for (;;) {
            skipSpace();
            if (m_pos >= m_text.size() || m_text[m_pos] != '"')
                return error("expected a string key");
            std::string key;
            if (!parseString(key))
                return false;
            skipSpace();
            if (m_pos >= m_text.size() || m_text[m_pos] != ':')
                return error("expected ':'");
            ++m_pos;
            skipSpace();
            Json value;
            if (!parseValue(value, depth + 1))
                return false;
            if (!members.emplace(std::move(key), std::move(value)).second)
                return error("duplicate object key");
            skipSpace();
            if (m_pos >= m_text.size())
                return error("unterminated object");
            const char c = m_text[m_pos++];
            if (c == '}')
                break;
            if (c != ',')
                return error("expected ',' or '}'");
        }
        out = Json(std::move(members));
        return true;
    }

    bool hex4(std::uint32_t &out)
    {
        if (m_pos + 4 > m_text.size())
            return error("short \\u escape");
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_text[m_pos++];
            out <<= 4;
            if (c >= '0' && c <= '9')
                out |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f')
                out |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                out |= static_cast<std::uint32_t>(c - 'A' + 10);
            else
                return error("invalid \\u escape");
        }
        return true;
    }

    // Validates one UTF-8 sequence starting at m_pos and copies it.
    bool utf8(std::string &out)
    {
        const auto c0 = static_cast<unsigned char>(m_text[m_pos]);
        int extra = 0;
        std::uint32_t cp = 0;
        if (c0 >= 0xC2 && c0 <= 0xDF) {
            extra = 1;
            cp = c0 & 0x1Fu;
        } else if (c0 >= 0xE0 && c0 <= 0xEF) {
            extra = 2;
            cp = c0 & 0x0Fu;
        } else if (c0 >= 0xF0 && c0 <= 0xF4) {
            extra = 3;
            cp = c0 & 0x07u;
        } else {
            return error("invalid UTF-8");
        }
        if (m_pos + static_cast<std::size_t>(extra) >= m_text.size())
            return error("truncated UTF-8");
        for (int i = 1; i <= extra; ++i) {
            const auto c = static_cast<unsigned char>(m_text[m_pos + static_cast<std::size_t>(i)]);
            if ((c & 0xC0) != 0x80)
                return error("invalid UTF-8");
            cp = (cp << 6) | (c & 0x3Fu);
        }
        if ((extra == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) || (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)))
            return error("invalid UTF-8");
        out.append(m_text.substr(m_pos, static_cast<std::size_t>(extra) + 1));
        m_pos += static_cast<std::size_t>(extra) + 1;
        return true;
    }

    bool parseString(std::string &out)
    {
        ++m_pos; // opening quote
        while (m_pos < m_text.size()) {
            if (out.size() > m_limits.maxStringBytes)
                return error("string too long");
            const auto c = static_cast<unsigned char>(m_text[m_pos]);
            if (c == '"') {
                ++m_pos;
                return true;
            }
            if (c < 0x20)
                return error("control character in string");
            if (c == '\\') {
                if (++m_pos >= m_text.size())
                    return error("unterminated escape");
                const char e = m_text[m_pos++];
                switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!hex4(cp))
                        return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        std::uint32_t low = 0;
                        if (m_text.substr(m_pos, 2) != "\\u")
                            return error("unpaired surrogate");
                        m_pos += 2;
                        if (!hex4(low))
                            return false;
                        if (low < 0xDC00 || low > 0xDFFF)
                            return error("unpaired surrogate");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return error("unpaired surrogate");
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return error("invalid escape");
                }
                continue;
            }
            if (c < 0x80) {
                out += static_cast<char>(c);
                ++m_pos;
            } else if (!utf8(out)) {
                return false;
            }
        }
        return error("unterminated string");
    }

    bool parseNumber(Json &out)
    {
        const std::size_t start = m_pos;
        auto digit = [&] { return m_pos < m_text.size() && m_text[m_pos] >= '0' && m_text[m_pos] <= '9'; };
        if (m_pos < m_text.size() && m_text[m_pos] == '-')
            ++m_pos;
        if (!digit())
            return error("invalid value");
        if (m_text[m_pos] == '0') {
            ++m_pos;
        } else {
            while (digit())
                ++m_pos;
        }
        if (m_pos < m_text.size() && m_text[m_pos] == '.') {
            ++m_pos;
            if (!digit())
                return error("invalid number");
            while (digit())
                ++m_pos;
        }
        if (m_pos < m_text.size() && (m_text[m_pos] == 'e' || m_text[m_pos] == 'E')) {
            ++m_pos;
            if (m_pos < m_text.size() && (m_text[m_pos] == '+' || m_text[m_pos] == '-'))
                ++m_pos;
            if (!digit())
                return error("invalid number");
            while (digit())
                ++m_pos;
        }
        double value = 0.0;
        const auto [ptr, ec] = std::from_chars(m_text.data() + start, m_text.data() + m_pos, value);
        if (ec != std::errc() || ptr != m_text.data() + m_pos || !std::isfinite(value))
            return error("number out of range");
        out = Json(value);
        return true;
    }

    std::string_view m_text;
    const JsonParseLimits &m_limits;
    std::size_t m_pos = 0;
    std::size_t m_elements = 0;
    std::string m_error;
};

} // namespace

const std::string &Json::asString() const
{
    return isString() ? m_string : kEmptyString;
}

const Json::Array &Json::asArray() const
{
    return isArray() ? *m_array : kEmptyArray;
}

const Json::Object &Json::asObject() const
{
    return isObject() ? *m_object : kEmptyObject;
}

std::optional<std::int64_t> Json::asInteger(std::int64_t min, std::int64_t max) const
{
    if (!isNumber() || std::trunc(m_number) != m_number)
        return std::nullopt;
    if (m_number < static_cast<double>(min) || m_number > static_cast<double>(max))
        return std::nullopt;
    return static_cast<std::int64_t>(m_number);
}

const Json &Json::operator[](std::string_view key) const
{
    if (!isObject())
        return kNull;
    const auto it = m_object->find(key);
    return it == m_object->end() ? kNull : it->second;
}

bool Json::contains(std::string_view key) const
{
    return isObject() && m_object->find(key) != m_object->end();
}

Json &Json::set(std::string key, Json value)
{
    if (!isObject()) {
        *this = Json(Object{});
    } else if (m_object.use_count() > 1) {
        m_object = std::make_shared<Object>(*m_object); // copy on write
    }
    (*m_object)[std::move(key)] = std::move(value);
    return *this;
}

std::string Json::dump() const
{
    std::string out;
    dumpTo(out);
    return out;
}

void Json::dumpTo(std::string &out) const
{
    switch (m_type) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += m_bool ? "true" : "false"; break;
    case Type::Number: {
        if (!std::isfinite(m_number)) {
            out += "null";
            break;
        }
        char buf[32];
        const auto [ptr, ec] = std::to_chars(buf, buf + sizeof buf, m_number);
        out.append(buf, ec == std::errc() ? ptr : buf);
        break;
    }
    case Type::String: dumpString(out, m_string); break;
    case Type::Array: {
        out += '[';
        bool first = true;
        for (const Json &v : *m_array) {
            if (!first)
                out += ',';
            first = false;
            v.dumpTo(out);
        }
        out += ']';
        break;
    }
    case Type::Object: {
        out += '{';
        bool first = true;
        for (const auto &[k, v] : *m_object) {
            if (!first)
                out += ',';
            first = false;
            dumpString(out, k);
            out += ':';
            v.dumpTo(out);
        }
        out += '}';
        break;
    }
    }
}

bool Json::operator==(const Json &other) const
{
    if (m_type != other.m_type)
        return false;
    switch (m_type) {
    case Type::Null: return true;
    case Type::Bool: return m_bool == other.m_bool;
    case Type::Number: return m_number == other.m_number;
    case Type::String: return m_string == other.m_string;
    case Type::Array: return *m_array == *other.m_array;
    case Type::Object: return *m_object == *other.m_object;
    }
    return false;
}

JsonParseResult parseJson(std::string_view text, const JsonParseLimits &limits)
{
    return Parser(text, limits).run();
}

} // namespace spatialae::ipc
