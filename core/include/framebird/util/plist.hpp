#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace framebird::plist {

// A minimal XML property-list model: enough for the usbmuxd protocol,
// not a general-purpose plist library.
struct Value;
using Dict = std::map<std::string, Value, std::less<>>;
using Array = std::vector<Value>;

struct Value {
    using Storage = std::variant<std::string, int64_t, bool, double, Dict, Array>;
    Storage storage;

    Value() : storage(std::string{}) {}
    Value(std::string text) : storage(std::move(text)) {}
    Value(const char* text) : storage(std::string(text)) {}
    Value(int64_t number) : storage(number) {}
    Value(int number) : storage(static_cast<int64_t>(number)) {}
    Value(bool flag) : storage(flag) {}
    Value(double number) : storage(number) {}
    Value(Dict dict) : storage(std::move(dict)) {}
    Value(Array array) : storage(std::move(array)) {}

    [[nodiscard]] const std::string* as_string() const { return std::get_if<std::string>(&storage); }
    [[nodiscard]] const int64_t* as_integer() const { return std::get_if<int64_t>(&storage); }
    [[nodiscard]] const Dict* as_dict() const { return std::get_if<Dict>(&storage); }
    [[nodiscard]] const Array* as_array() const { return std::get_if<Array>(&storage); }
};

// Serializes a dictionary as a complete XML plist document.
std::string to_xml(const Dict& root);

// Parses an XML plist document. Returns nullopt if it's malformed.
std::optional<Value> parse_xml(std::string_view xml);

// Convenience lookups that return nullptr when the key is missing or has another type.
const std::string* find_string(const Dict& dict, std::string_view key);
const int64_t* find_integer(const Dict& dict, std::string_view key);
const Dict* find_dict(const Dict& dict, std::string_view key);
const Array* find_array(const Dict& dict, std::string_view key);

} // namespace framebird::plist
