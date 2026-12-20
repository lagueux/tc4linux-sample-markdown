#include "html_escape.hpp"
#include "markdown_renderer.hpp"
#include "support/test_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <regex>
#include <string>

using namespace tc4::samples::markdown;
using namespace std::string_literals;
using testutil::generatedDocument;
using testutil::referenceLinkBomb;

namespace {
const std::string kEmptyPage = "<html><body>\n</body></html>";
bool has(const std::string &haystack, const std::string &needle) {
    return haystack.find(needle) != std::string::npos;
}
} // namespace

TEST_CASE("raw HTML blocks are dropped entirely", "[safety][html]") {
    CHECK(renderHtml("<script>alert(1)</script>\n") == kEmptyPage);
    // CommonMark type-1 blocks end only at </script>: an unclosed one runs to EOF.
    CHECK(renderHtml("<script>\nalert(1)\n\n# After\n") == kEmptyPage);
    CHECK(renderHtml("<script>x</script>\n\n# After\n") == "<html><body>\n<h1>After</h1>\n</body></html>");
    CHECK(renderHtml("<!-- a > b -->\n\n# T\n") == "<html><body>\n<h1>T</h1>\n</body></html>");
    CHECK(renderHtml("<!-- x\n\ny\n") == kEmptyPage);
    for (const char *block : {"<style>body{color:red}</style>\n", "<textarea>\nx\n</textarea>\n",
                              "<noscript>\nevil\n</noscript>\n", "<![CDATA[x]]>\n", "<?php x ?>\n",
                              "<!DOCTYPE x>\n", "<div onclick=\"x()\">\nhi\n</div>\n"}) {
        CAPTURE(block);
        CHECK(renderHtml(block) == kEmptyPage);
    }
}

TEST_CASE("inline HTML tags are dropped, their surrounding text kept", "[safety][html]") {
    CHECK(has(renderHtml("a <b>bold</b> c"), "<p>a bold c</p>"));
    const std::string img = renderHtml("x <img src=y onerror=alert(1)> z");
    CHECK_FALSE(has(img, "onerror"));
    CHECK_FALSE(has(img, "<img"));
    const std::string anchor = renderHtml("<a id=\"overview\"></a>\n\n# Overview");
    CHECK(anchor == "<html><body>\n<h1>Overview</h1>\n</body></html>");
    CHECK(has(renderHtml("a <!-- c --> b"), "<p>a  b</p>"));
}

TEST_CASE("unsafe link destinations lose their anchor", "[safety][links]") {
    CHECK(has(renderHtml("[x](javascript:alert(1))"), "<p>x</p>"));
    CHECK(has(renderHtml("[x](&#106;avascript:alert(1))"), "<p>x</p>"));
    CHECK(has(renderHtml("[x](data:text/html,hi)"), "<p>x</p>"));
    CHECK(has(renderHtml("[x](<java\tscript:y>)"), "<p>x</p>"));
    CHECK(has(renderHtml("[x](http://a/\"onmouseover=y)"),
              "<a href=\"http://a/&quot;onmouseover=y\">x</a>"));
}

TEST_CASE("markup in the document cannot inject HTML", "[safety]") {
    const std::string html = renderHtml("evil `<script>alert(1)</script>` here");
    CHECK_FALSE(has(html, "<script>"));
    CHECK(has(html, "&lt;script&gt;"));
}

TEST_CASE("rendered pages carry no colours, styles or classes", "[safety][theme]") {
    const std::string kitchenSink =
        "# H1\n## H2\n\nText **b** *i* ~~s~~ `c` [l](https://a) ![img](x.png)\n\n> quote\n\n"
        "- [ ] task\n- [x] done\n\n1. one\n2. two\n\n```cpp\nint x;\n```\n\n---\n\n"
        "| a | b |\n|:--|--:|\n| 1 | 2 |\n\n<p style=\"color:red\">raw</p>\n\n"
        "<font color=red>f</font> <span class=\"x\" style=\"background:#000\">s</span>\n";
    const std::string html = renderHtml(kitchenSink);
    const std::regex forbidden(R"((style\s*=|class\s*=|color|bgcolor|background|<font|<style))",
                               std::regex::icase);
    CHECK_FALSE(std::regex_search(html, forbidden));
}

TEST_CASE("control characters and invalid UTF-8 never reach the page", "[safety][utf8]") {
    const std::string controls = renderHtml("a\x01" "b\x1b" "c\td");
    CHECK(has(controls, "a\xEF\xBF\xBD" "b\xEF\xBF\xBD" "c\td"));
    const std::string invalid = renderHtml("bad \xFF\xFE overlong \xC0\xAF surrogate \xED\xA0\x80 end");
    CHECK(isValidUtf8(invalid));
    CHECK(has(invalid, "\xEF\xBF\xBD"));
    CHECK(isValidUtf8(renderHtml("nul\0here"s)));
}

TEST_CASE("reference-link expansion stays bounded and still trips a small cap", "[safety][cap]") {
    // 8000 uses of a 4 KiB URL would be about 32 MiB of links. libcmark stops
    // resolving references past max(document size, 100 KB), so the page stays
    // small; the incremental cap still stops it at any lower limit.
    const std::string bomb = referenceLinkBomb(4096, 8000);
    const std::string html = renderHtml(bomb);
    CHECK(html.size() < (std::size_t{1} << 20U));
    CHECK_THROWS_AS(renderHtml(bomb, RenderControl{.maxOutputBytes = std::size_t{64} << 10U}),
                    RenderTooLarge);
}

TEST_CASE("escaping expansion is stopped by the default 16 MiB output cap", "[safety][cap]") {
    const std::string quotes = testutil::escapeExpansionDocument(std::size_t{3} << 20U);
    const auto start = std::chrono::steady_clock::now();
    CHECK_THROWS_AS(renderHtml(quotes), RenderTooLarge);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(30));
    // The same text under the cap renders.
    CHECK_NOTHROW(renderHtml(testutil::escapeExpansionDocument(std::size_t{1} << 20U)));
}

TEST_CASE("the output cap is exact", "[safety][cap]") {
    const std::string page = renderHtml("abc");
    CHECK(renderHtml("abc", RenderControl{.maxOutputBytes = page.size()}) == page);
    CHECK_THROWS_AS(renderHtml("abc", RenderControl{.maxOutputBytes = page.size() - 1}),
                    RenderTooLarge);
}

TEST_CASE("large and deeply nested documents render without recursion", "[safety][stress]") {
    const auto start = std::chrono::steady_clock::now();
    const std::string big = renderHtml(generatedDocument(std::size_t{4} << 20U));
    CHECK(has(big, "<h2>Section 0</h2>"));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(60));

    std::string quotes;
    for (int i = 0; i < 100000; ++i) {
        quotes += "> ";
    }
    quotes += "deep";
    CHECK(has(renderHtml(quotes), "deep"));

    std::string lists;
    for (int i = 0; i < 50000; ++i) {
        lists += "- ";
    }
    lists += "deep";
    CHECK(has(renderHtml(lists), "deep"));

    std::string emphasis;
    for (int i = 0; i < 20000; ++i) {
        emphasis += "*a **b ";
    }
    CHECK_NOTHROW(renderHtml(emphasis));
}

TEST_CASE("rendering honours cancellation and calls the heartbeat", "[safety][cancel]") {
    std::stop_source stopped;
    stopped.request_stop();
    CHECK_THROWS_AS(renderHtml("# x", RenderControl{.stop = stopped.get_token()}), RenderCancelled);

    std::stop_source source;
    int beats = 0;
    const RenderControl midway{.stop = source.get_token(), .heartbeat = [&] {
                                   if (++beats == 3) {
                                       source.request_stop();
                                   }
                               }};
    CHECK_THROWS_AS(renderHtml(generatedDocument(std::size_t{512} << 10U), midway), RenderCancelled);
    CHECK(beats == 3);

    int count = 0;
    const std::string doc = generatedDocument(std::size_t{1} << 20U);
    CHECK_NOTHROW(renderHtml(doc, RenderControl{.heartbeat = [&] { ++count; }}));
    CHECK(count > 16);
}
