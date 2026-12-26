#include "background/widgets.h"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>
#include <nlohmann/json.hpp>
#include <vector>

#include "bar/layout.h"  // formatDateTime
#include "foundation/store.h"
#include "ui/shapes.h"

namespace codenamemeep {

namespace {

constexpr double kCookieSize = 230;
constexpr double kColumnSpacing = 10;
constexpr double kStatusRowHeight = 10;  // StatusRow with nothing to say: its 5 px padding

double degToRad(double d) { return d * M_PI / 180; }

// Three box blurs on the alpha of an ARGB32 surface (a Gaussian's stand-in).
void blurAlpha(cairo_surface_t* surface, int radius) {
    if (radius <= 0) return;
    cairo_surface_flush(surface);
    const int w = cairo_image_surface_get_width(surface);
    const int h = cairo_image_surface_get_height(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    unsigned char* data = cairo_image_surface_get_data(surface);
    std::vector<double> a(static_cast<size_t>(w) * h), tmp(a.size());
    for (int y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const uint32_t*>(data + static_cast<ptrdiff_t>(y) * stride);
        for (int x = 0; x < w; ++x) a[static_cast<size_t>(y) * w + x] = static_cast<double>(row[x] >> 24);
    }
    const auto pass = [&](bool horizontal) {
        const int n = horizontal ? w : h;
        const int lines = horizontal ? h : w;
        for (int line = 0; line < lines; ++line) {
            const auto at = [&](int i) -> double& {
                return horizontal ? a[static_cast<size_t>(line) * w + i] : a[static_cast<size_t>(i) * w + line];
            };
            double sum = 0;
            for (int i = -radius; i <= radius; ++i) sum += (i >= 0 && i < n) ? at(i) : 0;
            for (int i = 0; i < n; ++i) {
                (horizontal ? tmp[static_cast<size_t>(line) * w + i] : tmp[static_cast<size_t>(i) * w + line]) =
                    sum / (2 * radius + 1);
                const int out = i - radius;
                const int in = i + radius + 1;
                if (out >= 0) sum -= at(out);
                if (in < n) sum += at(in);
            }
        }
        a.swap(tmp);
    };
    for (int k = 0; k < 3; ++k) {
        pass(true);
        pass(false);
    }
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(data + static_cast<ptrdiff_t>(y) * stride);
        for (int x = 0; x < w; ++x) {
            const auto alpha = static_cast<uint32_t>(std::clamp(a[static_cast<size_t>(y) * w + x], 0.0, 255.0));
            row[x] = alpha << 24;  // black, premultiplied; painted as a mask
        }
    }
    cairo_surface_mark_dirty(surface);
}

// StyledDropShadow (radius 8) of a shape `size` square: an alpha mask with
// `margin` around it.
cairo_surface_t* shapeShadow(const std::function<void(cairo_t*)>& path, double size, int margin) {
    const int px = static_cast<int>(std::ceil(size)) + margin * 2;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
    cairo_t* cr = cairo_create(surface);
    cairo_translate(cr, margin, margin);
    path(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, 1);
    cairo_fill(cr);
    cairo_destroy(cr);
    blurAlpha(surface, 3);
    return surface;
}

void paintShadow(cairo_t* cr, cairo_surface_t* shadow, double x, double y, int margin, const Color& color) {
    if (!shadow) return;
    setColor(cr, color);
    cairo_mask_surface(cr, shadow, x - margin, y - margin);
}

void appendCubics(cairo_t* cr, const std::vector<ShapeCubic>& cubics, double x, double y, double size) {
    if (cubics.empty()) return;
    cairo_move_to(cr, x + cubics[0][0] * size, y + cubics[0][1] * size);
    for (const ShapeCubic& c : cubics) {
        cairo_curve_to(cr, x + c[2] * size, y + c[3] * size, x + c[4] * size, y + c[5] * size, x + c[6] * size,
                       y + c[7] * size);
    }
    cairo_close_path(cr);
}

// SineCookie.qml's polyline.
void appendSineCookie(cairo_t* cr, double x, double y, double size, double sides) {
    const double amplitude = size / 50;
    const double radius = size / 2 - amplitude;
    const double cx = x + size / 2;
    const double cy = y + size / 2;
    for (int i = 0; i <= 360; ++i) {
        const double angle = i / 360.0 * 2 * M_PI;
        const double wave = std::sin(angle * sides + M_PI / 2) * amplitude;
        const double px = std::cos(angle) * (radius + wave) + cx;
        const double py = std::sin(angle) * (radius + wave) + cy;
        if (i == 0) cairo_move_to(cr, px, py);
        else cairo_line_to(cr, px, py);
    }
    cairo_close_path(cr);
}

// A Rectangle in an item turned by `degrees` around (cx, cy): `r` in the
// item's unrotated coordinates.
void fillTurned(cairo_t* cr, double cx, double cy, double degrees, const Rect& r, double radius, const Color& color) {
    cairo_save(cr);
    cairo_translate(cr, cx, cy);
    cairo_rotate(cr, degToRad(degrees));
    cairo_translate(cr, -cx, -cy);
    fillRounded(cr, r, std::min(radius, std::min(r.w, r.h) / 2), color);
    cairo_restore(cr);
}

TextStyle weighted(const std::string& family, double size, int weight) {
    TextStyle s{family, size, "wght=" + std::to_string(weight), weight};
    return s;
}

// Text.Raised: the text again one pixel down in the style colour, under it.
void drawRaised(cairo_t* cr, const std::string& text, const TextStyle& style, const Rect& box, const Color& color,
                const Color& shadow, HAlign align) {
    drawText(cr, text, style, {box.x, box.y + 1, box.w, box.h}, shadow, align, false);
    drawText(cr, text, style, box, color, align, false);
}

std::vector<std::string> splitTime(const std::string& time) {
    std::vector<std::string> out;
    std::string current;
    for (char c : time) {
        if (c == ':' || c == ' ') {
            out.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    out.push_back(current);
    return out;
}

bool isTwoDigits(const std::string& s) {
    for (size_t i = 0; i + 1 < s.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(s[i])) && std::isdigit(static_cast<unsigned char>(s[i + 1]))) return true;
    }
    return false;
}

std::string padTwo(const std::string& s) {
    return s.size() >= 2 ? s : std::string(2 - s.size(), '0') + s;
}

}  // namespace

// ---------------------------------------------------------------- config

ClockWidgetConfig ClockWidgetConfig::read(const SettingsStore& c) {
    ClockWidgetConfig r;
    const std::string k = "background.widgets.clock.";
    r.enable = c.getBool(k + "enable", r.enable);
    r.showOnlyWhenLocked = c.getBool(k + "showOnlyWhenLocked", r.showOnlyWhenLocked);
    r.placement = c.getString(k + "placementStrategy", r.placement);
    r.x = c.getDouble(k + "x", r.x);
    r.y = c.getDouble(k + "y", r.y);
    r.style = c.getString(k + "style", r.style);
    r.sides = std::clamp(c.getInt(k + "cookie.sides", r.sides), 0, 40);
    r.dialNumberStyle = c.getString(k + "cookie.dialNumberStyle", r.dialNumberStyle);
    r.hourHandStyle = c.getString(k + "cookie.hourHandStyle", r.hourHandStyle);
    r.minuteHandStyle = c.getString(k + "cookie.minuteHandStyle", r.minuteHandStyle);
    r.secondHandStyle = c.getString(k + "cookie.secondHandStyle", r.secondHandStyle);
    r.dateStyle = c.getString(k + "cookie.dateStyle", r.dateStyle);
    r.timeIndicators = c.getBool(k + "cookie.timeIndicators", r.timeIndicators);
    r.hourMarks = c.getBool(k + "cookie.hourMarks", r.hourMarks);
    r.constantlyRotate = c.getBool(k + "cookie.constantlyRotate", r.constantlyRotate);
    r.useSineCookie = c.getBool(k + "cookie.useSineCookie", r.useSineCookie);
    r.vertical = c.getBool(k + "digital.vertical", r.vertical);
    r.showDate = c.getBool(k + "digital.showDate", r.showDate);
    r.adaptiveAlignment = c.getBool(k + "digital.adaptiveAlignment", r.adaptiveAlignment);
    r.fontFamily = c.getString(k + "digital.font.family", r.fontFamily);
    r.fontWeight = std::clamp(c.getDouble(k + "digital.font.weight", r.fontWeight), 1.0, 1000.0);
    r.fontWidth = std::clamp(c.getDouble(k + "digital.font.width", r.fontWidth), 25.0, 151.0);
    r.fontSize = std::clamp(c.getDouble(k + "digital.font.size", r.fontSize), 8.0, 700.0);
    r.fontRoundness = std::clamp(c.getDouble(k + "digital.font.roundness", r.fontRoundness), 0.0, 100.0);
    r.quoteEnable = c.getBool(k + "quote.enable", r.quoteEnable);
    r.quote = c.getString(k + "quote.text", r.quote);
    r.secondPrecision = c.getBool("time.secondPrecision", r.secondPrecision);
    r.timeFormat = c.getString("time.format", r.timeFormat);
    r.dateFormat = c.getString("time.dateFormat", r.dateFormat);
    return r;
}

WeatherWidgetConfig WeatherWidgetConfig::read(const SettingsStore& c) {
    WeatherWidgetConfig r;
    const std::string k = "background.widgets.weather.";
    r.enable = c.getBool(k + "enable", r.enable);
    r.placement = c.getString(k + "placementStrategy", r.placement);
    r.x = c.getDouble(k + "x", r.x);
    r.y = c.getDouble(k + "y", r.y);
    return r;
}

std::optional<RegionResult> parseRegionJson(const std::string& text) {
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return std::nullopt;
    const auto cx = json.find("center_x");
    const auto cy = json.find("center_y");
    if (cx == json.end() || cy == json.end() || !cx->is_number() || !cy->is_number()) return std::nullopt;
    RegionResult r;
    r.centerX = cx->get<double>();
    r.centerY = cy->get<double>();
    if (const auto d = json.find("dominant_color"); d != json.end() && d->is_string()) {
        Color c;
        if (Color::parse(d->get<std::string>(), c)) r.dominant = c;
    }
    return r;
}

Color colorWithLightness(const Color& c, double lightness) {
    return Color::adaptToAccent(Color::hsla(0, 0, std::clamp(lightness, 0.0, 1.0), c.a), c);
}

// ---------------------------------------------------------------- base

void BackgroundWidgetView::setScreen(double width, double height) {
    if (width == screenW_ && height == screenH_) return;
    screenW_ = width;
    screenH_ = height;
    needsDraw = true;
}

void BackgroundWidgetView::setRegion(const RegionResult& region) {
    dominant_ = region.dominant;
    const TextSize size = contentSize();
    regionX_ = region.centerX - size.width / 2;
    regionY_ = region.centerY - size.height / 2;
    needsDraw = true;
}

double BackgroundWidgetView::contentX() const {
    const double w = contentSize().width;
    double x = configX();
    if (dragging_) x = dragX_;
    else if (movedX_) x = *movedX_;
    else if (placement() != "free" && regionX_) x = *regionX_;
    return std::max(0.0, std::min(x, screenW_ - w));
}

double BackgroundWidgetView::contentY() const {
    const double h = contentSize().height;
    double y = configY();
    if (dragging_) y = dragY_;
    else if (movedY_) y = *movedY_;
    else if (placement() != "free" && regionY_) y = *regionY_;
    return std::max(0.0, std::min(y, screenH_ - h));
}

Color BackgroundWidgetView::colText() const {
    if (plainBackground_) return theme().color("colOnLayer0");
    const Color primary = theme().color("colPrimary");
    const Color dominant = dominant_.value_or(primary);
    return colorWithLightness(primary, dominant.hslLightness() < 0.5 ? 0.8 : 0.12);
}

PanelLayer BackgroundWidgetView::layer() const {
    PanelLayer l;
    l.layer = PanelLayer::Layer::Bottom;
    l.anchor = 1 | 4;  // top | left
    const TextSize size = contentSize();
    l.width = static_cast<int>(std::ceil(size.width + kPad * 2));
    l.height = static_cast<int>(std::ceil(size.height + kPad * 2));
    marginLeft_ = std::max(0.0, std::round(contentX() - kPad));
    marginTop_ = std::max(0.0, std::round(contentY() - kPad));
    l.marginLeft = static_cast<int>(marginLeft_);
    l.marginTop = static_cast<int>(marginTop_);
    l.exclusiveZone = -1;  // never pushed by bars' zones: placed on the screen
    l.inputEverywhere = false;
    if (placement() == "free") {
        l.input.push_back({contentX() - marginLeft_, contentY() - marginTop_, size.width, size.height});
    }
    return l;
}

void BackgroundWidgetView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    needsDraw = true;
}

void BackgroundWidgetView::draw(cairo_t* cr, Clock::time_point now) {
    const TextSize size = contentSize();
    const double x = contentX() - marginLeft_;
    const double y = contentY() - marginTop_;
    const double target = (placement() == "free" && pressed_) ? 1.05 : 1;
    if (!scalePlaced_) {
        scale_.jump(target);
        scalePlaced_ = true;
    } else {
        scale_.animateTo(target, theme().animation.elementResize, now);
    }
    const double k = scale_.value(now);
    cairo_save(cr);
    if (k != 1) {
        cairo_translate(cr, x + size.width / 2, y + size.height / 2);
        cairo_scale(cr, k, k);
        cairo_translate(cr, -(x + size.width / 2), -(y + size.height / 2));
    }
    drawContent(cr, x, y, now);
    cairo_restore(cr);
}

int BackgroundWidgetView::timeoutMs(Clock::time_point now) const {
    if (scale_.running(now)) return 0;
    return contentTimeoutMs(now);
}

void BackgroundWidgetView::pointerMotion(double x, double y) {
    if (!pressed_ || placement() != "free") return;
    const double screenX = marginLeft_ + x;
    const double screenY = marginTop_ + y;
    if (!dragging_ && std::hypot(screenX - grabX_, screenY - grabY_) < 3) return;
    dragging_ = true;
    dragX_ = startX_ + (screenX - grabX_);
    dragY_ = startY_ + (screenY - grabY_);
    needsDraw = true;
}

void BackgroundWidgetView::pointerLeave() {
    // A drag goes on outside (the surface follows the pointer, but may lag a frame).
}

void BackgroundWidgetView::press(double x, double y, uint32_t button) {
    if (button != BTN_LEFT || placement() != "free") return;
    pressed_ = true;
    grabX_ = marginLeft_ + x;
    grabY_ = marginTop_ + y;
    startX_ = contentX();
    startY_ = contentY();
    needsDraw = true;
}

void BackgroundWidgetView::release(double, double, uint32_t button) {
    if (button != BTN_LEFT || !pressed_) return;
    pressed_ = false;
    if (dragging_) {
        const double x = contentX();
        const double y = contentY();
        dragging_ = false;
        movedX_ = x;
        movedY_ = y;
        if (env_.savePosition) env_.savePosition(x, y);
    }
    needsDraw = true;
}

// ---------------------------------------------------------------- clock

ClockWidgetView::~ClockWidgetView() {
    dropShadowCache();
}

void ClockWidgetView::dropShadowCache() {
    if (shadow_) cairo_surface_destroy(shadow_);
    shadow_ = nullptr;
}

void ClockWidgetView::setConfig(const ClockWidgetConfig& config) {
    if (config == config_) return;
    // The config caught up with a drag.
    if (config.x != config_.x || config.y != config_.y || config.placement != config_.placement) {
        movedX_.reset();
        movedY_.reset();
    }
    config_ = config;
    needsDraw = true;
}

ClockWidgetView::Hands ClockWidgetView::handsAt(int hour, int minute, int second) {
    Hands h;
    h.hourDegrees = -90 + 360.0 / 12 * ((hour % 12) + minute / 60.0);
    h.minuteDegrees = -90 + 360.0 / 60 * minute;
    h.secondDegrees = 360.0 / 60 * second + 90;
    return h;
}

TextStyle ClockWidgetView::digitalStyle() const {
    std::string axes = "wght=" + std::to_string(static_cast<int>(std::lround(config_.fontWeight)));
    axes += ",wdth=" + std::to_string(static_cast<int>(std::lround(config_.fontWidth)));
    axes += ",ROND=" + std::to_string(static_cast<int>(std::lround(config_.fontRoundness)));
    return {config_.fontFamily, config_.fontSize, axes, static_cast<int>(std::lround(config_.fontWeight))};
}

TextSize ClockWidgetView::quoteSize() const {
    const Theme& t = theme();
    const TextSize text = measurer().measure(config_.quote, {t.fontFamily.reading, static_cast<double>(t.pixelSize.large), ""});
    const double icon = t.pixelSize.huge;
    return {icon + 4 + text.width + 16, std::max(icon, text.height) + 8};
}

TextSize ClockWidgetView::digitalSize() const {
    const Theme& t = theme();
    const std::string time = formatDateTime(std::time(nullptr), config_.timeFormat);
    const TextStyle big = digitalStyle();
    const std::vector<std::string> parts = splitTime(time);
    double w = 0;
    double h = 0;
    const TextSize top = measurer().measure(config_.vertical ? padTwo(parts[0]) : time, big);
    w = top.width;
    h = top.height;
    if (config_.vertical && parts.size() > 1) {
        const TextSize bottom = measurer().measure(padTwo(parts[1]), big);
        w = std::max(w, bottom.width);
        h += 4 - 40 + bottom.height;
    }
    if (config_.showDate) {
        const TextSize date = measurer().measure(formatDateTime(std::time(nullptr), config_.dateFormat),
                                                 weighted(t.fontFamily.expressive, 20, 350));
        w = std::max(w, date.width);
        h += 4 - 20 + date.height;
    }
    if (config_.quoteEnable && !config_.quote.empty()) {
        const TextSize quote = measurer().measure(config_.quote, weighted(t.fontFamily.expressive, t.pixelSize.normal, 350));
        w = std::max(w, quote.width);
        h += 4 + quote.height;
    }
    return {std::ceil(w), std::ceil(h)};
}

TextSize ClockWidgetView::contentSize() const {
    TextSize s;
    if (config_.style == "digital") {
        s = digitalSize();
    } else {
        s = {kCookieSize, kCookieSize};
        if (config_.quoteEnable && !config_.quote.empty()) {
            const TextSize q = quoteSize();
            s.width = std::max(s.width, q.width);
            s.height += kColumnSpacing + q.height;
        }
    }
    const TextSize status = statusSize();
    s.width = std::max(s.width, status.width);
    s.height += kColumnSpacing + status.height;
    return s;
}

void ClockWidgetView::setLocked(bool showText, bool overBlur) {
    lockedText_ = showText;
    plainBackground_ = overBlur;
    needsDraw = true;
}

TextSize ClockWidgetView::statusSize() const {
    if (!lockedText_) return {0, kStatusRowHeight};
    const Theme& t = theme();
    const TextSize text = measurer().measure(tr().tr("Locked"), weighted(t.fontFamily.main, t.pixelSize.large, 400));
    const double icon = t.pixelSize.huge;
    // Two fillers of implicitWidth 1 and the 14 px spacing around the text.
    return {std::ceil(icon + 4 + text.width) + 2 + 14 * 2 + 10, std::ceil(std::max(icon, text.height)) + 10};
}

void ClockWidgetView::drawStatus(cairo_t* cr, double x, double y, double width) {
    if (!lockedText_) return;
    const Theme& t = theme();
    const TextSize row = statusSize();
    const Rect box{x + (width - row.width) / 2, y, row.width, row.height};
    const bool cookie = config_.style != "digital";
    Color color = colText();
    if (cookie) {
        drawShadow(cr, box, t.rounding.small, t.color("colShadow"), 9);
        fillRounded(cr, box, t.rounding.small, t.color("colSecondaryContainer"));
        color = t.color("colOnSecondaryContainer");
    }
    const std::string label = tr().tr("Locked");
    const TextStyle style = weighted(t.fontFamily.main, t.pixelSize.large, 400);
    const TextSize text = measurer().measure(label, style);
    const double icon = t.pixelSize.huge;
    const double left = box.cx() - (icon + 4 + text.width) / 2;
    drawSymbol(cr, "lock", t, icon, {left, box.cy() - icon / 2, icon, icon}, color);
    drawRaised(cr, label, style, {left + icon + 4, box.cy() - text.height / 2, text.width + 2, text.height}, color,
               t.color("colShadow"), HAlign::Left);
}

int ClockWidgetView::contentTimeoutMs(Clock::time_point) const {
    if (config_.style != "digital" && config_.constantlyRotate) return 33;
    const bool seconds = config_.secondPrecision && config_.style != "digital"
                         && (config_.secondHandStyle != "hide" || config_.dateStyle == "border");
    const auto wall = std::chrono::system_clock::now().time_since_epoch();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(wall).count();
    const long long period = seconds ? 1000 : 60000;
    return static_cast<int>(period - ms % period) + 5;
}

void ClockWidgetView::drawContent(cairo_t* cr, double x, double y, Clock::time_point now) {
    const TextSize size = contentSize();
    drawStatus(cr, x, y + size.height - statusSize().height, size.width);
    if (config_.style == "digital") {
        drawDigital(cr, x, y, size.width);
        return;
    }
    drawCookie(cr, x + (size.width - kCookieSize) / 2, y, now);
    if (config_.quoteEnable && !config_.quote.empty()) {
        const TextSize q = quoteSize();
        drawQuote(cr, x + (size.width - q.width) / 2, y + kCookieSize + kColumnSpacing);
    }
}

void ClockWidgetView::drawQuote(cairo_t* cr, double x, double y) {
    const Theme& t = theme();
    const TextSize q = quoteSize();
    const Rect box{x, y, q.width, q.height};
    drawShadow(cr, {box.x, box.y + 2, box.w, box.h}, t.rounding.small, t.color("colShadow"), 12);
    fillRounded(cr, box, t.rounding.small, t.color("colSecondaryContainer"));
    const double icon = t.pixelSize.huge;
    drawSymbol(cr, "format_quote", t, icon, {x + 8, y + 4, icon, icon}, t.color("colOnSecondaryContainer"));
    drawText(cr, config_.quote, {t.fontFamily.reading, static_cast<double>(t.pixelSize.large), ""},
             {x + 8 + icon + 4, y + 4, box.w - 16 - icon - 4, q.height - 8}, t.color("colOnSecondaryContainer"), HAlign::Left,
             false);
}

void ClockWidgetView::drawDigital(cairo_t* cr, double x, double y, double width) {
    const Theme& t = theme();
    const std::time_t clock = std::time(nullptr);
    const std::string time = formatDateTime(clock, config_.timeFormat);
    const std::vector<std::string> parts = splitTime(time);
    const Color text = colText();
    const Color shadow = t.color("colShadow");
    // textHorizontalAlignment: by the third of the screen it is in.
    HAlign align = HAlign::Center;
    bool right = false;
    if (config_.adaptiveAlignment && !config_.vertical && screenWidth() > 0) {
        const double cx = contentX();
        if (cx < screenWidth() / 3) align = HAlign::Left;
        else if (cx > screenWidth() * 2 / 3) right = true;
    }
    const auto place = [&](const std::string& s, const TextStyle& style, double top, bool centred) {
        const TextSize m = measurer().measure(s, style);
        double left = x + (width - m.width) / 2;
        if (!centred && align == HAlign::Left) left = x;
        if (!centred && right) left = x + width - m.width;
        drawRaised(cr, s, style, {left, top, m.width + 2, m.height}, text, shadow, HAlign::Left);
        return m.height;
    };
    const TextStyle big = digitalStyle();
    double cy = y;
    cy += place(config_.vertical ? padTwo(parts[0]) : time, big, cy, true);
    if (config_.vertical && parts.size() > 1) cy += place(padTwo(parts[1]), big, cy + 4 - 40, false) + 4 - 40;
    if (config_.showDate) {
        const TextStyle date = weighted(t.fontFamily.expressive, 20, 350);
        cy += place(formatDateTime(clock, config_.dateFormat), date, cy + 4 - 20, false) + 4 - 20;
    }
    if (config_.quoteEnable && !config_.quote.empty()) {
        place(config_.quote, weighted(t.fontFamily.expressive, t.pixelSize.normal, 350), cy + 4, false);
    }
}

void ClockWidgetView::drawCookie(cairo_t* cr, double x, double y, Clock::time_point now) {
    const Theme& t = theme();
    const double s = kCookieSize;
    const double cx = x + s / 2;
    const double cy = y + s / 2;
    const Color colBackground = t.color("colPrimaryContainer");
    const Color colOnBackground = Color::mix(t.color("colSecondary"), colBackground, 0.15);
    const Color colInfo = Color::mix(t.color("colPrimary"), colBackground, 0.55);
    const Color colHour = t.color("colPrimary");
    const Color colMinute = t.color("colTertiary");
    const Color colSecond = t.color("colPrimary");

    std::time_t clock = std::time(nullptr);
    std::tm local{};
    localtime_r(&clock, &local);
    const std::string time = formatDateTime(clock, config_.timeFormat);
    const std::vector<std::string> numbers = splitTime(time);
    int hour = 0;
    try {
        hour = std::stoi(numbers[0]) % 12;
    } catch (...) {
        hour = local.tm_hour % 12;
    }
    const Hands hands = handsAt(hour, local.tm_min, local.tm_sec);

    // The cookie and its shadow (turning for constantlyRotate: 360 -> 0 in 30 s).
    double turn = 0;
    if (config_.constantlyRotate) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        turn = 360.0 - static_cast<double>(ms % 30000) / 30000.0 * 360.0;
    }
    const auto cookiePath = [this, s](cairo_t* c) {
        if (config_.useSineCookie) appendSineCookie(c, 0, 0, s, config_.sides);
        else appendCubics(c, cookieCubics(config_.sides), 0, 0, s);
    };
    constexpr int kShadowMargin = 16;
    if (!shadow_ || shadowSides_ != config_.sides || shadowSine_ != config_.useSineCookie) {
        dropShadowCache();
        shadow_ = shapeShadow(cookiePath, s, kShadowMargin);
        shadowSides_ = config_.sides;
        shadowSine_ = config_.useSineCookie;
    }
    cairo_save(cr);
    cairo_translate(cr, cx, cy);
    cairo_rotate(cr, degToRad(turn));
    cairo_translate(cr, -s / 2, -s / 2);
    paintShadow(cr, shadow_, 0, 0, kShadowMargin, t.color("colShadow"));
    cookiePath(cr);
    setColor(cr, colBackground);
    cairo_fill(cr);
    cairo_restore(cr);

    // MinuteMarks.
    if (config_.dialNumberStyle == "dots") {
        for (int i = 0; i < 12; ++i) {
            const double a = degToRad(30.0 * i);
            const double r = s / 2 - 10 - 12 - 6;
            cairo_new_path(cr);
            cairo_arc(cr, cx - std::cos(a) * r, cy - std::sin(a) * r, 6, 0, 2 * M_PI);
            setColor(cr, colOnBackground);
            cairo_fill(cr);
        }
    } else if (config_.dialNumberStyle == "full") {
        const double left = x + 10 + 12;
        for (int i = 0; i < 12; ++i) fillTurned(cr, cx, cy, 30.0 * i, {left, cy - 2, 18, 4}, 2, colOnBackground);
        for (int i = 0; i < 60; ++i) fillTurned(cr, cx, cy, 6.0 * i, {left, cy - 1, 7, 2}, 1, colOnBackground);
    } else if (config_.dialNumberStyle == "numbers") {
        const TextStyle style = weighted(t.fontFamily.reading, 80, 900);
        for (int i = 0; i < 4; ++i) {
            const double a = degToRad(90.0 * (i + 1));
            const double r = s / 2 - 10 - 40;
            const double nx = cx + std::sin(a) * r;
            const double ny = cy - std::cos(a) * r;
            const std::string text = std::to_string(3 * (i + 1));
            const TextSize m = measurer().measure(text, style);
            drawText(cr, text, style, {nx - m.width / 2, ny - m.height / 2, m.width + 2, m.height}, colOnBackground,
                     HAlign::Left, false);
        }
    }
    // HourMarks.
    if (config_.hourMarks) {
        const double d = 135;
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, d / 2, 0, 2 * M_PI);
        setColor(cr, colOnBackground);
        cairo_fill(cr);
        const Color mark = Color::mix(colInfo, colOnBackground, 0.5);
        for (int i = 0; i < 12; ++i) fillTurned(cr, cx, cy, 30.0 * i, {cx - d / 2 + 8, cy - 2, 12, 4}, 2, mark);
    }
    // TimeColumn.
    if (config_.timeIndicators) {
        std::vector<std::pair<std::string, TextStyle>> rows;
        double total = 0;
        for (const std::string& n : numbers) {
            const std::string text = padTwo(n);
            const bool ampm = !isTwoDigits(text);
            const double px = config_.hourMarks ? (ampm ? 20 : 40) : (ampm ? 26 : 68);
            const TextStyle style = weighted(t.fontFamily.expressive, px, 700);
            total += measurer().measure(text, style).height;
            rows.emplace_back(text, style);
        }
        total -= 16.0 * static_cast<double>(rows.size() - 1);
        double ty = cy - total / 2;
        for (const auto& [text, style] : rows) {
            const TextSize m = measurer().measure(text, style);
            drawText(cr, text, style, {cx - m.width / 2, ty, m.width + 2, m.height}, colInfo, HAlign::Left, false);
            ty += m.height - 16;
        }
    }
    const auto hourHand = [&] {
        if (config_.hourHandStyle == "hide") return;
        const bool classic = config_.hourHandStyle == "classic";
        const double w = classic ? 8 : 20;
        const Rect r{cx - 10 - (classic ? 15 : 0), cy - w / 2, 72, w};
        const double radius = classic ? 2 : 10;
        cairo_save(cr);
        cairo_translate(cr, cx, cy);
        cairo_rotate(cr, degToRad(hands.hourDegrees));
        cairo_translate(cr, -cx, -cy);
        if (config_.hourHandStyle != "hollow") fillRounded(cr, r, radius, colHour);
        cairo_new_path(cr);
        roundedRect(cr, {r.x + 2, r.y + 2, r.w - 4, r.h - 4}, std::max(0.0, radius - 2));
        setColor(cr, colHour);
        cairo_set_line_width(cr, 4);
        cairo_stroke(cr);
        cairo_restore(cr);
    };
    const auto date = [&] {
        if (config_.dateStyle == "border") {
            const std::string text = formatDateTime(clock, "ddd dd");
            const double step = 12.0;
            double rotation = 0;
            const size_t count = std::max<size_t>(1, text.size());
            if (config_.secondPrecision) rotation = 6.0 * local.tm_sec + 180 - step * static_cast<double>(count) / 2;
            const TextStyle style{t.fontFamily.title, 30, t.variableAxes.title};
            cairo_save(cr);
            cairo_translate(cr, cx, cy);
            cairo_rotate(cr, degToRad(rotation));
            for (size_t i = 0; i < text.size(); ++i) {
                const double angle = degToRad(static_cast<double>(i) * step) - M_PI / 2;
                const std::string ch(1, text[i]);
                const TextSize m = measurer().measure(ch, style);
                cairo_save(cr);
                cairo_translate(cr, 90 * std::cos(angle), 90 * std::sin(angle));
                cairo_rotate(cr, angle + M_PI / 2);
                drawText(cr, ch, style, {-m.width / 2, -m.height / 2, m.width + 2, m.height}, colInfo, HAlign::Left, false);
                cairo_restore(cr);
            }
            cairo_restore(cr);
        } else if (config_.dateStyle == "rect") {
            const Rect r{x + s - 10 - 45, cy - 15, 45, 30};
            fillRounded(cr, r, t.rounding.small, Color::mix(colInfo, t.color("colSecondaryContainerHover"), 0.5));
            const TextStyle style = weighted(t.fontFamily.expressive, 20, 1000);
            const std::string text = formatDateTime(clock, "dd");
            const TextSize m = measurer().measure(text, style);
            drawText(cr, text, style, {r.cx() - m.width / 2, r.cy() - m.height / 2, m.width + 2, m.height},
                     t.color("colSecondaryHover"), HAlign::Left, false);
        } else if (config_.dateStyle == "bubble") {
            const auto bubble = [&](const Rect& r, MaterialShapeKind shape, const Color& bg, const Color& fg,
                                    const std::string& text) {
                cairo_new_path(cr);
                appendMaterialShape(cr, shape, r);
                setColor(cr, bg);
                cairo_fill(cr);
                const TextStyle style = weighted(t.fontFamily.expressive, 30, 900);
                const TextSize m = measurer().measure(text, style);
                drawText(cr, text, style, {r.cx() - m.width / 2, r.cy() - m.height / 2, m.width + 2, m.height}, fg,
                         HAlign::Left, false);
            };
            bubble({x, y, 64, 64}, MaterialShapeKind::Pentagon, t.color("colTertiaryContainer"),
                   t.color("colOnTertiaryContainer"), formatDateTime(clock, "d"));
            bubble({x + s - 64, y + s - 64, 64, 64}, MaterialShapeKind::Pill, t.color("colSecondaryContainer"),
                   t.color("colOnSecondaryContainer"), formatDateTime(clock, "MM"));
        }
    };
    const bool hollow = config_.hourHandStyle == "hollow";
    if (hollow) hourHand();
    date();
    // Minute hand.
    if (config_.minuteHandStyle != "hide") {
        const std::string& style = config_.minuteHandStyle;
        const double w = style == "bold" ? 20 : style == "medium" ? 12 : 5;
        const double left = cx - w / 2 - (style == "classic" ? 15 : 0);
        fillTurned(cr, cx, cy, hands.minuteDegrees, {left, cy - w / 2, 95, w}, style == "classic" ? 2 : w / 2, colMinute);
    }
    if (!hollow) hourHand();
    // Second hand.
    if (config_.secondPrecision && config_.secondHandStyle != "hide") {
        const std::string& style = config_.secondHandStyle;
        if (style == "dot") {
            fillTurned(cr, cx, cy, hands.secondDegrees, {x + 10 + 20, cy - 10, 20, 20}, 10, colSecond);
        } else {
            fillTurned(cr, cx, cy, hands.secondDegrees, {x + 10, cy - 1, 95, 2}, 1, colSecond);
            if (style == "classic") {
                fillTurned(cr, cx, cy, hands.secondDegrees, {x + 40, cy - 7, 14, 14}, t.rounding.small, colSecond);
            }
        }
    }
    // Centre dot.
    if (config_.minuteHandStyle != "bold") {
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, 3, 0, 2 * M_PI);
        setColor(cr, config_.minuteHandStyle == "medium" ? colBackground : colMinute);
        cairo_fill(cr);
    }
}

// ---------------------------------------------------------------- weather

WeatherWidgetView::~WeatherWidgetView() {
    if (shadow_) cairo_surface_destroy(shadow_);
}

void WeatherWidgetView::setConfig(const WeatherWidgetConfig& config) {
    if (config == config_) return;
    if (config.x != config_.x || config.y != config_.y || config.placement != config_.placement) {
        movedX_.reset();
        movedY_.reset();
    }
    config_ = config;
    needsDraw = true;
}

void WeatherWidgetView::setWeather(const std::string& temp, const std::string& symbol) {
    if (temp == temp_ && symbol == symbol_) return;
    temp_ = temp;
    symbol_ = symbol;
    needsDraw = true;
}

void WeatherWidgetView::drawContent(cairo_t* cr, double x, double y, Clock::time_point) {
    const Theme& t = theme();
    constexpr double s = 200;
    constexpr int kShadowMargin = 16;
    if (!shadow_) {
        shadow_ = shapeShadow([](cairo_t* c) { appendMaterialShape(c, MaterialShapeKind::Pill, {0, 0, s, s}); }, s,
                              kShadowMargin);
    }
    paintShadow(cr, shadow_, x, y, kShadowMargin, t.color("colShadow"));
    cairo_new_path(cr);
    appendMaterialShape(cr, MaterialShapeKind::Pill, {x, y, s, s});
    setColor(cr, t.color("colPrimaryContainer"));
    cairo_fill(cr);
    // Weather.data.temp without its unit letter ("12°C" -> "12°").
    std::string temp = temp_;
    if (!temp.empty()) {
        size_t cut = temp.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(temp[cut]) & 0xC0) == 0x80) --cut;
        temp = temp.substr(0, cut);
    }
    const TextStyle style = weighted(t.fontFamily.expressive, 80, 500);
    const TextSize m = measurer().measure(temp, style);
    drawText(cr, temp, style, {x + s - 16 - m.width, y + 20, m.width + 2, m.height}, t.color("colPrimary"), HAlign::Left,
             false);
    drawSymbol(cr, symbol_, t, 80, {x + 16, y + s - 20 - 80, 80, 80}, t.color("colOnPrimaryContainer"));
}

}  // namespace codenamemeep
