#pragma once

#include "markdown_renderer.hpp"

#include <tc4/pluginsdk/viewer_plugin.hpp>

#include <chrono>
#include <cstddef>

namespace tc4::samples::markdown {

inline constexpr const char *kPluginId = "com.tc4linux.sample.markdown";
inline constexpr const char *kDisplayName = "Markdown viewer (sample)";

struct MarkdownViewerConfig {
    // Larger files show their first maxSourceBytes plus a notice.
    std::size_t maxSourceBytes = std::size_t{4} << 20U;
    // Rendered HTML beyond this is refused as "document too large to preview".
    std::size_t maxOutputBytes = kDefaultMaxOutputBytes;
    // Minimum gap between explicit keep-alive frames on a negotiated host.
    std::chrono::milliseconds heartbeatInterval{2000};
};

// True when `content` still fits one wire frame once PluginServer encodes it
// (JSON, then base64 inside the response envelope).
[[nodiscard]] bool fitsWireFrame(const pluginsdk::ViewerContent &content);

// The viewer: says how much it wants a file and converts the ones it takes to
// HTML. It never draws; Lister and Quick View render (and theme) the page.
// Holds only its configuration, so concurrent requests are safe.
class MarkdownViewerPlugin final : public pluginsdk::ViewerPlugin {
  public:
    explicit MarkdownViewerPlugin(MarkdownViewerConfig config = {});

    pluginsdk::ViewerPriority priority(const std::string &filePath,
                                       const QByteArray &prefix,
                                       pluginsdk::HostServices &services) override;

    pluginsdk::ViewerContent
    render(const std::string &filePath, int options, pluginsdk::HostServices &services) override;

  private:
    const MarkdownViewerConfig config_;
};

} // namespace tc4::samples::markdown
