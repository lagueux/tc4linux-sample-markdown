#pragma once

#include <tc4/pluginsdk/host_services.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace tc4::samples::markdown {

// Rate-limited plugin activity for one viewer.render call: honours host
// cancellation on every call and, only when the host negotiated keep-alives,
// sends at most one frame per interval. Create one per request (stack-local);
// it is not shared between threads.
class Heartbeat {
  public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    Heartbeat(pluginsdk::HostServices &services,
              std::chrono::milliseconds interval,
              Clock clock = [] { return std::chrono::steady_clock::now(); });

    // Throws PluginError(Cancelled) once the host cancelled or went away.
    void tick();
    // Like tick(), but a due frame carries read progress.
    void progress(const std::string &source,
                  std::uint64_t bytesDone,
                  std::optional<std::uint64_t> totalBytes);

  private:
    [[nodiscard]] bool due();

    pluginsdk::HostServices &services_;
    std::chrono::milliseconds interval_;
    Clock clock_;
    std::chrono::steady_clock::time_point last_;
};

} // namespace tc4::samples::markdown
