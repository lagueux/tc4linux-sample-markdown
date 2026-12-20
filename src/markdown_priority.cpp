#include "markdown_priority.hpp"

#include "html_escape.hpp"

#include <array>

namespace tc4::samples::markdown {

namespace {

[[nodiscard]] bool hasMarkdownExtension(std::string_view filePath) noexcept {
    const std::size_t slash = filePath.rfind('/');
    const std::string_view leaf =
        slash == std::string_view::npos ? filePath : filePath.substr(slash + 1);
    const std::size_t dot = leaf.rfind('.');
    if (dot == std::string_view::npos || dot == 0) {
        return false; // no extension, or a dot file such as ".md"
    }
    const std::string_view ext = leaf.substr(dot + 1);
    static constexpr std::array<std::string_view, 3> kExtensions{"md", "markdown", "mdown"};
    for (const std::string_view wanted : kExtensions) {
        if (ext.size() != wanted.size()) {
            continue;
        }
        bool same = true;
        for (std::size_t i = 0; i < ext.size(); ++i) {
            char c = ext[i];
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
            if (c != wanted[i]) {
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

// Drops a trailing, incomplete UTF-8 sequence that our own cut produced.
[[nodiscard]] std::string_view trimCutSequence(std::string_view head) noexcept {
    std::size_t start = head.size();
    std::size_t continuation = 0;
    while (start > 0 && continuation < 3 &&
           (static_cast<unsigned char>(head[start - 1]) & 0xC0u) == 0x80u) {
        --start;
        ++continuation;
    }
    if (start == 0) {
        return head;
    }
    const auto lead = static_cast<unsigned char>(head[start - 1]);
    std::size_t length = 1;
    if (lead >= 0xC0 && lead <= 0xDF) {
        length = 2;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3;
    } else if (lead >= 0xF0 && lead <= 0xF7) {
        length = 4;
    }
    if (length > 1 && continuation + 1 < length) {
        return head.substr(0, start - 1);
    }
    return head;
}

} // namespace

Claim classify(std::string_view filePath, std::string_view prefix) noexcept {
    if (filePath.empty()) {
        return Claim::Decline;
    }
    if (prefix.find('\0') != std::string_view::npos) {
        return Claim::Decline;
    }
    if (hasMarkdownExtension(filePath)) {
        return Claim::Preferred;
    }
    std::string_view head = prefix.substr(0, kSniffBytes);
    if (prefix.size() > kSniffBytes) {
        head = trimCutSequence(head); // only a cut we made may end mid-character
    }
    if (!isValidUtf8(head)) {
        return Claim::Decline;
    }
    if (head.starts_with("\xEF\xBB\xBF")) {
        head.remove_prefix(3);
    }
    return head.starts_with("# ") ? Claim::Fallback : Claim::Decline;
}

} // namespace tc4::samples::markdown
