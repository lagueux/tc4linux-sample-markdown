#include "html_escape.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace tc4::samples::markdown {

namespace {
constexpr std::string_view kReplacement = "\xEF\xBF\xBD"; // U+FFFD

[[nodiscard]] constexpr bool isReplacedControl(unsigned char c) noexcept {
    return c < 0x20 && c != '\t' && c != '\n';
}

[[nodiscard]] constexpr char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}
} // namespace

void appendEscaped(std::string &out, std::string_view text, bool attribute) {
    std::size_t plainStart = 0;
    const auto flush = [&](std::size_t end) {
        if (end > plainStart) {
            out.append(text.substr(plainStart, end - plainStart));
        }
    };
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::string_view replacement;
        switch (c) {
        case '&':
            replacement = "&amp;";
            break;
        case '<':
            replacement = "&lt;";
            break;
        case '>':
            replacement = "&gt;";
            break;
        case '"':
            replacement = "&quot;";
            break;
        case '\'':
            if (attribute) {
                replacement = "&#39;";
            }
            break;
        default:
            if (isReplacedControl(c)) {
                replacement = kReplacement;
            }
            break;
        }
        if (!replacement.empty()) {
            flush(i);
            out.append(replacement);
            plainStart = i + 1;
        }
    }
    flush(text.size());
}

std::string escapeText(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    appendEscaped(out, text, false);
    return out;
}

std::string escapeAttribute(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    appendEscaped(out, text, true);
    return out;
}

bool isSafeHref(std::string_view url) noexcept {
    bool blank = true;
    for (const char ch : url) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) {
            return false; // control characters anywhere, including tab and newline
        }
        if (c != ' ') {
            blank = false;
        }
    }
    if (blank) {
        return false; // empty or only spaces
    }
    const std::size_t end = url.find_first_of("/?#");
    const std::size_t colon = url.find(':');
    if (colon == std::string_view::npos || (end != std::string_view::npos && colon > end)) {
        return true; // no scheme: a relative reference
    }
    const std::string_view scheme = url.substr(0, colon);
    static constexpr std::array<std::string_view, 4> kAllowed{"http", "https", "mailto", "ftp"};
    for (const std::string_view allowed : kAllowed) {
        if (scheme.size() != allowed.size()) {
            continue;
        }
        bool same = true;
        for (std::size_t i = 0; i < scheme.size(); ++i) {
            if (asciiLower(scheme[i]) != allowed[i]) {
                same = false;
                break;
            }
        }
        if (same) {
            return true;
        }
    }
    return false;
}

bool isValidUtf8(std::string_view text) noexcept {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        if (lead < 0x80) {
            ++i;
            continue;
        }
        std::size_t length = 0;
        std::uint32_t codePoint = 0;
        if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
            codePoint = lead & 0x1Fu;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            codePoint = lead & 0x0Fu;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            codePoint = lead & 0x07u;
        } else {
            return false;
        }
        if (text.size() - i < length) {
            return false;
        }
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0u) != 0x80u) {
                return false;
            }
            codePoint = (codePoint << 6u) | (next & 0x3Fu);
        }
        if ((length == 3 && codePoint < 0x800) || (length == 4 && codePoint < 0x10000) ||
            codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF)) {
            return false;
        }
        i += length;
    }
    return true;
}

} // namespace tc4::samples::markdown
