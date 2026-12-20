#include "html_escape.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace tc4::samples::markdown;
using namespace std::string_literals;

TEST_CASE("text escaping covers markup characters and C0 controls", "[escape]") {
    CHECK(escapeText("<a href=\"x\">&</a>") == "&lt;a href=&quot;x&quot;&gt;&amp;&lt;/a&gt;");
    CHECK(escapeText("it's") == "it's");
    CHECK(escapeAttribute("it's") == "it&#39;s");
    CHECK(escapeText("a\x01" "b\x1b" "c") == "a\xEF\xBF\xBD" "b\xEF\xBF\xBD" "c");
    CHECK(escapeText("tab\tnew\nline") == "tab\tnew\nline");
    CHECK(escapeText("nul\0x"s) == "nul\xEF\xBF\xBDx");
}

TEST_CASE("isSafeHref refuses dangerous or malformed URLs", "[escape][safety]") {
    for (const std::string &url :
         {""s, "   "s, "javascript:alert(1)"s, "JaVaScRiPt:x"s, "java\tscript:x"s,
          "java\nscript:x"s, "java\x01script:x"s, "java\x7fscript:x"s, "http://a/\0"s,
          "vbscript:x"s, "data:text/html,x"s, "file:///etc/passwd"s, "foo:bar"s,
          " javascript:x"s}) {
        CAPTURE(url);
        CHECK_FALSE(isSafeHref(url));
    }
}

TEST_CASE("isSafeHref allows web, mail and relative references", "[escape][safety]") {
    for (const char *url : {"http://a", "HTTPS://a", "mailto:a@b", "ftp://a", "#frag", "docs/x.md",
                            "./x?y=1:2", "/abs", "x#a:b", "?q=a:b", "//host/path"}) {
        CAPTURE(url);
        CHECK(isSafeHref(url));
    }
}

TEST_CASE("UTF-8 validation is strict", "[escape]") {
    CHECK(isValidUtf8("plain"));
    CHECK(isValidUtf8("\xE2\x82\xAC \xF0\x9F\x98\x80"));
    CHECK_FALSE(isValidUtf8("\xFF\xFE"));
    CHECK_FALSE(isValidUtf8("\xC0\xAF"));         // overlong '/'
    CHECK_FALSE(isValidUtf8("\xED\xA0\x80"));     // lone surrogate
    CHECK_FALSE(isValidUtf8("\xF4\x90\x80\x80")); // past U+10FFFF
    CHECK_FALSE(isValidUtf8("\xE2\x82"));         // truncated
}
