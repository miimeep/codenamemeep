// The ii family's background widgets (Background.qml's widgets/): the clock
// (ClockWidget.qml: CookieClock or DigitalClock, the quote) and the weather
// (WeatherWidget.qml), each `background.widgets.<name>`.
//
// In the QML they are items in the full-screen wallpaper window. Here each is
// a small layer surface of its own on the bottom layer (under windows, above
// the wallpaper), placed with margins: a ~300 x 300 buffer instead of a
// screen-sized one, redrawn once a minute (every second only when a second
// hand or rotating date is shown, continuously only for constantlyRotate).
//
// Placement: "free" takes x/y from the config and is draggable (the release
// writes them back); "leastBusy"/"mostBusy" ask the host to run
// least_busy_region.py on the wallpaper, as AbstractBackgroundWidget does.
#pragma once

#include <cairo/cairo.h>

#include <functional>
#include <optional>
#include <string>

#include "foundation/color.h"
#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/anim.h"
#include "ui/paint.h"
#include "ui/panelview.h"

namespace codenamemeep {

class SettingsStore;
struct WeatherData;

struct ClockWidgetConfig {
    bool enable = false;
    bool showOnlyWhenLocked = false;
    std::string placement = "leastBusy";
    double x = 100;
    double y = 100;
    std::string style = "cookie";
    // cookie
    int sides = 14;
    std::string dialNumberStyle = "full";
    std::string hourHandStyle = "fill";
    std::string minuteHandStyle = "medium";
    std::string secondHandStyle = "dot";
    std::string dateStyle = "bubble";
    bool timeIndicators = true;
    bool hourMarks = false;
    bool constantlyRotate = false;
    bool useSineCookie = false;
    // digital
    bool vertical = false;
    bool showDate = true;
    bool adaptiveAlignment = true;
    std::string fontFamily = "Google Sans Flex";
    double fontWeight = 350;
    double fontWidth = 100;
    double fontSize = 90;
    double fontRoundness = 0;
    // quote
    bool quoteEnable = false;
    std::string quote;
    // time
    bool secondPrecision = false;
    std::string timeFormat = "hh:mm";
    std::string dateFormat = "dddd, dd/MM";

    static ClockWidgetConfig read(const SettingsStore& config);
    bool operator==(const ClockWidgetConfig&) const = default;
    // Shown at all (there is no shell lock screen: showOnlyWhenLocked hides it).
    bool shown() const { return enable && !showOnlyWhenLocked; }
    // AbstractBackgroundWidget.refreshPlacementIfNeeded: the script runs.
    bool needsRegion() const { return placement != "free" || style == "digital"; }
};

struct WeatherWidgetConfig {
    bool enable = false;
    std::string placement = "free";
    double x = 400;
    double y = 100;
    static WeatherWidgetConfig read(const SettingsStore& config);
    bool operator==(const WeatherWidgetConfig&) const = default;
    bool needsRegion() const { return placement != "free"; }
};

// least_busy_region.py's JSON: {center_x, center_y, dominant_color}.
struct RegionResult {
    double centerX = 0;
    double centerY = 0;
    std::optional<Color> dominant;
};
std::optional<RegionResult> parseRegionJson(const std::string& text);

// ColorUtils.colorWithLightness
Color colorWithLightness(const Color& c, double lightness);

class BackgroundWidgetView : public PanelView {
public:
    struct Env {
        const Theme& theme;
        const TextMeasurer& measurer;
        const Translation& tr;
        // Draggable widgets: the new top-left (config x/y), on release.
        std::function<void(double x, double y)> savePosition;
    };

    explicit BackgroundWidgetView(Env env) : env_(std::move(env)) {}

    void setScreen(double width, double height);
    void setRegion(const RegionResult& region);
    double contentX() const;  // targetX
    double contentY() const;

    PanelLayer layer() const override;
    void setSize(double width, double height) override;
    void draw(cairo_t* cr, Clock::time_point now) override;
    void pointerMotion(double x, double y) override;
    void pointerLeave() override;
    void press(double x, double y, uint32_t button) override;
    void release(double x, double y, uint32_t button) override;
    int timeoutMs(Clock::time_point now) const override;

    virtual bool needsRegion() const = 0;
    // The content's size (implicitWidth/Height).
    virtual TextSize contentSize() const = 0;

protected:
    virtual std::string placement() const = 0;
    virtual double configX() const = 0;
    virtual double configY() const = 0;
    virtual void drawContent(cairo_t* cr, double x, double y, Clock::time_point now) = 0;
    // The next redraw the content needs by itself (-1: none).
    virtual int contentTimeoutMs(Clock::time_point now) const = 0;

    const Theme& theme() const { return env_.theme; }
    const TextMeasurer& measurer() const { return env_.measurer; }
    const Translation& tr() const { return env_.tr; }
    // colText: the primary colour, light on a dark wallpaper region, dark on a light one.
    Color colText() const;
    bool plainBackground_ = false;  // the locked, blurred wallpaper: colOnLayer0
    double screenWidth() const { return screenW_; }

    static constexpr double kPad = 32;  // room for the shadow and the 1.05 press scale

    Env env_;
    double screenW_ = 0;
    double screenH_ = 0;
    std::optional<double> regionX_;  // the script's placement (target top-left)
    std::optional<double> regionY_;
    std::optional<Color> dominant_;
    // Dragging ("free").
    bool dragging_ = false;
    bool pressed_ = false;
    double dragX_ = 0, dragY_ = 0;      // the content's top-left while dragging
    double grabX_ = 0, grabY_ = 0;      // the pointer on the screen at the press
    double startX_ = 0, startY_ = 0;
    std::optional<double> movedX_;      // after a drag, until the config says so
    std::optional<double> movedY_;
    Tween scale_;
    bool scalePlaced_ = false;
    double width_ = 0, height_ = 0;
    mutable double marginLeft_ = 0, marginTop_ = 0;  // as last asked for
};

class ClockWidgetView : public BackgroundWidgetView {
public:
    ClockWidgetView(Env env, ClockWidgetConfig config) : BackgroundWidgetView(std::move(env)), config_(std::move(config)) {}
    ~ClockWidgetView() override;
    void setConfig(const ClockWidgetConfig& config);
    const ClockWidgetConfig& config() const { return config_; }

    bool needsRegion() const override { return config_.needsRegion(); }
    TextSize contentSize() const override;

    // The clock on the lock screen: colOnLayer0 over the blurred wallpaper,
    // and ClockWidget.qml's StatusRow saying "Locked" (lock.showLockedText).
    void setLocked(bool showText, bool overBlur);

    // Tests: what the cookie clock shows for a time.
    struct Hands {
        double hourDegrees = 0;    // HourHand.rotation
        double minuteDegrees = 0;  // MinuteHand.rotation
        double secondDegrees = 0;  // SecondHand.rotation
    };
    static Hands handsAt(int hour, int minute, int second);

protected:
    std::string placement() const override { return config_.placement; }
    double configX() const override { return config_.x; }
    double configY() const override { return config_.y; }
    void drawContent(cairo_t* cr, double x, double y, Clock::time_point now) override;
    int contentTimeoutMs(Clock::time_point now) const override;

private:
    TextSize statusSize() const;  // the "Locked" row
    void drawStatus(cairo_t* cr, double x, double y, double width);
    TextSize digitalSize() const;
    TextSize quoteSize() const;
    void drawCookie(cairo_t* cr, double x, double y, Clock::time_point now);
    void drawDigital(cairo_t* cr, double x, double y, double width);
    void drawQuote(cairo_t* cr, double x, double y);
    void dropShadowCache();
    TextStyle digitalStyle() const;

    ClockWidgetConfig config_;
    bool lockedText_ = false;
    cairo_surface_t* shadow_ = nullptr;  // the cookie's blurred shadow
    int shadowSides_ = -1;
    bool shadowSine_ = false;
};

class WeatherWidgetView : public BackgroundWidgetView {
public:
    WeatherWidgetView(Env env, WeatherWidgetConfig config) : BackgroundWidgetView(std::move(env)), config_(config) {}
    ~WeatherWidgetView() override;
    void setConfig(const WeatherWidgetConfig& config);
    void setWeather(const std::string& temp, const std::string& symbol);

    bool needsRegion() const override { return config_.needsRegion(); }
    TextSize contentSize() const override { return {200, 200}; }

protected:
    std::string placement() const override { return config_.placement; }
    double configX() const override { return config_.x; }
    double configY() const override { return config_.y; }
    void drawContent(cairo_t* cr, double x, double y, Clock::time_point now) override;
    int contentTimeoutMs(Clock::time_point) const override { return -1; }

private:
    WeatherWidgetConfig config_;
    std::string temp_ = "--°";
    std::string symbol_ = "cloud";
    cairo_surface_t* shadow_ = nullptr;
};

}  // namespace codenamemeep
