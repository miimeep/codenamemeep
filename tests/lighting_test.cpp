// Module 10 verification: Hyprsunset (night light schedule, manual
// override, gamma, kill/restart commands), Brightness (ddcutil detection,
// init, DDC-debounced and brightnessctl writes, the gamma hand-off,
// anti-flashbang) and Idle (keep-awake default and persistence).
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "foundation/store.h"
#include "services/brightness.h"
#include "services/idle.h"
#include "services/nightlight.h"

using namespace codenamemeep;
using Argv = std::vector<std::string>;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

const Argv kKill{"bash", "-c", "killall hyprsunset 2>/dev/null"};
const Argv kStart{"bash", "-c", "pidof hyprsunset || hyprsunset"};
Argv temperature(int k) {
    return {"bash", "-c", "hyprctl hyprsunset temperature " + std::to_string(k)};
}
Argv gamma(int g) {
    return {"bash", "-c", "hyprctl hyprsunset gamma " + std::to_string(g)};
}

NightLightSchedule schedule(bool automatic, int temperatureK = 5000) {
    NightLightSchedule s;
    s.automatic = automatic;
    s.colorTemperature = temperatureK;
    return s;
}

void testClockParts() {
    CHECK(nightLightClockPart("19:00", 0) == 19);
    CHECK(nightLightClockPart("06:30", 1) == 30);
    CHECK(nightLightClockPart("7", 1) == 0);    // undefined -> NaN -> 0
    CHECK(nightLightClockPart("x:5", 0) == 0);  // NaN -> 0
    CHECK(nightLightClockPart(":5", 0) == 0);   // Number("") == 0
}

void testNightLightStartup() {
    // automatic off (the user's config): load() kills hyprsunset, and so
    // does the first minute's evaluation.
    std::vector<Argv> spawned;
    NightLight n([&](const Argv& a) { spawned.push_back(a); });
    n.setClock(20, 0);
    n.load();
    n.setSchedule(schedule(false, 6500));
    CHECK(spawned.size() == 1 && spawned[0] == kKill);
    CHECK(!n.temperatureActive());
    n.setClock(20, 0);  // no change: nothing
    CHECK(spawned.size() == 1);
    n.setClock(20, 1);
    // shouldBeOn flips (inside 19:00-06:30) and the first evaluation runs:
    // both ensureState() calls kill, since automatic is off.
    CHECK(n.shouldBeOn());
    CHECK(spawned.size() == 3 && spawned[1] == kKill && spawned[2] == kKill);
    n.setClock(20, 2);
    CHECK(spawned.size() == 3);
    n.fetchedState("Couldn't connect to hyprsunset\n");
    CHECK(!n.temperatureActive());
    n.fetchedState("4500\n");
    CHECK(n.temperatureActive());
    n.fetchedState("6500");
    CHECK(!n.temperatureActive());
}

void testNightLightAutomatic() {
    std::vector<Argv> spawned;
    NightLight n([&](const Argv& a) { spawned.push_back(a); });
    n.setClock(19, 30);
    n.load();  // Config not ready: automatic false
    spawned.clear();
    // Config ready with automatic on, inside 19:00-06:30.
    n.setSchedule(schedule(true, 4000));
    CHECK(n.shouldBeOn() && n.temperatureActive());
    // onShouldBeOnChanged, then the first evaluation: enabled twice.
    CHECK(spawned.size() == 4);
    CHECK(spawned[0] == kStart && spawned[1] == temperature(4000));
    // A temperature change while active goes straight to hyprctl.
    spawned.clear();
    n.setSchedule(schedule(true, 3500));
    CHECK(spawned.size() == 1 && spawned[0] == (Argv{"hyprctl", "hyprsunset", "temperature", "3500"}));
    // The morning edge (06:30 inclusive) turns it off at 06:31: killed.
    spawned.clear();
    n.setClock(6, 30);
    CHECK(spawned.empty() && n.shouldBeOn());
    n.setClock(6, 31);
    CHECK(!n.shouldBeOn() && !n.temperatureActive());
    CHECK(spawned.size() == 1 && spawned[0] == kKill);

    // A manual override at 12:00 holds until the next edge (19:00) passes.
    spawned.clear();
    n.setClock(12, 0);
    n.toggleTemperature();
    CHECK(n.manualActive() && *n.manualActive() && n.temperatureActive());
    CHECK(spawned.size() == 2 && spawned[1] == temperature(3500));
    n.setClock(18, 59);
    CHECK(n.manualActive().has_value());
    spawned.clear();
    n.setClock(19, 0);  // inBetween(from, manual, t): the override ends; it should be on anyway
    CHECK(!n.manualActive().has_value());
    CHECK(n.shouldBeOn() && n.temperatureActive());
    CHECK(spawned.size() == 2 && spawned[1] == temperature(3500));

    // Turning automatic off: override cleared, re-evaluated, killed.
    spawned.clear();
    n.toggleTemperature(false);
    CHECK(n.manualActive() && !*n.manualActive());
    spawned.clear();
    n.setSchedule(schedule(false, 3500));
    CHECK(!n.manualActive().has_value() && !n.temperatureActive());
    CHECK(!spawned.empty() && spawned.back() == kKill);

    // Wrapping is inclusive at both ends; from < to is a plain range.
    NightLightSchedule day = schedule(true);
    day.from = "08:00";
    day.to = "09:00";
    NightLight d([](const Argv&) {});
    d.setClock(7, 59);
    d.load();
    d.setSchedule(day);
    CHECK(!d.shouldBeOn());
    d.setClock(8, 0);
    CHECK(d.shouldBeOn());
    d.setClock(9, 0);
    CHECK(d.shouldBeOn());
    d.setClock(9, 1);
    CHECK(!d.shouldBeOn());
}

void testGamma() {
    std::vector<Argv> spawned;
    NightLight n([&](const Argv& a) { spawned.push_back(a); });
    n.setGamma(10);
    CHECK(n.gamma() == NightLight::kGammaLowerLimit);
    CHECK(spawned.size() == 2 && spawned[0] == kStart && spawned[1] == gamma(25));
    n.setGamma(250);
    CHECK(n.gamma() == 100 && spawned.back() == gamma(100));
}

// ------------------------------------------------------------------ brightness

const char* kDetect =
    "Display 1\n"
    "   I2C bus:          /dev/i2c-8\n"
    "   DRM connector:    card0-DP-2\n"
    "   drm_connector_id: 535\n"
    "   Monitor:          GSM:LG ULTRAGEAR:307MATW8SV89\n"
    "\n"
    "Invalid display\n"
    "   I2C bus:          /dev/i2c-9\n"
    "\n"
    "Display 2\n"
    "   I2C bus:          /dev/i2c-5\n"
    "   DRM connector:    card1-HDMI-A-1\n"
    "\n";

void testBrightnessParsing() {
    const std::vector<DdcMonitor> d = parseDdcDetect(kDetect);
    CHECK(d.size() == 2);
    if (d.size() == 2) {
        CHECK(d[0].name == "DP-2" && d[0].busNum == "8");
        CHECK(d[1].name == "HDMI-A-1" && d[1].busNum == "5");
    }
    CHECK(parseDdcDetect("").empty());
    CHECK(parseDdcDetect("Display 1\n   Monitor: x\n").empty());  // missing lines: skipped

    const auto line = parseBrightnessLine("VCP 10 C 100 100");
    CHECK(line && line->first == 100 && line->second == 100);
    const auto ctl = parseBrightnessLine("a b c 120 255");
    CHECK(ctl && ctl->first == 120 && ctl->second == 255);
    CHECK(!parseBrightnessLine("VCP 10 ERR"));
    CHECK(std::fabs(antiFlashbangMultiplier(0) - 2.22960491) < 1e-6);
    CHECK(antiFlashbangMultiplier(100) < 0.07);

    Brightness::Monitor m;
    m.isDdc = true;
    m.busNum = "8";
    m.rawMaxBrightness = 100;
    CHECK((Brightness::syncCommand(m, 0.55) == Argv{"ddcutil", "-b", "8", "setvcp", "10", "55"}));
    CHECK((Brightness::syncCommand(m, 0) == Argv{"ddcutil", "-b", "8", "setvcp", "10", "1"}));
    m.isDdc = false;
    CHECK((Brightness::syncCommand(m, 0.429) == Argv{"brightnessctl", "--class", "backlight", "s", "42%", "--quiet"}));
    CHECK((Brightness::syncCommand(m, 0.004) == Argv{"brightnessctl", "--class", "backlight", "s", "1", "--quiet"}));
}

void testBrightnessFlow() {
    std::vector<Argv> detached;
    std::vector<Argv> jobs;
    NightLight n([&](const Argv& a) { detached.push_back(a); });
    Brightness b(n, [&](const Argv& a) { detached.push_back(a); }, "/tmp/cnm/af");
    b.testSpawn = [&](const Argv& a) { jobs.push_back(a); };

    b.setScreens({"DP-2", "eDP-1"});
    CHECK(jobs.size() == 1 && jobs[0] == (Argv{"ddcutil", "detect", "--brief"}));
    b.setScreens({"DP-2", "eDP-1"});  // unchanged: no new detection
    CHECK(jobs.size() == 1);
    b.ddcDetectFinished(kDetect);
    CHECK(jobs.size() == 2 && jobs[1] == (Argv{"ddcutil", "-b", "8", "getvcp", "10", "--brief"}));
    b.initFinished(0, "VCP 10 C 50 100\n");
    CHECK(jobs.size() == 3 && jobs[2][0] == "sh");  // eDP-1: brightnessctl g / m
    b.initFinished(1, "a b c 0 1\n");
    const Brightness::Monitor* dp = b.monitor("DP-2");
    CHECK(dp && dp->isDdc && dp->ready && std::fabs(dp->brightness - 0.5) < 1e-9);
    CHECK(jobs.size() == 3);  // nothing written back after reading
    CHECK(b.timeoutMs(Brightness::Clock::now()) == -1);

    // DDC: 300 ms after the last change, one setvcp.
    b.increase("DP-2");
    b.increase("DP-2");
    CHECK(jobs.size() == 3);
    const int wait = b.timeoutMs(Brightness::Clock::now());
    CHECK(wait > 200 && wait <= 301);
    b.tick(Brightness::Clock::now() + std::chrono::milliseconds(350));
    CHECK(jobs.size() == 4 && jobs[3] == (Argv{"ddcutil", "-b", "8", "setvcp", "10", "60"}));

    // brightnessctl monitors write at once; at 0 % the gamma goes down.
    b.increase("eDP-1");
    CHECK(jobs.size() == 5 && jobs[4][0] == "brightnessctl" && jobs[4][4] == "5%");
    b.decrease("eDP-1");
    CHECK(jobs.size() == 6 && jobs[5][4] == "1");  // 0 % is written as "1"
    detached.clear();
    b.decrease("eDP-1");
    CHECK(n.gamma() == 95);
    CHECK(detached.size() == 2 && detached[1] == gamma(95));
    // With the gamma lowered, increasing raises it before the brightness.
    b.increase("eDP-1");
    CHECK(n.gamma() == 100);
    CHECK(b.monitor("eDP-1")->brightness == 0);
    // An unknown focused monitor: decreasing still lowers the gamma.
    b.decrease("HDMI-A-9");
    CHECK(n.gamma() == 95);

    // Anti-flashbang: only in dark mode with the option on; events debounce.
    b.hyprlandEvent("workspacev2");
    CHECK(b.timeoutMs(Brightness::Clock::now()) == -1);
    b.setAntiFlashbang(true, true);
    b.hyprlandEvent("activewindowv2");
    CHECK(b.timeoutMs(Brightness::Clock::now()) <= 31);
    jobs.clear();
    b.tick(Brightness::Clock::now() + std::chrono::milliseconds(40));
    CHECK(jobs.size() == 2 && jobs[0][0] == "bash");
    CHECK(jobs[0][2].find("grim -o 'DP-2' -") != std::string::npos);
    CHECK(jobs[0][2].find("mkdir -p '/tmp/cnm/af'") == 0);
    jobs.clear();
    detached.clear();
    b.screenshotFinished(0, "80.5\n");  // a bright screen dims the DDC monitor
    CHECK(detached.size() == 1 && detached[0][0] == "rm");
    const double expected = std::floor(0.6 * antiFlashbangMultiplier(80.5) * 100);
    b.tick(Brightness::Clock::now() + std::chrono::milliseconds(350));
    CHECK(jobs.size() == 1 && jobs[0][5] == std::to_string(static_cast<int>(expected)));

    // A new screen list rebuilds the monitors and detects again.
    jobs.clear();
    b.setScreens({"DP-2"});
    CHECK(b.monitors().size() == 1 && !b.monitors()[0].ready);
    CHECK(jobs.size() == 1 && jobs[0][1] == "detect");
}

// ------------------------------------------------------------------ idle

void testIdle() {
    SettingsStore persistent;
    persistent.root() = json::parse(R"({"idle": {"inhibit": false}})");
    IdleInhibit a;
    CHECK(a.inhibit());  // default on
    a.load(persistent, false);  // same Hyprland instance: restored
    CHECK(!a.inhibit());

    IdleInhibit b;
    b.load(persistent, true);  // new instance: the default wins and is stored
    CHECK(b.inhibit() && persistent.getBool("idle.inhibit", false));
    b.toggle(persistent);
    CHECK(!b.inhibit() && !persistent.getBool("idle.inhibit", true));
    b.toggle(persistent, true);
    CHECK(b.inhibit() && persistent.getBool("idle.inhibit", false));

    SettingsStore empty;
    empty.root() = json::object();
    IdleInhibit c;
    c.load(empty, false);  // JsonAdapter default: true
    CHECK(c.inhibit());
}

}  // namespace

int main() {
    testClockParts();
    testNightLightStartup();
    testNightLightAutomatic();
    testGamma();
    testBrightnessParsing();
    testBrightnessFlow();
    testIdle();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "lighting: all checks passed\n";
    return 0;
}
