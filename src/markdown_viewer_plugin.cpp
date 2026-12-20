#include "markdown_viewer_plugin.hpp"

#include "heartbeat.hpp"
#include "markdown_priority.hpp"
#include "source_reader.hpp"

#include <tc4/pluginsdk/payloads.hpp>
#include <tc4/pluginsdk/wire.hpp>

#include <QJsonDocument>

#include <string_view>
#include <utility>

namespace tc4::samples::markdown {

using pluginsdk::ErrorKind;
using pluginsdk::PluginError;
using pluginsdk::ViewerContent;
using pluginsdk::ViewerPriority;

namespace {
constexpr const char *kTooLarge = "document too large to preview";

// Room for the response envelope around the base64 payload.
constexpr std::size_t kEnvelopeBytes = 256;
constexpr std::size_t kMaxPayloadBytes = (pluginsdk::kMaxFrameLength - kEnvelopeBytes) / 4 * 3;
} // namespace

bool fitsWireFrame(const ViewerContent &content) {
    const QByteArray payload =
        QJsonDocument(content.toWire().toJson()).toJson(QJsonDocument::Compact);
    return static_cast<std::size_t>(payload.size()) <= kMaxPayloadBytes;
}

MarkdownViewerPlugin::MarkdownViewerPlugin(MarkdownViewerConfig config)
    : config_(std::move(config)) {}

ViewerPriority MarkdownViewerPlugin::priority(const std::string &filePath,
                                              const QByteArray &prefix,
                                              pluginsdk::HostServices &services) {
    services.throwIfCancelled();
    const std::string_view head{prefix.constData(), static_cast<std::size_t>(prefix.size())};
    switch (classify(filePath, head)) {
    case Claim::Preferred:
        return ViewerPriority::Preferred;
    case Claim::Fallback:
        return ViewerPriority::Fallback;
    case Claim::Decline:
        break;
    }
    return ViewerPriority::Decline;
}

ViewerContent MarkdownViewerPlugin::render(const std::string &filePath,
                                           int /*options*/,
                                           pluginsdk::HostServices &services) {
    // Quick View gets the same page as Lister: conversion is cheap, and a
    // half-window preview deserves real formatting.
    services.throwIfCancelled();
    Heartbeat heartbeat(services, config_.heartbeatInterval);

    const SourceText source = readSource(
        filePath, config_.maxSourceBytes,
        [&](std::uint64_t done, std::optional<std::uint64_t> total) {
            heartbeat.progress(filePath, done, total);
        });

    std::string html;
    try {
        html = renderHtml(source.bytes,
                          RenderControl{.stop = services.stopToken(),
                                        .heartbeat = [&] { heartbeat.tick(); },
                                        .maxOutputBytes = config_.maxOutputBytes});
        if (source.truncated) {
            const std::string notice = renderNotice(
                "Preview truncated: showing the first " + formatBytes(config_.maxSourceBytes) +
                (source.statSize > 0 ? " of " + formatBytes(source.statSize) + "."
                                     : " of a larger file."));
            if (notice.size() > config_.maxOutputBytes - std::min(html.size(), config_.maxOutputBytes)) {
                throw RenderTooLarge{};
            }
            const std::size_t body = html.rfind("</body>");
            html.insert(body == std::string::npos ? html.size() : body, notice);
        }
    } catch (const RenderCancelled &) {
        throw PluginError(ErrorKind::Cancelled, {});
    } catch (const RenderTooLarge &) {
        throw PluginError(ErrorKind::Failed, kTooLarge);
    }

    ViewerContent content = ViewerContent::html(std::move(html));
    if (!fitsWireFrame(content)) {
        throw PluginError(ErrorKind::Failed, kTooLarge);
    }
    services.throwIfCancelled();
    return content;
}

} // namespace tc4::samples::markdown
