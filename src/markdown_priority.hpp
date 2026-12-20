#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace tc4::samples::markdown {

// How much this plugin wants a file. Mirrors the SDK's ViewerPriority without
// depending on it, so the rule stays pure and testable.
enum class Claim : std::uint8_t { Decline, Fallback, Preferred };

// How many leading bytes the "starts like Markdown" sniff looks at.
inline constexpr std::size_t kSniffBytes = 512;

// The published priority rules (tc4mac-sample-markdown), with two Linux
// refinements:
//   - a NUL byte anywhere in the prefix declines, even for .md: it is binary;
//   - a multibyte character cut off at byte 512 no longer spoils the sniff.
// .md / .markdown / .mdown -> Preferred; text that starts with "# " -> Fallback;
// everything else -> Decline. Never Force.
[[nodiscard]] Claim classify(std::string_view filePath, std::string_view prefix) noexcept;

} // namespace tc4::samples::markdown
