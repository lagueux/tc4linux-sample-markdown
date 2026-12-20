#include "markdown_renderer.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using tc4::samples::markdown::renderHtml;

namespace {
bool has(const std::string &haystack, const std::string &needle) {
    return haystack.find(needle) != std::string::npos;
}
} // namespace

TEST_CASE("headings, paragraphs, lists and code fences convert", "[render]") {
    const std::string html = renderHtml("# Title\nSome text.\n\n- one\n- two\n\n```\nlet x = 1\n```\n");
    CHECK(html == "<html><body>\n<h1>Title</h1>\n<p>Some text.</p>\n<ul>\n<li>one</li>\n"
                  "<li>two</li>\n</ul>\n<pre>let x = 1</pre>\n</body></html>");
}

TEST_CASE("all six heading levels render", "[render]") {
    const std::string html = renderHtml("# a\n## b\n### c\n#### d\n##### e\n###### f\n");
    for (int level = 1; level <= 6; ++level) {
        const std::string tag = "h" + std::to_string(level);
        CHECK(has(html, "<" + tag + ">"));
        CHECK(has(html, "</" + tag + ">"));
    }
}

TEST_CASE("bold, italic and inline code convert inside a line", "[render]") {
    const std::string html = renderHtml("a **bold** and *italic* `code` word");
    CHECK(has(html, "<p>a <strong>bold</strong> and <em>italic</em> <code>code</code> word</p>"));
}

TEST_CASE("links become anchors, never raw [text](url) on screen", "[render]") {
    const std::string html = renderHtml("See [Overview](#overview) for more.");
    CHECK(has(html, "<a href=\"#overview\">Overview</a>"));
    CHECK_FALSE(has(html, "[Overview]("));
}

TEST_CASE("a badge (image inside a link) shows as linked alt text", "[render]") {
    const std::string html =
        renderHtml("[![Build](https://img.example/badge.svg)](https://ci.example/run)");
    CHECK(has(html, "<a href=\"https://ci.example/run\">[Build]</a>"));
    CHECK_FALSE(has(html, "<img"));
    CHECK_FALSE(has(html, "badge.svg"));
}

TEST_CASE("image alt text is plain text and images are never embedded", "[render]") {
    const std::string html = renderHtml("![*a* `b`](x.png) and ![](y.png)");
    CHECK(has(html, "[a b]"));
    CHECK(has(html, "[image]"));
    CHECK_FALSE(has(html, "<img"));
    CHECK_FALSE(has(html, "<em>a</em>"));
}

TEST_CASE("anchors stay balanced when unsafe links lose theirs", "[render]") {
    const std::string html =
        renderHtml("[ok](https://a) [bad](javascript:x) [*nested*](#n) [img ![i](p)](vbscript:y)");
    std::size_t opens = 0;
    std::size_t closes = 0;
    for (std::size_t at = html.find("<a "); at != std::string::npos; at = html.find("<a ", at + 1)) {
        ++opens;
    }
    for (std::size_t at = html.find("</a>"); at != std::string::npos; at = html.find("</a>", at + 1)) {
        ++closes;
    }
    CHECK(opens == 2);
    CHECK(closes == 2);
}

TEST_CASE("list items carry exactly one bullet source, the <li> itself", "[render]") {
    const std::string html = renderHtml("- [Overview](#overview)\n- [Team](#team)");
    CHECK(has(html, "<li><a href=\"#overview\">Overview</a></li>"));
    CHECK_FALSE(has(html, "<ul>\n<ul>"));
    CHECK_FALSE(has(html, "\xE2\x80\xA2")); // no literal bullet
    CHECK_FALSE(has(html, "<li><p>"));
}

TEST_CASE("ordered lists keep their start number and nesting", "[render]") {
    const std::string html = renderHtml("3. three\n4. four\n   - nested\n");
    CHECK(has(html, "<ol start=\"3\">"));
    CHECK(has(html, "<li>four\n<ul>\n<li>nested</li>\n</ul>\n</li>"));
    CHECK(has(renderHtml("1. one\n"), "<ol>\n<li>one</li>"));
}

TEST_CASE("loose list items keep their paragraphs", "[render]") {
    CHECK(has(renderHtml("- a\n\n- b\n"), "<li><p>a</p>\n</li>"));
}

TEST_CASE("blockquotes, thematic breaks and hard breaks render as elements", "[render]") {
    const std::string html = renderHtml("> quoted wisdom\n\n---\n\nline one  \nline two");
    CHECK(has(html, "<blockquote>\n<p>quoted wisdom</p>\n</blockquote>"));
    CHECK(has(html, "<hr>"));
    CHECK_FALSE(has(html, "---"));
    CHECK(has(html, "line one<br>\nline two"));
}

TEST_CASE("fenced code keeps its tags, rendered escaped", "[render]") {
    const std::string html = renderHtml("```html\n<div class=\"x\">\n```");
    CHECK(has(html, "<pre>&lt;div class=&quot;x&quot;&gt;</pre>"));
    CHECK_FALSE(has(html, "<div class="));
    CHECK_FALSE(has(html, "language-"));
}

TEST_CASE("an empty document is an empty page", "[render]") {
    CHECK(renderHtml("") == "<html><body>\n</body></html>");
}
