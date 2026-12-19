// Minimal, dependency-free JSON reader.
// Only what a 4chan client needs: parse, then walk objects and arrays.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> array;
    // Object members are stored as two parallel arrays to keep Value copyable
    // in C++14 without std::pair<const std::string, Value> tricks.
    std::vector<std::string> object_keys;
    std::vector<Value> object_values;

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Number; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    // Object member, or nullptr when missing.
    const Value *find(const std::string &key) const;

    std::string as_string(const std::string &fallback = std::string()) const;
    int as_int(int fallback = 0) const;
    long long as_int64(long long fallback = 0) const;
    double as_double(double fallback = 0.0) const;
    bool as_bool(bool fallback = false) const;

    std::size_t size() const;
    // Array item, or an empty Null value when out of range.
    const Value &operator[](std::size_t index) const;
};

// Returns false on syntax error and fills *error (optional).
bool parse(const std::string &text, Value &out, std::string *error = nullptr);

// Append a UTF-8 code point. Used by the parser and by the HTML text decoder.
void append_utf8(std::string &out, unsigned int codepoint);

} // namespace json
