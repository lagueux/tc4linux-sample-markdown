// PluginServer + MarkdownViewerPlugin over real pipes, in one process.
#include "markdown_viewer_plugin.hpp"
#include "support/test_support.hpp"
#include "support/wire_client.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <thread>

using namespace tc4::samples::markdown;
using namespace tc4::pluginsdk;
namespace mdt = tc4::samples::markdown::testutil;
using mdt::TempDir;
using namespace std::chrono_literals;
using tc4::pluginsdk::testutil::PipeTestClient;
using tc4::pluginsdk::testutil::Signal;

namespace {

PluginServerConfig serverConfig(std::shared_ptr<ViewerPlugin> viewer) {
    return PluginServerConfig{.id = kPluginId, .displayName = kDisplayName, .viewer = std::move(viewer)};
}

std::optional<ViewContent> contentOf(const Response &response) {
    if (response.error || !response.payload) {
        return std::nullopt;
    }
    return decodePayload<ViewContent>(*response.payload);
}

// Test-only decorator: holds render() until the host cancels.
class GatedViewer final : public ViewerPlugin {
  public:
    explicit GatedViewer(Signal &entered) : entered_(entered) {}
    ViewerPriority priority(const std::string &path, const QByteArray &prefix,
                            HostServices &services) override {
        return wrapped_.priority(path, prefix, services);
    }
    ViewerContent render(const std::string &path, int options, HostServices &services) override {
        entered_.notify();
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!services.isCancelled() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(1ms);
        }
        return wrapped_.render(path, options, services);
    }

  private:
    MarkdownViewerPlugin wrapped_;
    Signal &entered_;
};

} // namespace

TEST_CASE("PluginServer serves hello, priority, render and errors", "[wire]") {
    const TempDir dir;
    const std::string file = dir.write("wire.md", "# Wire\n\nWorks.");
    PipeTestClient client;
    client.startInProcess(serverConfig(std::make_shared<MarkdownViewerPlugin>()));

    const Hello hello = client.sendHello();
    CHECK(hello.id == kPluginId);
    CHECK(hello.displayName == kDisplayName);
    CHECK(hello.sdkVersion == kSdkVersion);

    client.sendRequest(2, method::viewerPriority, ViewFile{.path = file});
    auto reply = client.readResponse();
    REQUIRE(reply);
    REQUIRE(reply->payload);
    CHECK(decodePayload<ViewPriority>(*reply->payload)->priority == ViewerPriority::Preferred);

    client.sendRequest(3, method::viewerPriority,
                       ViewFile{.path = dir.path("README"), .prefix = QByteArray("# Title\n")});
    reply = client.readResponse();
    REQUIRE(reply);
    CHECK(decodePayload<ViewPriority>(*reply->payload)->priority == ViewerPriority::Fallback);

    client.sendRequest(4, method::viewerPriority,
                       ViewFile{.path = dir.path("data.bin"), .prefix = QByteArray("plain")});
    reply = client.readResponse();
    REQUIRE(reply);
    CHECK(decodePayload<ViewPriority>(*reply->payload)->priority == ViewerPriority::Decline);

    client.sendRequest(5, method::viewerRender, ViewFile{.path = file, .options = viewopt::quickView});
    const auto frames = client.readAllFor(5);
    REQUIRE_FALSE(frames.empty());
    const auto content = contentOf(frames.back());
    REQUIRE(content);
    CHECK(content->kind == "html");
    CHECK(content->text.value_or("").find("<h1>Wire</h1>") != std::string::npos);

    client.sendRequest(6, method::viewerRender, ViewFile{.path = dir.path("missing.md")});
    reply = client.readResponse();
    REQUIRE(reply);
    REQUIRE(reply->error);
    CHECK(reply->error->kind == ErrorKind::NotFound);

    CHECK(client.finish() == 0);
}

TEST_CASE("an over-cap page fails cleanly over the wire", "[wire][cap]") {
    const TempDir dir;
    const std::string bomb = dir.write("bomb.md", mdt::escapeExpansionDocument(std::size_t{3} << 20U));
    PipeTestClient client;
    client.startInProcess(serverConfig(std::make_shared<MarkdownViewerPlugin>()));
    static_cast<void>(client.sendHello());

    client.sendRequest(2, method::viewerRender, ViewFile{.path = bomb});
    const auto frames = client.readAllFor(2, 30s);
    REQUIRE_FALSE(frames.empty());
    REQUIRE(frames.back().error);
    CHECK(frames.back().error->kind == ErrorKind::Failed);
    CHECK(frames.back().error->detail == "document too large to preview");

    client.sendRequest(3, method::viewerPriority, ViewFile{.path = bomb});
    const auto after = client.readResponse();
    REQUIRE(after);
    CHECK_FALSE(after->error);
    CHECK(client.finish() == 0);
}

TEST_CASE("a host cancel stops viewer.render and the server keeps serving", "[wire][cancel]") {
    const TempDir dir;
    const std::string file = dir.write("cancel.md", "# Cancel\n\nBody.");
    Signal entered;
    PipeTestClient client;
    client.startInProcess(serverConfig(std::make_shared<GatedViewer>(entered)));
    static_cast<void>(client.sendHello());

    client.sendRequest(2, method::viewerRender, ViewFile{.path = file});
    REQUIRE(entered.wait());
    client.sendRequest(3, method::cancel, Cancel{.id = 2});

    const auto frames = client.readAllFor(2);
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.back().isFinal);
    REQUIRE(frames.back().error);
    CHECK(frames.back().error->kind == ErrorKind::Cancelled);

    client.sendRequest(4, method::viewerPriority, ViewFile{.path = file});
    const auto priority = client.readResponse();
    REQUIRE(priority);
    CHECK(priority->id == 4);
    CHECK_FALSE(priority->error);
    CHECK(client.finish() == 0);
}

TEST_CASE("keep-alive frames flow only when the host negotiated them", "[wire][keepalive]") {
    const TempDir dir;
    const std::string file =
        dir.write("long.md", mdt::generatedDocument(std::size_t{768} << 10U));
    const MarkdownViewerConfig eager{.heartbeatInterval = 0ms};

    const auto countNonFinal = [&](int services) {
        PipeTestClient client;
        client.startInProcess(serverConfig(std::make_shared<MarkdownViewerPlugin>(eager)));
        static_cast<void>(client.sendHello(services));
        client.sendRequest(2, method::viewerRender, ViewFile{.path = file});
        const auto frames = client.readAllFor(2, 30s);
        REQUIRE_FALSE(frames.empty());
        REQUIRE(frames.back().isFinal);
        REQUIRE(contentOf(frames.back()));
        int nonFinal = 0;
        for (const Response &frame : frames) {
            if (!frame.isFinal) {
                CHECK_FALSE(frame.error);
                ++nonFinal;
            }
        }
        CHECK(client.finish() == 0);
        return nonFinal;
    };

    CHECK(countNonFinal(hostsvc::singleReplyKeepAlive | hostsvc::requestCancellation) >= 1);
    CHECK(countNonFinal(0) == 0);
}
