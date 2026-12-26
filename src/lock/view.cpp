#include "lock/view.h"

#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "foundation/store.h"
#include "ui/shapes.h"

namespace codenamemeep {

namespace {

constexpr double kBarHeight = 56;  // Toolbar.qml
constexpr double kPad = 8;
constexpr double kSpacing = 4;
constexpr double kItem = kBarHeight - kPad * 2;
constexpr double kFieldWidth = 200;
constexpr double kBottomMargin = 20;
constexpr double kIslandGap = 10;
constexpr double kCharSize = 20;

bool isContinuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

}  // namespace

// ---------------------------------------------------------------- model

LockModel::LockModel() {
    text_.reserve(kMaxChars * 4);
    born_.reserve(kMaxChars);
}

LockModel::~LockModel() {
    clear();
}

size_t LockModel::offsetOf(size_t index) const {
    size_t at = 0;
    for (size_t seen = 0; at < text_.size(); ++at) {
        if (isContinuation(text_[at])) continue;
        if (seen++ == index) break;
    }
    return at;
}

void LockModel::clear() {
    if (!text_.empty()) explicit_bzero(text_.data(), text_.size());
    text_.clear();
    born_.clear();
    cursor_ = 0;
    selected_ = false;
}

void LockModel::insert(const std::string& text, Clock::time_point now) {
    for (size_t i = 0; i < text.size();) {
        size_t end = i + 1;
        while (end < text.size() && isContinuation(text[end])) ++end;
        if (born_.size() >= kMaxChars || text_.size() + (end - i) > kMaxChars * 4) return;
        text_.insert(offsetOf(cursor_), text, i, end - i);
        born_.insert(born_.begin() + static_cast<long>(cursor_), now);
        ++cursor_;
        i = end;
    }
}

void LockModel::erase(size_t index) {
    if (index >= born_.size()) return;
    const size_t from = offsetOf(index);
    const size_t length = offsetOf(index + 1) - from;
    const size_t size = text_.size();
    text_.erase(from, length);
    explicit_bzero(text_.data() + size - length, length);
    born_.erase(born_.begin() + static_cast<long>(index));
    if (cursor_ > index) --cursor_;
}

LockRequest LockModel::key(uint32_t sym, const std::string& text, const KeyModifiers& mods, Clock::time_point now) {
    ctrl_ = mods.ctrl;
    // The field is disabled while PAM is busy.
    if (busy_) return LockRequest::None;
    clearAt_ = now + kClearAfter;
    const size_t before = born_.size();
    switch (sym) {
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            keepAwake_ = mods.ctrl;
            busy_ = true;
            return LockRequest::Authenticate;
        case XKB_KEY_Escape: clear(); break;
        case XKB_KEY_BackSpace:
            if (selected_ || mods.ctrl) clear();
            else if (cursor_ > 0) erase(cursor_ - 1);
            break;
        case XKB_KEY_Delete:
            if (selected_) clear();
            else erase(cursor_);
            break;
        case XKB_KEY_Left:
            if (cursor_ > 0) --cursor_;
            selected_ = false;
            break;
        case XKB_KEY_Right:
            if (cursor_ < born_.size()) ++cursor_;
            selected_ = false;
            break;
        case XKB_KEY_Home: cursor_ = 0; selected_ = false; break;
        case XKB_KEY_End: cursor_ = born_.size(); selected_ = false; break;
        default:
            if (mods.ctrl && (sym == XKB_KEY_a || sym == XKB_KEY_A)) {
                selected_ = !born_.empty();
                cursor_ = born_.size();
            } else if (mods.ctrl && (sym == XKB_KEY_u || sym == XKB_KEY_U)) {
                clear();
            } else if (!mods.ctrl && !text.empty() && static_cast<unsigned char>(text[0]) >= 0x20 && text[0] != 0x7f) {
                if (selected_) clear();
                insert(text, now);
            }
    }
    if (born_.size() != before && !born_.empty()) failed_ = false;
    return LockRequest::None;
}

LockRequest LockModel::submit(Clock::time_point now) {
    if (busy_) return LockRequest::None;
    clearAt_ = now + kClearAfter;
    keepAwake_ = false;  // the button's tryUnlock() takes no argument
    busy_ = true;
    return LockRequest::Authenticate;
}

LockRequest LockModel::power(LockAction action, bool requirePassword, Clock::time_point now) {
    if (!requirePassword) return action == LockAction::Poweroff ? LockRequest::Poweroff : LockRequest::Reboot;
    clearAt_ = now + kClearAfter;
    target_ = target_ == action ? LockAction::Unlock : action;
    return LockRequest::None;
}

void LockModel::authFailed(Clock::time_point now) {
    busy_ = false;
    clear();
    failed_ = true;
    shakeStart_ = now;
    clearAt_ = now + kClearAfter;
}

bool LockModel::tick(Clock::time_point now) {
    if (!clearAt_ || now < *clearAt_ || busy_) return false;
    clearAt_.reset();
    target_ = LockAction::Unlock;
    clear();
    return true;
}

int LockModel::timeoutMs(Clock::time_point now) const {
    if (!clearAt_ || busy_) return -1;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(*clearAt_ - now).count();
    return static_cast<int>(std::max<long long>(0, ms + 1));
}

double LockModel::shake(Clock::time_point now) const {
    if (!shakeStart_) return 0;
    double t = std::chrono::duration<double, std::milli>(now - *shakeStart_).count();
    constexpr std::array<std::pair<double, double>, 5> steps{{{-30, 50}, {30, 50}, {-15, 40}, {15, 40}, {0, 30}}};
    double from = 0;
    for (const auto& [to, duration] : steps) {
        if (t < duration) return from + (to - from) * std::max(0.0, t) / duration;
        t -= duration;
        from = to;
    }
    return 0;
}

bool LockModel::animating(Clock::time_point now) const {
    if (shakeStart_ && now - *shakeStart_ < std::chrono::milliseconds(210)) return true;
    return std::any_of(born_.begin(), born_.end(),
                       [&](Clock::time_point t) { return now - t < std::chrono::milliseconds(1000); });
}

// ---------------------------------------------------------------- config

LockViewConfig LockViewConfig::read(const SettingsStore& c) {
    LockViewConfig r;
    r.blur = c.getBool("lock.blur.enable", r.blur);
    r.blurRadius = std::clamp(c.getInt("lock.blur.radius", r.blurRadius), 0, 400);
    r.extraZoom = std::clamp(c.getDouble("lock.blur.extraZoom", r.extraZoom), 1.0, 3.0);
    r.centerClock = c.getBool("lock.centerClock", r.centerClock);
    r.showLockedText = c.getBool("lock.showLockedText", r.showLockedText);
    r.requirePasswordToPower = c.getBool("lock.security.requirePasswordToPower", r.requirePasswordToPower);
    r.materialShapeChars = c.getBool("lock.materialShapeChars", r.materialShapeChars);
    r.clock = ClockWidgetConfig::read(c);
    r.clock.style = c.getString("background.widgets.clock.styleLocked", r.clock.style);
    return r;
}

// ---------------------------------------------------------------- blur

void blurPicture(cairo_surface_t* surface, double sigma) {
    // Three boxes of radius r have the variance r (r + 1).
    const int radius = static_cast<int>(std::lround((std::sqrt(1 + 4 * sigma * sigma) - 1) / 2));
    if (radius <= 0) return;
    cairo_surface_flush(surface);
    const int w = cairo_image_surface_get_width(surface);
    const int h = cairo_image_surface_get_height(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    unsigned char* data = cairo_image_surface_get_data(surface);
    std::vector<uint32_t> line(static_cast<size_t>(std::max(w, h)));
    const int window = 2 * radius + 1;
    const auto pass = [&](int lines, int n, ptrdiff_t lineStep, ptrdiff_t step) {
        for (int l = 0; l < lines; ++l) {
            unsigned char* base = data + l * lineStep;
            for (int i = 0; i < n; ++i) line[static_cast<size_t>(i)] = *reinterpret_cast<uint32_t*>(base + i * step);
            // Edges repeat, so the picture does not darken towards them.
            const auto at = [&](int i) { return line[static_cast<size_t>(std::clamp(i, 0, n - 1))]; };
            int sum[4] = {};
            for (int i = -radius; i <= radius; ++i) {
                for (int c = 0; c < 4; ++c) sum[c] += static_cast<int>(at(i) >> (c * 8) & 0xff);
            }
            for (int i = 0; i < n; ++i) {
                uint32_t out = 0;
                for (int c = 0; c < 4; ++c) out |= static_cast<uint32_t>((sum[c] + window / 2) / window) << (c * 8);
                *reinterpret_cast<uint32_t*>(base + i * step) = out;
                const uint32_t in = at(i + radius + 1);
                const uint32_t gone = at(i - radius);
                for (int c = 0; c < 4; ++c) {
                    sum[c] += static_cast<int>(in >> (c * 8) & 0xff) - static_cast<int>(gone >> (c * 8) & 0xff);
                }
            }
        }
    };
    for (int k = 0; k < 3; ++k) {
        pass(h, w, stride, 4);
        pass(w, h, 4, stride);
    }
    cairo_surface_mark_dirty(surface);
}

// ---------------------------------------------------------------- view

LockView::LockView(const Theme& theme, const TextMeasurer& measurer, const Translation& tr, LockViewConfig config,
                   LockModel& model, const LockStatus& status)
    : theme_(theme), measurer_(measurer), tr_(tr), config_(std::move(config)), model_(model), status_(status),
      clock_({theme, measurer, tr, {}}, config_.clock) {
    clock_.setLocked(config_.showLockedText, config_.blur);
}

LockView::~LockView() {
    if (settled_) cairo_surface_destroy(settled_);
}

void LockView::setSize(double width, double height, int scale) {
    if (width == width_ && height == height_ && scale == scale_) return;
    width_ = width;
    height_ = height;
    scale_ = scale;
    if (settled_) cairo_surface_destroy(settled_);
    settled_ = nullptr;
}

void LockView::setWallpaper(cairo_surface_t* picture, Clock::time_point now) {
    wallpaper_ = picture;
    if (settled_) cairo_surface_destroy(settled_);
    settled_ = nullptr;
    zoom_.jump(1);
    if (config_.blur) zoom_.animateTo(config_.extraZoom, animationMs(400), theme_.animationCurves.expressiveDefaultSpatial, now);
}

TextStyle LockView::plain(const std::string& text) const {
    return styledText(theme_, text, theme_.pixelSize.small);
}

LockView::Layout LockView::layout() const {
    Layout l;
    const double y = height_ - kBottomMargin - kBarHeight;
    const double huge = theme_.pixelSize.huge;
    const double finger = status_.fingerprint ? 10 + theme_.pixelSize.hugeass + 6 + kSpacing : 0;
    const double mainWidth = kPad * 2 + finger + kFieldWidth + kSpacing + kItem;
    l.main = {std::round((width_ - mainWidth) / 2), y, mainWidth, kBarHeight};
    l.fingerprintX = l.main.x + kPad + 10;
    l.field = {l.main.x + kPad + finger, y + kPad, kFieldWidth, kItem};
    l.confirm = {l.field.right() + kSpacing, y + kPad, kItem, kItem};

    const double user = huge + 4 + std::ceil(measurer_.measure(status_.username, plain(status_.username)).width);
    const double keys = huge + 8 + std::ceil(measurer_.measure(status_.layout, plain(status_.layout)).width);
    const double leftWidth = kPad * 2 + 8 + user + 10 + kSpacing + keys + 8;
    l.left = {l.main.x - kIslandGap - leftWidth, y, leftWidth, kBarHeight};
    l.userX = l.left.x + kPad + 8;
    l.layoutX = l.userX + user + 10 + kSpacing;

    double battery = 0;
    if (status_.battery) {
        const std::string text = std::to_string(std::lround(status_.percentage * 100));
        battery = 10 + huge + 4 + std::ceil(measurer_.measure(text, plain(text)).width) + 10 + kSpacing;
    }
    const double rightWidth = kPad * 2 + battery + kItem * 3 + kSpacing * 2;
    l.right = {l.main.right() + kIslandGap, y, rightWidth, kBarHeight};
    l.batteryX = l.right.x + kPad + 10;
    l.sleep = {l.right.x + kPad + battery, y + kPad, kItem, kItem};
    l.power = {l.sleep.right() + kSpacing, y + kPad, kItem, kItem};
    l.reboot = {l.power.right() + kSpacing, y + kPad, kItem, kItem};
    return l;
}

LockView::Button LockView::buttonAt(double x, double y) const {
    const Layout l = layout();
    if (l.confirm.contains(x, y)) return model_.busy() ? Button::None : Button::Confirm;
    if (l.sleep.contains(x, y)) return Button::Sleep;
    if (l.power.contains(x, y)) return Button::Power;
    if (l.reboot.contains(x, y)) return Button::Reboot;
    return Button::None;
}

void LockView::pointerMotion(double x, double y) {
    hover_ = buttonAt(x, y);
}

void LockView::pointerLeave() {
    hover_ = down_ = Button::None;
}

void LockView::press(double x, double y) {
    down_ = buttonAt(x, y);
}

LockRequest LockView::release(double x, double y, Clock::time_point now) {
    const Button down = down_;
    down_ = Button::None;
    if (down == Button::None || buttonAt(x, y) != down) return LockRequest::None;
    switch (down) {
        case Button::Confirm: return model_.submit(now);
        case Button::Sleep: return LockRequest::Suspend;
        case Button::Power: return model_.power(LockAction::Poweroff, config_.requirePasswordToPower, now);
        case Button::Reboot: return model_.power(LockAction::Reboot, config_.requirePasswordToPower, now);
        case Button::None: break;
    }
    return LockRequest::None;
}

void LockView::drawBackground(cairo_t* cr, Clock::time_point now) {
    setColor(cr, withAlpha(theme_.color("colLayer0"), 1 / std::max(0.01, theme_.color("colLayer0").a)));
    cairo_paint(cr);
    if (!wallpaper_) return;
    const auto paint = [&](cairo_t* c) {
        const double zoom = zoom_.value(now);
        const double w = cairo_image_surface_get_width(wallpaper_);
        const double h = cairo_image_surface_get_height(wallpaper_);
        cairo_save(c);
        cairo_translate(c, width_ / 2, height_ / 2);
        cairo_scale(c, zoom * width_ / w, zoom * height_ / h);
        cairo_set_source_surface(c, wallpaper_, -w / 2, -h / 2);
        cairo_pattern_set_extend(cairo_get_source(c), CAIRO_EXTEND_PAD);
        cairo_paint(c);
        cairo_restore(c);
        if (config_.blur) {
            setColor(c, withAlpha(theme_.color("colLayer0"), 0.3));
            cairo_paint(c);
        }
    };
    if (zoom_.running(now)) {
        paint(cr);
        return;
    }
    if (!settled_) {
        settled_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(width_) * scale_,
                                              static_cast<int>(height_) * scale_);
        cairo_surface_set_device_scale(settled_, scale_, scale_);
        cairo_t* c = cairo_create(settled_);
        paint(c);
        cairo_destroy(c);
    }
    cairo_set_source_surface(cr, settled_, 0, 0);
    cairo_paint(cr);
}

void LockView::drawClock(cairo_t* cr, Clock::time_point now) {
    if (!config_.clock.enable) return;
    ClockWidgetConfig c = config_.clock;
    clock_.setScreen(width_, height_);
    if (config_.centerClock) {
        const TextSize size = clock_.contentSize();
        c.x = std::round((width_ - size.width) / 2);
        c.y = std::round((height_ - size.height) / 2);
    }
    c.placement = "free";
    clock_.setConfig(c);
    clock_.draw(cr, now);
}

void LockView::drawToolbar(cairo_t* cr, const Rect& r) {
    drawShadow(cr, r, r.h / 2, theme_.color("colShadow"), 9);
    fillRounded(cr, r, r.h / 2, theme_.m3("m3surfaceContainer"));
}

void LockView::drawButton(cairo_t* cr, const Rect& r, Button id, bool toggled, const std::string& icon,
                          double iconSize) {
    const bool confirm = id == Button::Confirm;
    const std::string base = confirm ? "colPrimary" : "colSecondaryContainer";
    const std::string state = down_ == id && hover_ == id ? "Active" : hover_ == id ? "Hover" : "";
    if (toggled) fillRounded(cr, r, r.h / 2, theme_.color(base + state));
    else if (!state.empty()) fillRounded(cr, r, r.h / 2, theme_.color("colLayer1" + state));
    Color color = theme_.color(toggled ? "colOnSecondaryContainer" : "colOnSurfaceVariant");
    if (confirm) color = theme_.color(model_.busy() ? "colSubtext" : "colOnPrimary");
    drawSymbol(cr, icon, theme_, iconSize, r, color);
}

void LockView::drawChars(cairo_t* cr, const Rect& field, Clock::time_point now) {
    static constexpr std::array<MaterialShapeKind, 7> kShapes{
        MaterialShapeKind::Clover4Leaf, MaterialShapeKind::Arrow,     MaterialShapeKind::Pill,
        MaterialShapeKind::SoftBurst,   MaterialShapeKind::Diamond,   MaterialShapeKind::ClamShell,
        MaterialShapeKind::Pentagon};
    const Rect view{field.x + 10, field.y, field.w - 20, field.h};
    const double content = -1 + kCharSize * static_cast<double>(model_.length());
    const double scrollTo = std::max(content - view.w, 0.0);
    const double cursorTo = kCharSize * static_cast<double>(model_.cursor());
    if (!placed_) {
        scroll_.jump(scrollTo);
        cursorX_.jump(cursorTo);
        placed_ = true;
    }
    scroll_.animateTo(scrollTo, theme_.animation.elementMoveEnter, now);
    cursorX_.animateTo(cursorTo, theme_.animation.elementMoveEnter, now);
    const double left = view.x - scroll_.value(now);
    const Color primary = theme_.color("colPrimary");
    const Color settled = theme_.color("colOnLayer1");

    fillRounded(cr, {left + cursorX_.value(now), view.cy() - kCharSize / 2, 2, kCharSize}, 0, primary);
    for (size_t i = 0; i < model_.length(); ++i) {
        const Rect cell{left - 1 + kCharSize * static_cast<double>(i), view.cy() - kCharSize / 2, kCharSize, kCharSize};
        const auto progress = [&](int duration, const std::vector<double>& curve) {
            const double ms = std::chrono::duration<double, std::milli>(now - model_.born(i)).count();
            const int d = animationMs(duration);
            return d <= 0 ? 1.0 : splineEase(curve, std::clamp(ms / d, 0.0, 1.0));
        };
        const auto& spatial = theme_.animationCurves.expressiveFastSpatial;
        const auto& fast = theme_.animation.elementMoveFast.bezier;
        const double size = 18 * progress(250, spatial) * (0.5 + 0.5 * progress(200, spatial));
        const double opacity = progress(50, fast);
        Color color = Color::mix(settled, primary, std::clamp(progress(1000, fast), 0.0, 1.0));
        if (model_.selected()) {
            fillRounded(cr, cell, 0, theme_.color("colSecondaryContainer"));
            color = theme_.color("colOnSecondaryContainer");
        }
        if (size <= 0) continue;
        cairo_new_path(cr);
        appendMaterialShape(cr, kShapes[i % kShapes.size()], {cell.cx() - size / 2, cell.cy() - size / 2, size, size});
        setColor(cr, withAlpha(color, opacity));
        cairo_fill(cr);
    }
}

void LockView::drawMain(cairo_t* cr, const Layout& l, Clock::time_point now) {
    drawToolbar(cr, l.main);
    if (status_.fingerprint) {
        const double size = theme_.pixelSize.hugeass;
        drawSymbol(cr, "fingerprint", theme_, size, {l.fingerprintX, l.main.cy() - size / 2, size, size},
                   theme_.color("colOnSurfaceVariant"), 0, 1);
    }
    Rect field = l.field;
    field.x += model_.shake(now);
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, {field.x, field.y, field.w - 8, field.h}, field.h / 2);
    cairo_clip(cr);
    fillRounded(cr, field, field.h / 2, theme_.color("colLayer1"));
    const Rect textBox{field.x + 10, field.y, field.w - 20, field.h};
    if (model_.length() == 0) {
        drawText(cr, model_.failed() ? tr_.tr("Incorrect password") : tr_.tr("Enter password"), plain("a"), textBox,
                 theme_.color("colSubtext"), HAlign::Left, true);
    } else if (!config_.materialShapeChars) {
        std::string dots;
        for (size_t i = 0; i < model_.length(); ++i) dots += "\u25cf";
        const TextStyle style = plain("a");
        const double w = measurer_.measure(dots, style).width;
        drawText(cr, dots, style, {textBox.x - std::max(0.0, w - textBox.w), textBox.y, w + 2, textBox.h},
                 theme_.color("colOnLayer1"), HAlign::Left, false);
    }
    if (config_.materialShapeChars) drawChars(cr, field, now);
    cairo_restore(cr);

    std::string icon = model_.ctrl() ? "coffee" : "arrow_right_alt";
    if (model_.target() == LockAction::Poweroff) icon = "power_settings_new";
    else if (model_.target() == LockAction::Reboot) icon = "restart_alt";
    drawButton(cr, l.confirm, Button::Confirm, true, icon, 24);
}

void LockView::drawLeft(cairo_t* cr, const Layout& l) {
    drawToolbar(cr, l.left);
    const double icon = theme_.pixelSize.huge;
    const Color color = theme_.color("colOnSurfaceVariant");
    const double top = l.left.cy() - icon / 2;
    drawSymbol(cr, "account_circle", theme_, icon, {l.userX, top, icon, icon}, color, 0, 1);
    drawText(cr, status_.username, plain(status_.username),
             {l.userX + icon + 4, l.left.y, l.layoutX - l.userX - icon, l.left.h}, color, HAlign::Left, false);
    drawSymbol(cr, "keyboard_alt", theme_, icon, {l.layoutX, top, icon, icon}, color, 0, 1);
    drawText(cr, status_.layout, plain(status_.layout), {l.layoutX + icon + 8, l.left.y, l.left.right() - l.layoutX, l.left.h},
             color, HAlign::Left, false);
}

void LockView::drawRight(cairo_t* cr, const Layout& l) {
    drawToolbar(cr, l.right);
    if (status_.battery) {
        const double icon = theme_.pixelSize.huge;
        const Color color = theme_.color(status_.low && !status_.charging ? "colError" : "colOnSurfaceVariant");
        drawSymbol(cr, status_.charging ? "bolt" : "battery_android_full", theme_, icon,
                   {l.batteryX, l.right.cy() - icon / 2, icon, icon}, color, 0, 1);
        const std::string text = std::to_string(std::lround(status_.percentage * 100));
        drawText(cr, text, plain(text), {l.batteryX + icon + 4, l.right.y, l.sleep.x - l.batteryX - icon, l.right.h},
                 color, HAlign::Left, false);
    }
    drawButton(cr, l.sleep, Button::Sleep, false, "dark_mode", 22);
    drawButton(cr, l.power, Button::Power, model_.target() == LockAction::Poweroff, "power_settings_new", 22);
    drawButton(cr, l.reboot, Button::Reboot, model_.target() == LockAction::Reboot, "restart_alt", 22);
}

void LockView::draw(cairo_t* cr, Clock::time_point now) {
    if (!appeared_) {
        appeared_ = true;
        appear_.jump(0.9);
        appear_.animateTo(1, animationMs(theme_.animation.elementMove.duration),
                          theme_.animationCurves.expressiveFastSpatial, now);
        fade_.jump(0);
        fade_.animateTo(1, theme_.animation.elementMoveFast, now);
    }
    drawBackground(cr, now);
    drawClock(cr, now);

    const Layout l = layout();
    const double k = appear_.value(now);
    const double opacity = fade_.value(now);
    const auto island = [&](const Rect& r, const auto& body) {
        cairo_save(cr);
        cairo_translate(cr, r.cx(), r.cy());
        cairo_scale(cr, k, k);
        cairo_translate(cr, -r.cx(), -r.cy());
        if (opacity < 1) cairo_push_group(cr);
        body();
        if (opacity < 1) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, opacity);
        }
        cairo_restore(cr);
    };
    island(l.left, [&] { drawLeft(cr, l); });
    island(l.main, [&] { drawMain(cr, l, now); });
    island(l.right, [&] { drawRight(cr, l); });
}

bool LockView::animating(Clock::time_point now) const {
    return !appeared_ || zoom_.running(now) || appear_.running(now) || fade_.running(now) || cursorX_.running(now)
           || scroll_.running(now) || model_.animating(now);
}

int LockView::timeoutMs(Clock::time_point now) const {
    return config_.clock.enable ? clock_.timeoutMs(now) : -1;
}

}  // namespace codenamemeep
