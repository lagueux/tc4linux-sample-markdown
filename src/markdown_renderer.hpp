#pragma once

#include <cstddef>
#include <exception>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>

namespace tc4::samples::markdown {

inline constexpr std::size_t kDefaultMaxOutputBytes = std::size_t{16} << 20U;
// How often (in AST nodes, or bytes for parser feeds and long literals) the
// renderer checks for cancellation and calls the heartbeat.
inline constexpr std::size_t kCheckEveryNodes = 1024;
inline constexpr std::size_t kFeedChunkBytes = std::size_t{64} << 10U;

struct RenderControl {
    // Checked between parser feeds and every kCheckEveryNodes nodes.
    std::stop_token stop{};
    // Called at the same points. May throw to abort (the plugin uses it to
    // emit keep-alives and to honour host cancellation).
    std::function<void()> heartbeat{};
    // Hard cap on the HTML produced, enforced on every append, so a small
    // document that expands enormously (reference links) is refused early.
    std::size_t maxOutputBytes = kDefaultMaxOutputBytes;
};

class RenderCancelled final : public std::exception {
  public:
    [[nodiscard]] const char *what() const noexcept override { return "render cancelled"; }
};

class RenderTooLarge final : public std::exception {
  public:
    [[nodiscard]] const char *what() const noexcept override {
        return "document too large to preview";
    }
};

// CommonMark (libcmark, safe mode) plus GitHub-style tables, ~~strikethrough~~
// and task lists, rendered as theme-agnostic HTML for QTextBrowser:
// no colours, no style or class attributes, no raw HTML, no <img>.
// Throws RenderCancelled or RenderTooLarge.
[[nodiscard]] std::string renderHtml(std::string_view markdown, const RenderControl &control = {});

// An escaped "<p><em>…</em></p>" paragraph for notes the plugin adds itself.
[[nodiscard]] std::string renderNotice(std::string_view text);

} // namespace tc4::samples::markdown
