#include "overview/searchview.h"

#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>
#include <regex>

#include "sidebar/converter.h"
#include "ui/paint.h"

namespace codenamemeep {
namespace {

constexpr double kShapeSize = 39;  // MaterialSymbol 22's implicitHeight (27) + padding 6 * 2
constexpr double kButton = 40;
constexpr double kSpacing = 6;
constexpr double kListMargin = 10;
constexpr double kListSpacing = 2;
constexpr double kItemMargin = 10;   // horizontalMargin
constexpr double kItemPadding = 10;  // buttonHorizontalPadding
constexpr double kItemVPadding = 6;  // buttonVerticalPadding
constexpr double kActionSize = 34;
constexpr double kThumbMaxW = 320;  // a clipboard picture's row
constexpr double kThumbMaxH = 96;
constexpr double kThumbGap = 4;
// ShapeCanvas.animation: M3 expressive fast spatial.
const std::vector<double> kMorphCurve{0.42, 1.67, 0.21, 0.90, 1, 1};
constexpr int kMorphMs = 350;
constexpr double kSpinMs = 12000;

// QQuickGridLayoutEngine snaps to the pixel grid; a half pixel goes down the page.
double snap(double v) {
    return std::floor(v + 0.5);
}
double rowCenter(double parent, double item) {
    return snap((parent - item) / 2);
}

std::vector<std::string> urlsIn(const std::string& text) {
    static const std::regex re(R"(https?:\/\/[^\s<>"{}|\\^`\[\]]+)", std::regex::icase);
    std::vector<std::string> out;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), re); it != std::sregex_iterator(); ++it) {
        const std::string url = it->str();
        if (url.find("\xE2\x80\xA6") == std::string::npos) out.push_back(url);  // elided: invalid
    }
    return out;
}

std::string domainOf(const std::string& url) {
    static const std::regex re(R"(^(?:https?:\/\/)?(?:www\.)?([^\/]+))");
    std::smatch m;
    return std::regex_search(url, m, re) ? m[1].str() : std::string();
}

bool printable(const std::string& text) {
    return text.size() >= 1 && static_cast<unsigned char>(text[0]) >= 0x20 && text != "\x7f";
}

TextStyle kEmojiStyle(const Theme& theme, const std::string& text) {
    return styledText(theme, text, std::round(theme.pixelSize.larger / 1.17));
}

}  // namespace

SearchPrefixLook searchPrefixLook(const std::string& t, const LauncherPrefixes& p) {
    const auto starts = [&t](const std::string& prefix) { return t.rfind(prefix, 0) == 0; };
    // An empty prefix matches everything, as JS startsWith("") does.
    if (starts(kInstallPrefix)) return {MaterialShapeKind::Gem, "download"};
    if (starts(p.action)) return {MaterialShapeKind::Pill, "settings_suggest"};
    if (starts(p.app)) return {MaterialShapeKind::Clover4Leaf, "apps"};
    if (starts(p.clipboard)) return {MaterialShapeKind::Gem, "content_paste_search"};
    if (starts(p.emojis)) return {MaterialShapeKind::Sunny, "add_reaction"};
    if (starts(p.math)) return {MaterialShapeKind::PuffyDiamond, "calculate"};
    if (starts(p.shellCommand)) return {MaterialShapeKind::PixelCircle, "terminal"};
    if (starts(p.webSearch)) return {MaterialShapeKind::SoftBurst, "travel_explore"};
    return {MaterialShapeKind::Cookie7Sided, "search"};
}

SearchView::SearchView(PanelUi& ui, Env env, std::unique_ptr<LauncherSearch> search)
    : ui_(ui), env_(std::move(env)), search_(std::move(search)) {
    width_.jump(ui_.theme.sizes.searchWidthCollapsed);
    morphProgress_.jump(1);
    musicProgress_.jump(1);
}

void SearchView::opened(bool cancel, Clock::time_point now) {
    if (cancel) {
        // cancelSearch(): the text stays, selected; the query empties.
        selectAll_ = !edit_.empty();
        search_->setQuery("", now);
        animateWidth_ = true;
    }
    focused_ = true;
    listFocused_ = false;
    blink_ = now;
    resultsChanged(now);
}

void SearchView::setSearchingText(const std::string& text, Clock::time_point now) {
    edit_.setText(text);
    edit_.setCursor(text.size());
    selectAll_ = false;
    textEdited(now);
    current_ = 0;  // focusFirstItem()
}

void SearchView::setFocused(bool focused) {
    focused_ = focused;
    blink_ = Clock::now();
}

double SearchView::fieldWidth(Clock::time_point now) const {
    return width_.value(now);
}

double SearchView::contentWidth(Clock::time_point now) const {
    // searchBar: leftMargin 10, the shape, field, two buttons (the last with
    // rightMargin 4), spacing 6, rightMargin 4.
    return 10 + kShapeSize + kSpacing + fieldWidth(now) + kSpacing + kButton + kSpacing + kButton + 4 + 4;
}

double SearchView::listHeight() const {
    return std::min(kListMax, contentHeight_ + 2 * kListMargin);
}

double SearchView::targetHeight() const {
    const double content = kBarHeight + 2 * kVerticalPadding + (showResults() ? 1 + listHeight() : 0);
    return content + kVerticalPadding * 2 + ui_.theme.sizes.elevationMargin * 2;
}

double SearchView::width(Clock::time_point now) const {
    return contentWidth(now) + ui_.theme.sizes.elevationMargin * 2;
}

double SearchView::height(Clock::time_point now) const {
    (void)now;
    return targetHeight();
}

size_t SearchView::shownCount() const {
    return std::min(limit_, search_->results().size());
}

double SearchView::rowHeight(const LauncherResult& r, bool selected) const {
    (void)selected;
    const Theme& theme = ui_.theme;
    const TextMeasurer& m = ui_.measurer;
    double icon = 0;
    switch (r.iconType) {
        case ResultIcon::System: icon = 35; break;
        case ResultIcon::Material: icon = m.lineHeight(materialSymbol(theme, 30, 0)); break;
        case ResultIcon::Text: icon = m.lineHeight(styledText(theme, r.iconName, theme.pixelSize.larger)); break;
        case ResultIcon::None: break;
    }
    double column = 0;
    const std::string& type = r.type.empty() ? std::string() : r.type;
    if (!type.empty() && type != "App") column += m.lineHeight(styledText(theme, type, theme.pixelSize.smaller));
    ClipImage image;
    if (!r.rawValue.empty() && parseClipImage(r.rawValue, image)) {
        // The picture stands where the name would; its metadata joins the type.
        double w = 0, h = 0;
        image.fit(kThumbMaxW, kThumbMaxH, w, h);
        return std::max(column + kThumbGap + h, r.actions.empty() ? 0 : kActionSize) + 2 * kItemVPadding;
    }
    TextStyle name = styledText(theme, "x", theme.pixelSize.small);
    if (r.monospace) name.family = theme.fontFamily.monospace;
    column += m.lineHeight(name);
    double actions = r.actions.empty() ? 0 : kActionSize;
    return std::max({icon, column, actions}) + 2 * kItemVPadding;
}

void SearchView::layoutRows() {
    rows_.clear();
    const size_t n = shownCount();
    rows_.reserve(n);
    double y = 0;
    for (size_t i = 0; i < n; ++i) {
        const double h = rowHeight(search_->results()[i], false);
        rows_.push_back({y, h});
        y += h + (i + 1 < n ? kListSpacing : 0);
    }
    contentHeight_ = y;
}

void SearchView::resultsChanged(Clock::time_point now) {
    // onResultsChanged: the first 15, then everything after a quiet 200 ms.
    seen_ = search_->generation();
    limit_ = kTypingResultLimit;
    debounceDue_ = now + std::chrono::milliseconds(kTypingDebounceMs);
    current_ = 0;
    layoutRows();
    ui_.dirty = true;
}

void SearchView::textEdited(Clock::time_point now) {
    const std::string& text = edit_.text();
    blink_ = now;
    // onTextChanged: LauncherSearch.query = text
    search_->setQuery(text, now);
    const SearchPrefixLook look = searchPrefixLook(search_->query(), search_->config().prefix);
    if (look.shape != shape_) {
        // The morph starts from what is drawn now.
        morph_.emplace(shape_, look.shape);
        shape_ = look.shape;
        morphProgress_.jump(0);
        morphProgress_.animateTo(1, kMorphMs, kMorphCurve, now);
    }
    const double target = search_->query().empty() ? ui_.theme.sizes.searchWidthCollapsed : ui_.theme.sizes.searchWidth;
    if (animateWidth_) width_.animateTo(target, 300, ui_.theme.animation.elementMove.bezier, now);
    else width_.jump(target);
    if (search_->generation() != seen_) resultsChanged(now);
    ui_.dirty = true;
}

void SearchView::activate(size_t index) {
    const auto& results = search_->results();
    if (index >= results.size()) return;
    auto execute = results[index].execute;  // the overview (and this) goes away first
    env_.close();
    if (execute) execute();
}

void SearchView::ensureVisible(size_t index) {
    if (index >= rows_.size()) return;
    const double view = listHeight();
    const double top = rows_[index].y + kListMargin;
    const double bottom = top + rows_[index].h;
    if (top < scroll_.target) scroll_.target = top - kListMargin;
    else if (bottom > scroll_.target + view) scroll_.target = bottom + kListMargin - view;
}

bool SearchView::key(uint32_t keysym, const std::string& text, KeyModifiers mods, Clock::time_point now) {
    blink_ = now;
    ui_.dirty = true;
    const std::string before = edit_.text();
    const auto edited = [&] {
        if (edit_.text() != before) textEdited(now);
    };
    if (keysym == XKB_KEY_Escape) return false;  // the Column's Keys handler closes the overview
    if (listFocused_) return listKey(keysym, text, mods, now);
    switch (keysym) {
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            // onAccepted: the first result, whatever is current.
            if (shownCount() > 0) activate(0);
            return true;
        case XKB_KEY_Tab:
            if (!search_->results().empty()) {
                const std::string name = search_->results()[0].name;
                edit_.setText(name);
                edit_.setCursor(name.size());
                selectAll_ = false;
                edited();
            }
            return true;
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down:
            // Focus moves on to the list, whose onFocusChanged makes the
            // second result current.
            if (shownCount() > 0) {
                listFocused_ = true;
                current_ = std::min(1, static_cast<int>(shownCount()) - 1);
                ensureVisible(static_cast<size_t>(current_));
            }
            return true;
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up:
            return true;
        case XKB_KEY_BackSpace:
            if (selectAll_) edit_.clear();
            else mods.ctrl ? edit_.deleteWordBackward() : edit_.backspace();
            selectAll_ = false;
            edited();
            return true;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete:
            if (selectAll_) edit_.clear();
            else mods.ctrl ? edit_.deleteWordForward() : edit_.deleteForward();
            selectAll_ = false;
            edited();
            return true;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
            if (selectAll_) edit_.setCursor(0);
            else mods.ctrl ? edit_.moveWordLeft() : edit_.moveLeft();
            selectAll_ = false;
            return true;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
            if (selectAll_) edit_.setCursor(edit_.text().size());
            else mods.ctrl ? edit_.moveWordRight() : edit_.moveRight();
            selectAll_ = false;
            return true;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
            edit_.moveHome();
            selectAll_ = false;
            return true;
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            edit_.moveEnd();
            selectAll_ = false;
            return true;
        case XKB_KEY_a:
        case XKB_KEY_A:
            if (mods.ctrl && !mods.alt) {
                selectAll_ = !edit_.empty();
                return true;
            }
            break;
        case XKB_KEY_v:
        case XKB_KEY_V:
            if (mods.ctrl && !mods.alt) {
                if (env_.requestPaste) env_.requestPaste();
                return true;
            }
            break;
        case XKB_KEY_Insert:
            if (mods.shift && env_.requestPaste) env_.requestPaste();
            return true;
        default:
            break;
    }
    if (mods.ctrl || mods.alt || mods.super || !printable(text)) return false;
    if (selectAll_) edit_.clear();
    selectAll_ = false;
    if (edit_.text().size() + text.size() <= 4096) edit_.insert(text);
    edited();
    current_ = 0;
    return true;
}

// The list has the focus: the ListView's and SearchItem's keys, and the
// SearchWidget's handler that sends typing back to the field.
bool SearchView::listKey(uint32_t keysym, const std::string& text, KeyModifiers mods, Clock::time_point now) {
    const auto& results = search_->results();
    const size_t n = shownCount();
    switch (keysym) {
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            if (static_cast<size_t>(current_) < n) activate(static_cast<size_t>(current_));
            return true;
        case XKB_KEY_Tab:
            if (!results.empty() && static_cast<size_t>(current_) < results.size()) {
                const std::string name = results[static_cast<size_t>(current_)].name;
                listFocused_ = false;  // focusSearchInput()
                edit_.setText(name);
                edit_.setCursor(name.size());
                selectAll_ = false;
                textEdited(now);
            }
            return true;
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down:
            if (static_cast<size_t>(current_) + 1 < n) ++current_;
            ensureVisible(static_cast<size_t>(current_));
            return true;
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up:
            if (current_ > 0) {
                --current_;
                ensureVisible(static_cast<size_t>(current_));
            } else {
                listFocused_ = false;  // KeyNavigation.up: searchBar
            }
            return true;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete:
            // Shift+Delete: the item's "Delete" action (clipboard entries).
            if (mods.shift && !mods.ctrl && static_cast<size_t>(current_) < n) {
                for (const LauncherResult& a : results[static_cast<size_t>(current_)].actions) {
                    if (a.name == ui_.tr("Delete") && a.execute) {
                        auto run = a.execute;
                        run();
                        break;
                    }
                }
            }
            return true;
        case XKB_KEY_BackSpace: {
            // A character (or word, with Ctrl) before the cursor; the cursor
            // ends up at the end.
            listFocused_ = false;
            selectAll_ = false;
            const std::string before = edit_.text();
            mods.ctrl ? edit_.deleteWordBackward() : edit_.backspace();
            edit_.setCursor(edit_.text().size());
            if (edit_.text() != before) textEdited(now);
            return true;
        }
        default:
            break;
    }
    if (mods.ctrl || mods.alt || mods.super || !printable(text) || text.size() > 4) return false;
    // Inserted at the field's cursor, the selection kept out of it.
    listFocused_ = false;
    selectAll_ = false;
    if (edit_.text().size() + text.size() <= 4096) edit_.insert(text);
    textEdited(now);
    current_ = 0;  // focusFirstItem()
    return true;
}

void SearchView::paste(const std::string& text, Clock::time_point now) {
    std::string line;
    for (char c : text) line += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
    while (!line.empty() && line.back() == ' ' && (text.back() == '\n' || text.back() == '\r')) line.pop_back();
    if (line.empty()) return;
    const std::string before = edit_.text();
    if (selectAll_) edit_.clear();
    selectAll_ = false;
    if (edit_.text().size() + line.size() <= 4096) edit_.insert(line);
    if (edit_.text() != before) textEdited(now);
}

void SearchView::tick(Clock::time_point now) {
    search_->tick(now);
    if (search_->generation() != seen_) resultsChanged(now);
    if (debounceDue_ && now >= *debounceDue_) {
        debounceDue_.reset();
        limit_ = search_->results().size();
        layoutRows();
        ui_.dirty = true;
    }
}

int SearchView::timeoutMs(Clock::time_point now) const {
    int t = search_->timeoutMs(now);
    const auto until = [&](Clock::time_point due) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(due - now).count();
        const int v = static_cast<int>(std::max<long long>(0, ms));
        t = t < 0 ? v : std::min(t, v);
    };
    if (debounceDue_) until(*debounceDue_);
    if (focused_) {
        // The cursor blinks every 500 ms from the last edit.
        const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(now - blink_).count();
        until(now + std::chrono::milliseconds(500 - since % 500));
    }
    return t;
}

bool SearchView::cursorChanged(Clock::time_point now) const {
    const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(now - blink_).count();
    const bool visible = focused_ && (since / 500) % 2 == 0;
    return visible != cursorDrawn_;
}

bool SearchView::animating(Clock::time_point now) const {
    return width_.running(now) || morphProgress_.running(now) || musicProgress_.running(now) ||
           (env_.songRecRunning && env_.songRecRunning());
}

void SearchView::draw(double rx, double ry, Clock::time_point now) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    if (search_->generation() != seen_) resultsChanged(now);
    const double rootW = width(now);
    const double contentW = contentWidth(now);
    const double margin = theme.sizes.elevationMargin;
    const double barH = kBarHeight;
    const double implicitH = barH + 2 * kVerticalPadding + (showResults() ? 1 + listHeight() : 0);
    // Behavior on implicitHeight: while there are results.
    static const AnimationSpec kAtOnce{};
    const double contentH = ui_.fx.value(fxKey(kSearchHeight), implicitH,
                                         showResults() ? theme.animation.elementMove : kAtOnce);
    const Rect content{rx + qtCenterOffset(rootW, contentW), ry + margin, contentW, contentH};
    const double radius = barH / 2 + kVerticalPadding;

    drawShadow(cr, content, radius, theme.color("colShadow"), margin * 0.9);
    fillRounded(cr, content, radius, theme.color("colBackgroundSurfaceContainer"));
    ui_.pushClip(content, radius);
    // The ColumnLayout is centred in the background (anchors.horizontalCenter).
    const double columnX = content.x + qtCenterOffset(contentW, contentW);
    drawBar({columnX + 10, content.y + kVerticalPadding, contentW - 14, barH}, now);
    if (showResults()) {
        const double sepY = content.y + barH + 2 * kVerticalPadding;
        cairo_rectangle(cr, columnX, sepY, contentW, 1);
        setColor(cr, theme.color("colOutlineVariant"));
        cairo_fill(cr);
        const Rect list{columnX, sepY + 1, contentW, listHeight()};
        const double offset = ui_.scroll(fxKey(kSearchList), scroll_, list, contentHeight_ + 2 * kListMargin);
        ui_.pushClip(list);
        const double top = list.y + kListMargin - offset;
        for (size_t i = 0; i < rows_.size(); ++i) {
            const Rect r{list.x, top + rows_[i].y, list.w, rows_[i].h};
            if (r.bottom() < list.y || r.y > list.bottom()) continue;
            drawRow(i, r, list.y, list.bottom());
        }
        ui_.popClip();
    }
    ui_.popClip();
}

void SearchView::drawBar(const Rect& bar, Clock::time_point now) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    // The search icon: MaterialShapeWrappedMaterialSymbol, the shape morphing.
    const Rect shape{bar.x, bar.y + rowCenter(bar.h, kShapeSize), kShapeSize, kShapeSize};
    const double progress = morphProgress_.value(now);
    cairo_new_path(cr);
    if (morph_ && progress < 1) appendShapeCubics(cr, morph_->asCubics(progress), shape);
    else appendShapeCubics(cr, materialShapeCubics(shape_), shape);
    setColor(cr, theme.color("colSecondaryContainer"));
    cairo_fill(cr);
    const SearchPrefixLook look = searchPrefixLook(search_->query(), search_->config().prefix);
    drawSymbol(cr, look.symbol, theme, theme.pixelSize.huge, shape, theme.color("colOnSecondaryContainer"));

    const double fieldW = fieldWidth(now);
    const Rect field{shape.right() + kSpacing, bar.y + 4, fieldW, 40};
    drawField(field, now);

    // Google Lens: IconToolbarButton.
    const Rect lens{field.right() + kSpacing, bar.y + 4, kButton, kButton};
    Zone lensZone;
    lensZone.id = fxKey(kSearchLens);
    lensZone.rect = lens;
    lensZone.tooltip = ui_.tr("Google Lens");
    lensZone.click = [this] {
        env_.close();
        if (env_.regionSearch) env_.regionSearch();
    };
    ui_.button(std::move(lensZone), {withAlpha(theme.color("colLayer1Hover"), 0), theme.color("colLayer1Hover"),
                                     theme.color("colLayer1Active"), kButton / 2});
    drawSymbol(cr, "image_search", theme, 22, lens, theme.color("colOnSurfaceVariant"));

    // Recognize music: its background is a MaterialShape.
    const Rect music{lens.right() + kSpacing, bar.y + 4, kButton, kButton};
    const FxKey musicId = fxKey(kSearchMusic);
    const bool toggled = env_.songRecRunning && env_.songRecRunning();
    const bool hovered = ui_.hovered(musicId);
    const bool down = ui_.down(musicId);
    const MaterialShapeKind wanted = down ? (toggled ? MaterialShapeKind::Circle : MaterialShapeKind::Square)
                                          : (toggled ? MaterialShapeKind::SoftBurst : MaterialShapeKind::Circle);
    if (wanted != musicShape_) {
        musicMorph_.emplace(musicShape_, wanted);
        musicShape_ = wanted;
        musicProgress_.jump(0);
        musicProgress_.animateTo(1, kMorphMs, kMorphCurve, now);
    }
    if (toggled) {
        if (musicSpin_ == Clock::time_point{}) musicSpin_ = now;  // RotationAnimation from 0
        musicAngle_ = std::fmod(std::chrono::duration<double, std::milli>(now - musicSpin_).count() / kSpinMs, 1) * 360;
    } else {
        musicSpin_ = {};  // it stops where it is
    }
    const Color high = theme.color("colSurfaceContainerHigh");
    const Color target = toggled ? (hovered ? theme.color("colPrimaryHover") : theme.color("colPrimary"))
                                 : (hovered ? high : withAlpha(high, 0));
    const Color musicColor = ui_.fx.color(fxKey(kSearchMusicColor), target, theme.animation.elementMoveFast);
    if (musicColor.a > 0) {
        const double p = musicProgress_.value(now);
        const std::vector<ShapeCubic> cubics =
            musicMorph_ && p < 1 ? musicMorph_->asCubics(p) : materialShapeCubics(musicShape_);
        cairo_save(cr);
        cairo_translate(cr, music.cx(), music.cy());
        cairo_rotate(cr, musicAngle_ * M_PI / 180);
        cairo_translate(cr, -music.cx(), -music.cy());
        cairo_new_path(cr);
        appendShapeCubics(cr, cubics, music);
        setColor(cr, musicColor);
        cairo_fill(cr);
        cairo_restore(cr);
    }
    Zone musicZone;
    musicZone.id = musicId;
    musicZone.rect = music;
    musicZone.tooltip = ui_.tr("Recognize music");
    musicZone.click = [this] {
        if (env_.toggleSongRec) env_.toggleSongRec();
    };
    ui_.add(std::move(musicZone));
    drawSymbol(cr, "music_cast", theme, 22, music,
               toggled ? theme.color("colOnPrimary") : theme.color("colOnSurfaceVariant"));
}

void SearchView::drawField(const Rect& r, Clock::time_point now) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    fillRounded(cr, r, r.h / 2, theme.color("colLayer1"));
    Zone zone;
    zone.id = fxKey(kSearchField);
    zone.rect = r;
    zone.press = [this] {
        listFocused_ = false;
        selectAll_ = false;
        focused_ = true;
        blink_ = Clock::now();
    };
    ui_.add(std::move(zone));

    const TextStyle style = styledText(theme, "x", theme.pixelSize.small);
    const double lineH = ui_.measurer.lineHeight(style);
    // TextField: padding 10; the Basic style's leftPadding is padding + 4. The
    // line sits a pixel under the centre (measured against the QML).
    const Rect inner{r.x + 14, r.y + 10, r.w - 24, r.h - 20};
    const Rect line{inner.x, inner.y + std::ceil((inner.h - lineH) / 2), inner.w, lineH};
    ui_.pushClip({r.x, r.y, r.w, r.h});
    const std::string& text = edit_.text();
    if (text.empty()) {
        drawTextOnQtBaseline(cr, ui_.measurer, ui_.tr("Search, calculate or run"), style, line, theme.color("colSubtext"));
    } else {
        if (selectAll_ && !listFocused_) {
            const double w = ui_.measurer.naturalWidth(text, style);
            cairo_rectangle(cr, line.x, line.y, w, lineH);
            setColor(cr, theme.color("colSecondaryContainer"));
            cairo_fill(cr);
        }
        drawTextOnQtBaseline(cr, ui_.measurer, text, style, line,
                             selectAll_ && !listFocused_ ? theme.color("colOnSecondaryContainer") : theme.color("colOnLayer1"));
    }
    const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(now - blink_).count();
    cursorDrawn_ = focused_ && !listFocused_ && ui_.active && (since / 500) % 2 == 0;
    if (cursorDrawn_) {
        const double at = ui_.measurer.naturalWidth(text.substr(0, edit_.cursor()), style);
        cairo_rectangle(cr, std::round(line.x + at), line.y, 1, lineH);
        setColor(cr, theme.color("colOnLayer1"));
        cairo_fill(cr);
    }
    ui_.popClip();
}

namespace {

// StyledText with StyledText markup: the matched characters underlined in
// colPrimary, elided on the right; the baseline where Qt puts it.
void drawName(cairo_t* cr, const TextMeasurer& m, const std::string& text, const TextStyle& style, const Rect& box,
              const Color& color, const std::vector<bool>& marks, const Color& markColor) {
    if (text.empty() || box.w <= 0) return;
    PangoLayout* layout = makeLayout(cr, text, style);
    pango_layout_set_width(layout, static_cast<int>(box.w * PANGO_SCALE));
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    bool any = false;
    for (bool b : marks) any = any || b;
    if (any) {
        PangoAttrList* attrs = pango_attr_list_new();
        for (size_t i = 0; i < marks.size();) {
            if (!marks[i]) {
                ++i;
                continue;
            }
            size_t j = i + 1;
            // A whole UTF-8 sequence, and a run of marked ones.
            while (j < marks.size() && (marks[j] || (static_cast<unsigned char>(text[j]) & 0xC0) == 0x80)) ++j;
            PangoAttribute* u = pango_attr_underline_new(PANGO_UNDERLINE_SINGLE);
            u->start_index = static_cast<guint>(i);
            u->end_index = static_cast<guint>(j);
            pango_attr_list_insert(attrs, u);
            const auto c16 = [](double v) { return static_cast<guint16>(std::clamp(v, 0.0, 1.0) * 65535); };
            PangoAttribute* fg = pango_attr_foreground_new(c16(markColor.r), c16(markColor.g), c16(markColor.b));
            fg->start_index = u->start_index;
            fg->end_index = u->end_index;
            pango_attr_list_insert(attrs, fg);
            i = j;
        }
        pango_layout_set_attributes(layout, attrs);
        pango_attr_list_unref(attrs);
    }
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    const double baseline = pango_layout_get_baseline(layout) / static_cast<double>(PANGO_SCALE);
    const double qtBaseline = std::round(box.y + (box.h - m.lineHeight(style)) / 2 + m.ascent(style));
    cairo_save(cr);
    setColor(cr, color);
    cairo_move_to(cr, std::round(box.x - logical.x), qtBaseline - baseline);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

}  // namespace

void SearchView::drawRow(size_t index, const Rect& r, double listTop, double listBottom) {
    const Theme& theme = ui_.theme;
    cairo_t* cr = ui_.cr;
    const TextMeasurer& m = ui_.measurer;
    const LauncherResult& e = search_->results()[index];
    const FxKey id = fxKey(kSearchRow, index);
    const bool hovered = ui_.hovered(id);
    const bool focus = static_cast<int>(index) == current_;
    const bool selected = hovered || focus;
    const bool down = ui_.down(id) || (keyboardDown_ && focus);

    // RippleButton: background inset by horizontalMargin, radius normal.
    const Rect bg{r.x + kItemMargin, r.y, r.w - 2 * kItemMargin, r.h};
    const Color container = theme.color("colPrimaryContainer");
    const Color rest = down ? theme.color("colPrimaryContainerActive") : selected ? container : withAlpha(container, 0);
    Zone zone;
    zone.id = id;
    // Only what the list shows can be hovered or clicked.
    zone.rect = {bg.x, std::max(r.y, listTop), bg.w, std::min(r.bottom(), listBottom) - std::max(r.y, listTop)};
    zone.click = [this, index] { activate(index); };
    ui_.button(std::move(zone), {rest, container, theme.color("colPrimaryContainerActive"), static_cast<double>(theme.rounding.normal)});

    const Color foreground = selected ? theme.color("colOnPrimaryContainer") : theme.m3("m3onSurface");
    const bool hasIcon = e.iconType != ResultIcon::None;
    const double spacing = hasIcon ? 10 : 0;
    const double left = r.x + kItemMargin + kItemPadding;
    const double right = r.right() - kItemMargin - kItemPadding;

    // Widths from the right: the action buttons, then "Open" while selected.
    const size_t actionCount = std::min<size_t>(e.actions.size(), 4);
    const double actionsW = actionCount ? actionCount * kActionSize + (actionCount - 1) * 4 : 0;
    const TextStyle verbStyle = styledText(theme, e.verb, theme.pixelSize.normal);
    const double verbW = selected ? std::ceil(m.naturalWidth(e.verb, verbStyle)) : 0;
    double iconW = 0;
    double iconH = 0;
    TextStyle bigText = styledText(theme, e.iconName, theme.pixelSize.larger);
    switch (e.iconType) {
        case ResultIcon::System: iconW = iconH = 35; break;
        case ResultIcon::Material: {
            const TextStyle s = materialSymbol(theme, 30, 0);
            iconW = std::ceil(qtSymbolWidth(m, e.iconName, s));
            iconH = m.lineHeight(s);
            break;
        }
        case ResultIcon::Text:
            // Qt draws a colour emoji at the pixel size (19 px of ink); Pango
            // scales the strike by the font's height (1.17 em): 16 px here.
            // Qt's box stays: its advance (21 at 19 px) and line height.
            iconW = std::ceil(m.naturalWidth(e.iconName, kEmojiStyle(theme, e.iconName))) + 1;
            iconH = m.lineHeight(bigText);
            break;
        case ResultIcon::None: break;
    }
    double x = left;
    const double actionsX = snap(right - actionsW);
    const double verbX = selected ? snap(actionsX - spacing - verbW) : actionsX;
    const double columnX = snap(x + iconW + spacing);
    const double columnW = std::max(0.0, (selected ? verbX : actionsX) - spacing - columnX);

    // Icon
    if (e.iconType == ResultIcon::System) {
        const Rect icon{x, r.y + rowCenter(r.h, 35), 35, 35};
        if (env_.icon) {
            if (cairo_surface_t* s = env_.icon(e.iconName, 35 * env_.scale, true)) {
                const double sw = cairo_image_surface_get_width(s);
                const double sh = cairo_image_surface_get_height(s);
                cairo_save(cr);
                cairo_translate(cr, icon.x, icon.y);
                cairo_scale(cr, icon.w / sw, icon.h / sh);
                cairo_set_source_surface(cr, s, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
                cairo_paint(cr);
                cairo_restore(cr);
            }
        }
    } else if (e.iconType == ResultIcon::Material) {
        drawSymbol(cr, e.iconName, theme, 30, {x, r.y + rowCenter(r.h, iconH), iconW, iconH}, foreground);
    } else if (e.iconType == ResultIcon::Text) {
        const TextStyle emoji = kEmojiStyle(theme, e.iconName);
        const double h = m.lineHeight(emoji);
        drawTextOnQtBaseline(cr, m, e.iconName, emoji, {x, r.y + rowCenter(r.h, iconH) + qtCenterOffset(iconH, h), iconW, h},
                             foreground);
    }

    // The text column: type, then the name row.
    const bool showType = !e.type.empty() && e.type != "App";
    ClipImage image;
    const bool picture = !e.rawValue.empty() && parseClipImage(e.rawValue, image);
    const std::string typeText = picture ? e.type + " \xC2\xB7 " + image.label() : e.type;
    const TextStyle typeStyle = styledText(theme, typeText, theme.pixelSize.smaller);
    const double typeH = showType ? m.lineHeight(typeStyle) : 0;
    TextStyle nameStyle = styledText(theme, e.name, theme.pixelSize.small);
    if (e.monospace) nameStyle.family = theme.fontFamily.monospace;
    const double nameH = m.lineHeight(nameStyle);
    double thumbW = 0, thumbH = 0;
    if (picture) image.fit(std::min(kThumbMaxW, columnW), kThumbMaxH, thumbW, thumbH);
    const double columnH = picture ? typeH + kThumbGap + thumbH : typeH + nameH;
    const double columnY = r.y + rowCenter(r.h, columnH);
    if (showType) {
        drawTextOnQtBaseline(cr, m, typeText, typeStyle, {columnX, columnY, columnW, typeH},
                             selected ? theme.color("colOnPrimaryContainer") : theme.color("colSubtext"));
    }
    double nameX = columnX;
    const std::string query = cleanOnePrefix(search_->query(), search_->config().prefix.all());
    // Favicons for links (not when the query is the name).
    if (!picture && query != e.name && env_.favicon) {
        for (const std::string& url : urlsIn(e.name)) {
            const double size = nameH;
            if (cairo_surface_t* s = env_.favicon(domainOf(url), static_cast<int>(std::ceil(size * env_.scale)))) {
                const double sw = cairo_image_surface_get_width(s);
                cairo_save(cr);
                cairo_arc(cr, nameX + size / 2, columnY + typeH + size / 2, size / 2, 0, 2 * M_PI);
                cairo_clip(cr);
                cairo_translate(cr, nameX, columnY + typeH);
                cairo_scale(cr, size / sw, size / sw);
                cairo_set_source_surface(cr, s, 0, 0);
                cairo_paint(cr);
                cairo_restore(cr);
            }
            nameX += size + 5;
        }
    }
    const Rect nameBox{nameX, columnY + typeH, std::max(0.0, columnX + columnW - nameX), nameH};
    std::vector<bool> marks;
    if (!selected && !e.monospace) marks = highlightedBytes(e.name, query);
    if (picture) {
        const Rect thumb{columnX, columnY + typeH + kThumbGap, thumbW, thumbH};
        // Work safety's blur: a few pixels, stretched.
        const int scale = std::max(1, env_.scale);
        const int maxW = e.blurImage ? 12 : static_cast<int>(thumbW) * scale;
        const int maxH = e.blurImage ? 12 : static_cast<int>(thumbH) * scale;
        const double radius = std::min<double>(theme.rounding.small, std::min(thumb.w, thumb.h) / 2);
        fillRounded(cr, thumb, radius, theme.color("colSurfaceContainerHigh"));
        if (cairo_surface_t* s = search_->thumbnail(image, maxW, maxH)) drawThumbnail(cr, s, thumb, radius);
        else drawSymbol(cr, "image", theme, theme.pixelSize.huge, thumb, theme.color("colSubtext"));
    } else {
        drawName(cr, m, e.name, nameStyle, nameBox, foreground, marks, theme.color("colPrimary"));
    }

    // "Open" while selected.
    if (selected && verbW > 0) {
        const double h = m.lineHeight(verbStyle);
        // A pixel under rowCenter, where the QML's Text lands.
        drawTextOnQtBaseline(cr, m, e.verb, verbStyle, {verbX, r.y + rowCenter(r.h, h) + 1, verbW, h},
                             theme.color("colOnPrimaryContainer"));
    }

    // Up to four action buttons, from the top (topMargin 6).
    for (size_t i = 0; i < actionCount; ++i) {
        const LauncherResult& a = e.actions[i];
        const Rect b{actionsX + i * (kActionSize + 4), r.y + kItemVPadding, kActionSize, kActionSize};
        Zone az;
        az.id = fxKey(kSearchAction, index, i);
        az.rect = b;
        az.parent = id;
        az.tooltip = a.name;
        az.click = [execute = a.execute] {
            if (execute) execute();
        };
        ui_.button(std::move(az), {withAlpha(theme.color("colLayer1Hover"), 0), theme.color("colSecondaryContainerHover"),
                                   theme.color("colSecondaryContainerActive"), static_cast<double>(theme.rounding.small), true});
        if (a.iconType == ResultIcon::Material || a.iconName.empty()) {
            drawSymbol(cr, a.iconName.empty() ? "video_settings" : a.iconName, theme, theme.pixelSize.hugeass, b,
                       foreground);
        } else if (env_.icon) {
            if (cairo_surface_t* s = env_.icon(a.iconName, 20 * env_.scale, false)) {
                const double sw = cairo_image_surface_get_width(s);
                const double sh = cairo_image_surface_get_height(s);
                const Rect ir{b.x + qtCenterOffset(b.w, 20), b.y + qtCenterOffset(b.h, 20), 20, 20};
                cairo_save(cr);
                cairo_translate(cr, ir.x, ir.y);
                cairo_scale(cr, ir.w / sw, ir.h / sh);
                cairo_set_source_surface(cr, s, 0, 0);
                cairo_paint(cr);
                cairo_restore(cr);
            }
        }
    }
}

}  // namespace codenamemeep
