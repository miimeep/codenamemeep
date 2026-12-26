// The lock screen without Wayland or PAM: the password field's editing and
// timers, the power buttons and the blur.
#include <cstdio>
#include <string>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "lock/view.h"

using namespace codenamemeep;
using namespace std::chrono_literals;

namespace {

int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
            ++failures; \
        } \
    } while (0)

void type(LockModel& m, const std::string& text, Clock::time_point now) {
    for (char c : text) m.key(static_cast<uint32_t>(c), std::string(1, c), {}, now);
}

void testEditing() {
    LockModel m;
    const auto now = Clock::now();
    type(m, "abcd", now);
    CHECK(m.password() == "abcd" && m.length() == 4 && m.cursor() == 4);
    m.key(XKB_KEY_Left, "", {}, now);
    m.key(XKB_KEY_BackSpace, "\b", {}, now);
    CHECK(m.password() == "abd" && m.cursor() == 2);
    m.key(XKB_KEY_Delete, "\x7f", {}, now);
    CHECK(m.password() == "ab");
    m.key(XKB_KEY_eacute, "\xc3\xa9", {}, now);
    CHECK(m.password() == "ab\xc3\xa9" && m.length() == 3);
    m.key(XKB_KEY_BackSpace, "\b", {}, now);
    CHECK(m.password() == "ab");
    m.key(XKB_KEY_Tab, "\t", {}, now);
    CHECK(m.password() == "ab");
    KeyModifiers ctrl;
    ctrl.ctrl = true;
    m.key(XKB_KEY_a, "\x01", ctrl, now);
    CHECK(m.selected());
    type(m, "z", now);
    CHECK(m.password() == "z" && !m.selected());
    m.key(XKB_KEY_Escape, "\x1b", {}, now);
    CHECK(m.password().empty() && m.length() == 0);
    type(m, std::string(LockModel::kMaxChars + 20, 'x'), now);
    CHECK(m.length() == LockModel::kMaxChars);
}

void testUnlockAndTimers() {
    LockModel m;
    const auto now = Clock::now();
    type(m, "secret", now);
    CHECK(!m.tick(now + 9s));
    CHECK(m.tick(now + 10s) && m.password().empty());
    type(m, "secret", now);
    KeyModifiers ctrl;
    ctrl.ctrl = true;
    CHECK(m.key(XKB_KEY_Return, "\r", ctrl, now) == LockRequest::Authenticate);
    CHECK(m.busy() && m.keepAwake() && m.password() == "secret");
    // Disabled while PAM runs: no typing, no second try, no clearing.
    type(m, "x", now);
    CHECK(m.submit(now) == LockRequest::None && !m.tick(now + 1min) && m.password() == "secret");
    m.authFailed(now);
    CHECK(!m.busy() && m.failed() && m.password().empty());
    CHECK(m.shake(now + 50ms) == -30 && m.shake(now + 100ms) == 30 && m.shake(now + 1s) == 0);
    type(m, "a", now);
    CHECK(!m.failed());
    CHECK(m.submit(now) == LockRequest::Authenticate && !m.keepAwake());
}

void testPower() {
    LockModel m;
    const auto now = Clock::now();
    CHECK(m.power(LockAction::Reboot, false, now) == LockRequest::Reboot);
    CHECK(m.target() == LockAction::Unlock);
    CHECK(m.power(LockAction::Poweroff, true, now) == LockRequest::None);
    CHECK(m.target() == LockAction::Poweroff);
    m.power(LockAction::Poweroff, true, now);
    CHECK(m.target() == LockAction::Unlock);
    m.power(LockAction::Reboot, true, now);
    m.tick(now + 10s);
    CHECK(m.target() == LockAction::Unlock);
}

void testBlur() {
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 40);
    cairo_t* cr = cairo_create(s);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    cairo_destroy(cr);
    blurPicture(s, 5);
    const auto* data = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(s));
    // A flat picture stays flat: the edges do not darken.
    CHECK(data[0] == 0xffffffffu && data[20 * 40 + 20] == 0xffffffffu);
    cairo_surface_destroy(s);
}

}  // namespace

int main() {
    testEditing();
    testUnlockAndTimers();
    testPower();
    testBlur();
    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
