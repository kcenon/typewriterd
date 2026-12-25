#include "typewriter/core/json.hpp"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace typewriter {
namespace {

class Parser {
public:
    explicit Parser(std::string_view src) : src_(src) {}

    bool parse_root(JsonValue& out, std::string& err) {
        skip_ws();
        if (!parse_value(out, err, 0)) {
            return false;
        }
        skip_ws();
        if (pos_ != src_.size()) {
            err = "trailing characters after JSON root";
            return false;
        }
        return true;
    }

private:
    static constexpr int kMaxDepth = 32;

    void skip_ws() noexcept {
        while (pos_ < src_.size() &&
               std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    bool consume(char expected) noexcept {
        if (pos_ < src_.size() && src_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool parse_value(JsonValue& out, std::string& err, int depth) {
        if (depth > kMaxDepth) {
            err = "JSON nesting exceeds max depth";
            return false;
        }
        skip_ws();
        if (pos_ >= src_.size()) {
            err = "unexpected end of JSON input";
            return false;
        }
        const char ch = src_[pos_];
        if (ch == '{') return parse_object(out, err, depth + 1);
        if (ch == '[') return parse_array(out, err, depth + 1);
        if (ch == '"') {
            std::string s;
            if (!parse_string(s, err)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (ch == 't' && src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out = JsonValue(true);
            return true;
        }
        if (ch == 'f' && src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out = JsonValue(false);
            return true;
        }
        if (ch == 'n' && src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            out = JsonValue(nullptr);
            return true;
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            return parse_number(out, err);
        }
        err = std::string("unexpected character in JSON: ") + ch;
        return false;
    }

    bool parse_string(std::string& out, std::string& err) {
        if (!consume('"')) {
            err = "expected '\"'";
            return false;
        }
        out.clear();
        while (pos_ < src_.size()) {
            const char ch = src_[pos_++];
            if (ch == '"') {
                return true;
            }
            if (ch == '\\') {
                if (pos_ >= src_.size()) {
                    err = "unterminated JSON escape sequence";
                    return false;
                }
                const char esc = src_[pos_++];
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
                        if (pos_ + 4 > src_.size()) {
                            err = "incomplete \\u escape";
                            return false;
                        }
                        uint32_t cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char h = src_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                            else {
                                err = "invalid hex digit in \\u escape";
                                return false;
                            }
                        }
                        if (cp < 0x80) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default:
                        err = std::string("invalid JSON escape \\") + esc;
                        return false;
                }
            } else if (static_cast<unsigned char>(ch) < 0x20) {
                err = "unescaped control character in JSON string";
                return false;
            } else {
                out.push_back(ch);
            }
        }
        err = "unterminated JSON string";
        return false;
    }

    bool parse_number(JsonValue& out, std::string& err) {
        const size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            err = "invalid JSON number";
            return false;
        }
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                err = "invalid fraction in JSON number";
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                err = "invalid exponent in JSON number";
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        const std::string token(src_.substr(start, pos_ - start));
        char* end_ptr = nullptr;
        const double val = std::strtod(token.c_str(), &end_ptr);
        if (end_ptr != token.c_str() + token.size() || !std::isfinite(val)) {
            err = "failed to parse JSON number";
            return false;
        }
        out = JsonValue(val);
        return true;
    }

    bool parse_array(JsonValue& out, std::string& err, int depth) {
        consume('[');
        JsonValue::Array arr;
        skip_ws();
        if (consume(']')) {
            out = JsonValue(std::move(arr));
            return true;
        }
        while (true) {
            JsonValue elem;
            if (!parse_value(elem, err, depth)) return false;
            arr.push_back(std::move(elem));
            skip_ws();
            if (consume(']')) {
                out = JsonValue(std::move(arr));
                return true;
            }
            if (!consume(',')) {
                err = "expected ',' or ']' in JSON array";
                return false;
            }
        }
    }

    bool parse_object(JsonValue& out, std::string& err, int depth) {
        consume('{');
        JsonValue::Object obj;
        skip_ws();
        if (consume('}')) {
            out = JsonValue(std::move(obj));
            return true;
        }
        while (true) {
            skip_ws();
            std::string key;
            if (!parse_string(key, err)) return false;
            skip_ws();
            if (!consume(':')) {
                err = "expected ':' after JSON object key";
                return false;
            }
            JsonValue val;
            if (!parse_value(val, err, depth)) return false;
            obj.insert_or_assign(std::move(key), std::move(val));
            skip_ws();
            if (consume('}')) {
                out = JsonValue(std::move(obj));
                return true;
            }
            if (!consume(',')) {
                err = "expected ',' or '}' in JSON object";
                return false;
            }
        }
    }

    std::string_view src_;
    size_t pos_ = 0;
};

void escape_string(std::string_view s, std::ostringstream& os) {
    os << '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': os << "\\\""; break;
            case '\\': os << "\\\\"; break;
            case '\b': os << "\\b"; break;
            case '\f': os << "\\f"; break;
            case '\n': os << "\\n"; break;
            case '\r': os << "\\r"; break;
            case '\t': os << "\\t"; break;
            default:
                if (c < 0x20) {
                    os << "\\u00" << std::hex << std::setw(2) << std::setfill('0')
                       << static_cast<unsigned int>(c) << std::dec;
                } else {
                    os << static_cast<char>(c);
                }
                break;
        }
    }
    os << '"';
}

void dump_impl(const JsonValue& v, std::ostringstream& os, bool pretty, int indent) {
    if (v.is_null()) {
        os << "null";
    } else if (const auto* b = v.as_bool()) {
        os << (*b ? "true" : "false");
    } else if (const auto* d = v.as_number()) {
        if (!std::isfinite(*d)) {
            os << "null";
        } else if (*d == std::floor(*d) && std::abs(*d) < 9e15) {
            os << static_cast<int64_t>(*d);
        } else {
            os << *d;
        }
    } else if (const auto* s = v.as_string()) {
        escape_string(*s, os);
    } else if (const auto* arr = v.as_array()) {
        if (arr->empty()) {
            os << "[]";
            return;
        }
        os << '[';
        for (size_t i = 0; i < arr->size(); ++i) {
            if (i > 0) os << ',';
            if (pretty) os << '\n' << std::string(static_cast<size_t>(indent + 2), ' ');
            dump_impl((*arr)[i], os, pretty, indent + 2);
        }
        if (pretty) os << '\n' << std::string(static_cast<size_t>(indent), ' ');
        os << ']';
    } else if (const auto* obj = v.as_object()) {
        if (obj->empty()) {
            os << "{}";
            return;
        }
        os << '{';
        size_t i = 0;
        for (const auto& [k, val] : *obj) {
            if (i++ > 0) os << ',';
            if (pretty) os << '\n' << std::string(static_cast<size_t>(indent + 2), ' ');
            escape_string(k, os);
            os << (pretty ? ": " : ":");
            dump_impl(val, os, pretty, indent + 2);
        }
        if (pretty) os << '\n' << std::string(static_cast<size_t>(indent), ' ');
        os << '}';
    }
}

}  // namespace

bool JsonValue::parse(std::string_view input, JsonValue& out, std::string& err) {
    Parser p(input);
    return p.parse_root(out, err);
}

std::string JsonValue::dump(bool pretty) const {
    std::ostringstream os;
    dump_impl(*this, os, pretty, 0);
    return os.str();
}

}  // namespace typewriter
