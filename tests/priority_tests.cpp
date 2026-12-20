#include "markdown_priority.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using tc4::samples::markdown::Claim;
using tc4::samples::markdown::classify;

TEST_CASE("markdown extensions are preferred, case-insensitively", "[priority]") {
    for (const char *path : {"/docs/a.md", "/docs/a.MD", "/x/b.markdown", "/x/c.mdown",
                             "/x/C.Markdown", "/a.b/c.md", "relative.md"}) {
        CAPTURE(path);
        CHECK(classify(path, "") == Claim::Preferred);
    }
}

TEST_CASE("files without a markdown extension fall back to the prefix sniff", "[priority]") {
    CHECK(classify("/x/README", "# Heading\nbody") == Claim::Fallback);
    CHECK(classify("/x/.md", "# Heading") == Claim::Fallback); // a dot file has no extension
    CHECK(classify("/x/.md", "plain") == Claim::Decline);
    CHECK(classify("/x/notes.txt", "# Title") == Claim::Fallback);
    CHECK(classify("/x/README", "#H") == Claim::Decline);
    CHECK(classify("/x/README", "## H") == Claim::Decline);
    CHECK(classify("/x/README", "plain text") == Claim::Decline);
    CHECK(classify("/x/README", "") == Claim::Decline);
    CHECK(classify("/x/README", "\xEF\xBB\xBF# With BOM") == Claim::Fallback);
}

TEST_CASE("binary prefixes decline, even with a markdown extension", "[priority]") {
    const std::string png("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16);
    CHECK(classify("/x/image.png", png) == Claim::Decline);
    std::string withNul = "# Title\n";
    withNul.push_back('\0');
    CHECK(classify("/x/a.md", withNul) == Claim::Decline);
    std::string lateNul(8000, 'a');
    lateNul.push_back('\0');
    CHECK(classify("/x/a.md", lateNul) == Claim::Decline);
    CHECK(classify("", "# Title") == Claim::Decline);
}

TEST_CASE("a character cut at the 512-byte sniff boundary is not invalid UTF-8", "[priority]") {
    // "# " + 509 ASCII bytes puts a 3-byte euro sign across bytes 511..513.
    std::string prefix = "# " + std::string(509, 'x') + "\xE2\x82\xAC" + std::string(100, 'y');
    REQUIRE(prefix.size() > 512);
    CHECK(classify("/x/README", prefix) == Claim::Fallback);
}

TEST_CASE("a short file that itself ends mid-character is invalid", "[priority]") {
    const std::string whole = "# Title \xE2\x82"; // truncated euro sign, whole file < 512 bytes
    CHECK(classify("/x/README", whole) == Claim::Decline);
    CHECK(classify("/x/README", "# Bad \xFF byte") == Claim::Decline);
}
