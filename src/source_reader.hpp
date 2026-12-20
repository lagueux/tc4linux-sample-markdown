#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace tc4::samples::markdown {

struct SourceText {
    std::string bytes;         // at most maxBytes, cut on a line or UTF-8 boundary
    std::uint64_t statSize = 0; // st_size; 0 when the file system does not know
    bool truncated = false;
};

// Called after every chunk; may throw to abort (cancellation).
using ReadProgress =
    std::function<void(std::uint64_t bytesDone, std::optional<std::uint64_t> totalBytes)>;

inline constexpr std::size_t kReadChunkBytes = std::size_t{256} << 10U;

// Reads a regular file, at most maxBytes of it. Opens non-blocking so a FIFO
// cannot hang the call, and refuses anything that is not a regular file.
// Throws PluginError: NotFound, PermissionDenied, NotSupported, Failed.
[[nodiscard]] SourceText
readSource(const std::string &path, std::size_t maxBytes, const ReadProgress &progress = {});

// Where to cut `bytes` (already at most the cap) so the kept part ends at the
// last newline, or, on one huge line, never inside a UTF-8 character.
[[nodiscard]] std::size_t safeCutPoint(std::string_view bytes) noexcept;

// "4 MiB", "1 KiB", "512 bytes", "9.3 MiB".
[[nodiscard]] std::string formatBytes(std::uint64_t bytes);

} // namespace tc4::samples::markdown
