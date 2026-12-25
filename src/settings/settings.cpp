#include "settings/settings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

#include <cairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "foundation/i18n.h"
#include "overlay/appicons.h"
#include "settings/about.h"
#include "settings/pages.h"
#include "settings/interfacepage.h"
#include "settings/hyprpages.h"
#include "overlay/util.h"
#include "sidebar/converter.h"  // qtCenterOffset, qtSymbolWidth

namespace codenamemeep {

namespace {

using Clock = std::chrono::steady_clock;

constexpr double kPad = 8;             // root.contentPadding
constexpr double kTitlebarHeight = 35;  // max(title 28, the 35 px close button)
constexpr double kRailExpanded = 150;  // navRailWrapper: navRail.expanded ? 150 : fab.baseSize
constexpr double kFabSize = 56;
constexpr double kItemSize = 56;      // NavigationRailButton.baseSize
constexpr double kHighlightHeight = 32;  // baseHighlightHeight
// StyledFlickable's wheel (fasterTouchpadScroll off: Flickable's own): a
// 120-unit notch flicks at maxVelocity / 4 (875 px/s), and notches while it
// still moves add up to maximumFlickVelocity (3500). Measured against Qt 6 in
// the rig: one notch travels 72 px, two quick ones 240, three 545, so the
// deceleration is 875^2 / (2 * 72) px/s^2.
constexpr double kWheelVelocity = 875;
constexpr double kWheelMaxVelocity = 3500;
constexpr double kWheelDeceleration = kWheelVelocity * kWheelVelocity / (2 * 72.0);

double lerp(double a, double b, double t) {
    return a + (b - a) * t;
}

Rect lerpRect(const Rect& a, const Rect& b, double t) {
    return {lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.w, b.w, t), lerp(a.h, b.h, t)};
}

// A symbol box centred in `outer` the way anchors.centerIn places it.
Rect centeredSymbol(const TextMeasurer& m, const std::string& icon, const TextStyle& style, const Rect& outer) {
    const double w = qtSymbolWidth(m, icon, style);
    const double h = textHeight(m, style);
    return {outer.x + qtCenterOffset(outer.w, w), outer.y + qtCenterOffset(outer.h, h), w, h};
}

// A Button's MaterialSymbol contentItem: the Basic style's 6 px padding sets
// its height, anchors.centerIn its position.
Rect buttonSymbol(const TextMeasurer& m, const std::string& icon, const TextStyle& style, const Rect& button) {
    const double w = qtSymbolWidth(m, icon, style);
    const double h = std::max(0.0, button.h - 12);
    return {button.x + qtCenterOffset(button.w, w), button.y + qtCenterOffset(button.h, h), w, h};
}

// Draws `text` in `box`, rotated by `degrees` around the box centre.
void drawRotated(cairo_t* cr, const std::string& text, const TextStyle& style, const Rect& box, const Color& color,
                 double degrees) {
    if (degrees == 0) {
        drawText(cr, text, style, box, color, HAlign::Left, false);
        return;
    }
    cairo_save(cr);
    cairo_translate(cr, box.cx(), box.cy());
    cairo_rotate(cr, degrees * M_PI / 180);
    drawText(cr, text, style, {-box.w / 2, -box.h / 2, box.w, box.h}, color, HAlign::Left, false);
    cairo_restore(cr);
}

enum RailFx : unsigned { kFxClose, kFxExpand, kFxFab, kFxTab, kFxTabIcon, kFxTabFill };  // a: tab

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::unique_ptr<SettingsPage> makePage(int index, const SettingsEnv& env, SettingsHost& host) {
    if (index == 4) return makeInterfacePage(env, host);
    if (index == 7) return makeDisplaysPage(env, host);
    if (index == 8) return makeKeybindsPage(env, host);
    if (index == 9) return std::make_unique<AboutPage>(env, host);
    return makeFormPage(index, env, host);
}

}  // namespace

const std::vector<SettingsPageInfo>& settingsPages() {
    static const std::vector<SettingsPageInfo> pages = {
        {"Quick", "instant_mix", 0, "quick"},
        {"General", "browse", 0, "general"},
        {"Bar", "toast", 180, "bar"},
        {"Background", "texture", 0, "background"},
        {"Interface", "bottom_app_bar", 0, "interface"},
        {"Services", "settings", 0, "services"},
        {"Advanced", "construction", 0, "advanced"},
        {"Displays", "monitor", 0, "displays"},
        {"Keybinds", "keyboard", 0, "keybinds"},
        {"About", "info", 0, "about"},
    };
    return pages;
}

std::optional<int> settingsPageIndex(const std::string& name) {
    const std::vector<SettingsPageInfo>& pages = settingsPages();
    if (!name.empty() && std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const int index = std::stoi(name);
        if (index >= 0 && index < static_cast<int>(pages.size())) return index;
        return std::nullopt;
    }
    const std::string wanted = lower(name);
    for (size_t i = 0; i < pages.size(); ++i) {
        if (wanted == pages[i].key || wanted == lower(pages[i].name)) return static_cast<int>(i);
    }
    return std::nullopt;
}

Color kdeLinkColor(const std::filesystem::path& kdeglobals) {
    const Color fallback{41 / 255.0, 128 / 255.0, 185 / 255.0, 1};  // Breeze's ForegroundLink, #2980b9
    auto ini = readIni(kdeglobals);
    const std::string value = ini["Colors:View"]["ForegroundLink"];
    if (value.empty()) return fallback;
    if (value.front() == '#') {
        Color parsed;
        return Color::parse(value, parsed) ? parsed : fallback;
    }
    // "r,g,b"
    std::istringstream in(value);
    int rgb[3] = {0, 0, 0};
    char comma = 0;
    if (!(in >> rgb[0] >> comma >> rgb[1] >> comma >> rgb[2])) return fallback;
    return {rgb[0] / 255.0, rgb[1] / 255.0, rgb[2] / 255.0, 1};
}

// ------------------------------------------------------------------ ContentPage

std::string SettingsPage::tr(const char* text) const {
    return env_.translation ? env_.translation->tr(text) : std::string(text);
}

void SettingsPage::setViewport(const Rect& viewport) {
    viewport_ = viewport;
    contentY_ = std::clamp(contentY_, 0.0, maxContentY());
}

SettingsPage::Geometry SettingsPage::geometry() {
    Geometry g;
    const double width = forceWidth() ? baseWidth() : std::max(baseWidth(), columnImplicitWidth());
    const double x = viewport_.x + qtCenterOffset(viewport_.w, width);
    const double y = viewport_.y + 20 - contentY_;  // anchors.margins: 20 (top)
    const double height = layoutColumn(x, y, width);
    g.column = {x, y, width, height};
    g.contentHeight = height + 100;  // bottomContentPadding
    // StyledScrollBar: 8 px wide at the right edge, rounding.normal padding.
    g.scrollTrack = {viewport_.right() - 8, viewport_.y, 8, viewport_.h};
    if (g.contentHeight > viewport_.h && viewport_.h > 0) {
        const double pad = env_.theme.rounding.normal;
        const double trackH = std::max(0.0, viewport_.h - 2 * pad);
        const double size = viewport_.h / g.contentHeight;
        g.handle = {g.scrollTrack.x + 2, viewport_.y + pad + trackH * (contentY_ / g.contentHeight), 4, trackH * size};
    }
    return g;
}

double SettingsPage::maxContentY() {
    const Geometry g = geometry();
    return std::max(0.0, g.contentHeight - viewport_.h);
}

void SettingsPage::scrollTo(double y) {
    contentY_ = std::clamp(y, 0.0, maxContentY());
}

void SettingsPage::advanceFlick(Clock::time_point now) {
    if (velocity_ == 0) return;
    const double dt = std::chrono::duration<double>(now - flickAt_).count();
    flickAt_ = now;
    if (dt <= 0) return;
    const double speed = std::abs(velocity_);
    const double t = std::min(dt, speed / kWheelDeceleration);  // until it stops
    const double dir = velocity_ > 0 ? 1 : -1;
    const double before = contentY_;
    scrollTo(contentY_ + dir * (speed * t - kWheelDeceleration * t * t / 2));
    const double left = speed - kWheelDeceleration * t;
    const bool atEnd = dir > 0 ? contentY_ >= maxContentY() : contentY_ <= 0;
    velocity_ = left <= 0 || atEnd ? 0 : dir * left;
    if (contentY_ != before) columnHover(hoverX_, hoverY_);  // the content moved under the pointer
}

void SettingsPage::draw(cairo_t* cr, int scale, Clock::time_point now) {
    advanceFlick(now);
    const Geometry g = geometry();
    cairo_save(cr);
    cairo_rectangle(cr, viewport_.x, viewport_.y, viewport_.w, viewport_.h);  // clip: true
    cairo_clip(cr);
    fx_.begin(now);
    drawColumn(cr, scale);
    fx_.end();
    // Shown (0.5) while the scroll bar is hovered or pressed and the content overflows.
    if (g.handle.h > 0 && (scrollHovered_ || scrollPressed_)) {
        fillRounded(cr, g.handle, 2, withAlpha(env_.theme.color("colOnSurfaceVariant"), 0.5));
    }
    cairo_restore(cr);
}

bool SettingsPage::hover(double x, double y) {
    hoverX_ = x;
    hoverY_ = y;
    const Geometry g = geometry();
    const bool overBar = g.handle.h > 0 && g.scrollTrack.contains(x, y);
    scrollHovered_ = overBar;
    columnHover(x, y);
    return true;
}

bool SettingsPage::press(double x, double y, uint32_t button) {
    const Geometry g = geometry();
    if (button == kSettingsLeftButton && g.handle.h > 0 && g.scrollTrack.contains(x, y)) {
        scrollPressed_ = true;
        if (y >= g.handle.y && y < g.handle.bottom()) {
            scrollGrabOffset_ = y - g.handle.y;
        } else {
            // A press on the track moves the handle under the pointer.
            scrollGrabOffset_ = g.handle.h / 2;
            motion(x, y);
        }
        return true;
    }
    columnPress(x, y, button);
    return true;
}

bool SettingsPage::motion(double x, double y) {
    if (scrollPressed_) {
        const Geometry g = geometry();
        const double pad = env_.theme.rounding.normal;
        const double trackH = std::max(1.0, viewport_.h - 2 * pad);
        const double handleY = y - scrollGrabOffset_ - (viewport_.y + pad);
        scrollTo(handleY / trackH * g.contentHeight);
        return true;
    }
    return hover(x, y);
}

bool SettingsPage::release(double x, double y, uint32_t button) {
    if (scrollPressed_ && button == kSettingsLeftButton) {
        scrollPressed_ = false;
        hover(x, y);
        return true;
    }
    columnRelease(x, y, button);
    return true;
}

bool SettingsPage::wheel(double x, double y, double dy, bool discrete) {
    if (!viewport_.contains(x, y)) return false;
    if (columnWheel(x, y, dy, discrete)) return true;
    const double before = contentY_;
    if (discrete) {
        const Clock::time_point now = Clock::now();
        advanceFlick(now);
        const double dir = dy > 0 ? 1 : -1;
        if (velocity_ * dir > 0) {
            velocity_ = dir * std::min(std::abs(velocity_) + kWheelVelocity, kWheelMaxVelocity);
        } else {
            velocity_ = dir * kWheelVelocity;
        }
        flickAt_ = now;
        if ((dir < 0 && contentY_ <= 0) || (dir > 0 && contentY_ >= maxContentY())) velocity_ = 0;
        return velocity_ != 0;
    }
    scrollTo(contentY_ + dy);
    if (contentY_ == before) return false;
    columnHover(x, y);  // the content moved under the pointer
    return true;
}

void SettingsPage::leave() {
    hoverX_ = hoverY_ = -1;
    scrollHovered_ = false;
    columnHover(-1, -1);
}

// ------------------------------------------------------------------ window

SettingsWindow::SettingsWindow(const SettingsEnv& env, SettingsHost host, int initialPage)
    : env_(env), host_(std::move(host)) {
    const int count = static_cast<int>(settingsPages().size());
    currentPage_ = shownPage_ = std::clamp(initialPage, 0, count - 1);
    page_ = makePage(shownPage_, env_, host_);
    measureLabels();
    const bool e = expanded();
    railWidth_.jump(e ? kRailExpanded : kFabSize);
    railProgress_.jump(e ? 1 : 0);
    expandRotation_.jump(e ? 0 : -180);
    highlightTop_.jump(kItemSize * currentPage_ + (e ? 0 : (kItemSize - kHighlightHeight) / 2));
    const TextStyle style = styledText(env_.theme, fabText(), 14);
    fabReveal_.jump(e ? env_.measurer.naturalWidth(fabText(), style) + 5 + (kFabSize - 26) / 2 : 0);
}

SettingsWindow::~SettingsWindow() = default;

std::string SettingsWindow::tr(const char* text) const {
    return env_.translation ? env_.translation->tr(text) : std::string(text);
}

std::string SettingsWindow::fabText() const {
    return fabJustCopied_ ? tr("Path copied") : tr("Config file");
}

double SettingsWindow::tabTextWidth(int index) const {
    return tabTextWidths_[static_cast<size_t>(index)];
}

// The rail labels' widths, measured once (and again when the config changes)
// instead of on every pointer motion.
void SettingsWindow::measureLabels() {
    tabTextWidths_.clear();
    for (const SettingsPageInfo& page : settingsPages()) {
        const std::string name = tr(page.name);
        tabTextWidths_.push_back(env_.measurer.naturalWidth(name, styledText(env_.theme, name, 14)));
    }
}

bool SettingsWindow::expanded() const {
    return expandedOverride_ ? *expandedOverride_ : width_ > 900;
}

void SettingsWindow::retargetFab(Clock::time_point now) {
    // Revealer: reveal ? text + elementSpacing + horizontalMargins : 0 (elementMoveEnter).
    const std::string text = fabText();
    const double target = expanded() ? env_.measurer.naturalWidth(text, styledText(env_.theme, text, 14)) + 5 +
                                           (kFabSize - 26) / 2
                                     : 0;
    fabReveal_.animateTo(target, env_.theme.animation.elementMoveEnter, now);
}

void SettingsWindow::resize(int width, int height) {
    const bool before = expanded();
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    if (expanded() != before) {
        animateExpanded(Clock::now());  // the `root.width > 900` binding flipped
    }
}

void SettingsWindow::animateExpanded(Clock::time_point now) {
    const bool e = expanded();
    const AnimationSpec& fast = env_.theme.animation.elementMoveFast;
    railWidth_.animateTo(e ? kRailExpanded : kFabSize, fast, now);
    railProgress_.animateTo(e ? 1 : 0, fast, now);
    expandRotation_.animateTo(e ? 0 : -180, fast, now);
    animateHighlight(now);
    retargetFab(now);
}

// NavigationRailTabArray highlight: topMargin itemHeight * currentIndex (+ the
// collapsed offset), Behavior with expressiveFastSpatial (350 ms).
void SettingsWindow::animateHighlight(Clock::time_point now) {
    const double top = kItemSize * currentPage_ + (expanded() ? 0 : (kItemSize - kHighlightHeight) / 2);
    highlightTop_.animateTo(top, 350, env_.theme.animationCurves.expressiveFastSpatial, now);
}

void SettingsWindow::toggleExpanded() {
    expandedOverride_ = !expanded();  // parent.expanded = !parent.expanded (breaks the width binding)
    animateExpanded(Clock::now());
}

void SettingsWindow::showPage(int index) {
    if (index == shownPage_) return;  // the same Loader.source: nothing reloads
    shownPage_ = index;
    page_.reset();  // Loader.source changed: the old page is destroyed first
    page_ = makePage(index, env_, host_);
}

void SettingsWindow::startSwitch(Clock::time_point now) {
    if (switch_ != Switch::Idle) showPage(currentPage_);  // switchAnim.complete()
    switch_ = Switch::FadeOut;
    switchStart_ = now;
}

void SettingsWindow::setCurrentPage(int index) {
    const int count = static_cast<int>(settingsPages().size());
    if (index < 0 || index >= count || index == currentPage_) return;
    const Clock::time_point now = Clock::now();
    currentPage_ = index;
    animateHighlight(now);
    startSwitch(now);
}

void SettingsWindow::syncPage(Clock::time_point now) {
    if (switch_ == Switch::FadeOut && now - switchStart_ >= std::chrono::milliseconds(animationMs(100))) {
        showPage(currentPage_);  // PropertyAction source + topMargin 20
        switch_ = Switch::FadeIn;
        switchStart_ += std::chrono::milliseconds(animationMs(100));
    }
    if (switch_ == Switch::FadeIn && now - switchStart_ >= std::chrono::milliseconds(animationMs(200))) switch_ = Switch::Idle;
}

SettingsLayout SettingsWindow::layout(Clock::time_point now) const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    const double W = width_;
    const double H = height_;
    SettingsLayout l;

    // Title bar (Config.options.windows.showTitlebar / centerTitle).
    l.titlebar = env_.config.getBool("windows.showTitlebar", true);
    if (l.titlebar) {
        const TextStyle titleStyle{theme.fontFamily.title, static_cast<double>(theme.pixelSize.title),
                                   theme.variableAxes.title};
        const std::string title = tr("Settings");
        const double tw = m.naturalWidth(title, titleStyle);
        const double th = textHeight(m, titleStyle);
        const bool center = env_.config.getBool("windows.centerTitle", true);
        const double tx = center ? kPad + qtCenterOffset(W - 2 * kPad, std::ceil(tw)) : kPad + 12;
        l.title = {tx, kPad + qtCenterOffset(kTitlebarHeight, th), tw, th};
        l.close = {W - kPad - 35, kPad, 35, 35};
        l.closeSymbol = buttonSymbol(m, "close", materialSymbol(theme, 20, 0), l.close);
    }
    const double rowY = l.titlebar ? kPad + kTitlebarHeight + 5 : kPad;
    const double rowH = std::max(0.0, H - kPad - rowY);

    // Navigation rail.
    const bool e = expanded();
    const double railW = railWidth_.value(now);
    const double railY = rowY + 5;
    l.railWrapper = {kPad + 5, railY, railW, std::max(0.0, rowH - 10)};
    l.expand = {kPad + 5 + 8, railY, 40, 40};
    l.expandSymbol = buttonSymbol(m, e ? "menu_open" : "menu", materialSymbol(theme, 24, 0), l.expand);
    l.expandRotation = expandRotation_.value(now);

    const double reveal = std::max(0.0, fabReveal_.value(now));
    const double fabW = e ? std::max(26 + reveal + 20, kFabSize) : kFabSize;
    l.fab = {kPad + 5, railY + 40 + 10, cell(fabW), kFabSize};
    const double margins = (kFabSize - 26) / 2;
    l.fabIcon = {l.fab.x + margins, l.fab.y + qtCenterOffset(kFabSize, 32), 26, 32};
    const std::string fab = fabText();
    const TextStyle fabStyle = styledText(theme, fab, 14);
    const double fabTextH = textHeight(m, fabStyle);
    l.fabReveal = {l.fabIcon.right(), l.fab.y + qtCenterOffset(kFabSize, fabTextH), reveal, fabTextH};
    l.fabText = {l.fabReveal.x + 5, l.fabReveal.y, m.naturalWidth(fab, fabStyle), fabTextH};

    // NavigationRailTabArray (Layout.topMargin 25).
    l.tabTop = l.fab.bottom() + 10 + 25;
    const std::vector<SettingsPageInfo>& pages = settingsPages();
    const double p = std::clamp(railProgress_.value(now), 0.0, 1.0);
    double columnW = kFabSize;
    std::vector<double> textWidths;
    for (size_t i = 0; i < pages.size(); ++i) {
        textWidths.push_back(tabTextWidth(static_cast<int>(i)));
        if (e) columnW = std::max(columnW, cell(kItemSize + 20 + textWidths.back()));
    }
    if (e) columnW = std::max({columnW, l.fab.w, 8.0 + 40});
    // The buttons close up (to 48 px) when the window is too short for 56 each.
    const double step = std::clamp((height_ - kPad - l.tabTop) / static_cast<double>(pages.size()), 48.0, kItemSize);
    for (size_t i = 0; i < pages.size(); ++i) {
        const double by = l.tabTop + step * static_cast<double>(i);
        const double tw = textWidths[i];
        SettingsRailButton b;
        b.visualWidth = e ? kItemSize + 20 + tw : kItemSize;
        b.hit = {kPad + 5, by, columnW, step};
        const Rect iconBox{kPad + 5, by + (step - kHighlightHeight) / 2, kItemSize, kHighlightHeight};
        const TextStyle symbolStyle = materialSymbol(theme, 24, 0);
        b.symbol = centeredSymbol(m, pages[i].icon, symbolStyle, iconBox);
        const TextStyle textStyle = styledText(theme, pages[i].name, 14);
        const double th = textHeight(m, textStyle);
        const Rect textCollapsed{jsRound(iconBox.cx() - tw / 2), iconBox.bottom() + 2, tw, th};
        const Rect textExpanded{iconBox.right(), iconBox.y + qtCenterOffset(kHighlightHeight, th), tw, th};
        b.text = lerpRect(textCollapsed, textExpanded, p);
        const Rect bgCollapsed = iconBox;
        const Rect bgExpanded{kPad + 5, by, kItemSize + 20 + tw, step};
        b.background = lerpRect(bgCollapsed, bgExpanded, p);
        l.tabs.push_back(b);
    }
    const SettingsRailButton& current = l.tabs[static_cast<size_t>(currentPage_)];
    // (The highlight's tween runs in 56 px steps.)
    l.highlight = {kPad + 5, l.tabTop + highlightTop_.value(now) * step / kItemSize, current.visualWidth,
                   e ? step : kHighlightHeight};

    // Content container and the page Loader.
    const double contentX = kPad + 5 + railW + 5 + kPad;
    l.content = {contentX, rowY, std::max(0.0, W - kPad - contentX), rowH};
    double topMargin = 0;
    l.pageOpacity = 1;
    if (switch_ == Switch::FadeOut && animationsEnabled()) {
        const double t = std::chrono::duration<double, std::milli>(now - switchStart_).count() / 100;
        l.pageOpacity = 1 - splineEase(theme.animationCurves.emphasizedFirstHalf, std::clamp(t, 0.0, 1.0));
    } else if (switch_ == Switch::FadeIn && animationsEnabled()) {
        const double t = std::chrono::duration<double, std::milli>(now - switchStart_).count() / 200;
        const double eased = splineEase(theme.animationCurves.emphasizedLastHalf, std::clamp(t, 0.0, 1.0));
        l.pageOpacity = eased;
        topMargin = 20 * (1 - eased);
    }
    l.page = {l.content.x, l.content.y + topMargin, l.content.w, std::max(0.0, l.content.h - topMargin)};
    return l;
}

SettingsWindow::Hit SettingsWindow::hitAt(double x, double y, Clock::time_point now) const {
    const SettingsLayout l = layout(now);
    if (l.titlebar && l.close.contains(x, y)) return {Target::Close, -1};
    if (l.expand.contains(x, y)) return {Target::Expand, -1};
    if (l.fab.contains(x, y)) return {Target::Fab, -1};
    for (size_t i = 0; i < l.tabs.size(); ++i) {
        if (l.tabs[i].hit.contains(x, y)) return {Target::Tab, static_cast<int>(i)};
    }
    if (page_ && l.page.contains(x, y)) return {Target::Page, -1};
    return {};
}

void SettingsWindow::draw(cairo_t* cr, int scale, Clock::time_point now) {
    syncPage(now);
    const Theme& theme = env_.theme;
    const SettingsLayout l = layout(now);
    const Hit hover = pointerInside_ ? hitAt(pointerX_, pointerY_, now) : Hit{};
    const auto isHovered = [&](Target t, int index = -1) { return hover.target == t && hover.index == index; };
    const auto isDown = [&](Target t, int index = -1) {
        return pressedButton_ == kSettingsLeftButton && pressed_.target == t && pressed_.index == index;
    };
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const Color hoverColor = theme.color("colLayer1Hover");
    const Color clear = Color::transparentize(hoverColor, 1);
    const Color rippleColor = theme.color("colLayer1Active");
    fx_.begin(now);

    // color: Appearance.m3colors.m3background
    setColor(cr, theme.m3("m3background"));
    cairo_paint(cr);

    if (l.titlebar) {
        const TextStyle titleStyle{theme.fontFamily.title, static_cast<double>(theme.pixelSize.title),
                                   theme.variableAxes.title};
        drawText(cr, tr("Settings"), titleStyle, l.title, theme.color("colOnLayer0"), HAlign::Left, false);
        fx_.rippleButton(cr, fxKey(kFxClose), l.close, theme.rounding.full, clear,
                         isHovered(Target::Close) ? hoverColor : clear, rippleColor, isDown(Target::Close), pressX_,
                         pressY_, theme);
        drawText(cr, "close", materialSymbol(theme, 20, 0), l.closeSymbol, theme.m3("m3onBackground"), HAlign::Left,
                 false);
    }

    // NavigationRailExpandButton (the whole button rotates; its background is a circle).
    const bool e = expanded();
    fx_.rippleButton(cr, fxKey(kFxExpand), l.expand, theme.rounding.full, clear,
                     isHovered(Target::Expand) ? hoverColor : clear, rippleColor, isDown(Target::Expand), pressX_,
                     pressY_, theme);
    drawRotated(cr, e ? "menu_open" : "menu", materialSymbol(theme, 24, 0), l.expandSymbol,
                theme.color("colOnLayer1"), l.expandRotation);

    // FloatingActionButton
    const Color fabRest = theme.color("colPrimaryContainer");
    fx_.rippleButton(cr, fxKey(kFxFab), l.fab, kFabSize / 14 * 4, fabRest,
                     isHovered(Target::Fab) ? theme.color("colPrimaryContainerHover") : fabRest,
                     theme.color("colPrimaryContainerActive"), isDown(Target::Fab), pressX_, pressY_, theme);
    const Color onFab = theme.color("colOnPrimaryContainer");
    drawText(cr, fabJustCopied_ ? "check" : "edit", materialSymbol(theme, 26, 0), l.fabIcon, onFab, HAlign::Left,
             false);
    if (l.fabReveal.w > 0) {
        cairo_save(cr);
        cairo_rectangle(cr, l.fabReveal.x, l.fabReveal.y, l.fabReveal.w, l.fabReveal.h);  // Revealer clip
        cairo_clip(cr);
        const std::string text = fabText();
        drawText(cr, text, styledText(theme, text, 14), l.fabText, onFab, HAlign::Left, false);
        cairo_restore(cr);
    }

    // The moving highlight, then the buttons.
    fillRounded(cr, l.highlight, theme.rounding.full, theme.color("colSecondaryContainer"));
    const std::vector<SettingsPageInfo>& pages = settingsPages();
    for (size_t i = 0; i < l.tabs.size(); ++i) {
        const SettingsRailButton& b = l.tabs[i];
        const int index = static_cast<int>(i);
        const bool toggled = index == currentPage_;
        const bool hovered = isHovered(Target::Tab, index);
        const bool down = isDown(Target::Tab, index);
        // showToggledHighlight: false -> the toggled button stays transparent.
        // (NavigationRailButton is a TabButton: its colours fade, no ripple.)
        const Color tabRest = Color::transparentize(toggled ? theme.color("colSecondaryContainer") : hoverColor, 1);
        const Color tabColor = toggled ? tabRest : down ? rippleColor : hovered ? hoverColor : tabRest;
        fillRounded(cr, b.background, theme.rounding.full, fx_.color(fxKey(kFxTab, i), tabColor, fast));
        const Color iconColor = fx_.color(
            fxKey(kFxTabIcon, i), toggled ? theme.m3("m3onSecondaryContainer") : theme.color("colOnLayer1"), fast);
        // `Behavior on fill`: the filled glyph fades in over the outline.
        const double fill = std::clamp(fx_.value(fxKey(kFxTabFill, i), toggled ? 1 : 0, fast), 0.0, 1.0);
        const int weight = (toggled || hovered) ? 600 : 400;
        if (fill < 1) {
            drawRotated(cr, pages[i].icon, materialSymbol(theme, 24, 0, weight), b.symbol, iconColor,
                        pages[i].iconRotation);
        }
        if (fill > 0) {
            drawRotated(cr, pages[i].icon, materialSymbol(theme, 24, 1, weight), b.symbol, withAlpha(iconColor, fill),
                        pages[i].iconRotation);
        }
        const std::string name = tr(pages[i].name);
        drawText(cr, name, styledText(theme, name, 14), b.text, theme.color("colOnLayer1"), HAlign::Left, false);
    }

    // Content container: m3surfaceContainerLow, radius windowRounding - contentPadding.
    fillRounded(cr, l.content, theme.rounding.windowRounding - kPad, theme.m3("m3surfaceContainerLow"));
    if (page_ && l.pageOpacity > 0) {
        page_->setViewport(l.page);
        if (l.pageOpacity < 1) cairo_push_group(cr);
        page_->draw(cr, scale, now);
        if (l.pageOpacity < 1) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, l.pageOpacity);
        }
        page_->drawPopups(cr, {0, 0, static_cast<double>(width_), static_cast<double>(height_)});
    }

    // StyledToolTip of the FAB while hovered.
    if (isHovered(Target::Fab)) {
        drawToolTip(cr, theme, tr("Open the shell config file\nAlternatively right-click to copy path"), l.fab,
                    {0, 0, static_cast<double>(width_), static_cast<double>(height_)});
    }
    fx_.end();
}

bool SettingsWindow::pointerMotion(double x, double y) {
    pointerX_ = x;
    pointerY_ = y;
    pointerInside_ = true;
    if (page_) {
        page_->setViewport(layout(Clock::now()).page);
        if (pressed_.target == Target::Page || hitAt(x, y, Clock::now()).target == Target::Page) {
            page_->motion(x, y);
        } else {
            page_->leave();
        }
    }
    return true;
}

void SettingsWindow::pointerLeave() {
    pointerInside_ = false;
    pointerX_ = pointerY_ = -1;
    if (page_) page_->leave();
}

bool SettingsWindow::press(double x, double y, uint32_t button) {
    pointerMotion(x, y);
    const Clock::time_point now = Clock::now();
    const Hit hit = hitAt(x, y, now);
    pressed_ = hit;
    pressedButton_ = button;
    pressX_ = x;
    pressY_ = y;
    switch (hit.target) {
        case Target::Expand:
            if (button == kSettingsLeftButton) toggleExpanded();  // downAction
            break;
        case Target::Fab:
            if (button == kSettingsLeftButton) {
                host_.openUrl(env_.configFile.string());  // downAction: Qt.openUrlExternally(config.json)
            } else if (button == kSettingsRightButton) {
                host_.copyText(env_.configFile.string());  // altAction: copy the path
                fabJustCopied_ = true;
                fabRevertAt_ = now + std::chrono::milliseconds(1500);  // revertTextTimer.restart()
                retargetFab(now);
            }
            break;
        case Target::Tab:
            if (button == kSettingsLeftButton) setCurrentPage(hit.index);  // onPressed
            break;
        case Target::Page:
            page_->setViewport(layout(now).page);
            page_->press(x, y, button);
            break;
        case Target::Close:
        case Target::None:
            break;
    }
    return true;
}

bool SettingsWindow::release(double x, double y, uint32_t button) {
    const Hit was = pressed_;
    pressed_ = {};
    pressedButton_ = 0;
    // RippleButton: the MouseArea's onReleased clicks wherever the pointer is.
    if (was.target == Target::Close && button == kSettingsLeftButton) {
        host_.close();
        return true;
    }
    if (was.target == Target::Page && page_) {
        page_->setViewport(layout(Clock::now()).page);
        page_->release(x, y, button);
    }
    return true;
}

bool SettingsWindow::wheel(double dy, bool discrete) {
    if (!page_ || !pointerInside_) return false;
    page_->setViewport(layout(Clock::now()).page);
    return page_->wheel(pointerX_, pointerY_, dy, discrete);
}

void SettingsWindow::paste(const std::string& text) {
    if (page_) page_->paste(text);
}

bool SettingsWindow::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    // A focused field takes the keys first (Ctrl+PageUp/Down/Tab still switch pages).
    if (page_ && page_->textFocused() && !(mods.ctrlOnly() && (keysym == XKB_KEY_Page_Down || keysym == XKB_KEY_Page_Up ||
                                                                 keysym == XKB_KEY_Tab))) {
        if (page_->key(keysym, utf8, mods)) return true;
    }
    // `event.modifiers === Qt.ControlModifier`: Control alone.
    if (!mods.ctrlOnly()) return false;
    const int count = static_cast<int>(settingsPages().size());
    switch (keysym) {
        case XKB_KEY_Page_Down:
        case XKB_KEY_KP_Page_Down:
            setCurrentPage(std::min(currentPage_ + 1, count - 1));
            return true;
        case XKB_KEY_Page_Up:
        case XKB_KEY_KP_Page_Up:
            setCurrentPage(std::max(currentPage_ - 1, 0));
            return true;
        case XKB_KEY_Tab:
            setCurrentPage((currentPage_ + 1) % count);
            return true;
        case XKB_KEY_ISO_Left_Tab:  // Qt.Key_Backtab (needs Shift, so never with Control alone)
            setCurrentPage((currentPage_ - 1 + count) % count);
            return true;
        default:
            return false;
    }
}

bool SettingsWindow::animating(Clock::time_point now) const {
    return switch_ != Switch::Idle || railWidth_.running(now) || railProgress_.running(now) ||
           expandRotation_.running(now) || fabReveal_.running(now) || highlightTop_.running(now) || fx_.running() ||
           (page_ && page_->animating());
}

int SettingsWindow::timeoutMs(Clock::time_point now) const {
    // Animations are not a timeout: the window's frame callbacks pace them,
    // and stop while it is hidden.
    int timeout = page_ ? page_->timeoutMs(now) : -1;
    if (fabRevertAt_) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(*fabRevertAt_ - now).count();
        const int wait = static_cast<int>(std::max<long long>(0, ms));
        timeout = timeout < 0 ? wait : std::min(timeout, wait);
    }
    return timeout;
}

bool SettingsWindow::tick(Clock::time_point now) {
    bool redraw = animating(now);
    if (fabRevertAt_ && now >= *fabRevertAt_) {
        fabRevertAt_.reset();
        fabJustCopied_ = false;
        retargetFab(now);
        redraw = true;
    }
    syncPage(now);
    if (page_ && page_->tick(now)) redraw = true;
    return redraw;
}

void SettingsWindow::configChanged() {
    // windows.showTitlebar/centerTitle and the theme are read at draw time.
    measureLabels();
    if (page_) page_->setViewport(layout(Clock::now()).page);
}

std::string SettingsWindow::summary(Clock::time_point now) const {
    const SettingsLayout l = layout(now);
    std::ostringstream out;
    out << "page=" << settingsPages()[static_cast<size_t>(currentPage_)].key
        << " shown=" << settingsPages()[static_cast<size_t>(shownPage_)].key << " expanded=" << (expanded() ? 1 : 0)
        << " size=" << width_ << "x" << height_ << " content=" << l.content.x << "," << l.content.y << " "
        << l.content.w << "x" << l.content.h;
    return out.str();
}

}  // namespace codenamemeep
