#include "overlay/notes.h"

#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#include "foundation/i18n.h"
#include "overlay/util.h"
#include "sidebar/converter.h"

namespace codenamemeep {

namespace {

namespace fs = std::filesystem;

constexpr double kLeftPadding = 28;  // Basic TextArea: leftPadding = padding + 4
constexpr double kPadding = 24;
constexpr double kStatusMargins = 16;
constexpr double kColumnSpacing = -16;
constexpr double kCopyButton = 20;  // min(max(height, normal + 6), maxCopyButtonSize)
constexpr double kCopyRightMargin = 10;
constexpr double kScrollBarWidth = 10;  // Basic ScrollBar: 6 px handle, padding 2
constexpr double kWheelStep = 875.0 * 875.0 / (2 * 1500.0);  // Qt's wheel flick
constexpr int kSaveDebounceMs = 500;
constexpr int kCopyListDebounceMs = 100;
constexpr int kJustCopiedMs = 700;
constexpr int kBlinkMs = 500;
constexpr int kBlinkStopMs = 10000;
constexpr int kScrollBarHideMs = 450 + 200;  // PauseAnimation + fade
constexpr int kDoubleClickMs = 400;
constexpr size_t kUndoLimit = 200;

const char* kPlaceholder =
    "Write something here...\nUse '-' to create copyable bullet points, like this:\n\nSheep fricker\n- 4x Slab\n"
    "- 1x Boat\n- 4x Redstone Dust\n- 1x Sticky Piston\n- 1x End Rod\n- 4x Redstone Repeater\n- 1x Redstone Torch\n"
    "- 1x Sheep";

bool isUtf8Continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// JS \s on a single code point (ASCII and the common Unicode spaces).
size_t spaceLength(const std::string& s, size_t i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r' || c == '\n') return 1;
    if (c == 0xC2 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xA0) return 2;  // NBSP
    if (c == 0xE2 && i + 2 < s.size()) {
        const unsigned char b = static_cast<unsigned char>(s[i + 1]);
        const unsigned char d = static_cast<unsigned char>(s[i + 2]);
        if (b == 0x80 && (d <= 0x8A || d == 0xA8 || d == 0xA9 || d == 0xAF)) return 3;
        if (b == 0x81 && d == 0x9F) return 3;
    }
    if (c == 0xE3 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x80 &&
        static_cast<unsigned char>(s[i + 2]) == 0x80) {
        return 3;
    }
    if (c == 0xEF && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xBB &&
        static_cast<unsigned char>(s[i + 2]) == 0xBF) {
        return 3;
    }
    return 0;
}

std::string trimJs(const std::string& s) {
    size_t a = 0;
    while (a < s.size()) {
        const size_t n = spaceLength(s, a);
        if (!n) break;
        a += n;
    }
    size_t b = s.size();
    while (b > a) {
        size_t start = b - 1;
        while (start > a && isUtf8Continuation(s[start])) --start;
        if (!spaceLength(s, start) || start + spaceLength(s, start) != b) break;
        b = start;
    }
    return s.substr(a, b - a);
}

// /^\s*-\s+(.*\S)\s*$/ on one line (no line terminators inside).
std::optional<std::string> matchBullet(const std::string& line) {
    size_t i = 0;
    while (i < line.size()) {
        const size_t n = spaceLength(line, i);
        if (!n) break;
        i += n;
    }
    if (i >= line.size() || line[i] != '-') return std::nullopt;
    ++i;
    const size_t afterDash = i;
    while (i < line.size()) {
        const size_t n = spaceLength(line, i);
        if (!n) break;
        i += n;
    }
    if (i == afterDash) return std::nullopt;  // \s+
    // (.*\S)\s*$: the rest must contain a non-space; backtracking gives the
    // group everything up to the last non-space, and \s+ above could have
    // given some of its spaces back only to make (.*\S) match, which it
    // never needs. `.` excludes line terminators (\r, \u2028, \u2029).
    const std::string rest = line.substr(i);
    if (rest.find('\r') != std::string::npos) return std::nullopt;
    if (rest.find("\xE2\x80\xA8") != std::string::npos || rest.find("\xE2\x80\xA9") != std::string::npos) {
        return std::nullopt;
    }
    const std::string trimmed = trimJs(rest);
    if (trimmed.empty()) return std::nullopt;
    return trimmed;
}

// QFile-like atomic write: a temporary next to the file, then rename.
bool writeFileAtomic(const fs::path& path, const std::string& text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const fs::path tmp = path.string() + ".tmp-codenamemeep";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << text;
        if (!out) return false;
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

}  // namespace

std::vector<NotesBullet> parseNotesBullets(const std::string& text) {
    std::vector<NotesBullet> out;
    if (text.empty()) return out;
    size_t start = 0;
    while (true) {
        const size_t nl = text.find('\n', start);
        size_t end = nl == std::string::npos ? text.size() : nl;
        // (.*?)(\r?\n|$): a \r right before \n belongs to the terminator.
        if (nl != std::string::npos && end > start && text[end - 1] == '\r') --end;
        // `.` stops at a lone \r too: the lazy group ends there only if \r\n
        // or the end follows, so a lone \r stays inside the line text.
        const std::string line = text.substr(start, end - start);
        if (auto content = matchBullet(line)) out.push_back({*content, start, end});
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

NotesWidget::NotesWidget(OverlayEnv& env, OverlayHost& host) : OverlayWidget(env, host, "notes") {
    placeholderText_ = env_.translation ? env_.translation->tr(kPlaceholder) : kPlaceholder;
    load();
}

NotesWidget::~NotesWidget() {
    // The QML drops a pending save with the component; flush it instead.
    if (saveDue_) save();
    freeLayouts();
}

std::string NotesWidget::title() const {
    return env_.translation ? env_.translation->tr("Notes") : "Notes";
}

OverlayWidget::Traits NotesWidget::traits() const {
    Traits t;
    t.showCenterButton = true;
    return t;
}

void NotesWidget::load() {
    const fs::path& path = env_.notesPath;
    std::error_code ec;
    if (path.empty()) return;
    if (!fs::exists(path, ec)) {
        // onLoadFailed(FileNotFound): content = ""; setText("")
        text_.clear();
        writeFileAtomic(path, "");
    } else {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        text_ = buffer.str();
    }
    // `text = ...` keeps the cursor where it was (0), clamped.
    cursor_ = anchor_ = 0;
    bullets_ = parseNotesBullets(text_);
    updateCopyList();
}

void NotesWidget::save() {
    saveDue_.reset();
    if (!env_.notesPath.empty()) writeFileAtomic(env_.notesPath, text_);
    requestRedraw();
}

std::string NotesWidget::statusText() const {
    const char* text = saveDue_ ? "Saving..." : "Saved    ";
    return env_.translation ? env_.translation->tr(text) : text;
}

// ------------------------------------------------------------------ layout

PangoLayout* NotesWidget::makeTextLayout(const std::string& text, double wrapWidth) const {
    const Theme& theme = env_.theme;
    const TextStyle style{theme.fontFamily.main, static_cast<double>(theme.pixelSize.small), theme.variableAxes.main};
    PangoLayout* layout = makeLayout(env_.measurer.context(), text, style);
    // renderType: Text.NativeRendering with Font.PreferFullHinting.
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_ON);
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_FULL);
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
    pango_cairo_context_set_font_options(pango_layout_get_context(layout), options);
    cairo_font_options_destroy(options);
    pango_layout_context_changed(layout);
    if (wrapWidth > 0) {
        pango_layout_set_width(layout, static_cast<int>(std::floor(wrapWidth * PANGO_SCALE)));
        pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);  // WrapAtWordBoundaryOrAnywhere
    }
    return layout;
}

double NotesWidget::widestLine(PangoLayout* layout) const {
    int widest = 0;
    PangoLayoutIter* it = pango_layout_get_iter(layout);
    do {
        PangoLayoutLine* line = pango_layout_iter_get_line_readonly(it);
        PangoRectangle logical;
        pango_layout_line_get_extents(line, nullptr, &logical);
        widest = std::max(widest, logical.width);
    } while (pango_layout_iter_next_line(it));
    pango_layout_iter_free(it);
    return std::ceil(static_cast<double>(widest) / PANGO_SCALE - 1e-6);
}

void NotesWidget::freeLayouts() {
    if (layout_) g_object_unref(layout_);
    if (placeholder_) g_object_unref(placeholder_);
    layout_ = placeholder_ = nullptr;
}

void NotesWidget::relayout(bool fromViewWidth) {
    const double viewWidth = frame.content.w;
    if (!placeholder_) {
        // QFontMetrics: the font's unhinted ascent and descent rounded each,
        // and lineSpacing = the rounded line height (the rest is leading).
        const Theme& theme = env_.theme;
        const TextStyle style{theme.fontFamily.main, static_cast<double>(theme.pixelSize.small),
                              theme.variableAxes.main};
        PangoLayout* probe = makeLayout(env_.measurer.context(), "", style);
        PangoContext* context = pango_layout_get_context(probe);
        cairo_font_options_t* unhinted = cairo_font_options_create();
        cairo_font_options_set_hint_metrics(unhinted, CAIRO_HINT_METRICS_OFF);
        cairo_font_options_set_hint_style(unhinted, CAIRO_HINT_STYLE_NONE);
        pango_cairo_context_set_font_options(context, unhinted);
        cairo_font_options_destroy(unhinted);
        pango_layout_context_changed(probe);
        PangoFontMetrics* metrics =
            pango_context_get_metrics(context, pango_layout_get_font_description(probe), nullptr);
        if (metrics) {
            const double ascent = static_cast<double>(pango_font_metrics_get_ascent(metrics)) / PANGO_SCALE;
            const double descent = static_cast<double>(pango_font_metrics_get_descent(metrics)) / PANGO_SCALE;
            const double height = static_cast<double>(pango_font_metrics_get_height(metrics)) / PANGO_SCALE;
            ascent_ = static_cast<int>(std::lround(ascent));
            descent_ = static_cast<int>(std::lround(descent));
            lineSpacing_ = std::max(ascent_ + descent_, static_cast<int>(std::lround(std::max(height, ascent + descent))));
            pango_font_metrics_unref(metrics);
        }
        g_object_unref(probe);
        PangoLayout* natural = makeTextLayout(placeholderText_, 0);
        placeholderWidth_ = widestLine(natural);
        g_object_unref(natural);
    }
    double width = fromViewWidth ? viewWidth : areaWidth_;
    const double floor = placeholderWidth_ + kLeftPadding + kPadding;
    PangoLayout* layout = nullptr;
    // implicitWidth = max(contentWidth, placeholder.implicitWidth) + padding,
    // with the text wrapped at the current width: iterate to the fixed point.
    for (int i = 0; i < 8; ++i) {
        if (layout) g_object_unref(layout);
        layout = makeTextLayout(text_, width - kLeftPadding - kPadding);
        const double next = std::max(floor, widestLine(layout) + kLeftPadding + kPadding);
        if (next == width) break;
        width = next;
    }
    if (layout_) g_object_unref(layout_);
    layout_ = layout;
    areaWidth_ = width;
    contentTextWidth_ = widestLine(layout_);
    contentTextHeight_ = pango_layout_get_line_count(layout_) * static_cast<double>(lineSpacing_);
    if (placeholder_) g_object_unref(placeholder_);
    placeholder_ = makeTextLayout(placeholderText_, width - kLeftPadding - kPadding);
    // PlaceholderText is a Text: its lines are ascent + descent apart.
    placeholderHeight_ = pango_layout_get_line_count(placeholder_) * static_cast<double>(ascent_ + descent_);
    viewWidth_ = viewWidth;
    layoutFromView_ = false;
}

NotesWidget::Layout NotesWidget::layout(const OverlayFrame& f) const {
    const Theme& theme = env_.theme;
    Layout l;
    l.background = f.content;
    const TextStyle statusStyle = styledText(theme, statusText(), theme.pixelSize.small);
    const double statusH = textHeight(env_.measurer, statusStyle);
    const double statusCell = statusH + kStatusMargins * 2;
    l.view = {f.content.x, f.content.y, f.content.w, std::max(0.0, f.content.h - statusCell - kColumnSpacing)};
    l.status = {f.content.x + kStatusMargins, l.view.bottom() + kColumnSpacing + kStatusMargins,
                std::max(0.0, f.content.w - kStatusMargins * 2), statusH};
    l.contentWidth = areaWidth_;
    l.contentHeight = std::max(contentTextHeight_, placeholderHeight_) + kPadding * 2;
    l.area = {l.view.x - contentX_, l.view.y - contentY_, areaWidth_, std::max(l.view.h, l.contentHeight)};
    l.text = {l.area.x + kLeftPadding, l.area.y + kPadding, std::max(0.0, areaWidth_ - kLeftPadding - kPadding),
              contentTextHeight_};
    for (size_t i = 0; i < shownBullets_.size(); ++i) {
        const Rect r = positionToRectangle(shownBullets_[i].start);
        l.copyButtons.push_back({shownBullets_[i].content,
                                 {l.area.x + areaWidth_ - kCopyRightMargin - kCopyButton, l.area.y + r.y, kCopyButton,
                                  kCopyButton}});
    }
    l.verticalScrollable = l.contentHeight > l.view.h + 1e-6;
    l.horizontalScrollable = l.contentWidth > l.view.w + 1e-6;
    l.verticalBar = {l.view.right() - kScrollBarWidth, l.view.y, kScrollBarWidth, l.view.h};
    l.horizontalBar = {l.view.x, l.view.bottom() - kScrollBarWidth, l.view.w, kScrollBarWidth};
    return l;
}

Rect NotesWidget::positionToRectangle(size_t position) const {
    if (!layout_) return {kLeftPadding, kPadding, 1, static_cast<double>(lineSpacing_)};
    position = std::min(position, text_.size());
    int line = 0;
    int xPos = 0;
    pango_layout_index_to_line_x(layout_, static_cast<int>(position), 0, &line, &xPos);
    return {kLeftPadding + static_cast<double>(xPos) / PANGO_SCALE, kPadding + line * static_cast<double>(lineSpacing_),
            1, static_cast<double>(lineSpacing_)};
}

size_t NotesWidget::positionAt(double x, double y) const {
    if (!layout_) return 0;
    const Layout l = layout(frame);
    const double lx = x - l.text.x;
    const double ly = y - l.text.y;
    const int count = pango_layout_get_line_count(layout_);
    const int lineIndex = std::clamp(static_cast<int>(std::floor(ly / lineSpacing_)), 0, count - 1);
    PangoLayoutLine* line = pango_layout_get_line_readonly(layout_, lineIndex);
    if (!line) return text_.size();
    int index = 0;
    int trailing = 0;
    pango_layout_line_x_to_index(line, static_cast<int>(lx * PANGO_SCALE), &index, &trailing);
    size_t position = static_cast<size_t>(std::max(0, index));
    for (int i = 0; i < trailing && position < text_.size(); ++i) position = nextChar(position);
    // A line's end: before its newline, or before the soft break's
    // following line start (the cursor stays on this line).
    const size_t lineStart = static_cast<size_t>(line->start_index);
    size_t lineEnd = lineStart + static_cast<size_t>(line->length);
    const bool softBreak = lineIndex + 1 < count && lineEnd < text_.size() && text_[lineEnd] != '\n'
                        && lineEnd > lineStart;
    if (softBreak && position >= lineEnd) position = prevChar(lineEnd);
    return std::clamp(position, lineStart, std::min(lineEnd, text_.size()));
}

// ------------------------------------------------------------------ text helpers

size_t NotesWidget::prevChar(size_t p) const {
    if (p == 0) return 0;
    --p;
    while (p > 0 && isUtf8Continuation(text_[p])) --p;
    return p;
}

size_t NotesWidget::nextChar(size_t p) const {
    if (p >= text_.size()) return text_.size();
    ++p;
    while (p < text_.size() && isUtf8Continuation(text_[p])) ++p;
    return p;
}

size_t NotesWidget::wordLeft(size_t pos) const {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    while (pos > 0 && space(text_[pos - 1])) --pos;
    while (pos > 0 && !space(text_[pos - 1])) --pos;
    return pos;
}

size_t NotesWidget::wordRight(size_t pos) const {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    while (pos < text_.size() && !space(text_[pos])) ++pos;
    while (pos < text_.size() && space(text_[pos])) ++pos;
    return pos;
}

// Visual line bounds (QTextCursor::StartOfLine / EndOfLine).
size_t NotesWidget::lineStartOf(size_t position) const {
    if (!layout_) return 0;
    int line = 0;
    int x = 0;
    pango_layout_index_to_line_x(layout_, static_cast<int>(std::min(position, text_.size())), 0, &line, &x);
    PangoLayoutLine* l = pango_layout_get_line_readonly(layout_, line);
    return l ? static_cast<size_t>(l->start_index) : 0;
}

size_t NotesWidget::lineEndOf(size_t position) const {
    if (!layout_) return text_.size();
    int line = 0;
    int x = 0;
    pango_layout_index_to_line_x(layout_, static_cast<int>(std::min(position, text_.size())), 0, &line, &x);
    PangoLayoutLine* l = pango_layout_get_line_readonly(layout_, line);
    if (!l) return text_.size();
    size_t end = static_cast<size_t>(l->start_index + l->length);
    const bool last = line + 1 >= pango_layout_get_line_count(layout_);
    if (!last && end < text_.size() && text_[end] != '\n' && end > static_cast<size_t>(l->start_index)) {
        end = prevChar(end);  // a soft-wrapped line ends before its break
    }
    return std::min(end, text_.size());
}

// ------------------------------------------------------------------ editing

void NotesWidget::replaceRange(size_t start, size_t end, const std::string& text, bool typing, bool deleting) {
    Edit e;
    e.position = start;
    e.removed = text_.substr(start, end - start);
    e.inserted = text;
    e.cursorBefore = cursor_;
    e.anchorBefore = anchor_;
    text_.replace(start, end - start, text);
    cursor_ = anchor_ = start + text.size();
    e.cursorAfter = cursor_;
    e.typing = typing;
    e.deleting = deleting;
    redo_.clear();
    // Consecutive typing (or deleting) merges into one undo step.
    if (!undo_.empty()) {
        Edit& last = undo_.back();
        if (typing && last.typing && e.removed.empty() && last.position + last.inserted.size() == start &&
            text != "\n") {
            last.inserted += text;
            last.cursorAfter = cursor_;
            textChanged();
            return;
        }
        if (deleting && last.deleting && e.inserted.empty() && last.inserted.empty()) {
            if (start + e.removed.size() == last.position) {  // backspace
                last.position = start;
                last.removed = e.removed + last.removed;
                last.cursorAfter = cursor_;
                textChanged();
                return;
            }
            if (start == last.position) {  // delete forward
                last.removed += e.removed;
                last.cursorAfter = cursor_;
                textChanged();
                return;
            }
        }
    }
    undo_.push_back(std::move(e));
    if (undo_.size() > kUndoLimit) undo_.erase(undo_.begin());
    textChanged();
}

bool NotesWidget::deleteSelection() {
    if (cursor_ == anchor_) return false;
    replaceRange(selectionStart(), selectionEnd(), "", false, false);
    return true;
}

void NotesWidget::insertText(const std::string& text) {
    std::string clean;
    clean.reserve(text.size());
    for (char c : text) {
        if (c == '\r') continue;  // QTextDocument stores \r\n as one break
        clean += c;
    }
    replaceRange(selectionStart(), selectionEnd(), clean, clean.size() <= 4, false);
}

void NotesWidget::textChanged() {
    // onTextChanged: restart the save debounce while focused; the copy list
    // updates immediately.
    if (focused_) saveDue_ = Clock::now() + std::chrono::milliseconds(kSaveDebounceMs);
    desiredX_.reset();
    if (frame.content.w > 0) relayout(false);
    bullets_ = parseNotesBullets(text_);
    updateCopyList();
    ensureCursorVisible();
    resetBlink();
    requestRedraw();
}

void NotesWidget::setCursor(size_t position, bool keepAnchor) {
    position = std::min(position, text_.size());
    while (position > 0 && position < text_.size() && isUtf8Continuation(text_[position])) --position;
    cursor_ = position;
    if (!keepAnchor) anchor_ = position;
    cursorMoved(false);
}

void NotesWidget::selectAll() {
    anchor_ = 0;
    cursor_ = text_.size();
    cursorMoved(false);
}

std::string NotesWidget::selectedText() const {
    return text_.substr(selectionStart(), selectionEnd() - selectionStart());
}

void NotesWidget::cursorMoved(bool immediateCopyList) {
    if (immediateCopyList) updateCopyList();
    else copyListDue_ = Clock::now() + std::chrono::milliseconds(kCopyListDebounceMs);
    ensureCursorVisible();
    resetBlink();
    requestRedraw();
}

void NotesWidget::undo() {
    if (undo_.empty()) return;
    Edit e = std::move(undo_.back());
    undo_.pop_back();
    text_.replace(e.position, e.inserted.size(), e.removed);
    cursor_ = e.cursorBefore;
    anchor_ = e.anchorBefore;
    redo_.push_back(std::move(e));
    textChanged();
}

void NotesWidget::redo() {
    if (redo_.empty()) return;
    Edit e = std::move(redo_.back());
    redo_.pop_back();
    text_.replace(e.position, e.removed.size(), e.inserted);
    cursor_ = anchor_ = e.cursorAfter;
    undo_.push_back(std::move(e));
    textChanged();
}

void NotesWidget::moveVertical(int lines, bool keepAnchor) {
    if (!layout_) return;
    int line = 0;
    int xPos = 0;
    pango_layout_index_to_line_x(layout_, static_cast<int>(cursor_), 0, &line, &xPos);
    if (!desiredX_) desiredX_ = static_cast<double>(xPos) / PANGO_SCALE;
    const int count = pango_layout_get_line_count(layout_);
    const int target = line + lines;
    if (target < 0 || target >= count) {
        // QTextCursor::Up/Down fail on the first/last line; PageUp/PageDown
        // go to the start/end.
        if (std::abs(lines) > 1) {
            const std::optional<double> keep = desiredX_;
            setCursor(lines < 0 ? 0 : text_.size(), keepAnchor);
            desiredX_ = keep;
        }
        return;
    }
    PangoLayoutLine* l = pango_layout_get_line_readonly(layout_, target);
    int index = 0;
    int trailing = 0;
    pango_layout_line_x_to_index(l, static_cast<int>(*desiredX_ * PANGO_SCALE), &index, &trailing);
    size_t position = static_cast<size_t>(index);
    for (int i = 0; i < trailing; ++i) position = nextChar(position);
    const size_t lineStart = static_cast<size_t>(l->start_index);
    const size_t lineEnd = lineEndOf(lineStart);
    position = std::clamp(position, lineStart, lineEnd);
    const std::optional<double> keep = desiredX_;
    setCursor(position, keepAnchor);
    desiredX_ = keep;
}

// ------------------------------------------------------------------ scrolling

void NotesWidget::clampScroll() {
    const Layout l = layout(frame);
    contentY_ = std::clamp(contentY_, 0.0, std::max(0.0, l.contentHeight - l.view.h));
    contentX_ = std::clamp(contentX_, 0.0, std::max(0.0, l.contentWidth - l.view.w));
}

void NotesWidget::setContentY(double y) {
    const double before = contentY_;
    contentY_ = y;
    clampScroll();
    if (contentY_ != before) {
        updateCopyList();
        requestRedraw();
    }
}

void NotesWidget::setContentX(double x) {
    const double before = contentX_;
    contentX_ = x;
    clampScroll();
    if (contentX_ != before) requestRedraw();
}

// QQuickTextAreaPrivate::ensureCursorVisible with the paddings.
void NotesWidget::ensureCursorVisible() {
    if (frame.content.w <= 0) return;
    const Layout l = layout(frame);
    const Rect cr = positionToRectangle(cursor_);
    const double fw = l.view.w;
    const double fh = l.view.h;
    if (cr.x <= contentX_ + kLeftPadding) setContentX(cr.x - kLeftPadding);
    else if (cr.right() >= contentX_ + fw - kPadding) setContentX(cr.right() - fw + kPadding);
    if (cr.y <= contentY_ + kPadding) setContentY(cr.y - kPadding);
    else if (cr.bottom() >= contentY_ + fh - kPadding) setContentY(cr.bottom() - fh + kPadding);
}

void NotesWidget::showScrollBars() {
    scrollShown_ = true;
    scrollShownAt_ = Clock::now();
    requestRedraw();
}

void NotesWidget::resetBlink() {
    blinkStart_ = Clock::now();
    cursorVisible_ = true;
}

// ------------------------------------------------------------------ copy list

void NotesWidget::updateCopyList() {
    copyListDue_.reset();
    // updateCopylistPositions: hide the lines the selection (or caret) touches.
    std::vector<NotesBullet> shown;
    const size_t rangeStart = selectionStart();
    const size_t rangeEnd = selectionEnd();
    for (const NotesBullet& b : bullets_) {
        const bool caretIntersects = rangeEnd > b.start && rangeStart <= b.end;
        if (!caretIntersects) shown.push_back(b);
    }
    if (bullets_.empty()) shown.clear();
    if (shown.size() != shownBullets_.size() ||
        !std::equal(shown.begin(), shown.end(), shownBullets_.begin(), [](const auto& a, const auto& b) {
            return a.start == b.start && a.content == b.content;
        })) {
        shownBullets_ = std::move(shown);
        hoveredCopy_ = -1;
        requestRedraw();
    }
}

int NotesWidget::copyButtonAt(double x, double y) const {
    const Layout l = layout(frame);
    if (!l.view.contains(x, y)) return -1;
    const Rect clip{l.area.x, l.area.y, l.contentWidth, l.contentHeight};  // the Item (clip: true)
    if (!clip.contains(x, y)) return -1;
    for (size_t i = 0; i < l.copyButtons.size(); ++i) {
        if (l.copyButtons[i].rect.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

// ------------------------------------------------------------------ input

void NotesWidget::contentHover(double x, double y, bool inside) {
    pointerX_ = x;
    pointerY_ = y;
    const bool wasInside = pointerInside_;
    pointerInside_ = inside;
    const int hovered = inside && drag_ == Drag::None ? copyButtonAt(x, y) : -1;
    if (hovered != hoveredCopy_) {
        hoveredCopy_ = hovered;
        requestRedraw();
    }
    if (inside != wasInside) requestRedraw();
    if (inside && frame.content.w > 0) {
        const Layout l = layout(frame);
        const bool overBar = (l.verticalScrollable && l.verticalBar.contains(x, y)) ||
                             (l.horizontalScrollable && l.horizontalBar.contains(x, y));
        if (overBar) showScrollBars();  // a hovered ScrollBar is active
    }
}

bool NotesWidget::contentPress(double x, double y, uint32_t button) {
    if (!layout_ || viewWidth_ < 0) relayout(true);
    const Layout l = layout(frame);
    if (button != kOverlayLeftButton) return false;
    if (!l.view.contains(x, y)) return false;
    pointerX_ = x;
    pointerY_ = y;
    // Scroll bars sit above the content.
    if (l.verticalScrollable && l.verticalBar.contains(x, y)) {
        drag_ = Drag::VerticalBar;
        const double track = l.verticalBar.h - 4;
        const double size = l.view.h / l.contentHeight;
        const double range = l.contentHeight - l.view.h;
        const double handleY = l.verticalBar.y + 2 + track * (1 - size) * (range > 0 ? contentY_ / range : 0);
        const double handleH = track * size;
        if (y < handleY || y > handleY + handleH) {
            // A click on the track pages towards it (ScrollBar.increase/decrease by stepSize... page).
            setContentY(contentY_ + (y < handleY ? -l.view.h : l.view.h));
            drag_ = Drag::None;
        } else {
            dragGrab_ = y - handleY;
        }
        showScrollBars();
        return true;
    }
    if (l.horizontalScrollable && l.horizontalBar.contains(x, y)) {
        drag_ = Drag::HorizontalBar;
        const double track = l.horizontalBar.w - 4;
        const double size = l.view.w / l.contentWidth;
        const double range = l.contentWidth - l.view.w;
        const double handleX = l.horizontalBar.x + 2 + track * (1 - size) * (range > 0 ? contentX_ / range : 0);
        const double handleW = track * size;
        if (x < handleX || x > handleX + handleW) {
            setContentX(contentX_ + (x < handleX ? -l.view.w : l.view.w));
            drag_ = Drag::None;
        } else {
            dragGrab_ = x - handleX;
        }
        showScrollBars();
        return true;
    }
    const int copy = copyButtonAt(x, y);
    if (copy >= 0) {
        pressedCopy_ = copy;
        drag_ = Drag::CopyButton;
        requestRedraw();
        return true;
    }
    // The TextArea: focus, then place the cursor / select.
    if (!Rect{l.area.x, l.area.y, l.area.w, l.area.h}.contains(x, y)) return false;
    focused_ = true;
    const Clock::time_point now = Clock::now();
    const bool sameSpot = std::abs(x - lastClickX_) < 5 && std::abs(y - lastClickY_) < 5;
    clickCount_ = (sameSpot && now - lastClick_ < std::chrono::milliseconds(kDoubleClickMs)) ? clickCount_ + 1 : 1;
    if (clickCount_ > 3) clickCount_ = 1;
    lastClick_ = now;
    lastClickX_ = x;
    lastClickY_ = y;
    const size_t position = positionAt(x, y);
    desiredX_.reset();
    if (clickCount_ == 2) {
        // Double click: the word under the pointer.
        size_t start = position;
        size_t end = position;
        const auto wordChar = [this](size_t i) {
            const char c = text_[i];
            return !(c == ' ' || c == '\t' || c == '\n' || c == '\r');
        };
        while (start > 0 && wordChar(prevChar(start))) start = prevChar(start);
        while (end < text_.size() && wordChar(end)) end = nextChar(end);
        anchor_ = start;
        cursor_ = end;
        selectionOriginStart_ = start;
        selectionOriginEnd_ = end;
    } else if (clickCount_ == 3) {
        // Triple click: the paragraph.
        size_t start = position == 0 ? 0 : text_.rfind('\n', position - 1);
        start = (start == std::string::npos || position == 0) ? 0 : start + 1;
        size_t end = text_.find('\n', position);
        if (end == std::string::npos) end = text_.size();
        anchor_ = start;
        cursor_ = end;
        selectionOriginStart_ = start;
        selectionOriginEnd_ = end;
    } else {
        cursor_ = position;
        anchor_ = position;
        selectionOriginStart_ = selectionOriginEnd_ = position;
    }
    drag_ = Drag::Text;
    cursorMoved(false);
    return true;
}

void NotesWidget::contentMotion(double x, double y) {
    pointerX_ = x;
    pointerY_ = y;
    if (!layout_) return;
    const Layout l = layout(frame);
    switch (drag_) {
        case Drag::Text: {
            const size_t position = positionAt(x, y);
            if (position < selectionOriginStart_) {
                anchor_ = selectionOriginEnd_;
                cursor_ = position;
            } else if (position > selectionOriginEnd_) {
                anchor_ = selectionOriginStart_;
                cursor_ = position;
            } else {
                anchor_ = selectionOriginStart_;
                cursor_ = selectionOriginEnd_;
            }
            cursorMoved(false);
            break;
        }
        case Drag::VerticalBar: {
            const double track = l.verticalBar.h - 4;
            const double size = l.view.h / l.contentHeight;
            const double span = track * (1 - size);
            const double range = l.contentHeight - l.view.h;
            if (span > 0) setContentY((y - dragGrab_ - l.verticalBar.y - 2) / span * range);
            showScrollBars();
            break;
        }
        case Drag::HorizontalBar: {
            const double track = l.horizontalBar.w - 4;
            const double size = l.view.w / l.contentWidth;
            const double span = track * (1 - size);
            const double range = l.contentWidth - l.view.w;
            if (span > 0) setContentX((x - dragGrab_ - l.horizontalBar.x - 2) / span * range);
            showScrollBars();
            break;
        }
        case Drag::CopyButton: {
            const int over = copyButtonAt(x, y);
            const int hovered = over == pressedCopy_ ? over : -1;
            if (hovered != hoveredCopy_) {
                hoveredCopy_ = hovered;
                requestRedraw();
            }
            break;
        }
        case Drag::None: break;
    }
}

void NotesWidget::contentRelease(double x, double y, uint32_t button) {
    if (button != kOverlayLeftButton) return;
    if (drag_ == Drag::CopyButton) {
        const int over = copyButtonAt(x, y);
        if (over >= 0 && over == pressedCopy_ && static_cast<size_t>(over) < shownBullets_.size()) {
            // Quickshell.clipboardText = content; justCopied for 700 ms.
            const std::string& content = shownBullets_[static_cast<size_t>(over)].content;
            if (env_.testSpawn) env_.testSpawn({"wl-copy", "--", content});
            else if (host_.copyText) host_.copyText(content);
            justCopied_ = content;
            justCopiedIndex_ = static_cast<size_t>(over);
            justCopiedUntil_ = Clock::now() + std::chrono::milliseconds(kJustCopiedMs);
        }
        pressedCopy_ = -1;
    }
    drag_ = Drag::None;
    contentHover(x, y, frame.content.contains(x, y));
    requestRedraw();
}

void NotesWidget::contentCancel() {
    drag_ = Drag::None;
    pressedCopy_ = -1;
    hoveredCopy_ = -1;
    requestRedraw();
}

void NotesWidget::pressedElsewhere() {
    if (!focused_) return;
    focused_ = false;  // another item took the activeFocus
    requestRedraw();
}

bool NotesWidget::contentWheel(double x, double y, double steps, bool isWheel) {
    if (!layout_) return false;
    const Layout l = layout(frame);
    if (!l.view.contains(x, y) || !l.verticalScrollable) return false;
    setContentY(contentY_ - (isWheel ? steps * kWheelStep : steps));
    showScrollBars();
    return true;
}

void NotesWidget::focusChanged(bool focused) {
    if (windowFocused_ == focused) return;
    windowFocused_ = focused;
    resetBlink();
    requestRedraw();
}

void NotesWidget::paste(const std::string& text) {
    if (!focused_ || text.empty()) return;
    insertText(text);
}

bool NotesWidget::key(uint32_t sym, const std::string& text, KeyModifiers mods) {
    if (!focused_ || !windowFocused_) return false;
    const bool shift = mods.shift;
    const bool ctrl = mods.ctrl;
    switch (sym) {
        case XKB_KEY_Escape: return false;  // OverlayContent closes the overlay
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
            desiredX_.reset();
            if (!shift && cursor_ != anchor_ && !ctrl) setCursor(selectionStart(), false);
            else setCursor(ctrl ? wordLeft(cursor_) : prevChar(cursor_), shift);
            return true;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
            desiredX_.reset();
            if (!shift && cursor_ != anchor_ && !ctrl) setCursor(selectionEnd(), false);
            else setCursor(ctrl ? wordRight(cursor_) : nextChar(cursor_), shift);
            return true;
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up: moveVertical(-1, shift); return true;
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down: moveVertical(1, shift); return true;
        case XKB_KEY_Page_Up:
        case XKB_KEY_KP_Page_Up:
            moveVertical(-std::max(1, static_cast<int>(layout(frame).view.h / lineSpacing_)), shift);
            return true;
        case XKB_KEY_Page_Down:
        case XKB_KEY_KP_Page_Down:
            moveVertical(std::max(1, static_cast<int>(layout(frame).view.h / lineSpacing_)), shift);
            return true;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
            desiredX_.reset();
            setCursor(ctrl ? 0 : lineStartOf(cursor_), shift);
            return true;
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            desiredX_.reset();
            setCursor(ctrl ? text_.size() : lineEndOf(cursor_), shift);
            return true;
        case XKB_KEY_BackSpace:
            if (deleteSelection()) return true;
            if (cursor_ == 0) return true;
            replaceRange(ctrl ? wordLeft(cursor_) : prevChar(cursor_), cursor_, "", false, true);
            return true;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete:
            if (shift && !ctrl) {  // Shift+Delete cuts
                if (cursor_ != anchor_) {
                    if (host_.copyText) host_.copyText(selectedText());
                    deleteSelection();
                }
                return true;
            }
            if (deleteSelection()) return true;
            if (cursor_ >= text_.size()) return true;
            {
                const size_t start = cursor_;
                replaceRange(start, ctrl ? wordRight(cursor_) : nextChar(cursor_), "", false, true);
                cursor_ = anchor_ = start;
            }
            return true;
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            insertText("\n");
            return true;
        case XKB_KEY_Insert:
        case XKB_KEY_KP_Insert:
            if (shift && !ctrl) {
                if (host_.requestPaste) host_.requestPaste();
            } else if (ctrl && !shift && cursor_ != anchor_ && host_.copyText) {
                host_.copyText(selectedText());
            }
            return true;
        default: break;
    }
    if (ctrl && !mods.alt) {
        switch (sym) {
            case XKB_KEY_a:
            case XKB_KEY_A: selectAll(); return true;
            case XKB_KEY_c:
            case XKB_KEY_C:
                if (cursor_ != anchor_ && host_.copyText) host_.copyText(selectedText());
                return true;
            case XKB_KEY_x:
            case XKB_KEY_X:
                if (cursor_ != anchor_) {
                    if (host_.copyText) host_.copyText(selectedText());
                    deleteSelection();
                }
                return true;
            case XKB_KEY_v:
            case XKB_KEY_V:
                if (host_.requestPaste) host_.requestPaste();
                return true;
            case XKB_KEY_z:
                undo();
                return true;
            case XKB_KEY_Z:
            case XKB_KEY_y:
            case XKB_KEY_Y:
                if (sym == XKB_KEY_Z || !shift) redo();
                return true;
            default: return false;
        }
    }
    if (sym == XKB_KEY_Tab || sym == XKB_KEY_KP_Tab) {
        insertText("\t");  // tabChangesFocus: false
        return true;
    }
    if (!text.empty() && !mods.alt && !mods.super) {
        const unsigned char c = static_cast<unsigned char>(text[0]);
        if (c >= 0x20 && c != 0x7f) {
            insertText(text);
            return true;
        }
    }
    return false;
}

// ------------------------------------------------------------------ timers

int NotesWidget::timeoutMs(Clock::time_point now) const {
    long best = -1;
    const auto consider = [&](Clock::time_point due) {
        const long ms = std::max<long>(
            0, static_cast<long>(std::chrono::ceil<std::chrono::milliseconds>(due - now).count()));
        if (best < 0 || ms < best) best = ms;
    };
    if (saveDue_) consider(*saveDue_);
    if (copyListDue_) consider(*copyListDue_);
    if (justCopiedUntil_) consider(*justCopiedUntil_);
    if (focused_ && windowFocused_) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
        if (elapsed < kBlinkStopMs) consider(blinkStart_ + std::chrono::milliseconds((elapsed / kBlinkMs + 1) * kBlinkMs));
    }
    if (scrollShown_) consider(scrollShownAt_ + std::chrono::milliseconds(kScrollBarHideMs));
    return static_cast<int>(best);
}

bool NotesWidget::tick(Clock::time_point now) {
    bool redraw = false;
    if (saveDue_ && now >= *saveDue_) {
        save();
        redraw = true;
    }
    if (copyListDue_ && now >= *copyListDue_) {
        updateCopyList();
        redraw = true;
    }
    if (justCopiedUntil_ && now >= *justCopiedUntil_) {
        justCopiedUntil_.reset();
        justCopied_.clear();
        redraw = true;
    }
    if (focused_ && windowFocused_) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
        const bool visible = elapsed >= kBlinkStopMs || (elapsed / kBlinkMs) % 2 == 0;
        if (visible != cursorVisible_) {
            cursorVisible_ = visible;
            redraw = true;
        }
    }
    if (scrollShown_ && now >= scrollShownAt_ + std::chrono::milliseconds(kScrollBarHideMs)) {
        if (drag_ == Drag::VerticalBar || drag_ == Drag::HorizontalBar) {
            scrollShownAt_ = now;
        } else {
            scrollShown_ = false;
            redraw = true;
        }
    }
    if (redraw) requestRedraw();
    return false;  // requestRedraw() already asks for a full repaint
}

// ------------------------------------------------------------------ drawing

void NotesWidget::drawContent(cairo_t* cr, const OverlayFrame& f, bool) {
    if (!layout_ || viewWidth_ < 0) {
        relayout(true);
        clampScroll();
        updateCopyList();
    }
    const Theme& theme = env_.theme;
    const Layout l = layout(f);
    fillRounded(cr, l.background, theme.rounding.windowRounding - kOverlayPadding, theme.m3("m3surfaceContainer"));

    cairo_save(cr);
    cairo_rectangle(cr, l.view.x, l.view.y, l.view.w, l.view.h);  // ScrollView clip
    cairo_clip(cr);

    const auto showLine = [&](PangoLayout* layout, int index, double top, const Color& color) {
        PangoLayoutLine* line = pango_layout_get_line_readonly(layout, index);
        if (!line) return;
        setColor(cr, color);
        cairo_move_to(cr, l.text.x, top + ascent_);
        pango_cairo_show_layout_line(cr, line);
    };

    if (text_.empty() && placeholder_) {
        const int lines = pango_layout_get_line_count(placeholder_);
        for (int i = 0; i < lines; ++i) {
            showLine(placeholder_, i, l.text.y + i * static_cast<double>(ascent_ + descent_), theme.m3("m3outline"));
        }
    }

    const int lines = layout_ ? pango_layout_get_line_count(layout_) : 0;
    // Selection rectangles (per visual line), then the text; the selected
    // part again in selectedTextColor.
    std::vector<Rect> selection;
    if (cursor_ != anchor_ && layout_) {
        const int start = static_cast<int>(selectionStart());
        const int end = static_cast<int>(selectionEnd());
        for (int i = 0; i < lines; ++i) {
            PangoLayoutLine* line = pango_layout_get_line_readonly(layout_, i);
            const int ls = line->start_index;
            const int le = line->start_index + line->length;
            if (end < ls || start > le || (start == le && le != end)) continue;
            int* ranges = nullptr;
            int count = 0;
            pango_layout_line_get_x_ranges(line, std::max(start, ls), std::min(end, le), &ranges, &count);
            const double top = l.text.y + i * static_cast<double>(lineSpacing_);
            for (int r = 0; r < count; ++r) {
                const double x0 = l.text.x + static_cast<double>(ranges[2 * r]) / PANGO_SCALE;
                const double x1 = l.text.x + static_cast<double>(ranges[2 * r + 1]) / PANGO_SCALE;
                if (x1 > x0) selection.push_back({x0, top, x1 - x0, static_cast<double>(lineSpacing_)});
            }
            g_free(ranges);
        }
        setColor(cr, theme.color("colSecondaryContainer"));
        for (const Rect& r : selection) cairo_rectangle(cr, r.x, r.y, r.w, r.h);
        cairo_fill(cr);
    }
    const double firstVisible = std::floor((l.view.y - l.text.y) / lineSpacing_) - 1;
    const double lastVisible = std::ceil((l.view.bottom() - l.text.y) / lineSpacing_) + 1;
    for (int i = std::max(0, static_cast<int>(firstVisible)); i < lines && i <= lastVisible; ++i) {
        showLine(layout_, i, l.text.y + i * static_cast<double>(lineSpacing_), theme.color("colOnLayer0"));
    }
    if (!selection.empty()) {
        cairo_save(cr);
        for (const Rect& r : selection) cairo_rectangle(cr, r.x, r.y, r.w, r.h);
        cairo_clip(cr);
        for (int i = std::max(0, static_cast<int>(firstVisible)); i < lines && i <= lastVisible; ++i) {
            showLine(layout_, i, l.text.y + i * static_cast<double>(lineSpacing_),
                     theme.m3("m3onSecondaryContainer"));
        }
        cairo_restore(cr);
    }
    // The cursor (1 px, the text colour) while the TextArea has activeFocus.
    if (focused_ && windowFocused_ && cursorVisible_) {
        const Rect c = positionToRectangle(cursor_);
        setColor(cr, theme.color("colOnLayer0"));
        cairo_rectangle(cr, l.area.x + c.x, l.area.y + c.y, 1, c.h);
        cairo_fill(cr);
    }

    // Copy buttons (z: 5) in the clipped Item over the text.
    if (!l.copyButtons.empty()) {
        cairo_save(cr);
        cairo_rectangle(cr, l.area.x, l.area.y, l.contentWidth, l.contentHeight);
        cairo_clip(cr);
        const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.normal, 0);
        for (size_t i = 0; i < l.copyButtons.size(); ++i) {
            const Rect& b = l.copyButtons[i].rect;
            const Color hover = theme.color("colLayer1Hover");
            const Color rest = Color::transparentize(hover, 1);
            contentFx.rippleButton(cr, fxKey(0, i), b, b.h / 2, rest,
                                   hoveredCopy_ == static_cast<int>(i) ? hover : rest, theme.color("colLayer1Active"),
                                   pressedCopy_ == static_cast<int>(i), pressX, pressY, theme);
            const bool copied = justCopiedUntil_ && justCopiedIndex_ == i && justCopied_ == l.copyButtons[i].content;
            const char* icon = copied ? "check" : "content_copy";
            const double iw = qtSymbolWidth(env_.measurer, icon, iconStyle);
            const double ih = textHeight(env_.measurer, iconStyle);
            // contentItem: an Item centred in the padded area; the symbol centred on it.
            const Rect box{b.x + qtCenterOffset(b.w, iw), b.y + qtCenterOffset(b.h, ih), iw, ih};
            drawText(cr, icon, iconStyle, box, theme.color("colOnLayer1"), HAlign::Left, false);
        }
        cairo_restore(cr);
    }

    // ScrollBars (Basic: shown while active, 0.75 opacity).
    const bool hoveredV = pointerInside_ && l.verticalScrollable && l.verticalBar.contains(pointerX_, pointerY_);
    const bool hoveredH = pointerInside_ && l.horizontalScrollable && l.horizontalBar.contains(pointerX_, pointerY_);
    const Color mid{0xbd / 255.0, 0xbd / 255.0, 0xbd / 255.0, 1};
    const Color dark{0x9f / 255.0, 0x9f / 255.0, 0x9f / 255.0, 1};
    if (l.verticalScrollable && (scrollShown_ || hoveredV || drag_ == Drag::VerticalBar)) {
        const double track = l.verticalBar.h - 4;
        const double size = l.view.h / l.contentHeight;
        const double range = l.contentHeight - l.view.h;
        const double y = l.verticalBar.y + 2 + track * (1 - size) * (range > 0 ? contentY_ / range : 0);
        fillRounded(cr, {l.verticalBar.x + 2, y, 6, track * size}, 3,
                    withAlpha(drag_ == Drag::VerticalBar ? dark : mid, 0.75));
    }
    if (l.horizontalScrollable && (scrollShown_ || hoveredH || drag_ == Drag::HorizontalBar)) {
        const double track = l.horizontalBar.w - 4;
        const double size = l.view.w / l.contentWidth;
        const double range = l.contentWidth - l.view.w;
        const double x = l.horizontalBar.x + 2 + track * (1 - size) * (range > 0 ? contentX_ / range : 0);
        fillRounded(cr, {x, l.horizontalBar.y + 2, track * size, 6}, 3,
                    withAlpha(drag_ == Drag::HorizontalBar ? dark : mid, 0.75));
    }
    cairo_restore(cr);

    // statusLabel: right-aligned, trailing spaces included.
    const std::string status = statusText();
    const TextStyle statusStyle = styledText(theme, status, theme.pixelSize.small);
    const double sw = env_.measurer.naturalWidth(status, statusStyle);
    drawText(cr, status, statusStyle, {l.status.right() - sw, l.status.y, sw, l.status.h}, theme.color("colSubtext"),
             HAlign::Left, false);
}

}  // namespace codenamemeep
