// The built bundle's executable, spawned and driven over its stdin/stdout.
#include "markdown_viewer_plugin.hpp"
#include "support/test_support.hpp"
#include "support/wire_client.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>

using namespace tc4::samples::markdown;
using namespace tc4::pluginsdk;
namespace mdt = tc4::samples::markdown::testutil;
using mdt::TempDir;
using namespace std::chrono_literals;
using tc4::pluginsdk::testutil::PipeTestClient;

TEST_CASE("the bundled Markdown executable speaks the wire", "[process]") {
    const TempDir dir;
    const std::string small = dir.write("doc.md", "# Spawned\n\n- [x] works\n");
    const std::string large = dir.write("large.md", mdt::generatedDocument(std::size_t{3} << 20U));

    PipeTestClient client;
    client.launchProcess(std::string(MARKDOWN_BUNDLE_DIR) + "/Contents/Linux/Markdown");
    const Hello hello = client.sendHello();
    CHECK(hello.id == kPluginId);

    client.sendRequest(2, method::viewerPriority, ViewFile{.path = small});
    auto reply = client.readResponse();
    REQUIRE(reply);
    REQUIRE(reply->payload);
    CHECK(decodePayload<ViewPriority>(*reply->payload)->priority == ViewerPriority::Preferred);

    client.sendRequest(3, method::viewerRender, ViewFile{.path = small});
    auto frames = client.readAllFor(3);
    REQUIRE_FALSE(frames.empty());
    REQUIRE(frames.back().payload);
    const auto content = decodePayload<ViewContent>(*frames.back().payload);
    REQUIRE(content);
    CHECK(content->text.value_or("").find("<h1>Spawned</h1>") != std::string::npos);

    client.sendRequest(4, method::viewerRender, ViewFile{.path = dir.path("missing.md")});
    reply = client.readResponse();
    REQUIRE(reply);
    REQUIRE(reply->error);
    CHECK(reply->error->kind == ErrorKind::NotFound);

    client.sendRequest(5, method::viewerRender, ViewFile{.path = large});
    frames = client.readAllFor(5, 60s);
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.back().isFinal);
    CHECK_FALSE(frames.back().error);

    // Closing stdin ends the plugin cleanly; nothing else was ever on stdout,
    // since every byte read so far decoded as a frame.
    const auto start = std::chrono::steady_clock::now();
    CHECK(client.finish() == 0);
    CHECK(std::chrono::steady_clock::now() - start < 5s);
}
