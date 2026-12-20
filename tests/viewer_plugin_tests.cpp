#include "markdown_viewer_plugin.hpp"
#include "support/test_support.hpp"

#include <tc4/pluginsdk/payloads.hpp>
#include <tc4/pluginsdk/wire.hpp>

#include <catch2/catch_test_macros.hpp>

#include <climits>
#include <thread>
#include <variant>

using namespace tc4::samples::markdown;
using tc4::pluginsdk::encode;
using tc4::pluginsdk::ErrorKind;
using tc4::pluginsdk::kMaxFrameLength;
using tc4::pluginsdk::PluginError;
using tc4::pluginsdk::Response;
using tc4::pluginsdk::ViewerContent;
using tc4::pluginsdk::ViewerPriority;
using tc4::pluginsdk::viewopt::quickView;
using testutil::FakeHostServices;
using testutil::TempDir;

namespace {
std::string htmlOf(const ViewerContent &content) {
    const auto *html = std::get_if<ViewerContent::Html>(&content.value);
    REQUIRE(html != nullptr);
    return html->html;
}
ErrorKind renderErrorKind(MarkdownViewerPlugin &plugin, const std::string &path,
                          std::string *detail = nullptr) {
    FakeHostServices services;
    try {
        static_cast<void>(plugin.render(path, 0, services));
    } catch (const PluginError &error) {
        if (detail != nullptr) {
            *detail = error.detail();
        }
        return error.kind();
    }
    FAIL("render did not throw");
    return ErrorKind::Failed;
}
} // namespace

TEST_CASE("priority maps the pure rule onto SDK priorities", "[plugin]") {
    MarkdownViewerPlugin plugin;
    FakeHostServices services;
    CHECK(plugin.priority("/x/a.md", QByteArray(), services) == ViewerPriority::Preferred);
    CHECK(plugin.priority("/x/README", QByteArray("# Hi\n"), services) == ViewerPriority::Fallback);
    CHECK(plugin.priority("/x/a.bin", QByteArray("\x7f" "ELF", 4), services) ==
          ViewerPriority::Decline);
    services.stop.request_stop();
    CHECK_THROWS_AS(plugin.priority("/x/a.md", QByteArray(), services), PluginError);
}

TEST_CASE("Lister and Quick View get the same HTML page", "[plugin]") {
    const TempDir dir;
    const std::string file = dir.write("sample.md", "# Hello\n\nSome **bold** text.");
    MarkdownViewerPlugin plugin;
    FakeHostServices services;
    const std::string lister = htmlOf(plugin.render(file, 0, services));
    const std::string quick = htmlOf(plugin.render(file, quickView, services));
    CHECK(lister == quick);
    CHECK(lister.find("<h1>Hello</h1>") != std::string::npos);
    CHECK(lister.find("<strong>bold</strong>") != std::string::npos);
}

TEST_CASE("oversized files render their head plus a notice from the config", "[plugin]") {
    const TempDir dir;
    std::string doc;
    while (doc.size() < 3000) {
        doc += "a line of text\n";
    }
    doc.resize(3000);
    const std::string file = dir.write("big.md", doc);
    MarkdownViewerPlugin plugin(MarkdownViewerConfig{.maxSourceBytes = 1024});
    FakeHostServices services;
    const std::string html = htmlOf(plugin.render(file, 0, services));
    CHECK(html.ends_with("<p><em>Preview truncated: showing the first 1 KiB of 2.9 KiB.</em></p>\n"
                         "</body></html>"));
}

TEST_CASE("render failures carry the right error kinds", "[plugin]") {
    const TempDir dir;
    MarkdownViewerPlugin plugin;
    CHECK(renderErrorKind(plugin, dir.path("missing.md")) == ErrorKind::NotFound);
    CHECK(renderErrorKind(plugin, dir.path("")) == ErrorKind::NotSupported);

    const std::string bomb = dir.write("bomb.md", testutil::escapeExpansionDocument(std::size_t{3} << 20U));
    std::string detail;
    CHECK(renderErrorKind(plugin, bomb, &detail) == ErrorKind::Failed);
    CHECK(detail == "document too large to preview");

    FakeHostServices cancelled;
    cancelled.stop.request_stop();
    CHECK_THROWS_AS(plugin.render(dir.write("x.md", "# x"), 0, cancelled), PluginError);
}

TEST_CASE("the wire-size guard matches the SDK frame limit", "[plugin][cap]") {
    CHECK(fitsWireFrame(ViewerContent::html("<p>small</p>")));
    // Backslashes double under JSON escaping: 25 MiB becomes a 50 MiB payload.
    CHECK_FALSE(fitsWireFrame(ViewerContent::html(std::string(std::size_t{25} << 20U, '\\'))));

    // The envelope around a base64 payload stays well inside the 256-byte margin.
    for (const qsizetype n : {qsizetype{3000}, qsizetype{3001}, qsizetype{3002}}) {
        const QByteArray payload(n, 'x');
        const auto framed = static_cast<std::size_t>(
            encode(Response{.id = INT_MAX, .payload = payload, .error = std::nullopt, .isFinal = true}).size());
        const auto base64 = static_cast<std::size_t>((n + 2) / 3 * 4);
        CHECK(framed - base64 < 256);
    }
    CHECK(kMaxFrameLength == (std::size_t{64} << 20U));
}

TEST_CASE("one plugin instance serves concurrent renders", "[plugin][threads]") {
    const TempDir dir;
    const std::string file = dir.write("shared.md", testutil::generatedDocument(std::size_t{256} << 10U));
    MarkdownViewerPlugin plugin(MarkdownViewerConfig{.heartbeatInterval = std::chrono::milliseconds{0}});
    std::string first;
    std::string second;
    std::thread a([&] {
        FakeHostServices services(tc4::pluginsdk::hostsvc::singleReplyKeepAlive);
        // No Catch2 assertions off the main thread.
        first = std::get<ViewerContent::Html>(plugin.render(file, 0, services).value).html;
    });
    std::thread b([&] {
        FakeHostServices services(tc4::pluginsdk::hostsvc::singleReplyKeepAlive);
        second = std::get<ViewerContent::Html>(plugin.render(file, quickView, services).value).html;
    });
    a.join();
    b.join();
    CHECK_FALSE(first.empty());
    CHECK(first == second);
}
