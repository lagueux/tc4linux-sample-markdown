#include "html_escape.hpp"
#include "markdown_priority.hpp"
#include "markdown_renderer.hpp"
#include "markdown_viewer_plugin.hpp"
#include "support/test_support.hpp"
#include "support/wire_client.hpp"

#include <tc4/pluginsdk/payloads.hpp>
#include <tc4/pluginsdk/wire.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <regex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <variant>

#include <sys/stat.h>
#include <unistd.h>

using namespace tc4::samples::markdown;
using namespace tc4::pluginsdk;
using namespace std::chrono_literals;
using namespace std::string_literals;
namespace mdt = tc4::samples::markdown::testutil;
using mdt::FakeHostServices;
using mdt::TempDir;
using tc4::pluginsdk::testutil::PipeTestClient;
using tc4::pluginsdk::testutil::Signal;

namespace {

bool has(const std::string &haystack, std::string_view needle) {
    return haystack.find(needle) != std::string::npos;
}

std::string bodyOf(std::string_view markdown) {
    const std::string html = renderHtml(markdown);
    constexpr std::string_view kOpen = "<html><body>\n";
    constexpr std::string_view kClose = "</body></html>";
    REQUIRE(html.starts_with(kOpen));
    REQUIRE(html.ends_with(kClose));
    return html.substr(kOpen.size(), html.size() - kOpen.size() - kClose.size());
}

std::string htmlOf(const ViewerContent &content) {
    const auto *html = std::get_if<ViewerContent::Html>(&content.value);
    REQUIRE(html != nullptr);
    return html->html;
}

// Decorator that waits for a render heartbeat to fire on a real
// MarkdownViewerPlugin render before signalling the host to send cancel.
class MidRenderCancelPlugin final : public ViewerPlugin {
  public:
    MidRenderCancelPlugin(Signal &inProgress, Signal &cancelSent)
        : inProgress_(inProgress), cancelSent_(cancelSent) {}

    ViewerPriority priority(const std::string &path, const QByteArray &prefix,
                            HostServices &services) override {
        return wrapped_.priority(path, prefix, services);
    }

    ViewerContent render(const std::string &path, int options, HostServices &services) override {
        // Wrap HostServices so the very first keep-alive / progress callback
        // inside MarkdownViewerPlugin::render notifies the test to cancel and
        // waits briefly until the cancel frame flips services.stopToken().
        struct ObservingServices final : HostServices {
            HostServices &inner;
            Signal &inProgress;
            Signal &cancelSent;
            std::atomic<bool> &armed;

            ObservingServices(HostServices &base, Signal &prog, Signal &sent,
                              std::atomic<bool> &arm)
                : inner(base), inProgress(prog), cancelSent(sent), armed(arm) {}

            void pauseOnce() {
                if (armed.exchange(false)) {
                    inProgress.notify();
                    static_cast<void>(cancelSent.wait(5s));
                    const auto deadline = std::chrono::steady_clock::now() + 5s;
                    while (!inner.isCancelled() && std::chrono::steady_clock::now() < deadline) {
                        std::this_thread::sleep_for(1ms);
                    }
                }
            }

            bool report(const Progress &progress) override {
                pauseOnce();
                return inner.report(progress);
            }
            bool keepAlive() override {
                pauseOnce();
                return inner.keepAlive();
            }
            [[nodiscard]] int grantedServices() const noexcept override {
                return inner.grantedServices();
            }
            [[nodiscard]] std::stop_token stopToken() const noexcept override {
                return inner.stopToken();
            }
            void log(const LogEvent &event) override { inner.log(event); }
            std::optional<std::string> request(const Prompt &prompt) override {
                return inner.request(prompt);
            }
            std::optional<std::string> secret(const SecretOperation &operation) override {
                return inner.secret(operation);
            }
        };

        ObservingServices proxy(services, inProgress_, cancelSent_, armed_);
        return wrapped_.render(path, options, proxy);
    }

  private:
    MarkdownViewerPlugin wrapped_{MarkdownViewerConfig{.heartbeatInterval = 0ms}};
    Signal &inProgress_;
    Signal &cancelSent_;
    std::atomic<bool> armed_{true};
};

} // namespace

// --- Area 1: Priority & prefix probing rules ---------------------------------

TEST_CASE("priority enforces 512-byte UTF-8 boundary, BOM, extension and 8 KiB NUL rules",
          "[adversarial][priority]") {
    // Case-insensitive extensions and non-matching path shapes.
    for (const char *preferred :
         {"/a/f.md", "/a/f.MD", "/a/f.markdown", "/a/f.MARKDOWN", "/a/f.mdown", "/a/f.MDOWN"}) {
        CAPTURE(preferred);
        CHECK(classify(preferred, "# heading") == Claim::Preferred);
    }
    for (const char *declined :
         {"/dir.md/readme", "/dir.md/notes.txt", "/a/file.md/", "/a/file.mdx", "/a/file.md.bak"}) {
        CAPTURE(declined);
        CHECK(classify(declined, "plain text") == Claim::Decline);
    }

    // BOM handling.
    CHECK(classify("/a/notes.txt", "\xEF\xBB\xBF# BOM Heading\n") == Claim::Fallback);
    CHECK(classify("/a/notes.txt", "\xEF\xBB\xBFplain text\n") == Claim::Decline);
    CHECK(classify("/a/notes.txt", "\xEF\xBB\xBF## H2\n") == Claim::Decline);

    // Exact 512-byte valid UTF-8 prefix -> Fallback.
    const std::string exactValid = "# " + std::string(507, 'a') + "\xE2\x82\xAC";
    REQUIRE(exactValid.size() == 512);
    CHECK(classify("/a/README", exactValid) == Claim::Fallback);

    // Exact 512-byte prefix ending mid-character (NOT > 512, so must NOT trim).
    const std::string exactCut2 = "# " + std::string(509, 'a') + "\xC3";
    const std::string exactCut3 = "# " + std::string(508, 'a') + "\xE2\x82";
    const std::string exactCut4 = "# " + std::string(507, 'a') + "\xF0\x9F\x98";
    REQUIRE(exactCut2.size() == 512);
    REQUIRE(exactCut3.size() == 512);
    REQUIRE(exactCut4.size() == 512);
    CHECK(classify("/a/README", exactCut2) == Claim::Decline);
    CHECK(classify("/a/README", exactCut3) == Claim::Decline);
    CHECK(classify("/a/README", exactCut4) == Claim::Decline);

    // > 512-byte prefix with 2-, 3- and 4-byte UTF-8 sequences straddling byte 512 -> Fallback.
    CHECK(classify("/a/README", "# " + std::string(509, 'a') + "\xC3\xA9" + "tail") ==
          Claim::Fallback);
    CHECK(classify("/a/README", "# " + std::string(508, 'a') + "\xE2\x82\xAC" + "tail") ==
          Claim::Fallback);
    CHECK(classify("/a/README", "# " + std::string(509, 'a') + "\xF0\x9F\x98\x80" + "tail") ==
          Claim::Fallback);
    CHECK(classify("/a/README", "# " + std::string(508, 'a') + "\xF0\x9F\x98\x80" + "tail") ==
          Claim::Fallback);
    CHECK(classify("/a/README", "# " + std::string(507, 'a') + "\xF0\x9F\x98\x80" + "tail") ==
          Claim::Fallback);

    // > 512-byte prefix with genuinely invalid UTF-8 inside the first 512 bytes -> Decline.
    for (const std::string &bad :
         {"# " + std::string(100, 'a') + "\xC0\xAF" + std::string(500, 'b'),
          "# " + std::string(100, 'a') + "\xED\xA0\x80" + std::string(500, 'b'),
          "# " + std::string(100, 'a') + "\x80" + std::string(500, 'b'),
          "# " + std::string(100, 'a') + "\xFF" + std::string(500, 'b')}) {
        REQUIRE(bad.size() > 512);
        CHECK(classify("/a/README", bad) == Claim::Decline);
    }

    // Invalid non-NUL byte strictly AFTER byte 512 does not invalidate the 512-byte UTF-8 sniff.
    const std::string badAfter512 = "# " + std::string(520, 'a') + "\xFF\xFE";
    CHECK(classify("/a/README", badAfter512) == Claim::Fallback);

    // NUL byte anywhere in an 8 KiB prefix declines even for .md/.markdown/.mdown.
    for (const std::size_t pos : {std::size_t{0}, std::size_t{511}, std::size_t{512}, std::size_t{8191}}) {
        std::string buf(8192, 'a');
        buf[0] = '#';
        buf[1] = ' ';
        buf[pos] = '\0';
        for (const char *path : {"/a/x.md", "/a/x.markdown", "/a/x.mdown", "/a/README"}) {
            CAPTURE(pos, path);
            CHECK(classify(path, buf) == Claim::Decline);
        }
    }
}

// --- Area 2: Zero hardcoded colours/styles -----------------------------------

TEST_CASE("all markdown constructs and notices emit zero hardcoded colours or styles",
          "[adversarial][theme]") {
    const std::string allConstructs =
        "# H1\n## H2\n### H3\n#### H4\n##### H5\n###### H6\n\n"
        "Paragraph with **strong**, *em*, ~~strike~~, `code`, [https](https://example.com), "
        "[rel](docs/page.md), [bad](javascript:alert(1)), and ![alt](pic.png).\n\n"
        "> Outer quote\n>> Nested quote\n\n"
        "- [ ] todo\n- [x] done\n- plain item\n\n"
        "5. ordered five\n6. ordered six\n\n"
        "```css\nbody { color: red; background: #000; }\n```\n\n"
        "    indented code block\n\n"
        "---\n\n"
        "| Left | Center | Right | Plain |\n"
        "|:-----|:------:|------:|-------|\n"
        "| **a** | *b* | ~~c~~ | [d](https://example.com) |\n\n"
        "No | Outer | Pipes\n"
        ":-- | :-: | --:\n"
        "1 | 2 | 3\n\n"
        "<style>body{color:red;background:#fff}</style>\n\n"
        "<table bgcolor=\"red\"><tr><td style=\"color:blue\">raw</td></tr></table>\n\n"
        "Inline <font color=\"red\">text</font> and <span class=\"hl\" style=\"background:#111\">hi</span>.\n";

    const std::string html = renderHtml(allConstructs);
    const std::string notice = renderNotice("Preview truncated: showing the first 4 MiB of 8 MiB.");

    // Check tags and attributes (strip <pre> literal text which intentionally holds CSS code text).
    const std::size_t preStart = html.find("<pre>");
    const std::size_t preEnd = html.find("</pre>");
    REQUIRE(preStart != std::string::npos);
    REQUIRE(preEnd != std::string::npos);
    const std::string htmlWithoutCodeBody =
        html.substr(0, preStart + 5) + html.substr(preEnd);

    const std::regex forbidden(
        R"((style\s*=|class\s*=|color\s*=|bgcolor|background|<font|<style))",
        std::regex::icase);
    CHECK_FALSE(std::regex_search(htmlWithoutCodeBody, forbidden));
    CHECK_FALSE(std::regex_search(notice, forbidden));
}

// --- Area 3: HTML sanitization, image blocking & isSafeHref hardening --------

TEST_CASE("raw HTML blocks, inline HTML tags, images and hostile hrefs are strictly sanitized",
          "[adversarial][safety]") {
    const std::string kEmpty = "<html><body>\n</body></html>";

    // Additional HTML_BLOCK elements dropped completely.
    for (const char *block : {
             "<iframe src=\"https://evil.example\"></iframe>\n",
             "<object data=\"x.swf\"></object>\n",
             "<embed src=\"x.swf\">\n",
             "<svg>\n<script>alert(1)</script>\n</svg>\n",
             "<form action=\"/steal\"><input name=\"pw\"></form>\n",
             "<table><tr><td>raw html table</td></tr></table>\n",
         }) {
        CAPTURE(block);
        CHECK(renderHtml(block) == kEmpty);
    }
    // Single-line <svg><script>...</script></svg> is parsed as inline HTML: tags dropped.
    const std::string inlineSvg = renderHtml("<svg><script>alert(1)</script></svg>\n");
    CHECK_FALSE(has(inlineSvg, "<svg"));
    CHECK_FALSE(has(inlineSvg, "<script"));

    // HTML_INLINE drops only tags and escapes inner plain text.
    CHECK(bodyOf("before <span style=\"color:red\">a & b < c</span> after") ==
          "<p>before a &amp; b &lt; c after</p>\n");
    const std::string inlineHostile =
        renderHtml("hi <script>alert(1)</script> <a href=\"javascript:alert(1)\">click</a> bye");
    CHECK_FALSE(has(inlineHostile, "<script"));
    CHECK_FALSE(has(inlineHostile, "<a "));
    CHECK_FALSE(has(inlineHostile, "javascript:"));
    CHECK(has(inlineHostile, "click"));

    // Images never emit <img> in any context; alt text is escaped.
    const std::string images = renderHtml(
        "# ![head <img src=x>](a.png)\n\n"
        "> ![quote & \"alt\"](b.png)\n\n"
        "| ![cell](c.png) | ![](d.png) |\n"
        "|---|---|\n"
        "| [![linked](e.png)](https://example.com) | ![js](javascript:alert(1)) |\n");
    CHECK_FALSE(has(images, "<img"));
    CHECK(has(images, "[head ]"));
    CHECK(has(images, "[quote &amp; &quot;alt&quot;]"));
    CHECK(has(images, "[cell]"));
    CHECK(has(images, "[image]"));
    CHECK(has(images, "<a href=\"https://example.com\">[linked]</a>"));
    CHECK(has(images, "[js]"));
    CHECK_FALSE(has(images, "javascript:"));

    // Exhaustive ASCII control characters (0x00..0x1F and 0x7F) rejected anywhere in href.
    for (unsigned int code = 0; code <= 0x1F; ++code) {
        const char ch = static_cast<char>(code);
        CAPTURE(code);
        CHECK_FALSE(isSafeHref(std::string(1, ch) + "https://example.com"));
        CHECK_FALSE(isSafeHref("https://example.com/" + std::string(1, ch) + "path"));
        CHECK_FALSE(isSafeHref("java" + std::string(1, ch) + "script:alert(1)"));
        CHECK_FALSE(isSafeHref("rel/" + std::string(1, ch)));
    }
    CHECK_FALSE(isSafeHref("https://example.com/\x7f"));
    CHECK_FALSE(isSafeHref("java\x7fscript:alert(1)"));
    CHECK_FALSE(isSafeHref("\x7frel"));

    // Hostile/empty/whitespace/obfuscated schemes in Markdown links lose their <a>.
    for (const char *badLink : {
             "[t]()",
             "[t](   )",
             "[t](<   >)",
             "[t](JAVASCRIPT:alert(1))",
             "[t](jAvAsCrIpT:alert(1))",
             "[t](&#x6a;avascript:alert(1))",
             "[t](javascript&#58;alert(1))",
             "[t](DATA:text/html;base64,PHNjcmlwdD4=)",
             "[t](FILE:///etc/passwd)",
             "[t](VbScRiPt:msgbox(1))",
             "[t](<java\tscript:alert(1)>)",
             "[t](<java\x01script:alert(1)>)",
             "[t](<java\x7fscript:alert(1)>)",
         }) {
        CAPTURE(badLink);
        const std::string rendered = renderHtml(badLink);
        CHECK_FALSE(has(rendered, "<a "));
        CHECK(has(rendered, "<p>t</p>"));
    }
    // CR inside angle-bracket link destination is not even a valid link; zero <a>.
    CHECK_FALSE(has(renderHtml("[t](<java\rscript:alert(1)>)"), "<a "));

    // Safe links preserve allowlisted schemes and escape single quotes in href attributes.
    CHECK(has(renderHtml("[m](mailto:u@example.com)"), "<a href=\"mailto:u@example.com\">m</a>"));
    CHECK(has(renderHtml("[f](ftp://files.example.com/a)"), "<a href=\"ftp://files.example.com/a\">f</a>"));
    CHECK(has(renderHtml("[q](https://example.com/it's)"),
              "<a href=\"https://example.com/it&#39;s\">q</a>"));
}

// --- Area 4: GFM extensions & non-recursive emitter edge cases ---------------

TEST_CASE("GFM tables, strikethrough and task lists handle adversarial edge cases",
          "[adversarial][gfm]") {
    // Single-column table with outer pipes.
    CHECK(bodyOf("| only |\n|---|\n| row |\n") ==
          "<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">\n"
          "<tr><th>only</th></tr>\n"
          "<tr><td>row</td></tr>\n"
          "</table>\n");

    // Alignment applies to both <th> and <td>; plain --- emits NO align attribute.
    const std::string alignedBody =
        bodyOf("L | C | R | P\n:-- | :-: | --: | ---\n1 | 2 | 3 | 4\n");
    CHECK(has(alignedBody, "<th align=\"left\">L</th><th align=\"center\">C</th>"
                           "<th align=\"right\">R</th><th>P</th>"));
    CHECK(has(alignedBody, "<td align=\"left\">1</td><td align=\"center\">2</td>"
                           "<td align=\"right\">3</td><td>4</td>"));

    // Backslash hard linebreaks split table rows cleanly too.
    const std::string backslashBreak =
        bodyOf("| a | b |\\\n|---|---|\n| 1 | 2 |\\\n| 3 | 4 |\n");
    CHECK(has(backslashBreak, "<tr><th>a</th><th>b</th></tr>\n"
                              "<tr><td>1</td><td>2</td></tr>\n"
                              "<tr><td>3</td><td>4</td></tr>"));

    // Nested inlines inside body cells and strikethrough isolation per cell.
    const std::string richCells =
        bodyOf("| h1 | h2 |\n|---|---|\n"
               "| **b** `x | y` [l](https://a) | *~~in~~* ~~*out*~~ |\n"
               "| ~~cross | cell~~ |\n"
               "| ~~left~~ | ~~right~~ |\n");
    CHECK(has(richCells,
              "<td><strong>b</strong> <code>x | y</code> <a href=\"https://a\">l</a></td>"));
    CHECK(has(richCells, "<td><em><s>in</s></em> <s><em>out</em></s></td>"));
    CHECK(has(richCells, "<td>~~cross</td><td>cell~~</td>"));
    CHECK(has(richCells, "<td><s>left</s></td><td><s>right</s></td>"));

    // Strikethrough exact ~~ rules across tilde lengths and contexts (prefix with
    // text so leading ~~~/~~~~ is not a CommonMark tilde code fence).
    CHECK(bodyOf("x ~~~~quad~~~~") == "<p>x ~~~~quad~~~~</p>\n");
    CHECK(bodyOf("x ~~a~~~") == "<p>x ~~a~~~</p>\n");
    CHECK(bodyOf("x ~~~a~~") == "<p>x ~~~a~~</p>\n");
    CHECK(bodyOf("~~**bold**~~") == "<p><s><strong>bold</strong></s></p>\n");
    CHECK(bodyOf("# ~~Title~~\n") == "<h1><s>Title</s></h1>\n");
    CHECK(bodyOf("> ~~quoted~~\n") == "<blockquote>\n<p><s>quoted</s></p>\n</blockquote>\n");
    CHECK(bodyOf("[~~old~~](https://example.com)") ==
          "<p><a href=\"https://example.com\"><s>old</s></a></p>\n");
    CHECK(has(bodyOf("- [x] ~~done~~\n"), "<li>\xE2\x98\x91 <s>done</s></li>"));

    // Task lists: never corrupt mid-paragraph, code span, plain paragraph or second paragraph.
    for (const char *nonTask : {
             "- first [x] second\n",
             "- `[x]` code span\n",
             "- `[ ]` code span\n",
             "[x] plain paragraph\n",
             "[ ] plain paragraph\n",
             "- first\n\n  [x] second paragraph\n",
         }) {
        CAPTURE(nonTask);
        const std::string rendered = bodyOf(nonTask);
        CHECK_FALSE(has(rendered, "\xE2\x98\x90"));
        CHECK_FALSE(has(rendered, "\xE2\x98\x91"));
    }
    CHECK(has(bodyOf("- [ ] *italic*\n"), "<li>\xE2\x98\x90 <em>italic</em></li>"));
    const std::string orderedTasks = bodyOf("1. [ ] one\n2. [x] two\n");
    CHECK(has(orderedTasks, "<li>\xE2\x98\x90 one</li>"));
    CHECK(has(orderedTasks, "<li>\xE2\x98\x91 two</li>"));
}

TEST_CASE("non-recursive emitter survives 5000+ nested blockquotes, lists and closed emphasis",
          "[adversarial][gfm][stress]") {
    std::string deepQuotes;
    deepQuotes.reserve(12000);
    for (int i = 0; i < 6000; ++i) {
        deepQuotes += "> ";
    }
    deepQuotes += "core";
    CHECK(has(renderHtml(deepQuotes), "core"));

    std::string deepLists;
    deepLists.reserve(12000);
    for (int i = 0; i < 6000; ++i) {
        deepLists += "- ";
    }
    deepLists += "leaf";
    CHECK(has(renderHtml(deepLists), "leaf"));

    // Genuinely closed nested emphasis exercising renderInlines' explicit stack.
    std::string nestedEm;
    constexpr int kDepth = 5000;
    nestedEm.reserve(static_cast<std::size_t>(kDepth) * 4 + 8);
    for (int i = 0; i < kDepth; ++i) {
        nestedEm += "*a ";
    }
    nestedEm += "x";
    for (int i = 0; i < kDepth; ++i) {
        nestedEm += " a*";
    }
    const std::string html = renderHtml(nestedEm);
    CHECK(has(html, "<em>"));
    CHECK(has(html, "x"));
    CHECK(has(html, "</em>"));
}

// --- Area 5: Resource caps, bomb protection, wire bound & cancellation -------

TEST_CASE("default 4 MiB source cap truncates at UTF-8 boundary and splices notice before closing body",
          "[adversarial][caps]") {
    const TempDir dir;
    constexpr std::size_t kFourMiB = std::size_t{4} << 20U;

    // Single huge line containing literal `</body>` in a code span early on and a
    // 3-byte euro character straddling the exact 4 MiB boundary (bytes kFourMiB - 1 .. +1).
    std::string huge = "literal `</body>` marker ";
    huge.append(kFourMiB - 1 - huge.size(), 'a');
    huge += "\xE2\x82\xAC";
    huge.append(1024, 'z');
    REQUIRE(huge.size() > kFourMiB);

    const std::string file = dir.write("oversize.md", huge);
    MarkdownViewerPlugin plugin;
    FakeHostServices services;
    const std::string html = htmlOf(plugin.render(file, 0, services));

    CHECK(isValidUtf8(html));
    CHECK(has(html, "literal <code>&lt;/body&gt;</code> marker"));
    const std::string expectedTail =
        "<p><em>Preview truncated: showing the first 4 MiB of 4.0 MiB.</em></p>\n</body></html>";
    CHECK(html.ends_with(expectedTail));

    // When the truncation notice itself would exceed maxOutputBytes, render fails cleanly.
    const std::string smallOver = dir.write("small-over.md", std::string(100, 'x'));
    const std::size_t baseSize = renderHtml(std::string(50, 'x')).size();
    MarkdownViewerPlugin tight(MarkdownViewerConfig{
        .maxSourceBytes = 50,
        .maxOutputBytes = baseSize + 5, // fits body, cannot fit truncation notice
    });
    CHECK_THROWS_AS(tight.render(smallOver, 0, services), PluginError);
}

TEST_CASE("reference-link bomb and wire-size guard enforce caps without OOM",
          "[adversarial][caps]") {
    // 1) Reference-link bomb under strict incremental cap trips promptly.
    const std::string bomb = mdt::referenceLinkBomb(4096, 8000);
    const auto start = std::chrono::steady_clock::now();
    CHECK_THROWS_AS(renderHtml(bomb, RenderControl{.maxOutputBytes = std::size_t{32} << 10U}),
                    RenderTooLarge);
    CHECK(std::chrono::steady_clock::now() - start < 10s);

    // 2) Reference-link bomb with a large '&'-heavy URL hits the default 16 MiB
    //    HtmlSink cap promptly without OOM ('&' is not percent-encoded by cmark
    //    and expands 5x to "&amp;" in href attributes).
    std::string url = "https://example.com/?";
    url.append(4000, '&');
    std::string bigBomb = "[r]: <" + url + ">\n\n";
    // Pad document size to 4 MiB so libcmark's expansion budget permits reaching >16 MiB.
    bigBomb.append(std::size_t{4} << 20U, 'x');
    bigBomb += "\n\n";
    for (int i = 0; i < 1200; ++i) {
        bigBomb += "[r] ";
    }
    const auto bombStart = std::chrono::steady_clock::now();
    CHECK_THROWS_AS(renderHtml(bigBomb), RenderTooLarge);
    CHECK(std::chrono::steady_clock::now() - bombStart < 30s);

    // 3) Pre-return wire-size bound enforced inside MarkdownViewerPlugin::render.
    //    Use a fenced code block so CommonMark does not unescape "\\" pairs;
    //    26 MiB of literal '\' stays 26 MiB in HTML and doubles to 52 MiB (>48 MiB) in JSON.
    const TempDir dir;
    std::string fence = "```\n";
    fence.append(std::size_t{26} << 20U, '\\');
    fence += "\n```\n";
    const std::string backslashes = dir.write("wirebound.md", fence);
    MarkdownViewerPlugin wide(MarkdownViewerConfig{
        .maxSourceBytes = std::size_t{30} << 20U,
        .maxOutputBytes = std::size_t{30} << 20U,
    });
    FakeHostServices services;
    try {
        static_cast<void>(wide.render(backslashes, 0, services));
        FAIL("expected PluginError when payload exceeds wire frame bound");
    } catch (const PluginError &error) {
        CHECK(error.kind() == ErrorKind::Failed);
        CHECK(error.detail() == "document too large to preview");
    }
}

TEST_CASE("wire handles mid-render cancellation with one final Cancelled frame and unreadable paths cleanly",
          "[adversarial][wire][cancel]") {
    const TempDir dir;
    const std::string bigFile =
        dir.write("cancel-big.md", mdt::generatedDocument(std::size_t{768} << 10U));
    const std::string fifo = dir.path("fifo.md");
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);

    Signal inProgress;
    Signal cancelSent;
    PipeTestClient client;
    client.startInProcess(PluginServerConfig{
        .id = kPluginId,
        .displayName = kDisplayName,
        .viewer = std::make_shared<MidRenderCancelPlugin>(inProgress, cancelSent),
    });
    static_cast<void>(client.sendHello(hostsvc::singleReplyKeepAlive | hostsvc::requestCancellation));

    // Mid-render cancel during an actual MarkdownViewerPlugin::render run.
    client.sendRequest(2, method::viewerRender, ViewFile{.path = bigFile});
    REQUIRE(inProgress.wait(5s));
    client.sendRequest(3, method::cancel, Cancel{.id = 2});
    cancelSent.notify();

    const auto frames = client.readAllFor(2, 10s);
    REQUIRE_FALSE(frames.empty());
    const auto finalCount = std::ranges::count_if(frames, [](const Response &r) { return r.isFinal; });
    CHECK(finalCount == 1);
    CHECK(frames.back().isFinal);
    REQUIRE(frames.back().error);
    CHECK(frames.back().error->kind == ErrorKind::Cancelled);

    // Directory path over the wire -> NotSupported.
    client.sendRequest(4, method::viewerRender, ViewFile{.path = dir.path("")});
    auto reply = client.readResponse();
    REQUIRE(reply);
    REQUIRE(reply->error);
    CHECK(reply->error->kind == ErrorKind::NotSupported);

    // FIFO path over the wire -> NotSupported, returns immediately without hanging.
    const auto fifoStart = std::chrono::steady_clock::now();
    client.sendRequest(5, method::viewerRender, ViewFile{.path = fifo});
    reply = client.readResponse();
    CHECK(std::chrono::steady_clock::now() - fifoStart < 2s);
    REQUIRE(reply);
    REQUIRE(reply->error);
    CHECK(reply->error->kind == ErrorKind::NotSupported);

    // Unreadable file over the wire -> PermissionDenied (when non-root).
    if (::geteuid() != 0) {
        const std::string locked = dir.write("locked.md", "# secret\n");
        REQUIRE(::chmod(locked.c_str(), 0) == 0);
        client.sendRequest(6, method::viewerRender, ViewFile{.path = locked});
        reply = client.readResponse();
        REQUIRE(reply);
        REQUIRE(reply->error);
        CHECK(reply->error->kind == ErrorKind::PermissionDenied);
    }

    // Server remains healthy after errors and cancellation.
    const std::string ok = dir.write("ok.md", "# Still Alive\n");
    client.sendRequest(7, method::viewerRender, ViewFile{.path = ok});
    const auto okFrames = client.readAllFor(7);
    REQUIRE_FALSE(okFrames.empty());
    REQUIRE(okFrames.back().payload);
    const auto content = decodePayload<ViewContent>(*okFrames.back().payload);
    REQUIRE(content);
    CHECK(has(content->text.value_or(""), "<h1>Still Alive</h1>"));

    CHECK(client.finish() == 0);
}
