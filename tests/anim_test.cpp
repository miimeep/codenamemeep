// Module 13 verification: the easing curves and durations against Qt's, the
// AnimatedTabIndexPair, the keyed effects (hover fades, ripples) and their
// memory bounds, and that a bar settles: running() turns false on its own and
// its last frame is the one a still bar draws.
#include <cairo/cairo.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>

#include "bar/render.h"
#include "sidebar/left.h"
#include "ui/anim.h"
#include "ui/effects.h"

using namespace codenamemeep;
using Clock = std::chrono::steady_clock;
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

bool near(double a, double b, double eps = 1e-3) {
    return std::abs(a - b) <= eps;
}

const Clock::time_point t0 = Clock::now();
Clock::time_point at(int ms) {
    return t0 + milliseconds(ms);
}

void testTheme() {
    // Appearance.qml
    const Theme theme;
    CHECK(theme.animation.elementMove.duration == 500);
    CHECK(theme.animation.elementMoveSmall.duration == 350);
    CHECK(theme.animation.elementMoveEnter.duration == 400);
    CHECK(theme.animation.elementMoveFast.duration == 200);
    CHECK((theme.animation.elementMoveFast.bezier == std::vector<double>{0.34, 0.80, 0.34, 1.00, 1, 1}));
    CHECK((theme.animation.elementMoveSmall.bezier == std::vector<double>{0.42, 1.67, 0.21, 0.90, 1, 1}));
}

void testEasings() {
    Tween t;
    t.jump(0);
    CHECK(!t.running(t0));
    // SwipeView, logged from Qt at 470 px per page: 61.60 at 64 ms.
    t.animateTo(470, kSidebarPageMoveMs, Easing::InOutQuad, t0);
    CHECK(near(t.value(at(16)), 3.85, 0.01));
    CHECK(near(t.value(at(64)), 61.60, 0.01));
    CHECK(near(t.value(at(125)), 235, 0.01));
    CHECK(near(t.value(at(176)), 387.64, 0.05));
    CHECK(t.running(at(249)) && !t.running(at(250)) && t.value(at(250)) == 470);
    // A new target starts from where it is.
    t.animateTo(0, kSidebarPageMoveMs, Easing::InOutQuad, at(125));
    CHECK(near(t.value(at(125)), 235, 0.01));
    CHECK(t.value(at(375)) == 0);

    TabIndexPair pair;
    pair.moveTo(2, t0);
    CHECK(!pair.running(t0) && pair.low(t0) == 2 && pair.high(t0) == 2);
    pair.moveTo(5, t0);
    // OutSine over 100 and 300 ms: the leading end arrives first.
    CHECK(near(pair.high(at(50)), 2 + 3 * std::sin(M_PI / 4)));
    CHECK(near(pair.low(at(50)), 2 + 3 * std::sin(M_PI / 12)));
    CHECK(pair.high(at(100)) == 5 && pair.low(at(100)) < 5 && pair.running(at(100)));
    CHECK(!pair.running(at(300)) && pair.low(at(300)) == 5);
}

void testEffects() {
    const Theme theme;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const Color rest{0, 0, 0, 0.2};
    const Color hover{1, 0.5, 0, 0.6};
    Effects fx;
    const auto frame = [&](int ms, const Color& target) {
        fx.begin(at(ms));
        const Color c = fx.color(fxKey(1, 7), rest, target, fast);
        fx.end();
        return c;
    };
    // At rest nothing is stored.
    CHECK(frame(0, rest).a == rest.a && fx.size() == 0 && !fx.running());
    // Hover starts from the resting colour and moves for 200 ms.
    CHECK(frame(10, hover).r == 0 && fx.running() && fx.size() == 1);
    const Color mid = frame(60, hover);
    CHECK(mid.r > 0.3 && mid.r < 1 && near(mid.g, mid.r / 2));
    // Leaving halfway turns back from there.
    CHECK(near(frame(60, rest).r, mid.r));
    CHECK(frame(259, rest).r > 0 || fx.running());
    CHECK(frame(260, rest).r == 0 && !fx.running() && fx.size() == 0);
    // Hovered to the end: kept, still.
    frame(300, hover);
    CHECK(frame(500, hover).r == 1 && !fx.running() && fx.size() == 1);
    // Not drawn any more (scrolled away, closed popup): forgotten.
    fx.begin(at(510));
    fx.end();
    CHECK(fx.size() == 0 && !fx.running());

    // Without a resting value the first one is taken as is.
    const auto toggle = [&](int ms, double target) {
        fx.begin(at(ms));
        const double v = fx.value(fxKey(2), target, fast);
        fx.end();
        return v;
    };
    CHECK(toggle(600, 1) == 1 && !fx.running());
    CHECK(toggle(610, 0) == 1 && fx.running());
    CHECK(toggle(810, 0) == 0 && !fx.running());

    // Ripple: 1200 ms of growth, still while held, 2400 ms of fade.
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 40);
    cairo_t* cr = cairo_create(surface);
    const Rect button{5, 5, 30, 30};
    const auto ripple = [&](int ms, bool down) {
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        fx.begin(at(ms));
        fx.ripple(cr, fxKey(3), button, 4, {1, 1, 1, 1}, down, 20, 20, theme);
        fx.end();
        cairo_surface_flush(surface);
        return cairo_image_surface_get_data(surface)[20 * cairo_image_surface_get_stride(surface) + 20 * 4 + 3];
    };
    CHECK(ripple(1000, false) == 0 && fx.size() == 0);
    ripple(1000, true);
    CHECK(fx.running());
    CHECK(ripple(1300, true) == 255);
    ripple(2200, true);
    CHECK(!fx.running() && fx.size() == 1);
    ripple(5000, false);
    CHECK(fx.running());
    const int fading = ripple(5300, false);
    CHECK(fading > 0 && fading < 200);
    CHECK(ripple(7400, false) == 0 && fx.size() == 0 && !fx.running());
    // Clipped to the button.
    ripple(8000, true);
    ripple(9200, true);
    CHECK(cairo_image_surface_get_data(surface)[1 * cairo_image_surface_get_stride(surface) + 20 * 4 + 3] == 0);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

void testSidebarMotion() {
    const Theme theme;
    const std::vector<SidebarLeftTab> tabs = {{"a", "Anime"}, {"b", "Converter"}};
    const TextMeasure measure = [](const std::string&, const TextStyle&) { return TextSize{20, 16}; };
    SidebarLeftState state;
    const SidebarLeftLayout still = computeSidebarLeftLayout(theme, state, tabs, 0, 1000, measure);
    SidebarLeftMotion motion{0, 0, theme.sizes.sidebarWidth, sidebarLeftWindowWidth(theme, false)};
    const SidebarLeftLayout same = computeSidebarLeftLayout(theme, state, tabs, 0, 1000, measure, &motion);
    CHECK(same.indicator.x == still.indicator.x && same.indicator.w == still.indicator.w);
    CHECK(same.background.w == still.background.w && same.windowWidth == still.windowWidth);
    // Mid-switch the indicator spans from one tab towards the other.
    motion.indicatorHigh = 0.5;
    const SidebarLeftLayout moving = computeSidebarLeftLayout(theme, state, tabs, 0, 1000, measure, &motion);
    CHECK(moving.indicator.x == still.indicator.x);
    CHECK(near(moving.indicator.w, still.indicator.w + still.tabBar.w / 4));
}

// A bar drawn frame by frame like main.cpp does: at `now`, again while running(now).
struct BarFixture {
    Theme theme;
    Translation translation;
    SettingsStore config;
    BarRenderer renderer{std::filesystem::path(CODENAMEME_SOURCE_ROOT) / "assets/icons"};
    BarInputs in;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1920, 60);

    ~BarFixture() { cairo_surface_destroy(surface); }
    BarFixture() {
        for (int i = 0; i < 10; ++i) in.workspaces.ids.push_back(i + 1);
        in.workspaces.occupied = {true, true, false, true, false, false, false, false, false, false};
        in.workspaces.activeIndex = 0;
        in.workspaceHasWindow.assign(10, false);
    }
    BarLayout layout() { return computeBarLayout(config, theme, 1920, in, renderer.measurer()); }
    std::vector<unsigned char> draw(BarAnimations& anim, Clock::time_point now) {
        cairo_t* cr = cairo_create(surface);
        renderer.render(cr, layout(), in, RenderContext{theme, translation, config, 0, "linux-symbolic"}, anim, now);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        const unsigned char* data = cairo_image_surface_get_data(surface);
        return {data, data + cairo_image_surface_get_stride(surface) * 60};
    }
    // Draws at 60 Hz until still; returns the frames it took.
    int settle(BarAnimations& anim, int& ms) {
        int frames = 0;
        do {
            ms += 16;
            draw(anim, at(ms));
            ++frames;
        } while (anim.running(at(ms)) && frames < 1000);
        return frames;
    }
};

void testBar() {
    BarFixture f;
    BarAnimations anim;
    int ms = 0;
    // The first frame is still.
    const auto first = f.draw(anim, at(ms));
    CHECK(!anim.running(at(ms)));

    // Another active workspace: 300 ms of frames, then nothing.
    f.in.workspaces.activeIndex = 4;
    f.draw(anim, at(ms));
    CHECK(anim.running(at(ms)));
    const auto moving = f.draw(anim, at(ms + 60));
    CHECK(moving != first);
    ms += 60;
    const int frames = f.settle(anim, ms);
    CHECK(frames >= 14 && frames <= 17);
    // The settled frame is what a new bar draws.
    BarAnimations fresh;
    CHECK(f.draw(anim, at(ms + 16)) == f.draw(fresh, at(ms + 16)));

    // Occupied pills join with elementMoveSmall (350 ms).
    f.in.workspaces.occupied[2] = true;
    f.draw(anim, at(ms));
    CHECK(anim.running(at(ms + 340)) && !anim.running(at(ms + 351)));
    f.settle(anim, ms);
    BarAnimations joined;
    CHECK(f.draw(anim, at(ms + 16)) == f.draw(joined, at(ms + 16)));

    // Hover, then leave: back to the same pixels, and nothing left stored.
    const auto before = f.draw(anim, at(ms));
    const size_t stored = anim.fx.size();
    const BarLayout l = f.layout();
    f.in.pointerInside = true;
    f.in.pointerX = l.workspaceCells[7].cx();
    f.in.pointerY = l.workspaces.cy();
    f.settle(anim, ms);
    CHECK(f.draw(anim, at(ms)) != before);
    f.in.pointerInside = false;
    f.settle(anim, ms);
    CHECK(f.draw(anim, at(ms + 16)) == before);
    CHECK(anim.fx.size() == stored);

    // The special workspace pill comes and goes.
    f.in.workspaces.specialActive = true;
    f.in.workspaces.specialName = "music";
    f.settle(anim, ms);
    CHECK(f.draw(anim, at(ms)) != before);
    f.in.workspaces.specialActive = false;
    f.settle(anim, ms);
    CHECK(f.draw(anim, at(ms + 16)) == before);
}

}  // namespace

// Game mode: nothing eases, the target is taken at once.
void testAnimationsOff() {
    const Tween::Clock::time_point t0{};
    setAnimationsEnabled(false);
    Tween tween;
    tween.jump(0);
    tween.animateTo(10, 200, Easing::OutSine, t0);
    assert(!tween.running(t0) && tween.value(t0) == 10);
    AnimationSpec spec;
    spec.duration = 200;
    Effects fx;
    fx.begin(t0);
    assert(fx.value(fxKey(1), 0, spec) == 0);
    assert(fx.value(fxKey(1), 1, spec) == 1);
    assert(!fx.running());
    fx.end();
    setAnimationsEnabled(true);
    tween.animateTo(0, 200, Easing::OutSine, t0);
    assert(tween.running(t0));
}

int main() {
    testTheme();
    testEasings();
    testEffects();
    testAnimationsOff();
    testSidebarMotion();
    testBar();
    if (failures == 0) std::cout << "anim: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
