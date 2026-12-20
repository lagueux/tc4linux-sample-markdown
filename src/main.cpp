// The Markdown viewer plugin process. stdout carries SDK 2 wire frames only;
// anything diagnostic goes to stderr through HostServices::log.
#include "markdown_viewer_plugin.hpp"

#include <tc4/pluginsdk/plugin_server.hpp>

#include <memory>

int main() {
    using namespace tc4::samples::markdown;
    tc4::pluginsdk::PluginServer server(tc4::pluginsdk::PluginServerConfig{
        .id = kPluginId,
        .displayName = kDisplayName,
        .viewer = std::make_shared<MarkdownViewerPlugin>(),
    });
    return server.run();
}
