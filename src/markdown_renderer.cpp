#include "markdown_renderer.hpp"

#include "html_escape.hpp"

#include <cmark.h>
#include <cmark_version.h>

#include <algorithm>
#include <memory>
#include <new>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

static_assert(CMARK_VERSION >= ((0 << 16) | (30 << 8)), "libcmark 0.30 or newer is required");

namespace tc4::samples::markdown {

namespace {

struct NodeDeleter {
    void operator()(cmark_node *node) const noexcept { cmark_node_free(node); }
};
struct IterDeleter {
    void operator()(cmark_iter *iter) const noexcept { cmark_iter_free(iter); }
};
using NodePtr = std::unique_ptr<cmark_node, NodeDeleter>;
using IterPtr = std::unique_ptr<cmark_iter, IterDeleter>;

// cmark_parser_free() does not free a document that was never finished, so a
// parse abandoned midway (cancellation) finishes it here and frees the result.
class Parser {
  public:
    explicit Parser(int options) : parser_(cmark_parser_new(options)) {
        if (parser_ == nullptr) {
            throw std::bad_alloc{};
        }
    }
    ~Parser() {
        if (!finished_) {
            cmark_node_free(cmark_parser_finish(parser_));
        }
        cmark_parser_free(parser_);
    }
    Parser(const Parser &) = delete;
    Parser &operator=(const Parser &) = delete;
    Parser(Parser &&) = delete;
    Parser &operator=(Parser &&) = delete;

    void feed(std::string_view chunk) { cmark_parser_feed(parser_, chunk.data(), chunk.size()); }
    [[nodiscard]] NodePtr finish() {
        finished_ = true;
        NodePtr document{cmark_parser_finish(parser_)};
        if (!document) {
            throw std::bad_alloc{};
        }
        return document;
    }

  private:
    cmark_parser *parser_;
    bool finished_ = false;
};

constexpr std::string_view kUnchecked = "\xE2\x98\x90 "; // U+2610 BALLOT BOX
constexpr std::string_view kChecked = "\xE2\x98\x91 ";   // U+2611 BALLOT BOX WITH CHECK

// Cancellation, heartbeat and the output cap, in one place.
class HtmlSink {
  public:
    explicit HtmlSink(const RenderControl &control) : control_(control) {}

    void checkpoint() {
        if (control_.stop.stop_requested()) {
            throw RenderCancelled{};
        }
        if (control_.heartbeat) {
            control_.heartbeat();
        }
    }

    // Counts one unit of work; checkpoints every kCheckEveryNodes.
    void tick() {
        if (++work_ >= kCheckEveryNodes) {
            work_ = 0;
            checkpoint();
        }
    }

    void append(std::string_view text) {
        if (text.size() > control_.maxOutputBytes - std::min(out_.size(), control_.maxOutputBytes)) {
            throw RenderTooLarge{};
        }
        out_.append(text);
    }

    // Escapes in bounded slices so a huge literal is capped (and cancellable)
    // without first building its whole escaped copy.
    void appendEscaped(std::string_view text, bool attribute = false) {
        std::string piece;
        for (std::size_t at = 0; at < text.size(); at += kFeedChunkBytes) {
            piece.clear();
            tc4::samples::markdown::appendEscaped(piece, text.substr(at, kFeedChunkBytes), attribute);
            append(piece);
            if (text.size() > kFeedChunkBytes) {
                checkpoint();
            }
        }
    }

    [[nodiscard]] std::string take() { return std::move(out_); }

  private:
    const RenderControl &control_;
    std::string out_;
    std::size_t work_ = 0;
};

[[nodiscard]] std::string_view literalOf(cmark_node *node) {
    const char *text = cmark_node_get_literal(node);
    return text == nullptr ? std::string_view{} : std::string_view{text};
}

[[nodiscard]] bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

// One piece of inline content: a whole AST node, a slice of a TEXT literal,
// or raw HTML the renderer itself produced (the task-list ballot box).
struct Seg {
    enum class Kind : std::uint8_t { Node, Text, Raw };
    struct Del {
        std::size_t offset; // where "~~" sits inside `text`
        bool open;
    };
    Kind kind = Kind::Node;
    cmark_node *node = nullptr;
    std::string_view text{};
    std::vector<Del> dels{};
};
using Segs = std::vector<Seg>;

[[nodiscard]] std::string_view trimLeft(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) {
        s.remove_prefix(1);
    }
    return s;
}
[[nodiscard]] std::string_view trimRight(std::string_view s) {
    while (!s.empty() && isSpace(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

// Trims whitespace at the outer edges of an inline run, dropping slices that
// become empty.
void trimSegs(Segs &segs) {
    while (!segs.empty() && segs.front().kind == Seg::Kind::Text) {
        segs.front().text = trimLeft(segs.front().text);
        if (!segs.front().text.empty()) {
            break;
        }
        segs.erase(segs.begin());
    }
    while (!segs.empty() && segs.back().kind == Seg::Kind::Text) {
        segs.back().text = trimRight(segs.back().text);
        if (!segs.back().text.empty()) {
            break;
        }
        segs.pop_back();
    }
}

// What a neighbour looks like to the ~~ flanking rule: nullopt for whitespace
// (or nothing), otherwise "something".
[[nodiscard]] bool segIsWhitespaceEdge(const Seg &seg, bool lastChar) {
    switch (seg.kind) {
    case Seg::Kind::Raw:
        return true;
    case Seg::Kind::Text:
        if (seg.text.empty()) {
            return true;
        }
        return isSpace(lastChar ? seg.text.back() : seg.text.front());
    case Seg::Kind::Node: {
        const cmark_node_type type = cmark_node_get_type(seg.node);
        return type == CMARK_NODE_SOFTBREAK || type == CMARK_NODE_LINEBREAK;
    }
    }
    return true;
}

// GFM strikethrough over ONE inline run: exact "~~" runs in direct TEXT
// members, paired with a stack, so <s> always wraps whole siblings and can
// never cross an <em>, a link or a table cell.
void markStrikethrough(Segs &segs) {
    struct Candidate {
        std::size_t seg;
        std::size_t offset;
    };
    std::vector<Candidate> openers;
    for (std::size_t s = 0; s < segs.size(); ++s) {
        if (segs[s].kind != Seg::Kind::Text) {
            continue;
        }
        const std::string_view text = segs[s].text;
        std::size_t i = 0;
        while (i < text.size()) {
            if (text[i] != '~') {
                ++i;
                continue;
            }
            std::size_t end = i;
            while (end < text.size() && text[end] == '~') {
                ++end;
            }
            if (end - i == 2) {
                const bool spaceBefore =
                    i > 0 ? isSpace(text[i - 1])
                          : (s == 0 || segIsWhitespaceEdge(segs[s - 1], /*lastChar=*/true));
                const bool spaceAfter =
                    end < text.size()
                        ? isSpace(text[end])
                        : (s + 1 >= segs.size() || segIsWhitespaceEdge(segs[s + 1], false));
                const bool canOpen = !spaceAfter;
                const bool canClose = !spaceBefore;
                if (canClose && !openers.empty()) {
                    const Candidate opener = openers.back();
                    openers.pop_back();
                    segs[opener.seg].dels.push_back({opener.offset, true});
                    segs[s].dels.push_back({i, false});
                } else if (canOpen) {
                    openers.push_back({s, i});
                }
            }
            i = end;
        }
    }
    for (Seg &seg : segs) {
        std::ranges::sort(seg.dels, {}, &Seg::Del::offset);
    }
}

// Pipe-table structure parsed from a paragraph's direct children.
struct Table {
    std::vector<std::string_view> align; // "" for unaligned columns
    std::vector<Segs> header;
    std::vector<std::vector<Segs>> body;
};

// Splits one row's segments into cells at '|' inside direct TEXT members.
[[nodiscard]] std::vector<Segs> splitCells(Segs row) {
    trimSegs(row);
    if (!row.empty() && row.front().kind == Seg::Kind::Text && row.front().text.starts_with('|')) {
        row.front().text.remove_prefix(1);
    }
    if (!row.empty() && row.back().kind == Seg::Kind::Text && row.back().text.ends_with('|')) {
        row.back().text.remove_suffix(1);
    }
    std::vector<Segs> cells(1);
    for (Seg &seg : row) {
        if (seg.kind != Seg::Kind::Text) {
            cells.back().push_back(std::move(seg));
            continue;
        }
        std::string_view rest = seg.text;
        for (std::size_t bar = rest.find('|'); bar != std::string_view::npos; bar = rest.find('|')) {
            Seg left = seg;
            left.text = rest.substr(0, bar);
            cells.back().push_back(left);
            cells.emplace_back();
            rest.remove_prefix(bar + 1);
        }
        Seg tail = seg;
        tail.text = rest;
        cells.back().push_back(tail);
    }
    for (Segs &cell : cells) {
        trimSegs(cell);
    }
    return cells;
}

// Parses a GFM delimiter row ("| :-- | --: | --- |") into alignments.
[[nodiscard]] std::optional<std::vector<std::string_view>> parseDelimiterRow(const Segs &row) {
    std::string joined;
    for (const Seg &seg : row) {
        if (seg.kind != Seg::Kind::Text) {
            return std::nullopt;
        }
        joined.append(seg.text);
    }
    std::string_view line = trimRight(trimLeft(joined));
    if (line.find('|') == std::string_view::npos) {
        return std::nullopt;
    }
    if (line.starts_with('|')) {
        line.remove_prefix(1);
    }
    if (line.ends_with('|')) {
        line.remove_suffix(1);
    }
    std::vector<std::string_view> align;
    while (true) {
        const std::size_t bar = line.find('|');
        std::string_view cell = trimRight(trimLeft(line.substr(0, bar)));
        const bool left = cell.starts_with(':');
        const bool right = cell.ends_with(':') && cell.size() > (left ? 1U : 0U);
        if (left) {
            cell.remove_prefix(1);
        }
        if (right) {
            cell.remove_suffix(1);
        }
        if (cell.empty() || cell.find_first_not_of('-') != std::string_view::npos) {
            return std::nullopt;
        }
        align.emplace_back(left && right ? "center" : left ? "left" : right ? "right" : "");
        if (bar == std::string_view::npos) {
            break;
        }
        line.remove_prefix(bar + 1);
    }
    return align;
}

class Renderer {
  public:
    explicit Renderer(const RenderControl &control) : sink_(control) {}

    std::string run(std::string_view markdown) {
        sink_.checkpoint();
        NodePtr document;
        {
            Parser parser(CMARK_OPT_DEFAULT | CMARK_OPT_VALIDATE_UTF8);
            for (std::size_t at = 0; at < markdown.size(); at += kFeedChunkBytes) {
                parser.feed(markdown.substr(at, kFeedChunkBytes));
                sink_.checkpoint();
            }
            document = parser.finish();
        }
        // cmark leaves "[", "]" and similar as separate TEXT nodes; merge
        // neighbours so "[ ] task" and "a | b" are seen as one literal.
        cmark_consolidate_text_nodes(document.get());
        sink_.checkpoint();
        renderBlocks(document.get());
        return sink_.take();
    }

  private:
    HtmlSink sink_;
    // TEXT nodes whose leading "[ ] " / "[x] " marker becomes a ballot box.
    std::unordered_map<cmark_node *, std::string_view> taskMarkers_;

    void renderBlocks(cmark_node *root) {
        IterPtr iter{cmark_iter_new(root)};
        cmark_event_type event{};
        while ((event = cmark_iter_next(iter.get())) != CMARK_EVENT_DONE) {
            sink_.tick();
            cmark_node *node = cmark_iter_get_node(iter.get());
            const bool entering = event == CMARK_EVENT_ENTER;
            switch (cmark_node_get_type(node)) {
            case CMARK_NODE_DOCUMENT:
                sink_.append(entering ? "<html><body>\n" : "</body></html>");
                break;
            case CMARK_NODE_BLOCK_QUOTE:
                sink_.append(entering ? "<blockquote>\n" : "</blockquote>\n");
                break;
            case CMARK_NODE_LIST:
                renderList(node, entering);
                break;
            case CMARK_NODE_ITEM:
                if (entering) {
                    noteTaskMarker(node);
                    sink_.append("<li>");
                } else {
                    sink_.append("</li>\n");
                }
                break;
            case CMARK_NODE_CODE_BLOCK: {
                std::string_view code = literalOf(node);
                if (code.ends_with('\n')) {
                    code.remove_suffix(1);
                }
                sink_.append("<pre>");
                sink_.appendEscaped(code);
                sink_.append("</pre>\n");
                break;
            }
            case CMARK_NODE_HTML_BLOCK:
                break; // raw HTML never reaches the page, not even as text
            case CMARK_NODE_THEMATIC_BREAK:
                sink_.append("<hr>\n");
                break;
            case CMARK_NODE_HEADING: {
                const int level = std::clamp(cmark_node_get_heading_level(node), 1, 6);
                const std::string tag = "h" + std::to_string(level);
                sink_.append("<" + tag + ">");
                renderInlines(childSegs(node));
                sink_.append("</" + tag + ">\n");
                cmark_iter_reset(iter.get(), node, CMARK_EVENT_EXIT);
                break;
            }
            case CMARK_NODE_PARAGRAPH:
                renderParagraph(node);
                cmark_iter_reset(iter.get(), node, CMARK_EVENT_EXIT);
                break;
            default:
                break; // custom blocks: their children render on their own
            }
        }
    }

    void renderList(cmark_node *list, bool entering) {
        const bool ordered = cmark_node_get_list_type(list) == CMARK_ORDERED_LIST;
        if (!entering) {
            sink_.append(ordered ? "</ol>\n" : "</ul>\n");
            return;
        }
        if (!ordered) {
            sink_.append("<ul>\n");
            return;
        }
        const int start = cmark_node_get_list_start(list);
        sink_.append(start == 1 ? std::string{"<ol>\n"}
                                : "<ol start=\"" + std::to_string(start) + "\">\n");
    }

    // A task item: ITEM -> first child PARAGRAPH -> first child TEXT that
    // starts with exactly "[ ] ", "[x] " or "[X] ".
    void noteTaskMarker(cmark_node *item) {
        cmark_node *paragraph = cmark_node_first_child(item);
        if (paragraph == nullptr || cmark_node_get_type(paragraph) != CMARK_NODE_PARAGRAPH) {
            return;
        }
        cmark_node *text = cmark_node_first_child(paragraph);
        if (text == nullptr || cmark_node_get_type(text) != CMARK_NODE_TEXT) {
            return;
        }
        const std::string_view literal = literalOf(text);
        if (literal.starts_with("[ ] ")) {
            taskMarkers_.emplace(text, kUnchecked);
        } else if (literal.starts_with("[x] ") || literal.starts_with("[X] ")) {
            taskMarkers_.emplace(text, kChecked);
        }
    }

    // The direct children of an inline container as segments.
    Segs directSegs(cmark_node *parent) {
        Segs segs;
        for (cmark_node *child = cmark_node_first_child(parent); child != nullptr;
             child = cmark_node_next(child)) {
            if (cmark_node_get_type(child) != CMARK_NODE_TEXT) {
                segs.push_back(Seg{.kind = Seg::Kind::Node, .node = child});
                continue;
            }
            std::string_view literal = literalOf(child);
            if (const auto marker = taskMarkers_.find(child); marker != taskMarkers_.end()) {
                segs.push_back(Seg{.kind = Seg::Kind::Raw, .text = marker->second});
                literal.remove_prefix(4);
            }
            segs.push_back(Seg{.kind = Seg::Kind::Text, .node = child, .text = literal});
        }
        return segs;
    }

    Segs childSegs(cmark_node *parent) {
        Segs segs = directSegs(parent);
        markStrikethrough(segs);
        return segs;
    }

    [[nodiscard]] static bool inTightList(cmark_node *paragraph) {
        cmark_node *item = cmark_node_parent(paragraph);
        if (item == nullptr || cmark_node_get_type(item) != CMARK_NODE_ITEM) {
            return false;
        }
        cmark_node *list = cmark_node_parent(item);
        return list != nullptr && cmark_node_get_list_tight(list) != 0;
    }

    // A paragraph made only of raw HTML tags would render as an empty <p>.
    [[nodiscard]] static bool onlyRawHtml(cmark_node *paragraph) {
        for (cmark_node *child = cmark_node_first_child(paragraph); child != nullptr;
             child = cmark_node_next(child)) {
            const cmark_node_type type = cmark_node_get_type(child);
            if (type != CMARK_NODE_HTML_INLINE && type != CMARK_NODE_SOFTBREAK &&
                type != CMARK_NODE_LINEBREAK) {
                return false;
            }
        }
        return true;
    }

    void renderParagraph(cmark_node *paragraph) {
        if (onlyRawHtml(paragraph)) {
            return;
        }
        Segs segs = directSegs(paragraph);
        if (auto table = parseTable(segs)) {
            renderTable(*table);
            return;
        }
        markStrikethrough(segs);
        if (inTightList(paragraph)) {
            renderInlines(std::move(segs));
            if (cmark_node_next(paragraph) != nullptr) {
                sink_.append("\n");
            }
            return;
        }
        sink_.append("<p>");
        renderInlines(std::move(segs));
        sink_.append("</p>\n");
    }

    static std::optional<Table> parseTable(const Segs &segs) {
        std::vector<Segs> rows(1);
        for (const Seg &seg : segs) {
            if (seg.kind == Seg::Kind::Node) {
                const cmark_node_type type = cmark_node_get_type(seg.node);
                if (type == CMARK_NODE_SOFTBREAK || type == CMARK_NODE_LINEBREAK) {
                    rows.emplace_back();
                    continue;
                }
            }
            rows.back().push_back(seg);
        }
        if (rows.size() < 2) {
            return std::nullopt;
        }
        auto align = parseDelimiterRow(rows[1]);
        if (!align) {
            return std::nullopt;
        }
        Table table;
        table.header = splitCells(rows[0]);
        if (table.header.size() != align->size()) {
            return std::nullopt;
        }
        table.align = std::move(*align);
        for (std::size_t r = 2; r < rows.size(); ++r) {
            std::vector<Segs> cells = splitCells(rows[r]);
            cells.resize(table.align.size()); // pad short rows, drop extra cells
            table.body.push_back(std::move(cells));
        }
        return table;
    }

    void renderCell(std::string_view tag, std::string_view align, Segs cell) {
        sink_.append("<");
        sink_.append(tag);
        if (!align.empty()) {
            sink_.append(" align=\"");
            sink_.append(align);
            sink_.append("\"");
        }
        sink_.append(">");
        markStrikethrough(cell); // per cell, after splitting
        renderInlines(std::move(cell));
        sink_.append("</");
        sink_.append(tag);
        sink_.append(">");
    }

    void renderTable(Table &table) {
        sink_.append("<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">\n<tr>");
        for (std::size_t c = 0; c < table.header.size(); ++c) {
            renderCell("th", table.align[c], std::move(table.header[c]));
        }
        sink_.append("</tr>\n");
        for (std::vector<Segs> &row : table.body) {
            sink_.append("<tr>");
            for (std::size_t c = 0; c < row.size(); ++c) {
                renderCell("td", table.align[c], std::move(row[c]));
            }
            sink_.append("</tr>\n");
        }
        sink_.append("</table>\n");
    }

    void renderText(const Seg &seg) {
        std::size_t at = 0;
        for (const Seg::Del &del : seg.dels) {
            sink_.appendEscaped(seg.text.substr(at, del.offset - at));
            sink_.append(del.open ? "<s>" : "</s>"); // QTextBrowser ignores <del>
            at = del.offset + 2;
        }
        sink_.appendEscaped(seg.text.substr(at));
    }

    // An image's alt text as plain text only: the image subtree's literals.
    std::string altText(cmark_node *image) {
        std::string alt;
        IterPtr iter{cmark_iter_new(image)};
        cmark_event_type event{};
        while ((event = cmark_iter_next(iter.get())) != CMARK_EVENT_DONE) {
            sink_.tick();
            if (event != CMARK_EVENT_ENTER) {
                continue;
            }
            cmark_node *node = cmark_iter_get_node(iter.get());
            switch (cmark_node_get_type(node)) {
            case CMARK_NODE_TEXT:
            case CMARK_NODE_CODE:
                alt.append(literalOf(node));
                break;
            case CMARK_NODE_SOFTBREAK:
            case CMARK_NODE_LINEBREAK:
                alt.push_back(' ');
                break;
            default:
                break;
            }
        }
        return alt;
    }

    // Iterative (explicit stack), so deeply nested emphasis cannot overflow.
    void renderInlines(Segs segs) {
        struct Frame {
            Segs segs;
            std::size_t next = 0;
            std::string_view close{}; // "</a>" only when an anchor was opened
        };
        std::vector<Frame> stack;
        stack.push_back(Frame{.segs = std::move(segs)});
        while (!stack.empty()) {
            if (stack.back().next == stack.back().segs.size()) {
                const std::string_view close = stack.back().close;
                stack.pop_back();
                sink_.append(close);
                continue;
            }
            const Seg seg = std::move(stack.back().segs[stack.back().next++]);
            sink_.tick();
            switch (seg.kind) {
            case Seg::Kind::Raw:
                sink_.append(seg.text);
                continue;
            case Seg::Kind::Text:
                renderText(seg);
                continue;
            case Seg::Kind::Node:
                break;
            }
            cmark_node *node = seg.node;
            switch (cmark_node_get_type(node)) {
            case CMARK_NODE_SOFTBREAK:
                sink_.append("\n");
                break;
            case CMARK_NODE_LINEBREAK:
                sink_.append("<br>\n");
                break;
            case CMARK_NODE_CODE:
                sink_.append("<code>");
                sink_.appendEscaped(literalOf(node));
                sink_.append("</code>");
                break;
            case CMARK_NODE_HTML_INLINE:
                break; // the tag token is dropped; text around it stays
            case CMARK_NODE_EMPH:
                sink_.append("<em>");
                stack.push_back(Frame{.segs = childSegs(node), .close = "</em>"});
                break;
            case CMARK_NODE_STRONG:
                sink_.append("<strong>");
                stack.push_back(Frame{.segs = childSegs(node), .close = "</strong>"});
                break;
            case CMARK_NODE_LINK: {
                const char *url = cmark_node_get_url(node);
                const std::string_view href = url == nullptr ? std::string_view{} : url;
                const bool anchor = isSafeHref(href);
                if (anchor) {
                    sink_.append("<a href=\"");
                    sink_.appendEscaped(href, /*attribute=*/true);
                    sink_.append("\">");
                }
                stack.push_back(Frame{.segs = childSegs(node), .close = anchor ? "</a>" : ""});
                break;
            }
            case CMARK_NODE_IMAGE: {
                const std::string alt = altText(node);
                sink_.append("[");
                sink_.appendEscaped(alt.empty() ? std::string_view{"image"} : alt);
                sink_.append("]");
                break;
            }
            default:
                stack.push_back(Frame{.segs = childSegs(node)});
                break;
            }
        }
    }
};

} // namespace

std::string renderHtml(std::string_view markdown, const RenderControl &control) {
    Renderer renderer(control);
    return renderer.run(markdown);
}

std::string renderNotice(std::string_view text) {
    return "<p><em>" + escapeText(text) + "</em></p>\n";
}

} // namespace tc4::samples::markdown
