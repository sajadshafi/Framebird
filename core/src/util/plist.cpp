#include "framebird/util/plist.hpp"

#include <cctype>
#include <charconv>
#include <format>

namespace framebird::plist {
namespace {

std::string escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string unescape(std::string_view text) {
    static constexpr std::pair<std::string_view, char> kEntities[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''},
    };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        bool replaced = false;
        if (text[i] == '&') {
            for (const auto& [entity, ch] : kEntities) {
                if (text.substr(i).starts_with(entity)) {
                    out += ch;
                    i += entity.size();
                    replaced = true;
                    break;
                }
            }
        }
        if (!replaced) {
            out += text[i++];
        }
    }
    return out;
}

void write_value(const Value& value, std::string& out, int depth);

void indent(std::string& out, int depth) {
    out.append(static_cast<size_t>(depth), '\t');
}

void write_dict(const Dict& dict, std::string& out, int depth) {
    indent(out, depth);
    out += "<dict>\n";
    for (const auto& [key, value] : dict) {
        indent(out, depth + 1);
        out += std::format("<key>{}</key>\n", escape(key));
        write_value(value, out, depth + 1);
    }
    indent(out, depth);
    out += "</dict>\n";
}

void write_value(const Value& value, std::string& out, int depth) {
    if (const auto* dict = value.as_dict()) {
        write_dict(*dict, out, depth);
        return;
    }
    if (const auto* array = value.as_array()) {
        indent(out, depth);
        out += "<array>\n";
        for (const auto& item : *array) {
            write_value(item, out, depth + 1);
        }
        indent(out, depth);
        out += "</array>\n";
        return;
    }
    indent(out, depth);
    if (const auto* text = value.as_string()) {
        out += std::format("<string>{}</string>\n", escape(*text));
    } else if (const auto* number = value.as_integer()) {
        out += std::format("<integer>{}</integer>\n", *number);
    } else if (const auto* flag = std::get_if<bool>(&value.storage)) {
        out += *flag ? "<true/>\n" : "<false/>\n";
    } else if (const auto* real = std::get_if<double>(&value.storage)) {
        out += std::format("<real>{}</real>\n", *real);
    }
}

// Recursive-descent parser over the small subset of XML that plists use.
class Parser {
public:
    explicit Parser(std::string_view xml) : xml_(xml) {}

    std::optional<Value> parse_document() {
        skip_prolog();
        auto tag = next_tag();
        if (!tag || tag->name != "plist") {
            return std::nullopt;
        }
        return parse_value();
    }

private:
    struct Tag {
        std::string_view name;
        bool closing = false;
        bool self_closing = false;
    };

    void skip_whitespace() {
        while (pos_ < xml_.size() && std::isspace(static_cast<unsigned char>(xml_[pos_]))) {
            ++pos_;
        }
    }

    // Skips <?xml ...?>, <!DOCTYPE ...> and comments.
    void skip_prolog() {
        for (;;) {
            skip_whitespace();
            if (xml_.substr(pos_).starts_with("<?") || xml_.substr(pos_).starts_with("<!")) {
                const auto end = xml_.find('>', pos_);
                pos_ = end == std::string_view::npos ? xml_.size() : end + 1;
            } else {
                return;
            }
        }
    }

    std::optional<Tag> next_tag() {
        skip_prolog();
        if (pos_ >= xml_.size() || xml_[pos_] != '<') {
            return std::nullopt;
        }
        const auto end = xml_.find('>', pos_);
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        std::string_view inner = xml_.substr(pos_ + 1, end - pos_ - 1);
        pos_ = end + 1;

        Tag tag;
        if (inner.starts_with('/')) {
            tag.closing = true;
            inner.remove_prefix(1);
        }
        if (inner.ends_with('/')) {
            tag.self_closing = true;
            inner.remove_suffix(1);
        }
        tag.name = inner.substr(0, inner.find_first_of(" \t\r\n"));
        return tag;
    }

    // Reads character data up to the closing tag for `name`.
    std::optional<std::string> read_text(std::string_view name) {
        const std::string closing = std::format("</{}>", name);
        const auto end = xml_.find(closing, pos_);
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        auto text = unescape(xml_.substr(pos_, end - pos_));
        pos_ = end + closing.size();
        return text;
    }

    std::optional<Value> parse_value() {
        auto tag = next_tag();
        if (!tag || tag->closing) {
            return std::nullopt;
        }
        const auto name = tag->name;

        if (name == "true") return Value(true);
        if (name == "false") return Value(false);
        if (name == "dict") return tag->self_closing ? std::optional<Value>(Dict{}) : parse_dict();
        if (name == "array") return tag->self_closing ? std::optional<Value>(Array{}) : parse_array();
        if (tag->self_closing) return Value(std::string{});

        auto text = read_text(name);
        if (!text) {
            return std::nullopt;
        }
        if (name == "string" || name == "data" || name == "date") {
            return Value(std::move(*text));
        }
        if (name == "integer") {
            int64_t number = 0;
            const auto [ptr, ec] = std::from_chars(text->data(), text->data() + text->size(), number);
            if (ec != std::errc{}) return std::nullopt;
            return Value(number);
        }
        if (name == "real") {
            double number = 0;
            const auto [ptr, ec] = std::from_chars(text->data(), text->data() + text->size(), number);
            if (ec != std::errc{}) return std::nullopt;
            return Value(number);
        }
        return std::nullopt;
    }

    std::optional<Value> parse_dict() {
        Dict dict;
        for (;;) {
            auto tag = next_tag();
            if (!tag) return std::nullopt;
            if (tag->closing && tag->name == "dict") return Value(std::move(dict));
            if (tag->name != "key") return std::nullopt;

            auto key = read_text("key");
            auto value = key ? parse_value() : std::nullopt;
            if (!value) return std::nullopt;
            dict.insert_or_assign(std::move(*key), std::move(*value));
        }
    }

    std::optional<Value> parse_array() {
        Array array;
        for (;;) {
            const size_t mark = pos_;
            auto tag = next_tag();
            if (!tag) return std::nullopt;
            if (tag->closing && tag->name == "array") return Value(std::move(array));

            pos_ = mark;
            auto value = parse_value();
            if (!value) return std::nullopt;
            array.push_back(std::move(*value));
        }
    }

    std::string_view xml_;
    size_t pos_ = 0;
};

template <typename T>
const T* find_as(const Dict& dict, std::string_view key) {
    const auto it = dict.find(key);
    return it == dict.end() ? nullptr : std::get_if<T>(&it->second.storage);
}

} // namespace

std::string to_xml(const Dict& root) {
    std::string out =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n";
    write_dict(root, out, 0);
    out += "</plist>\n";
    return out;
}

std::optional<Value> parse_xml(std::string_view xml) {
    return Parser(xml).parse_document();
}

const std::string* find_string(const Dict& dict, std::string_view key) {
    return find_as<std::string>(dict, key);
}

const int64_t* find_integer(const Dict& dict, std::string_view key) {
    return find_as<int64_t>(dict, key);
}

const Dict* find_dict(const Dict& dict, std::string_view key) {
    return find_as<Dict>(dict, key);
}

const Array* find_array(const Dict& dict, std::string_view key) {
    return find_as<Array>(dict, key);
}

} // namespace framebird::plist
