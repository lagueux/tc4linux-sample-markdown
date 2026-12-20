#include "heartbeat.hpp"

#include <tc4/pluginsdk/wire.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace tc4::samples::markdown {

using pluginsdk::ErrorKind;
using pluginsdk::PluginError;

namespace {
[[nodiscard]] std::int64_t clampToInt64(std::uint64_t value) noexcept {
    constexpr auto kMax = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    return static_cast<std::int64_t>(std::min(value, kMax));
}
} // namespace

Heartbeat::Heartbeat(pluginsdk::HostServices &services,
                     std::chrono::milliseconds interval,
                     Clock clock)
    : services_(services), interval_(interval), clock_(std::move(clock)), last_(clock_()) {}

bool Heartbeat::due() {
    if (!services_.supportsKeepAlive()) {
        return false; // the host never asked for keep-alives: stay silent
    }
    const auto now = clock_();
    if (now - last_ < interval_) {
        return false;
    }
    last_ = now;
    return true;
}

void Heartbeat::tick() {
    services_.throwIfCancelled();
    if (due() && !services_.keepAlive()) {
        services_.throwIfCancelled();
        throw PluginError(ErrorKind::Cancelled, "host went away");
    }
}

void Heartbeat::progress(const std::string &source,
                         std::uint64_t bytesDone,
                         std::optional<std::uint64_t> totalBytes) {
    services_.throwIfCancelled();
    if (!due()) {
        return;
    }
    pluginsdk::Progress update{.source = source, .bytesTransferred = clampToInt64(bytesDone)};
    if (totalBytes && *totalBytes > 0) {
        update.totalBytes = clampToInt64(*totalBytes);
        const std::uint64_t done = std::min(bytesDone, *totalBytes);
        update.percent = static_cast<int>(done * 100U / *totalBytes);
    }
    if (!services_.report(update)) {
        services_.throwIfCancelled();
        throw PluginError(ErrorKind::Cancelled, "host went away");
    }
}

} // namespace tc4::samples::markdown
