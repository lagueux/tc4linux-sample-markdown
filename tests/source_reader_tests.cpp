#include "html_escape.hpp"
#include "source_reader.hpp"
#include "support/test_support.hpp"

#include <tc4/pluginsdk/wire.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <stdexcept>

#include <sys/stat.h>
#include <unistd.h>

using namespace tc4::samples::markdown;
using tc4::pluginsdk::ErrorKind;
using tc4::pluginsdk::PluginError;
using testutil::TempDir;

namespace {
ErrorKind kindOf(const std::string &path, std::size_t max = 1024) {
    try {
        static_cast<void>(readSource(path, max));
    } catch (const PluginError &error) {
        return error.kind();
    }
    FAIL("readSource did not throw");
    return ErrorKind::Failed;
}
} // namespace

TEST_CASE("unreadable paths map to SDK error kinds", "[reader]") {
    const TempDir dir;
    CHECK(kindOf(dir.path("missing.md")) == ErrorKind::NotFound);
    CHECK(kindOf(dir.path("missing/below.md")) == ErrorKind::NotFound);
    CHECK(kindOf(dir.path("")) == ErrorKind::NotSupported); // the directory itself
    CHECK(kindOf("/dev/null") == ErrorKind::NotSupported);

    const std::string fifo = dir.path("pipe.md");
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);
    const auto start = std::chrono::steady_clock::now();
    CHECK(kindOf(fifo) == ErrorKind::NotSupported); // and it must not block
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));

    if (::geteuid() != 0) {
        const std::string locked = dir.write("locked.md", "# x");
        REQUIRE(::chmod(locked.c_str(), 0) == 0);
        CHECK(kindOf(locked) == ErrorKind::PermissionDenied);
    }
}

TEST_CASE("reading stops one byte past the cap to detect truncation", "[reader]") {
    const TempDir dir;
    const SourceText exact = readSource(dir.write("exact.md", std::string(10, 'a')), 10);
    CHECK_FALSE(exact.truncated);
    CHECK(exact.bytes.size() == 10);
    const SourceText over = readSource(dir.write("over.md", std::string(11, 'a')), 10);
    CHECK(over.truncated);
    CHECK(over.bytes.size() == 10);
    CHECK(over.statSize == 11);
}

TEST_CASE("truncation cuts at the last newline or a UTF-8 boundary", "[reader]") {
    const TempDir dir;
    const SourceText lines = readSource(dir.write("lines.md", "line1\nline2\nline3\n"), 14);
    CHECK(lines.truncated);
    CHECK(lines.bytes == "line1\nline2\n");

    // One long line with a 3-byte character across the cap.
    const SourceText utf8 = readSource(dir.write("euro.md", "aaaa\xE2\x82\xAC" "bbbb"), 5);
    CHECK(utf8.truncated);
    CHECK(utf8.bytes == "aaaa");
    CHECK(isValidUtf8(utf8.bytes));
    CHECK(safeCutPoint("abc") == 3);
    CHECK(safeCutPoint("ab\xE2\x82") == 2);
    CHECK(safeCutPoint("ab\xE2\x82\xAC") == 5);
}

TEST_CASE("files with no known size read fully and report no total", "[reader]") {
    std::optional<std::uint64_t> lastTotal = 42;
    int calls = 0;
    const SourceText status =
        readSource("/proc/self/status", std::size_t{1} << 20U,
                   [&](std::uint64_t, std::optional<std::uint64_t> total) {
                       ++calls;
                       lastTotal = total;
                   });
    CHECK_FALSE(status.truncated);
    CHECK(status.statSize == 0);
    CHECK_FALSE(status.bytes.empty());
    CHECK(calls >= 1);
    CHECK_FALSE(lastTotal.has_value());
}

TEST_CASE("symlinks to regular files are followed; progress may abort", "[reader]") {
    const TempDir dir;
    const std::string target = dir.write("target.md", std::string(std::size_t{600} << 10U, 'x'));
    std::filesystem::create_symlink(target, dir.path("link.md"));
    std::uint64_t seen = 0;
    const SourceText linked = readSource(dir.path("link.md"), std::size_t{1} << 20U,
                                         [&](std::uint64_t done, std::optional<std::uint64_t> total) {
                                             seen = done;
                                             CHECK(total == std::optional<std::uint64_t>{600U << 10U});
                                         });
    CHECK(linked.bytes.size() == (std::size_t{600} << 10U));
    CHECK(seen == (600U << 10U));

    CHECK_THROWS_AS(readSource(target, std::size_t{1} << 20U,
                               [](std::uint64_t, std::optional<std::uint64_t>) {
                                   throw std::runtime_error("cancelled");
                               }),
                    std::runtime_error);
}

TEST_CASE("byte counts format for people", "[reader]") {
    CHECK(formatBytes(512) == "512 bytes");
    CHECK(formatBytes(1024) == "1 KiB");
    CHECK(formatBytes(std::uint64_t{4} << 20U) == "4 MiB");
    CHECK(formatBytes(3000) == "2.9 KiB");
}
