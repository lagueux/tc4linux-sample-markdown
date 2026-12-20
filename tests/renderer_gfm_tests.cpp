#include "markdown_renderer.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using tc4::samples::markdown::renderHtml;

namespace {
bool has(const std::string &haystack, const std::string &needle) {
    return haystack.find(needle) != std::string::npos;
}
std::string body(const std::string &markdown) {
    std::string html = renderHtml(markdown);
    const std::string open = "<html><body>\n";
    const std::string close = "</body></html>";
    REQUIRE(html.starts_with(open));
    REQUIRE(html.ends_with(close));
    return html.substr(open.size(), html.size() - open.size() - close.size());
}
} // namespace

TEST_CASE("strikethrough never misnests with emphasis", "[gfm][strike]") {
    CHECK(body("*hello ~~world* foo~~") == "<p><em>hello ~~world</em> foo~~</p>\n");
}

TEST_CASE("strikethrough never crosses table cells", "[gfm][strike][table]") {
    const std::string html = body("| ~~a | b~~ |\n|---|---|\n| x | y |\n");
    CHECK(has(html, "<th>~~a</th><th>b~~</th>"));
    CHECK_FALSE(has(html, "<s>"));
}

TEST_CASE("strikethrough basics", "[gfm][strike]") {
    CHECK(body("~~a~~") == "<p><s>a</s></p>\n");
    CHECK(body("x ~~~a~~~") == "<p>x ~~~a~~~</p>\n");
    CHECK(body("~a~") == "<p>~a~</p>\n");
    CHECK(body("~~a") == "<p>~~a</p>\n");
    CHECK(body("`~~a~~`") == "<p><code>~~a~~</code></p>\n");
    CHECK(body("~~a *b* c~~") == "<p><s>a <em>b</em> c</s></p>\n");
    CHECK(body("~~ a~~") == "<p>~~ a~~</p>\n");
    CHECK(body("x ~~one~~ and ~~two~~ y") == "<p>x <s>one</s> and <s>two</s> y</p>\n");
}

TEST_CASE("table rows split on soft and hard breaks; outer pipes are optional", "[gfm][table]") {
    CHECK(body("a | b\nc | d") == "<p>a | b\nc | d</p>\n"); // no delimiter row
    const std::string hard = body("| a | b |\n|---|---|\n| c | d |  \n| e | f |\n");
    CHECK(has(hard, "<tr><td>c</td><td>d</td></tr>\n<tr><td>e</td><td>f</td></tr>"));
    CHECK(body("| a | b |\n|---|---|\n") == body("a | b\n--- | ---\n"));
    CHECK(body("| a | b |\n|---|---|\n") ==
          "<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">\n<tr><th>a</th><th>b</th></tr>\n</table>\n");
}

TEST_CASE("malformed tables stay paragraphs; short rows pad, long rows trim", "[gfm][table]") {
    CHECK(body("| a | b |\n|---|\n") == "<p>| a | b |\n|---|</p>\n");
    CHECK(has(body("intro\n| a | b |\n|---|---|\n"), "<p>intro"));
    const std::string ragged = body("| a | b |\n|---|---|\n| c |\n| d | e | f |\n");
    CHECK(has(ragged, "<tr><td>c</td><td></td></tr>"));
    CHECK(has(ragged, "<tr><td>d</td><td>e</td></tr>"));
    CHECK_FALSE(has(ragged, "f"));
}

TEST_CASE("table alignment and nested inline content", "[gfm][table]") {
    const std::string aligned = body("| a | b | c | d |\n|:--|--:|:-:|---|\n");
    CHECK(has(aligned, "<th align=\"left\">a</th><th align=\"right\">b</th>"
                       "<th align=\"center\">c</th><th>d</th>"));
    const std::string nested = body("| `a | b` | *c | d* |\n|---|---|\n");
    CHECK(has(nested, "<tr><th><code>a | b</code></th><th><em>c | d</em></th></tr>"));
}

TEST_CASE("task list markers become ballot boxes only in the right place", "[gfm][task]") {
    const std::string tasks = body("- [ ] a\n- [x] b\n- [X] c\n");
    CHECK(has(tasks, "<li>\xE2\x98\x90 a</li>"));
    CHECK(has(tasks, "<li>\xE2\x98\x91 b</li>"));
    CHECK(has(tasks, "<li>\xE2\x98\x91 c</li>"));
    for (const char *notTask : {"- *[ ] x*\n", "- > [ ] x\n", "- [y] x\n", "- [ ]x\n"}) {
        CAPTURE(notTask);
        const std::string html = body(notTask);
        CHECK_FALSE(has(html, "\xE2\x98\x90"));
        CHECK_FALSE(has(html, "\xE2\x98\x91"));
    }
    CHECK(has(body("- [ ] a\n\n- [x] b\n"), "<p>\xE2\x98\x90 a</p>"));
    CHECK(has(body("- [ ] outer\n  - [x] inner\n"), "<li>\xE2\x98\x91 inner</li>"));
}
