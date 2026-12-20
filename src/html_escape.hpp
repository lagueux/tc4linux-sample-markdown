#pragma once

#include <string>
#include <string_view>

namespace tc4::samples::markdown {

// Appends `text` HTML-escaped (& < > ") to `out`. C0 control characters other
// than tab and newline become U+FFFD: they mean nothing in a rendered page,
// and replacing them keeps the JSON escaping of the finished page at no more
// than two bytes per byte. With `attribute`, ' is escaped as well.
void appendEscaped(std::string &out, std::string_view text, bool attribute = false);

[[nodiscard]] std::string escapeText(std::string_view text);
[[nodiscard]] std::string escapeAttribute(std::string_view text);

// True when `url` may become an <a href>: a relative reference (path, query,
// fragment) or an http, https, mailto or ftp URL. Empty or blank URLs and any
// ASCII control character anywhere are refused, which also defeats
// "java\tscript:"-style tricks.
[[nodiscard]] bool isSafeHref(std::string_view url) noexcept;

// Strict UTF-8 validation: no overlong forms, no surrogates, nothing past U+10FFFF.
[[nodiscard]] bool isValidUtf8(std::string_view text) noexcept;

} // namespace tc4::samples::markdown
