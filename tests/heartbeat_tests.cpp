#include "heartbeat.hpp"
#include "support/test_support.hpp"

#include <tc4/pluginsdk/wire.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace tc4::samples::markdown;
using namespace std::chrono_literals;
using tc4::pluginsdk::ErrorKind;
using tc4::pluginsdk::PluginError;
using tc4::pluginsdk::hostsvc::requestCancellation;
using tc4::pluginsdk::hostsvc::singleReplyKeepAlive;
using testutil::FakeHostServices;

namespace {
struct FakeClock {
    std::chrono::steady_clock::time_point now{};
    Heartbeat::Clock fn() {
        return [this] { return now; };
    }
};
} // namespace

TEST_CASE("no frames are sent when the host did not negotiate keep-alives", "[heartbeat]") {
    FakeHostServices services(0);
    FakeClock clock;
    Heartbeat heartbeat(services, 0ms, clock.fn());
    heartbeat.tick();
    heartbeat.progress("f", 1, 2);
    CHECK(services.keepAlives == 0);
    CHECK(services.reports == 0);
}

TEST_CASE("keep-alives are rate limited", "[heartbeat]") {
    FakeHostServices services(singleReplyKeepAlive | requestCancellation);
    FakeClock clock;
    Heartbeat heartbeat(services, 2000ms, clock.fn());
    heartbeat.tick();
    CHECK(services.keepAlives == 0);
    clock.now += 2500ms;
    heartbeat.tick();
    heartbeat.tick();
    CHECK(services.keepAlives == 1);
    clock.now += 2000ms;
    heartbeat.progress("file.md", 50, 200);
    CHECK(services.reports == 1);
    REQUIRE(services.lastProgress);
    CHECK(services.lastProgress->source == "file.md");
    CHECK(services.lastProgress->bytesTransferred == 50);
    CHECK(services.lastProgress->totalBytes == 200);
    CHECK(services.lastProgress->percent == 25);
}

TEST_CASE("progress without a known total carries no percentage", "[heartbeat]") {
    FakeHostServices services(singleReplyKeepAlive);
    FakeClock clock;
    Heartbeat heartbeat(services, 0ms, clock.fn());
    heartbeat.progress("f", 10, std::nullopt);
    heartbeat.progress("f", 10, 0);
    REQUIRE(services.lastProgress);
    CHECK_FALSE(services.lastProgress->totalBytes);
    CHECK_FALSE(services.lastProgress->percent);
}

TEST_CASE("cancellation and a lost host both stop the request", "[heartbeat]") {
    FakeHostServices cancelled(singleReplyKeepAlive);
    cancelled.stop.request_stop();
    Heartbeat a(cancelled, 0ms);
    CHECK_THROWS_AS(a.tick(), PluginError);

    FakeHostServices gone(singleReplyKeepAlive);
    gone.keepAliveResult = false;
    Heartbeat b(gone, 0ms);
    try {
        b.tick();
        FAIL("expected PluginError");
    } catch (const PluginError &error) {
        CHECK(error.kind() == ErrorKind::Cancelled);
    }
}
