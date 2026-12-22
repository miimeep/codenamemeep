#include "dock/dock.h"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>

#include "foundation/store.h"

namespace codenamemeep {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

enum FxKind : unsigned { kFxPin = 1, kFxPinHeight, kFxApp, kFxOverview, kFxWindow, kFxClose, kFxDot };

constexpr double kPadding = 5;     // dockRow.padding
constexpr double kSpacing = 3;     // dockRow.spacing
constexpr double kPinSize = 35;
constexpr double kIconSize = 35;
constexpr double kListSpacing = 2;
constexpr double kPreviewMaxW = 300;  // maxWindowPreviewWidth
constexpr double kPreviewMaxH = 200;
constexpr double kControlsH = 30;     // windowControlsHeight
constexpr double kPopupPadding = 5;

}  // namespace

std::vector<TaskbarApp> taskbarApps(const std::vector<std::string>& pinned, const std::vector<std::string>& ignoredRegexes,
                                    const std::vector<HyprWindow>& windows, const std::string& activeAddress) {
    std::vector<TaskbarApp> out;
    const auto find = [&out](const std::string& id) -> TaskbarApp* {
        for (TaskbarApp& app : out) {
            if (app.appId == id) return &app;
        }
        return nullptr;
    };
    for (const std::string& id : pinned) {
        const std::string key = lower(id);
        if (key.empty() || find(key)) continue;
        out.push_back({key, true, false, {}});
    }
    if (!pinned.empty()) out.push_back({"SEPARATOR", false, true, {}});
    std::vector<std::regex> ignored;
    for (const std::string& pattern : ignoredRegexes) {
        try {
            ignored.emplace_back(pattern, std::regex::icase | std::regex::ECMAScript);
        } catch (const std::regex_error&) {
            // new RegExp() would throw too; the QML binding then fails as a whole.
        }
    }
    for (const HyprWindow& w : windows) {
        if (std::any_of(ignored.begin(), ignored.end(), [&w](const std::regex& re) { return std::regex_search(w.windowClass, re); })) {
            continue;
        }
        const std::string key = lower(w.windowClass);
        TaskbarApp* app = find(key);
        if (!app) {
            out.push_back({key, false, false, {}});
            app = &out.back();
        }
        app->windows.push_back({w.address, w.title, !activeAddress.empty() && w.address == activeAddress, w.width, w.height});
    }
    return out;
}

DockConfig DockConfig::read(const SettingsStore& config) {
    DockConfig c;
    c.height = std::clamp(config.getDouble("dock.height", 60), 30.0, 200.0);
    c.hoverRegionHeight = std::clamp(config.getDouble("dock.hoverRegionHeight", 2), 1.0, 50.0);
    c.hoverToReveal = config.getBool("dock.hoverToReveal", true);
    c.monochromeIcons = config.getBool("dock.monochromeIcons", true);
    return c;
}

DockView::DockView(Env env, DockConfig config, bool pinned, int scale)
    : env_(std::move(env)), config_(config), pinned_(pinned), scale_(std::max(1, scale)) {
    icons_ = std::make_unique<IconCache>(env_.loadIcon, 32);
}

DockView::~DockView() {
    dropPreviews();
}

void DockView::dropPreviews() {
    for (auto& [address, surface] : previews_) {
        if (surface) cairo_surface_destroy(surface);
    }
    previews_.clear();
    previewFailed_.clear();
}

void DockView::setApps(std::vector<TaskbarApp> apps) {
    // lastFocused follows the app id.
    std::vector<int> focused(apps.size(), -1);
    for (size_t i = 0; i < apps.size(); ++i) {
        for (size_t j = 0; j < apps_.size() && j < lastFocused_.size(); ++j) {
            if (apps_[j].appId == apps[i].appId) focused[i] = lastFocused_[j];
        }
    }
    std::string hovered = hoveredApp_ >= 0 && hoveredApp_ < static_cast<int>(apps_.size()) ? apps_[hoveredApp_].appId : "";
    apps_ = std::move(apps);
    lastFocused_ = std::move(focused);
    hoveredApp_ = -1;
    for (size_t i = 0; i < apps_.size(); ++i) {
        if (!hovered.empty() && apps_[i].appId == hovered) hoveredApp_ = static_cast<int>(i);
    }
    // Snapshots of windows that are gone go too.
    for (auto it = previews_.begin(); it != previews_.end();) {
        bool alive = false;
        for (const TaskbarApp& app : apps_) {
            for (const TaskbarWindow& w : app.windows) alive = alive || w.address == it->first;
        }
        if (alive) {
            ++it;
        } else {
            if (it->second) cairo_surface_destroy(it->second);
            it = previews_.erase(it);
        }
    }
    needsDraw = true;
}

void DockView::setConfig(const DockConfig& config) {
    if (config == config_) return;
    if (config.monochromeIcons != config_.monochromeIcons) icons_->clear();
    config_ = config;
    needsDraw = true;
}

void DockView::setPinned(bool pinned) {
    if (pinned == pinned_) return;
    pinned_ = pinned;
    needsDraw = true;
}

void DockView::setNothingFocused(bool nothing) {
    if (nothing == nothingFocused_) return;
    nothingFocused_ = nothing;
    needsDraw = true;
}

double DockView::bandHeight() const {
    return config_.height + env_.theme.sizes.elevationMargin + env_.theme.sizes.hyprlandGapsOut;
}

double DockView::hiddenOffset() const {
    return config_.hoverToReveal ? bandHeight() - config_.hoverRegionHeight : bandHeight() + 1;
}

bool DockView::shouldReveal() const {
    return pinned_ || (config_.hoverToReveal && inside_) || previewShown_ || nothingFocused_;
}

bool DockView::revealed() const {
    return shouldReveal();
}

double DockView::dockWidth() const {
    const double button = config_.height - 10;  // the list's height less the insets
    double apps = 0;
    for (size_t i = 0; i < apps_.size(); ++i) apps += (apps_[i].separator ? 1 : button) + (i ? kListSpacing : 0);
    const double row = kPinSize + kSpacing + 1 + kSpacing + apps + kSpacing + 1 + kSpacing + button;
    return row + kPadding * 2;
}

int DockView::previewIndex() const {
    if (hoveredApp_ < 0 || hoveredApp_ >= static_cast<int>(apps_.size())) return -1;
    return apps_[hoveredApp_].windows.empty() ? -1 : hoveredApp_;
}

// The popup background: windows side by side, each its title row over the
// snapshot (fitted into 300 x 200), padding 5.
Rect DockView::previewRect() const {
    const int index = previewIndex();
    if (index < 0) return {};
    const TaskbarApp& app = apps_[index];
    double w = 0;
    for (size_t i = 0; i < app.windows.size(); ++i) {
        double pw = kPreviewMaxW;
        const auto it = previews_.find(app.windows[i].address);
        if (it != previews_.end() && it->second) {
            const double iw = cairo_image_surface_get_width(it->second) / static_cast<double>(scale_);
            const double ih = cairo_image_surface_get_height(it->second) / static_cast<double>(scale_);
            pw = std::min(kPreviewMaxW, iw * std::min(1.0, kPreviewMaxH / std::max(1.0, ih)));
        }
        w += pw + (i ? 5 : 0);
    }
    const double h = kControlsH + kPreviewMaxH + 5;
    return {popupCenterX_ - (w + kPopupPadding * 2) / 2, 0, w + kPopupPadding * 2, h + kPopupPadding * 2};
}

PanelLayer DockView::layer() const {
    PanelLayer l;
    l.layer = PanelLayer::Layer::Top;
    l.anchor = 2;  // ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
    const double margin = env_.theme.sizes.elevationMargin;
    double w = dockWidth() + margin * 2;
    double h = bandHeight();
    if (previewShown_) {
        const Rect p = previewRect();
        // Centred surface: as wide as twice the farthest edge from its centre.
        const double center = w / 2;
        const double left = p.x - margin;
        const double right = p.right() + margin;
        const double half = std::max({center, center - left, right - center});
        w = std::max(w, half * 2);
        h += p.h + margin * 2;
    }
    if (screenWidth_ > 0) w = std::min(w, screenWidth_);
    l.width = static_cast<int>(std::ceil(w));
    l.height = static_cast<int>(std::ceil(h));
    // exclusiveZone: implicitHeight - gapsOut - (elevationMargin - gapsOut)
    l.exclusiveZone = pinned_ ? static_cast<int>(std::lround(bandHeight() - margin)) : 0;
    l.inputEverywhere = false;
    // The MouseArea (mask): from its animated top to the bottom; the popup.
    const double top = l.height - bandHeight() + (shouldReveal() ? 0 : hiddenOffset());
    const double dockOuter = dockWidth() + margin * 2;
    l.input.push_back({(l.width - dockOuter) / 2, top, dockOuter, l.height - top});
    if (previewShown_) {
        const Rect p = previewRect();
        const double shift = (l.width - dockOuter) / 2;
        l.input.push_back({shift + p.x, 0, p.w, p.h + margin * 2});
    }
    return l;
}

void DockView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    needsDraw = true;
}

DockView::Layout DockView::layoutAt(Clock::time_point now) const {
    Layout l;
    const Theme& t = env_.theme;
    const double margin = t.sizes.elevationMargin;
    const double gaps = t.sizes.hyprlandGapsOut;
    const double bandH = bandHeight();
    l.bandTop = height_ - bandH;
    l.offset = offsetPlaced_ ? offset_.value(now) : (shouldReveal() ? 0 : hiddenOffset());
    const double oy = l.bandTop + l.offset;
    const double dockOuter = dockWidth() + margin * 2;
    const double shift = std::round((width_ - dockOuter) / 2);
    const double bgX = shift + margin;
    // dockVisualBackground: the dock's height less elevationMargin above and gapsOut below.
    l.visual = {bgX, oy + margin, dockWidth(), std::max(0.0, config_.height - margin - gaps)};
    double x = bgX + kPadding;
    // VerticalButtonGroup (topMargin gapsOut): centred in the rest of the row.
    const double rowCenter = oy + (gaps + config_.height) / 2;
    l.pin = {x, rowCenter - kPinSize / 2, kPinSize, kPinSize};
    x += kPinSize + kSpacing;
    l.separators.push_back(x);
    x += 1 + kSpacing;
    const double button = config_.height - 10;
    const double buttonTop = oy + gaps + gaps + kPadding;  // the list's topMargin, then topInset
    const double buttonH = std::max(1.0, config_.height - gaps - 2 * (gaps + kPadding));
    for (size_t i = 0; i < apps_.size(); ++i) {
        if (i) x += kListSpacing;
        const double w = apps_[i].separator ? 1 : button;
        l.apps.push_back({x, buttonTop, w, buttonH});
        x += w;
    }
    x += kSpacing;
    l.separators.push_back(x);
    x += 1 + kSpacing;
    l.overview = {x, buttonTop, button, buttonH};

    if (previewShown_) {
        Rect p = previewRect();
        p.x += shift;
        p.y = l.bandTop - margin - p.h;
        l.preview = p;
        const int index = previewIndex();
        if (index >= 0) {
            double px = p.x + kPopupPadding;
            for (const TaskbarWindow& w : apps_[index].windows) {
                double pw = kPreviewMaxW;
                double ph = kPreviewMaxH;
                const auto it = previews_.find(w.address);
                if (it != previews_.end() && it->second) {
                    const double iw = cairo_image_surface_get_width(it->second) / static_cast<double>(scale_);
                    const double ih = cairo_image_surface_get_height(it->second) / static_cast<double>(scale_);
                    const double k = std::min({1.0, kPreviewMaxW / std::max(1.0, iw), kPreviewMaxH / std::max(1.0, ih)});
                    pw = iw * k;
                    ph = ih * k;
                }
                const double bw = std::max(pw, 0.0);
                const Rect buttonRect{px, p.y + kPopupPadding, bw, kControlsH + kPreviewMaxH + 5};
                l.previewButtons.push_back(buttonRect);
                l.previewClose.push_back({buttonRect.right() - kControlsH, buttonRect.y, kControlsH, kControlsH});
                l.previewImages.push_back({px + (bw - pw) / 2, buttonRect.y + kControlsH + 5 + (kPreviewMaxH - ph) / 2,
                                           pw, ph});
                px += bw + 5;
            }
        }
    }
    return l;
}

Rect DockView::pinButton(Clock::time_point now) const {
    return layoutAt(now).pin;
}

Rect DockView::appButton(size_t index, Clock::time_point now) const {
    const Layout l = layoutAt(now);
    return index < l.apps.size() ? l.apps[index] : Rect{};
}

Rect DockView::overviewButton(Clock::time_point now) const {
    return layoutAt(now).overview;
}

void DockView::updateReveal(Clock::time_point now) {
    const double target = shouldReveal() ? 0 : hiddenOffset();
    if (!offsetPlaced_) {
        offset_.jump(target);
        offsetPlaced_ = true;
        return;
    }
    offset_.animateTo(target, env_.theme.animation.elementMoveFast, now);
}

void DockView::updatePreview(Clock::time_point now) {
    if (previewTimer_ && now >= previewDue_) {
        previewTimer_ = false;
        const bool show = (popupHovered_ || buttonHovered_) && previewIndex() >= 0;
        if (show != previewShown_) {
            previewShown_ = show;
            if (!show) dropPreviews();  // taken again at the next opening
            needsDraw = true;
        }
    }
}

void DockView::tick(Clock::time_point now) {
    updatePreview(now);
    updateReveal(now);
}

PreviewRequest DockView::wantedPreview() const {
    if (!previewShown_) return {};
    const int index = previewIndex();
    if (index < 0) return {};
    for (const TaskbarWindow& w : apps_[index].windows) {
        if (previews_.count(w.address) || previewFailed_.count(w.address)) continue;
        // ScreencopyView constraintSize: the window fitted into 300 x 200.
        double pw = kPreviewMaxW, ph = kPreviewMaxH;
        if (w.width > 0 && w.height > 0) {
            const double k = std::min(kPreviewMaxW / w.width, kPreviewMaxH / w.height);
            pw = std::max(1.0, w.width * k);
            ph = std::max(1.0, w.height * k);
        }
        return {w.address, static_cast<int>(std::lround(pw * scale_)), static_cast<int>(std::lround(ph * scale_))};
    }
    return {};
}

void DockView::setPreview(const std::string& address, cairo_surface_t* surface) {
    if (!previewShown_) {
        if (surface) cairo_surface_destroy(surface);
        return;
    }
    if (!surface) {
        previewFailed_[address] = true;
        return;
    }
    auto& slot = previews_[address];
    if (slot) cairo_surface_destroy(slot);
    slot = surface;
    needsDraw = true;
}

void DockView::draw(cairo_t* cr, Clock::time_point now) {
    tick(now);
    const Theme& t = env_.theme;
    fx_.begin(now);
    const Layout l = layoutAt(now);
    const bool pressed = down_;
    const auto hovered = [&](const Rect& r) { return inside_ && r.contains(px_, py_); };
    const auto isDown = [&](const Rect& r) { return pressed && downButton_ == BTN_LEFT && r.contains(downX_, downY_); };

    // Clip to the dock band: content that slid below the edge is cut by the surface anyway.
    if (l.offset < hiddenOffset() + 0.5 || !l.preview.w) {
        drawShadow(cr, l.visual, t.rounding.large, t.color("colShadow"), 0.9 * t.sizes.elevationMargin);
        fillRounded(cr, l.visual, t.rounding.large, t.color("colLayer0"));
        cairo_new_path(cr);
        roundedRect(cr, {l.visual.x + 0.5, l.visual.y + 0.5, l.visual.w - 1, l.visual.h - 1}, t.rounding.large - 0.5);
        setColor(cr, t.color("colLayer0Border"));
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);

        // Pin (GroupButton: taller while pressed).
        {
            const double h = fx_.value(fxKey(kFxPinHeight), kPinSize, isDown(l.pin) ? kPinSize + 20 : kPinSize,
                                       t.animation.elementResize);
            const Rect r{l.pin.x, l.pin.cy() - h / 2, l.pin.w, h};
            const double radius = isDown(l.pin) ? t.rounding.small : t.rounding.normal;
            const Color rest = pinned_ ? t.color("colPrimary") : Color::transparentize(t.color("colLayer1Hover"), 1);
            const Color target = pinned_ ? (isDown(l.pin) ? t.color("colPrimaryActive")
                                            : hovered(l.pin) ? t.color("colPrimaryHover") : t.color("colPrimary"))
                                         : (isDown(l.pin) ? t.color("colLayer1Active")
                                            : hovered(l.pin) ? t.color("colLayer1Hover") : rest);
            fillRounded(cr, r, radius, fx_.color(fxKey(kFxPin), target, t.animation.elementMoveFast));
            drawSymbol(cr, "keep", t, t.pixelSize.larger, r, pinned_ ? t.m3("m3onPrimary") : t.color("colOnLayer0"));
        }
        // Separators.
        for (double sx : l.separators) {
            const double top = l.bandTop + l.offset + t.sizes.elevationMargin + kPadding + t.rounding.normal;
            const double bottom = l.bandTop + l.offset + config_.height - (t.sizes.hyprlandGapsOut + kPadding + t.rounding.normal);
            cairo_rectangle(cr, sx, top, 1, std::max(0.0, bottom - top));
            setColor(cr, t.color("colOutlineVariant"));
            cairo_fill(cr);
        }
        // Apps.
        const Color tint = config_.monochromeIcons ? Color::transparentize(t.color("colPrimary"), 0.9) : Color{0, 0, 0, 0};
        const int iconPx = static_cast<int>(std::lround(kIconSize * scale_));
        for (size_t i = 0; i < apps_.size(); ++i) {
            const TaskbarApp& app = apps_[i];
            const Rect& r = l.apps[i];
            if (app.separator) {
                const double top = l.bandTop + l.offset + t.sizes.elevationMargin + kPadding + t.rounding.normal;
                const double bottom = l.bandTop + l.offset + config_.height - (t.sizes.hyprlandGapsOut + kPadding + t.rounding.normal);
                cairo_rectangle(cr, r.x, top, 1, std::max(0.0, bottom - top));
                setColor(cr, t.color("colOutlineVariant"));
                cairo_fill(cr);
                continue;
            }
            fx_.rippleButton(cr, fxKey(kFxApp, i), r, t.rounding.normal,
                             Color::transparentize(t.color("colLayer1Hover"), 1),
                             hovered(r) ? t.color("colLayer1Hover") : Color::transparentize(t.color("colLayer1Hover"), 1),
                             t.color("colLayer1Active"), isDown(r), downX_, downY_, t);
            const double iconX = r.cx() - kIconSize / 2;
            const double iconY = r.cy() - kIconSize / 2;
            if (cairo_surface_t* icon = icons_->get(app.appId, iconPx, tint)) {
                cairo_save(cr);
                cairo_translate(cr, iconX, iconY);
                const double k = kIconSize / std::max(1, cairo_image_surface_get_width(icon));
                cairo_scale(cr, k, k);
                cairo_set_source_surface(cr, icon, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
                cairo_paint(cr);
                cairo_restore(cr);
            }
            // Window count dots under the icon.
            const size_t n = std::min<size_t>(app.windows.size(), 3);
            if (n > 0) {
                const double dotW = app.windows.size() <= 3 ? 10 : 4;
                const double rowW = static_cast<double>(n) * dotW + static_cast<double>(n - 1) * 3;
                const bool active = std::any_of(app.windows.begin(), app.windows.end(),
                                                [](const TaskbarWindow& w) { return w.active; });
                const Color dot = active ? t.color("colPrimary") : Color::transparentize(t.color("colOnLayer0"), 0.4);
                double dx = r.cx() - rowW / 2;
                for (size_t k = 0; k < n; ++k) {
                    fillRounded(cr, {dx, iconY + kIconSize + 2, dotW, 4}, 2, dot);
                    dx += dotW + 3;
                }
            }
        }
        // Overview ("apps").
        fx_.rippleButton(cr, fxKey(kFxOverview), l.overview, t.rounding.normal,
                         Color::transparentize(t.color("colLayer1Hover"), 1),
                         hovered(l.overview) ? t.color("colLayer1Hover") : Color::transparentize(t.color("colLayer1Hover"), 1),
                         t.color("colLayer1Active"), isDown(l.overview), downX_, downY_, t);
        drawSymbol(cr, "apps", t, l.overview.w / 2, l.overview, t.color("colOnLayer0"));
    }

    // Previews popup.
    if (l.preview.w > 0) {
        const Rect& p = l.preview;
        drawShadow(cr, p, t.rounding.normal, t.color("colShadow"), 0.9 * t.sizes.elevationMargin);
        fillRounded(cr, p, t.rounding.normal, t.m3("m3surfaceContainer"));
        const int index = previewIndex();
        for (size_t i = 0; index >= 0 && i < l.previewButtons.size(); ++i) {
            const TaskbarWindow& w = apps_[index].windows[i];
            const Rect& b = l.previewButtons[i];
            fx_.rippleButton(cr, fxKey(kFxWindow, i), b, t.rounding.small,
                             Color::transparentize(t.color("colLayer1Hover"), 1),
                             hovered(b) ? t.color("colLayer1Hover") : Color::transparentize(t.color("colLayer1Hover"), 1),
                             t.color("colLayer1Active"), isDown(b) && !l.previewClose[i].contains(downX_, downY_), downX_,
                             downY_, t);
            const TextStyle title = styledText(t, w.title, t.pixelSize.small);
            drawText(cr, w.title, title, {b.x + 5, b.y, b.w - kControlsH - 10, kControlsH}, t.m3("m3onSurface"),
                     HAlign::Left, true);
            const Rect& c = l.previewClose[i];
            fillRounded(cr, c, c.h / 2,
                        fx_.color(fxKey(kFxClose, i),
                                  hovered(c) ? t.color("colLayer1Hover") : Color::transparentize(t.color("colSurfaceContainer"), 1),
                                  t.animation.elementMoveFast));
            drawSymbol(cr, "close", t, t.pixelSize.normal, c, t.m3("m3onSurface"));
            const Rect& img = l.previewImages[i];
            const auto it = previews_.find(w.address);
            if (it != previews_.end() && it->second) {
                cairo_save(cr);
                roundedRect(cr, img, t.rounding.small);
                cairo_clip(cr);
                cairo_translate(cr, img.x, img.y);
                cairo_scale(cr, img.w / cairo_image_surface_get_width(it->second),
                            img.h / cairo_image_surface_get_height(it->second));
                cairo_set_source_surface(cr, it->second, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
                cairo_paint(cr);
                cairo_restore(cr);
            } else {
                fillRounded(cr, img, t.rounding.small, t.color("colLayer1"));
            }
        }
    }
    fx_.end();
}

int DockView::timeoutMs(Clock::time_point now) const {
    if (offset_.running(now) || fx_.running()) return 0;
    if (previewTimer_) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(previewDue_ - now).count();
        return static_cast<int>(std::max<long long>(0, ms));
    }
    return -1;
}

void DockView::pointerMotion(double x, double y) {
    const Clock::time_point now = Clock::now();
    const bool wasInside = inside_;
    inside_ = true;
    px_ = x;
    py_ = y;
    const Layout l = layoutAt(now);
    // DockAppButton's MouseArea (only for apps with windows): lastHoveredButton.
    bool overButton = false;
    for (size_t i = 0; i < apps_.size(); ++i) {
        if (apps_[i].separator || apps_[i].windows.empty() || !l.apps[i].contains(x, y)) continue;
        overButton = true;
        if (hoveredApp_ != static_cast<int>(i) || !buttonHovered_) {
            hoveredApp_ = static_cast<int>(i);
            // popupCenterXForButton, from the band's left (the surface may be wider).
            const double margin = env_.theme.sizes.elevationMargin;
            const double shift = std::round((width_ - (dockWidth() + margin * 2)) / 2);
            popupCenterX_ = l.apps[i].cx() - shift;
            previewTimer_ = true;
            previewDue_ = now + std::chrono::milliseconds(100);
        }
    }
    if (overButton != buttonHovered_) {
        buttonHovered_ = overButton;
        previewTimer_ = true;
        previewDue_ = now + std::chrono::milliseconds(100);
    }
    const bool overPopup = l.preview.w > 0 && Rect{l.preview.x - env_.theme.sizes.elevationMargin, 0,
                                                   l.preview.w + 2 * env_.theme.sizes.elevationMargin,
                                                   l.bandTop}.contains(x, y);
    if (overPopup != popupHovered_) {
        popupHovered_ = overPopup;
        previewTimer_ = true;
        previewDue_ = now + std::chrono::milliseconds(100);
    }
    if (!wasInside) updateReveal(now);
    needsDraw = true;
}

void DockView::pointerLeave() {
    const Clock::time_point now = Clock::now();
    inside_ = false;
    px_ = py_ = -1;
    down_ = false;
    if (buttonHovered_ || popupHovered_) {
        buttonHovered_ = popupHovered_ = false;
        previewTimer_ = true;
        previewDue_ = now + std::chrono::milliseconds(100);
    }
    updateReveal(now);
    needsDraw = true;
}

void DockView::press(double x, double y, uint32_t button) {
    down_ = true;
    downX_ = x;
    downY_ = y;
    downButton_ = button;
    needsDraw = true;
}

void DockView::release(double x, double y, uint32_t button) {
    const Clock::time_point now = Clock::now();
    const bool wasDown = down_ && button == downButton_;
    down_ = false;
    needsDraw = true;
    if (!wasDown) return;
    const Layout l = layoutAt(now);
    const auto clicked = [&](const Rect& r) { return r.contains(x, y) && r.contains(downX_, downY_); };
    // The popup first (it is above the dock).
    const int index = previewIndex();
    for (size_t i = 0; index >= 0 && i < l.previewButtons.size(); ++i) {
        const TaskbarWindow& w = apps_[index].windows[i];
        if (clicked(l.previewClose[i])) {
            if (button == BTN_LEFT && env_.closeWindow) env_.closeWindow(w.address);
            return;
        }
        if (clicked(l.previewButtons[i])) {
            if (button == BTN_LEFT && env_.focusWindow) env_.focusWindow(w.address);
            if (button == BTN_MIDDLE && env_.closeWindow) env_.closeWindow(w.address);
            return;
        }
    }
    if (button == BTN_LEFT && clicked(l.pin)) {
        pinned_ = !pinned_;
        if (env_.setPinned) env_.setPinned(pinned_);
        updateReveal(now);
        return;
    }
    if (button == BTN_LEFT && clicked(l.overview)) {
        if (env_.toggleOverview) env_.toggleOverview();
        return;
    }
    for (size_t i = 0; i < apps_.size(); ++i) {
        const TaskbarApp& app = apps_[i];
        if (app.separator || !clicked(l.apps[i])) continue;
        if (button == BTN_LEFT) {
            if (app.windows.empty()) {
                if (env_.launch) env_.launch(app.appId);
            } else {
                int& last = lastFocused_[i];
                last = (last + 1) % static_cast<int>(app.windows.size());
                if (env_.focusWindow) env_.focusWindow(app.windows[last].address);
            }
        } else if (button == BTN_MIDDLE) {
            if (env_.launch) env_.launch(app.appId);
        } else if (button == BTN_RIGHT) {
            if (env_.togglePin) env_.togglePin(app.appId);
        }
        return;
    }
}

}  // namespace codenamemeep
