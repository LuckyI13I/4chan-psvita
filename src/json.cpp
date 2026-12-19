#include "json.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace json {

namespace {

const Value kNullValue;

struct Parser {
    const char *p;
    const char *end;
    std::string error;

    void skip_ws()
    {
        while (p < end) {
            const char c = *p;
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++p;
            } else {
                break;
            }
        }
    }

    bool fail(const char *message)
    {
        if (error.empty()) {
            error = message;
        }
        return false;
    }

    bool parse_hex4(unsigned int &out)
    {
        if (end - p < 4) {
            return fail("short \\u escape");
        }
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p++;
            out <<= 4;
            if (c >= '0' && c <= '9') {
                out |= unsigned(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                out |= unsigned(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                out |= unsigned(c - 'A' + 10);
            } else {
                return fail("bad \\u escape");
            }
        }
        return true;
    }

    bool parse_string(std::string &out)
    {
        if (p >= end || *p != '"') {
            return fail("expected string");
        }
        ++p;
        out.clear();
        while (p < end) {
            const char c = *p++;
            if (c == '"') {
                return true;
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (p >= end) {
                return fail("trailing backslash");
            }
            const char esc = *p++;
            switch (esc) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                unsigned int cp = 0;
                if (!parse_hex4(cp)) {
                    return false;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // Surrogate pair: a low half must follow.
                    if (end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        unsigned int low = 0;
                        if (!parse_hex4(low)) {
                            return false;
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else {
                        cp = 0xFFFD;
                    }
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    cp = 0xFFFD;
                }
                append_utf8(out, cp);
                break;
            }
            default:
                return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }

    bool parse_number(Value &out)
    {
        const char *start = p;
        while (p < end) {
            const char c = *p;
            if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E') {
                ++p;
            } else {
                break;
            }
        }
        if (start == p) {
            return fail("expected number");
        }
        char buffer[64];
        const std::size_t length = std::size_t(p - start);
        if (length >= sizeof(buffer)) {
            return fail("number too long");
        }
        std::memcpy(buffer, start, length);
        buffer[length] = '\0';
        out.type = Value::Type::Number;
        out.number = std::strtod(buffer, nullptr);
        return true;
    }

    bool parse_value(Value &out, int depth)
    {
        if (depth > 64) {
            return fail("nesting too deep");
        }
        skip_ws();
        if (p >= end) {
            return fail("unexpected end");
        }
        switch (*p) {
        case '{': {
            ++p;
            out = Value();
            out.type = Value::Type::Object;
            skip_ws();
            if (p < end && *p == '}') {
                ++p;
                return true;
            }
            while (p < end) {
                std::string key;
                skip_ws();
                if (!parse_string(key)) {
                    return false;
                }
                skip_ws();
                if (p >= end || *p != ':') {
                    return fail("expected ':'");
                }
                ++p;
                Value child;
                if (!parse_value(child, depth + 1)) {
                    return false;
                }
                out.object_keys.push_back(std::move(key));
                out.object_values.push_back(std::move(child));
                skip_ws();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == '}') {
                    ++p;
                    return true;
                }
                return fail("expected ',' or '}'");
            }
            return fail("unterminated object");
        }
        case '[': {
            ++p;
            out = Value();
            out.type = Value::Type::Array;
            skip_ws();
            if (p < end && *p == ']') {
                ++p;
                return true;
            }
            while (p < end) {
                Value child;
                if (!parse_value(child, depth + 1)) {
                    return false;
                }
                out.array.push_back(std::move(child));
                skip_ws();
                if (p < end && *p == ',') {
                    ++p;
                    continue;
                }
                if (p < end && *p == ']') {
                    ++p;
                    return true;
                }
                return fail("expected ',' or ']'");
            }
            return fail("unterminated array");
        }
        case '"':
            out = Value();
            out.type = Value::Type::String;
            return parse_string(out.string);
        case 't':
            if (end - p >= 4 && std::memcmp(p, "true", 4) == 0) {
                p += 4;
                out = Value();
                out.type = Value::Type::Bool;
                out.boolean = true;
                return true;
            }
            return fail("bad literal");
        case 'f':
            if (end - p >= 5 && std::memcmp(p, "false", 5) == 0) {
                p += 5;
                out = Value();
                out.type = Value::Type::Bool;
                out.boolean = false;
                return true;
            }
            return fail("bad literal");
        case 'n':
            if (end - p >= 4 && std::memcmp(p, "null", 4) == 0) {
                p += 4;
                out = Value();
                return true;
            }
            return fail("bad literal");
        default:
            out = Value();
            return parse_number(out);
        }
    }
};

} // namespace

void append_utf8(std::string &out, unsigned int codepoint)
{
    if (codepoint <= 0x7F) {
        out.push_back(char(codepoint));
    } else if (codepoint <= 0x7FF) {
        out.push_back(char(0xC0 | (codepoint >> 6)));
        out.push_back(char(0x80 | (codepoint & 0x3F)));
    } else if (codepoint <= 0xFFFF) {
        out.push_back(char(0xE0 | (codepoint >> 12)));
        out.push_back(char(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(char(0x80 | (codepoint & 0x3F)));
    } else {
        out.push_back(char(0xF0 | (codepoint >> 18)));
        out.push_back(char(0x80 | ((codepoint >> 12) & 0x3F)));
        out.push_back(char(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(char(0x80 | (codepoint & 0x3F)));
    }
}

const Value *Value::find(const std::string &key) const
{
    if (!is_object()) {
        return nullptr;
    }
    for (std::size_t i = 0; i < object_keys.size(); ++i) {
        if (object_keys[i] == key) {
            return &object_values[i];
        }
    }
    return nullptr;
}

std::string Value::as_string(const std::string &fallback) const
{
    return is_string() ? string : fallback;
}

int Value::as_int(int fallback) const
{
    if (is_number()) {
        return int(number);
    }
    if (is_string() && !string.empty()) {
        return std::atoi(string.c_str());
    }
    return fallback;
}

long long Value::as_int64(long long fallback) const
{
    if (is_number()) {
        return static_cast<long long>(number);
    }
    return fallback;
}

double Value::as_double(double fallback) const
{
    return is_number() ? number : fallback;
}

bool Value::as_bool(bool fallback) const
{
    if (is_bool()) {
        return boolean;
    }
    if (is_number()) {
        return number != 0.0;
    }
    return fallback;
}

std::size_t Value::size() const
{
    return is_array() ? array.size() : object_keys.size();
}

const Value &Value::operator[](std::size_t index) const
{
    if (!is_array() || index >= array.size()) {
        return kNullValue;
    }
    return array[index];
}

bool parse(const std::string &text, Value &out, std::string *error)
{
    Parser parser;
    parser.p = text.data();
    parser.end = text.data() + text.size();
    out = Value();
    if (!parser.parse_value(out, 0)) {
        if (error) {
            *error = parser.error.empty() ? "parse error" : parser.error;
        }
        return false;
    }
    parser.skip_ws();
    if (parser.p != parser.end) {
        if (error) {
            *error = "trailing data";
        }
        return false;
    }
    return true;
}

} // namespace json
