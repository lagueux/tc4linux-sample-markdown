// Feeds rendered pages to QTextDocument, the engine behind QTextBrowser, and
// checks that nothing in them fixes a colour: tc4linux's palette stylesheet
// must decide every foreground and background.
#include "markdown_renderer.hpp"

#include <catch2/catch_test_macros.hpp>

#include <QGuiApplication>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextList>
#include <QTextTable>
#include <QtGlobal>

#include <string>

namespace {

QGuiApplication &app() {
    static int argc = 1;
    static char name[] = "markdown_qtgui_tests";
    static char *argv[] = {name, nullptr};
    static QGuiApplication instance(argc, argv);
    return instance;
}

void load(QTextDocument &document, const std::string &markdown) {
    static_cast<void>(app());
    document.setHtml(QString::fromStdString(tc4::samples::markdown::renderHtml(markdown)));
}

const char *kKitchenSink =
    "# Title\n\nText **bold** *italic* ~~gone~~ `code` [link](https://example.com)\n\n"
    "> quoted\n\n- [ ] open\n- [x] done\n\n3. three\n4. four\n\n```\npre\n```\n\n---\n\n"
    "| a | b |\n|:--|--:|\n| 1 | 2 |\n";

} // namespace

TEST_CASE("no fragment carries its own foreground or background", "[qtgui]") {
    QTextDocument document;
    load(document, kKitchenSink);
    int fragments = 0;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        CHECK_FALSE(block.blockFormat().hasProperty(QTextFormat::BackgroundBrush));
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat format = it.fragment().charFormat();
            ++fragments;
            CAPTURE(it.fragment().text().toStdString());
            CHECK_FALSE(format.hasProperty(QTextFormat::BackgroundBrush));
            if (!format.isAnchor()) { // Qt itself paints links with the palette's link colour
                CHECK_FALSE(format.hasProperty(QTextFormat::ForegroundBrush));
            }
        }
    }
    CHECK(fragments > 10);
}

TEST_CASE("tables, strikethrough, task boxes and list numbers survive import", "[qtgui]") {
    QTextDocument document;
    load(document, kKitchenSink);

    int tables = 0;
    for (QTextFrame *frame : document.rootFrame()->childFrames()) {
        if (auto *table = qobject_cast<QTextTable *>(frame)) {
            ++tables;
            CHECK(table->rows() == 2);
            CHECK(table->columns() == 2);
        }
    }
    CHECK(tables == 1);

    bool struck = false;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            if (it.fragment().text() == QStringLiteral("gone")) {
                struck = it.fragment().charFormat().fontStrikeOut();
            }
        }
    }
    CHECK(struck);

    const QString text = document.toPlainText();
    CHECK(text.contains(QChar(0x2610)));
    CHECK(text.contains(QChar(0x2611)));

    bool sawStart = false;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        if (QTextList *list = block.textList(); list != nullptr && block.text() == QStringLiteral("three")) {
            sawStart = true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0) // QTextListFormat::start() is Qt 6.6+
            CHECK(list->format().start() == 3);
#endif
        }
    }
    CHECK(sawStart);
}

TEST_CASE("hostile HTML and GFM table strikethrough stay theme-agnostic in QTextDocument",
          "[qtgui][adversarial]") {
    const std::string doc =
        "# Heading\n\n"
        "<style>body{color:#fff;background:#000}</style>\n\n"
        "Inline <font color=\"red\">red</font> <span style=\"background:yellow\">span</span> "
        "![alt](https://evil.example/img.png)\n\n"
        "| Left | Center | Right | Plain |\n"
        "|:-----|:------:|------:|-------|\n"
        "| ~~struck~~ | *em* | [ok](https://example.com) | [no](javascript:alert(1)) |\n";
    QTextDocument document;
    load(document, doc);

    bool sawStruck = false;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        CHECK_FALSE(block.blockFormat().hasProperty(QTextFormat::BackgroundBrush));
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat format = it.fragment().charFormat();
            CHECK_FALSE(format.hasProperty(QTextFormat::BackgroundBrush));
            if (!format.isAnchor()) {
                CHECK_FALSE(format.hasProperty(QTextFormat::ForegroundBrush));
            }
            if (it.fragment().text() == QStringLiteral("struck")) {
                sawStruck = format.fontStrikeOut();
            }
        }
    }
    CHECK(sawStruck);
    CHECK(document.toPlainText().contains(QStringLiteral("[alt]")));
}
