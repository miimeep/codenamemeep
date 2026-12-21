// Module 16 verification: the OSD's timer rules and layout as measured in
// the QML, the volume protection, the triggers of Brightness and NightLight,
// and a render of every indicator.
#include <cairo/cairo.h>

#include <cmath>
#include <iostream>

#include "osd/osd.h"
#include "services/brightness.h"
#include "services/nightlight.h"

using namespace codenamemeep;
using Clock = OsdState::Clock;
using std::chrono::milliseconds;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

bool near(double a, double b, double eps = 1e-6) {
    return std::abs(a - b) <= eps;
}

void testState() {
    OsdState osd;
    const auto t0 = Clock::now();
    CHECK(!osd.open() && !osd.deadline());
    osd.changed(OsdIndicator::Brightness, t0, 1000);
    CHECK(osd.open() && osd.indicator() == OsdIndicator::Brightness);
    osd.tick(t0 + milliseconds(999));
    CHECK(osd.open());
    // Another trigger restarts the timer.
    osd.changed(OsdIndicator::Volume, t0 + milliseconds(500), 1000);
    osd.tick(t0 + milliseconds(1200));
    CHECK(osd.open() && osd.indicator() == OsdIndicator::Volume);
    osd.tick(t0 + milliseconds(1500));
    CHECK(!osd.open() && !osd.deadline());

    // `trigger` shows the last indicator; hiding leaves the timer running, so
    // it closes an OSD toggled open in the meantime.
    osd.changed(OsdIndicator::Gamma, t0, 1000);
    osd.hide();
    CHECK(!osd.open() && osd.deadline());
    osd.toggle();
    CHECK(osd.open());
    osd.tick(t0 + milliseconds(1000));
    CHECK(!osd.open());
    osd.toggle();  // no timer now: stays
    osd.tick(t0 + milliseconds(60000));
    CHECK(osd.open() && !osd.deadline());
    osd.trigger(t0, 1000);
    CHECK(osd.indicator() == OsdIndicator::Gamma);

    // The message outlives volume changes, not brightness ones or the timer.
    osd.protectionTriggered("Illegal increment", t0, 1000);
    osd.changed(OsdIndicator::Volume, t0, 1000);
    CHECK(osd.message() == "Illegal increment");
    osd.changed(OsdIndicator::Brightness, t0, 1000);
    CHECK(osd.message().empty());
    osd.protectionTriggered("Illegal increment", t0, 1000);
    osd.tick(t0 + milliseconds(1000));
    CHECK(osd.message().empty() && !osd.open());
}

void testProtection() {
    VolumeProtection off;
    CHECK(!off.volumeChanged(0.1, false, 99, 10).restore && !off.volumeChanged(1.5, false, 99, 10).restore);
    VolumeProtection p;
    CHECK(!p.volumeChanged(0.9, true, 99, 10).restore);  // the first value is only stored
    CHECK(!p.volumeChanged(0.3, true, 99, 10).restore);  // down is always fine
    CHECK(!p.volumeChanged(0.38, true, 99, 10).restore);
    auto v = p.volumeChanged(0.6, true, 99, 10);
    CHECK(v.reason && std::string(v.reason) == "Illegal increment" && near(*v.restore, 0.38));
    CHECK(!p.volumeChanged(0.38, true, 99, 10).restore);
    for (double x = 0.46; x < 0.99; x += 0.08) CHECK(!p.volumeChanged(x, true, 99, 10).restore);
    v = p.volumeChanged(1.0, true, 99, 10);
    CHECK(v.reason && std::string(v.reason) == "Exceeded max allowed" && *v.restore <= 0.99);
    v = p.volumeChanged(2.1, true, 500, 500);  // hardMaxValue
    CHECK(v.reason && std::string(v.reason) == "Exceeded max allowed");
}

void testTriggers() {
    int gamma = 0;
    int brightness = 0;
    NightLight night([](const std::vector<std::string>&) {});
    night.onGammaChangeAttempt = [&] { ++gamma; };
    Brightness b(night, [](const std::vector<std::string>&) {}, "/nonexistent");
    b.testSpawn = [](const std::vector<std::string>&) {};
    b.onBrightnessChanged = [&] { ++brightness; };
    b.setScreens({"DP-1"});
    b.increase("DP-1");
    CHECK(brightness == 0);  // not ready yet
    b.ddcDetectFinished("");
    b.initFinished(0, "a b c 90 100\n");
    CHECK(brightness == 0);  // the value read at startup
    b.increase("DP-1");
    CHECK(brightness == 1);
    b.increase("DP-1");
    b.increase("DP-1");
    CHECK(brightness == 2);  // already at 100 %
    CHECK(gamma == 0);
    b.monitor("DP-1")->brightness = 0;
    b.decrease("DP-1");
    CHECK(gamma == 1 && night.gamma() == 95 && brightness == 2);
    night.setGamma(100);
    night.setGamma(100);
    CHECK(gamma == 3);  // attempts, not changes
}

uint32_t pixel(cairo_surface_t* s, double x, double y) {
    const auto* row = cairo_image_surface_get_data(s) + static_cast<int>(y) * cairo_image_surface_get_stride(s);
    return reinterpret_cast<const uint32_t*>(row)[static_cast<int>(x)];
}

uint32_t argb(const Color& c) {
    const auto v = [](double x) { return static_cast<uint32_t>(std::lround(x * 255)); };
    return 0xff000000u | v(c.r) << 16 | v(c.g) << 8 | v(c.b);
}

bool close(uint32_t a, uint32_t b) {
    for (int shift = 0; shift < 32; shift += 8) {
        if (std::abs(static_cast<int>(a >> shift & 255) - static_cast<int>(b >> shift & 255)) > 2) return false;
    }
    return true;
}

void testView() {
    Theme theme;
    Translation translation;
    OsdView view(theme, translation);
    const auto t0 = Clock::now();
    OsdValues values;
    values.volume = 0.3;
    view.update(OsdIndicator::Volume, values, "");
    OsdLayout l = view.layout();
    // Measured in the QML: a 200x116 surface, of which the pill takes 180x48.
    CHECK(near(l.size.width, 200) && near(l.size.height, 116));
    CHECK(near(l.pill.x, 10) && near(l.pill.y, 10) && near(l.pill.w, 180) && near(l.pill.h, 48));
    CHECK(near(l.icon.x, 20) && near(l.icon.y, 19));
    CHECK(near(l.bar.x, 60) && near(l.bar.y, 44) && near(l.bar.w, 110) && near(l.bar.h, 4));

    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 116);
    cairo_t* cr = cairo_create(s);
    const auto draw = [&](int ms) {
        view.draw(cr, t0 + milliseconds(ms));
        cairo_surface_flush(s);
    };
    const uint32_t primary = argb(theme.color("colPrimary"));
    const uint32_t track = argb(theme.m3("m3secondaryContainer"));
    draw(0);
    CHECK(!view.needsDraw());  // the first value is taken as is
    CHECK(close(pixel(s, 70, 46), primary) && close(pixel(s, 60 + 33 + 8, 46), track));
    CHECK(close(pixel(s, 60 + 108, 46), primary));  // the stop point
    CHECK(pixel(s, 100, 90) == 0);                  // the message's place is empty

    values.volume = 0.8;
    view.update(OsdIndicator::Volume, values, "");
    CHECK(view.needsDraw());
    draw(10);
    CHECK(view.needsDraw() && !close(pixel(s, 60 + 80, 46), primary));
    draw(500);
    CHECK(!view.needsDraw() && close(pixel(s, 60 + 80, 46), primary));
    view.update(OsdIndicator::Volume, values, "");
    CHECK(!view.needsDraw());  // nothing new

    // Above 100 % the bar is full; another indicator starts without moving.
    values.volume = 1.4;
    view.update(OsdIndicator::Volume, values, "");
    draw(1000);
    draw(1500);
    CHECK(close(pixel(s, 60 + 104, 46), primary));
    values.brightness = 0.5;
    view.update(OsdIndicator::Brightness, values, "");
    draw(1600);
    CHECK(!view.needsDraw() && close(pixel(s, 60 + 90, 46), track));
    values.gamma = 0.25;
    view.update(OsdIndicator::Gamma, values, "");
    draw(1700);
    CHECK(!view.needsDraw() && close(pixel(s, 60 + 10, 46), track));  // from: 25 %

    view.update(OsdIndicator::Volume, values, "Illegal increment");
    l = view.layout();
    CHECK(near(l.size.height, 116) && l.size.width >= 200 && near(l.message.y, 68) && near(l.message.h, 48));
    draw(1800);
    CHECK(close(pixel(s, l.message.cx(), l.message.y + 4), argb(theme.m3("m3error"))));
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

}  // namespace

int main() {
    testState();
    testProtection();
    testTriggers();
    testView();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "osd: ok\n";
    return 0;
}
