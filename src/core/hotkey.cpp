#include "typewriter/core/hotkey.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace typewriter {
namespace {

std::string ascii_lower_trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    std::string out;
    out.reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(sv[i]))));
    }
    return out;
}

bool normalize_key_token(const std::string& tok, std::string& out_key) {
    if (tok.size() == 1) {
        const char c = tok[0];
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out_key = tok;
            return true;
        }
        return false;
    }
    if (tok.size() >= 2 && tok[0] == 'f') {
        const std::string num_part = tok.substr(1);
        const bool all_digits = !num_part.empty() &&
            std::all_of(num_part.begin(), num_part.end(), [](char ch) {
                return ch >= '0' && ch <= '9';
            });
        if (all_digits) {
            const int fn = std::stoi(num_part);
            if (fn >= 1 && fn <= 12) {
                out_key = tok;
                return true;
            }
        }
    }
    if (tok == "space") { out_key = "space"; return true; }
    if (tok == "return" || tok == "enter") { out_key = "return"; return true; }
    if (tok == "tab") { out_key = "tab"; return true; }
    if (tok == "escape" || tok == "esc") { out_key = "escape"; return true; }
    if (tok == "minus") { out_key = "minus"; return true; }
    if (tok == "equal" || tok == "equals") { out_key = "equal"; return true; }
    if (tok == "slash") { out_key = "slash"; return true; }
    if (tok == "semicolon") { out_key = "semicolon"; return true; }
    if (tok == "quote") { out_key = "quote"; return true; }
    if (tok == "comma") { out_key = "comma"; return true; }
    if (tok == "period") { out_key = "period"; return true; }
    if (tok == "bracket_left" || tok == "lbracket") { out_key = "bracket_left"; return true; }
    if (tok == "bracket_right" || tok == "rbracket") { out_key = "bracket_right"; return true; }
    return false;
}

std::string display_key_token(const std::string& key) {
    if (key.empty()) {
        return {};
    }
    if (key.size() == 1) {
        return std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(key[0]))));
    }
    if (key[0] == 'f' && key.size() <= 3 && std::isdigit(static_cast<unsigned char>(key[1]))) {
        std::string out = key;
        out[0] = 'F';
        return out;
    }
    std::string out = key;
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

}  // namespace

bool parse_hotkey(std::string_view text, HotkeySpec& out) {
    out = HotkeySpec{};
    const std::string trimmed = ascii_lower_trim(text);
    if (trimmed.empty() || trimmed == "none" || trimmed == "off") {
        return true;
    }

    HotkeySpec parsed{};
    size_t pos = 0;
    while (pos <= trimmed.size()) {
        const size_t plus = trimmed.find('+', pos);
        const std::string_view raw_part = (plus == std::string::npos)
            ? std::string_view(trimmed).substr(pos)
            : std::string_view(trimmed).substr(pos, plus - pos);
        const std::string tok = ascii_lower_trim(raw_part);
        if (tok.empty()) {
            return false;
        }

        if (tok == "ctrl" || tok == "control") {
            parsed.ctrl = true;
        } else if (tok == "opt" || tok == "option" || tok == "alt") {
            parsed.opt = true;
        } else if (tok == "cmd" || tok == "command" || tok == "meta" ||
                   tok == "super" || tok == "win" || tok == "windows") {
            parsed.cmd = true;
        } else if (tok == "shift") {
            parsed.shift = true;
        } else {
            std::string canonical_key;
            if (!parsed.key.empty() || !normalize_key_token(tok, canonical_key)) {
                return false;
            }
            parsed.key = std::move(canonical_key);
        }

        if (plus == std::string::npos) {
            break;
        }
        pos = plus + 1;
    }

    if (!parsed.valid()) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

std::string format_hotkey(const HotkeySpec& spec) {
    if (!spec.valid()) {
        return {};
    }
    std::string out;
    auto append = [&](std::string_view tok) {
        if (!out.empty()) out.push_back('+');
        out.append(tok);
    };
    if (spec.ctrl) append("ctrl");
    if (spec.opt) append("opt");
    if (spec.cmd) append("cmd");
    if (spec.shift) append("shift");
    append(spec.key);
    return out;
}

std::string format_hotkey_display(const HotkeySpec& spec) {
    if (!spec.valid()) {
        return "None";
    }
    std::string out;
    auto append = [&](std::string_view tok) {
        if (!out.empty()) out.push_back('+');
        out.append(tok);
    };
    if (spec.ctrl) append("Ctrl");
    if (spec.opt) append("Opt");
    if (spec.cmd) append("Cmd");
    if (spec.shift) append("Shift");
    append(display_key_token(spec.key));
    return out;
}

std::string format_hotkey_platform_display(const HotkeySpec& spec) {
#ifdef _WIN32
    if (!spec.valid()) {
        return "None";
    }
    std::string out;
    auto append = [&](std::string_view tok) {
        if (!out.empty()) out.push_back('+');
        out.append(tok);
    };
    if (spec.ctrl) append("Ctrl");
    if (spec.opt) append("Alt");
    if (spec.cmd) append("Win");
    if (spec.shift) append("Shift");
    append(display_key_token(spec.key));
    return out;
#else
    return format_hotkey_display(spec);
#endif
}

}  // namespace typewriter
