// Module 8 verification: VideoCompressor.qml. The state machine runs against
// a fake spawner (every Process command checked); layout numbers come from
// the QML item tree of an offscreen Quickshell instance (Basic style, the
// 425x958 page), shifted by the page origin used here (15, 67). The Slider's
// binding behaviour was checked there with QtTest mouse events.
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "services/videocompress.h"
#include "sidebar/converter.h"
#include "ui/paint.h"

using namespace codenamemeep;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

using Status = ConvertStatus;
using HitKind = VideoCompressorView::HitKind;

bool near(double a, double b, double eps = 0.02) {
    return std::fabs(a - b) < eps;
}

bool same(const Rect& r, double x, double y, double w, double h) {
    return near(r.x, x) && near(r.y, y) && near(r.w, w) && near(r.h, h);
}

void dump(const char* name, const Rect& r) {
    std::cerr << "  " << name << " = " << r.x << "," << r.y << " " << r.w << "x" << r.h << "\n";
}

#define CHECK_RECT(r, x, y, w, h)                  \
    do {                                           \
        if (!same((r), (x), (y), (w), (h))) {       \
            CHECK(same((r), (x), (y), (w), (h)));   \
            dump(#r, (r));                         \
        }                                          \
    } while (false)

struct Fake {
    VideoCompressorService s;
    std::vector<std::vector<std::string>> spawned;
    Fake() {
        s.testSpawn = [this](const std::vector<std::string>& argv) { spawned.push_back(argv); };
    }
    const std::vector<std::string>& last() const { return spawned.back(); }
};

std::vector<std::string> probeArgv(const std::string& path) {
    return {"ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", path};
}

void testHelpers() {
    CHECK(nearestVideoSize(137) == 100);
    CHECK(nearestVideoSize(150) == 100);  // a tie keeps the first option
    CHECK(nearestVideoSize(225) == 200);
    CHECK(nearestVideoSize(0.5) == 10);
    CHECK(nearestVideoSize(1000) == 500);

    CHECK(videoSizeLabel(10) == "10");
    CHECK(videoSizeLabel(123.456) == "123.46");
    CHECK(videoSizeLabel(0.005) == "0.01");
    CHECK(videoSizeLabel(12.5) == "12.5");
    CHECK(videoSizeLabel(0.1 + 0.2) == "0.3");
    CHECK(jsNumberToString(1e21) == "1e+21");
    CHECK(videoSizeLabel(1e21) == "999999999999999900000");  // (1e23 rounded) / 100, as in JS
    CHECK(jsNumberToString(0.000001) == "0.000001");
    CHECK(jsNumberToString(1e-7) == "1e-7");
    CHECK(jsNumberToString(123456789012345680000.0) == "123456789012345680000");
    CHECK(jsNumberToString(1.7) == "1.7");
    CHECK(jsNumberToString(-2.5) == "-2.5");

    double v = -1;
    CHECK(jsNumber("12.5", v) && v == 12.5);
    CHECK(jsNumber(" 5 ", v) && v == 5);
    CHECK(jsNumber("", v) && v == 0);
    CHECK(!jsNumber("abc", v));
    CHECK(jsNumber("1e2", v) && v == 100);
    CHECK(jsNumber("0x10", v) && v == 16);
    CHECK(jsNumber("0b101", v) && v == 5);
    CHECK(!jsNumber("-0x10", v));
    CHECK(jsNumber("-3", v) && v == -3);
    CHECK(jsNumber("Infinity", v) && std::isinf(v));
    CHECK(jsNumber("5.", v) && v == 5);
    CHECK(jsNumber(".5", v) && v == 0.5);
    CHECK(!jsNumber("1e", v));
    CHECK(!jsNumber("+-1", v));
    CHECK(!jsNumber("1,5", v));
    CHECK(!jsNumber("12 MB", v));

    CHECK(jsParseFloat("12.000000", v) && v == 12);
    CHECK(!jsParseFloat("N/A", v));
    CHECK(jsParseFloat("3.5abc", v) && v == 3.5);
    CHECK(jsParseFloat("  -2", v) && v == -2);
    CHECK(!jsParseFloat("", v));

    CHECK(videoOutputPath("/a/b.c/clip.mp4") == "/a/b.c/clip_compressed.mp4");
    CHECK(videoOutputPath("/a/b.c/noext") == "/a/b.c/noext_compressed.mp4");
    CHECK(videoOutputPath("/a/x.tar.gz") == "/a/x.tar_compressed.mp4");
    CHECK(videoExtensionAccepted("/v/x.MKV"));
    CHECK(videoExtensionAccepted("/v/x.m4v"));
    CHECK(!videoExtensionAccepted("/v/x.gif"));
    CHECK(!videoExtensionAccepted("/v/noext"));

    CHECK(videoBitrateKbps(10, 12) == 6698);
    CHECK(near(videoMinimumMB(60), 1.7, 1e-9));
    CHECK(near(videoMinimumMB(1), 0.1, 1e-9));

    const std::vector<std::string> argv = videoEncodeArgv("/v/in.mkv", "veryslow", 6698, "/v/in_compressed.mp4");
    CHECK(argv.size() == 7 && argv[0] == "bash" && argv[1] == "-c");
    CHECK(argv[2] ==
          "ffmpeg -y -i \"$0\" -c:v libx264 -preset \"$1\" -b:v \"$2\"k -pass 1 -passlogfile \"${XDG_RUNTIME_DIR:-/tmp}/vidcomp-passlog\" "
          "-an -f null /dev/null && ffmpeg -y -i \"$0\" -c:v libx264 -preset \"$1\" -b:v \"$2\"k -pass 2 "
          "-passlogfile \"${XDG_RUNTIME_DIR:-/tmp}/vidcomp-passlog\" -c:a aac -b:a 128k -movflags +faststart -progress pipe:1 "
          "-nostats \"$3\"");
    CHECK(argv[3] == "/v/in.mkv" && argv[4] == "veryslow" && argv[5] == "6698" && argv[6] == "/v/in_compressed.mp4");
}

void testQueue() {
    Fake f;
    VideoCompressorService& s = f.s;
    s.enqueueUrls({"file:///v/a.mp4", "file:///v/notes.txt", "file:///v/b%20c.webm"});
    CHECK(s.status() == Status::Converting && s.statusMessage() == "Compressing 0 / 2...");
    CHECK(s.queueTotal() == 2 && s.queued() == 1 && f.last() == probeArgv("/v/a.mp4"));

    s.finishProbe(0, "12.000000\n");
    CHECK(s.encoding() && s.progressFraction() == 0);
    CHECK(f.last()[0] == "bash" && f.last()[3] == "/v/a.mp4" && f.last()[4] == "fast" && f.last()[5] == "6698" &&
          f.last()[6] == "/v/a_compressed.mp4");

    // Pass 2's -progress stream, split anywhere; out_time_us is in microseconds.
    s.feedProgress("frame=1\nout_time_us=N/A\nout_time_us=6000000\nout_ti");
    CHECK(near(s.progressFraction(), 0.5));
    s.feedProgress("me_us=9000000\r\nprogress=continue\n");
    CHECK(near(s.progressFraction(), 0.75));
    s.feedProgress("out_time_us=99000000\n");
    CHECK(s.progressFraction() == 1);

    s.finishEncode(0);
    CHECK(!s.encoding() && s.progressFraction() == 0 && s.queueDone() == 1);
    CHECK(s.statusMessage() == "Compressing 1 / 2..." && f.last() == probeArgv("/v/b c.webm"));

    s.finishProbe(0, "N/A\n");
    CHECK(s.status() == Status::Error && s.statusMessage() == "Could not read video duration." && s.queued() == 0);
    s.tick(VideoCompressorService::Clock::now() + std::chrono::seconds(4));
    CHECK(s.status() == Status::Idle);

    // Two files done: "N videos compressed".
    Fake g;
    g.s.enqueuePaths({"/v/a.mp4", "/v/b.mov"});
    g.s.finishProbe(0, "4");
    g.s.finishEncode(0);
    g.s.finishProbe(0, "4");
    g.s.finishEncode(0);
    CHECK(g.s.status() == Status::Done && g.s.statusMessage() == "2 videos compressed" && g.s.queueTotal() == 0);
    // Done still blocks a drop until the reset (the QML checks "done" too).
    const size_t before = g.spawned.size();
    g.s.enqueuePaths({"/v/c.mp4"});
    CHECK(g.s.status() == Status::Done && g.s.statusMessage() == "Already converting, please wait...");
    CHECK(g.spawned.size() == before);
}

void testSingleAndErrors() {
    Fake f;
    VideoCompressorService& s = f.s;
    s.enqueuePaths({"/v/clip.mp4"});
    CHECK(s.statusMessage() == "Compressing...");
    s.finishProbe(0, "12");
    s.finishEncode(0);
    CHECK(s.status() == Status::Done && s.statusMessage() == "Saved: clip_compressed.mp4");

    Fake e;
    e.s.enqueuePaths({"/v/clip.gif"});
    CHECK(e.s.status() == Status::Error && e.s.statusMessage() == "No supported video files dropped.");
    CHECK(e.spawned.empty());
    e.s.dropFailed();
    CHECK(e.s.statusMessage() == "Could not read file path.");

    Fake t;
    t.s.beginSizeEdit();
    t.s.editSizeText("0.5");
    t.s.commitSize();
    t.s.enqueuePaths({"/v/long.mkv", "/v/other.mkv"});
    t.s.finishProbe(0, "60.0");
    CHECK(t.s.status() == Status::Error);
    CHECK(t.s.statusMessage() == "Target size too small \u2014 this video needs at least 1.7 MB.");
    CHECK(t.s.queued() == 0 && !t.s.encoding() && t.spawned.size() == 1);

    Fake x;
    x.s.enqueuePaths({"/v/a.mp4", "/v/b.mp4"});
    x.s.finishProbe(0, "10");
    x.s.finishEncode(1);
    CHECK(x.s.status() == Status::Error && x.s.statusMessage() == "Failed: a.mp4" && x.s.queueTotal() == 0);
}

void testCancelAndRaces() {
    Fake f;
    VideoCompressorService& s = f.s;
    s.enqueuePaths({"/v/a.mp4", "/v/b.mp4"});
    s.cancel();  // probing: nothing to kill yet (converter.running is false)
    CHECK(s.status() == Status::Converting && s.queued() == 1);
    s.finishProbe(0, "10");
    s.feedProgress("out_time_us=1000000\n");
    s.cancel();
    CHECK(!s.encoding() && s.progressFraction() == 0 && s.queueTotal() == 0 && s.queued() == 0);
    CHECK(s.busy());  // until the group has exited
    s.finishEncode(143);
    CHECK(s.status() == Status::Done && s.statusMessage() == "Cancelled" && !s.busy());

    // A drag over a running encode, then a drop: no second job.
    Fake r;
    r.s.enqueuePaths({"/v/a.mp4"});
    r.s.finishProbe(0, "10");
    r.s.dragEntered();
    CHECK(r.s.status() == Status::Hover);
    r.s.dragExited();
    CHECK(r.s.status() == Status::Converting);
    r.s.dragEntered();
    const size_t before = r.spawned.size();
    r.s.enqueuePaths({"/v/b.mp4"});
    CHECK(r.s.status() == Status::Converting && r.s.statusMessage() == "Already converting, please wait...");
    CHECK(r.spawned.size() == before);
    // The reset timer keeps the indicator while the encode runs.
    r.s.tick(VideoCompressorService::Clock::now() + std::chrono::seconds(4));
    CHECK(r.s.status() == Status::Converting);
}

void testSliderAndEditor() {
    VideoCompressorService s;
    CHECK(s.sliderBound() && s.sliderPosition() == 0 && s.sliderValue() == 10);
    // Before any interaction the slider follows targetSizeMB.
    s.beginSizeEdit();
    CHECK(s.sizeEditing() && s.sizeEditText() == "10");
    s.editSizeText("50");
    s.commitSize();
    CHECK(!s.sizeEditing() && s.targetSizeMB() == 50 && near(s.sliderPosition(), 40.0 / 490));
    s.beginSizeEdit();
    s.editSizeText("0.25");
    s.commitSize();
    CHECK(s.sizeLabel() == "0.25" && s.sliderPosition() == 0 && s.sliderValue() == 10);

    // A press at 140: the value is the pointer's (step 1), the target snaps.
    s.moveSlider(130.0 / 490);
    CHECK(!s.sliderBound() && s.sliderValue() == 140 && s.targetSizeMB() == 100);
    s.moveSlider(206.0 / 490);
    CHECK(s.sliderValue() == 216 && s.targetSizeMB() == 200);
    s.releaseSlider();
    CHECK(s.targetSizeMB() == 200 && s.sliderValue() == 216 && near(s.sliderPosition(), 206.0 / 490));
    // The binding is gone: a typed size no longer moves the handle.
    s.beginSizeEdit();
    s.editSizeText("321");
    s.commitSize();
    CHECK(s.targetSizeMB() == 321 && s.sliderValue() == 216);

    // Invalid, zero, negative and infinite input reverts without a change.
    for (const char* bad : {"abc", "0", "-5", "Infinity", "", "1e999"}) {
        s.beginSizeEdit();
        s.editSizeText(bad);
        s.commitSize();
        CHECK(s.targetSizeMB() == 321 && !s.sizeEditing());
    }
    s.beginSizeEdit();
    s.editSizeText("7");
    s.cancelSize();
    CHECK(s.targetSizeMB() == 321 && !s.sizeEditing());
    s.selectPreset("veryslow");
    CHECK(s.selectedPreset() == "veryslow");
}

struct View {
    Theme theme;
    TextMeasurer measurer;
    AudioConverterService audio;
    ImageConverterService image{"/nonexistent/realesrgan-ncnn-vulkan", "/nonexistent/models"};
    VideoCompressorService video;
    ImageConverterService editor{"/nonexistent/realesrgan-ncnn-vulkan", "/nonexistent/models"};
    std::vector<std::vector<std::string>> spawned;
    std::unique_ptr<ConverterTab> tab;
    View() {
        video.testSpawn = [this](const std::vector<std::string>& argv) { spawned.push_back(argv); };
        tab = std::make_unique<ConverterTab>(ConverterTab::Env{theme, measurer, audio, image, video, editor},
                                             ConverterTab::Host{});
        tab->setPage({15, 67, 425, 958}, 1);
    }
    VideoCompLayout layout() { return tab->video().layout(); }
    void click(double x, double y) {
        tab->pointerMotion(x, y);
        tab->pointerButton(x, y, BTN_LEFT, true);
        tab->pointerButton(x, y, BTN_LEFT, false);
    }
    void click(const Rect& r) { click(r.cx(), r.cy()); }
    bool key(uint32_t sym, const std::string& utf8 = {}) { return tab->key(sym, utf8, KeyModifiers{}); }
};

void testLayout() {
    View v;
    const VideoCompLayout l = v.layout();
    CHECK_RECT(l.slot, 19, 710, 417, 311);
    CHECK_RECT(l.column, 23, 714, 409, 303);
    CHECK_RECT(l.formatLabel, 23, 715, 409, 15);
    CHECK_RECT(l.dropZone, 23, 746, 409, 100);
    CHECK_RECT(l.progressBar, 47, 780, 361, 4);
    CHECK_RECT(l.targetLabel, 23, 863, 77, 19);
    CHECK_RECT(l.slider, 23, 894, 341, 45);
    CHECK_RECT(l.sizeSlot, 372, 905, 60, 24);
    CHECK_RECT(l.presetLabel, 23, 951, 48, 19);
    CHECK_RECT(l.presetFlow, 23, 982, 306, 33);
    CHECK(l.presets.size() == 3);
    if (l.presets.size() == 3) {
        CHECK_RECT(l.presets[0].rect, 23, 982, 76, 33);
        CHECK_RECT(l.presets[1].rect, 101, 982, 104, 33);
        CHECK_RECT(l.presets[2].rect, 207, 982, 80, 33);
        CHECK(l.presets[0].leftmost && !l.presets[0].rightmost && l.presets[2].rightmost && !l.presets[1].leftmost);
        CHECK(near(l.presets[0].iconBox.x, 36) && near(l.presets[0].iconBox.y, 987) &&
              near(l.presets[0].textBox.x, 59) && near(l.presets[0].textBox.y, 989));
        CHECK(near(l.presets[1].iconBox.x, 114) && near(l.presets[1].textBox.x, 137));
        CHECK(near(l.presets[2].iconBox.x, 220) && near(l.presets[2].textBox.x, 243));
    }
    CHECK_RECT(l.cancel.rect, 337, 982, 95, 33);
    CHECK(near(l.cancel.iconBox.x, 350) && near(l.cancel.textBox.x, 372));
}

void testViewInput() {
    View v;
    VideoCompressorService& s = v.video;
    VideoCompLayout l = v.layout();

    // Cancel is disabled while idle; the drop zone takes clicks.
    CHECK(v.tab->video().hitTest(l.cancel.rect.cx(), l.cancel.rect.cy()).kind == HitKind::None);
    CHECK(v.tab->video().hitTest(l.dropZone.cx(), l.dropZone.cy()).kind == HitKind::DropZone);

    v.click(l.presets[1].rect);
    CHECK(s.selectedPreset() == "medium");

    // The size label opens the editor with the caret at the end.
    v.click(l.sizeSlot);
    CHECK(s.sizeEditing() && s.sizeEditText() == "10" && v.tab->video().cursor() == 2);
    CHECK(v.key(XKB_KEY_BackSpace));
    CHECK(v.key(XKB_KEY_5, "5"));
    CHECK(s.sizeEditText() == "15");
    CHECK(v.key(XKB_KEY_Home) && v.key(XKB_KEY_2, "2") && s.sizeEditText() == "215");
    CHECK(v.key(XKB_KEY_Return));
    CHECK(!s.sizeEditing() && s.targetSizeMB() == 215);
    CHECK(!v.key(XKB_KEY_Escape));  // closed: the sidebar gets Esc

    v.click(l.sizeSlot);
    CHECK(v.key(XKB_KEY_period, "."));
    CHECK(v.key(XKB_KEY_5, "5"));
    CHECK(v.key(XKB_KEY_Escape));  // Keys.onEscapePressed: discarded
    CHECK(!s.sizeEditing() && s.targetSizeMB() == 215);

    v.click(l.sizeSlot);
    CHECK(v.key(XKB_KEY_End) && v.key(XKB_KEY_0, "0"));
    v.tab->setWindowFocused(false);  // focus out: onEditingFinished
    CHECK(!s.sizeEditing() && s.targetSizeMB() == 2150);
    v.tab->setWindowFocused(true);

    v.click(l.sizeSlot);
    CHECK(v.key(XKB_KEY_BackSpace));
    v.tab->loseFocus();  // another tab took focus
    CHECK(!s.sizeEditing() && s.targetSizeMB() == 215);

    // A slider press jumps and snaps; the drag keeps the raw value.
    const double x140 = l.slider.x + 4 + 1.5 + 130.0 / 490 * (l.slider.w - 11);
    v.tab->pointerMotion(x140, l.slider.cy());
    v.tab->pointerButton(x140, l.slider.cy(), BTN_LEFT, true);
    CHECK(v.tab->video().sliderPressed() && s.sliderValue() == 140 && s.targetSizeMB() == 100);
    const double x300 = l.slider.x + 4 + 1.5 + 290.0 / 490 * (l.slider.w - 11);
    v.tab->pointerMotion(x300, l.slider.cy() + 40);  // dragging continues outside
    CHECK(s.sliderValue() == 300 && s.targetSizeMB() == 300);
    v.tab->pointerButton(x300, l.slider.cy() + 40, BTN_LEFT, false);
    CHECK(!v.tab->video().sliderPressed() && s.targetSizeMB() == 300);

    // Drag and drop routes to the video drop zone.
    CHECK(v.tab->dragMotion(l.dropZone.cx(), l.dropZone.cy(), true));
    CHECK(s.status() == Status::Hover);
    v.tab->dropBegin();
    v.tab->drop({"file:///v/a.mp4"});
    CHECK(s.status() == Status::Converting && v.spawned.size() == 1 && v.spawned[0] == probeArgv("/v/a.mp4"));
    CHECK(v.tab->animating());
    // While converting the zone ignores clicks and Cancel is enabled.
    CHECK(v.tab->video().hitTest(l.dropZone.cx(), l.dropZone.cy()).kind == HitKind::None);
    s.finishProbe(0, "100");
    s.feedProgress("out_time_us=50000000\n");
    CHECK(!v.tab->animating());  // the progress bar replaces the indicator
    v.click(l.cancel.rect);
    CHECK(!s.encoding() && s.busy());
    s.finishEncode(143);
    CHECK(s.statusMessage() == "Cancelled");

    // The page going away commits an open edit.
    l = v.layout();
    v.click(l.sizeSlot);
    CHECK(v.key(XKB_KEY_BackSpace) && v.key(XKB_KEY_BackSpace));
    CHECK(s.sizeEditText() == "3");
    v.tab.reset();
    CHECK(!s.sizeEditing() && s.targetSizeMB() == 3);
}

}  // namespace

int main() {
    testHelpers();
    testQueue();
    testSingleAndErrors();
    testCancelAndRaces();
    testSliderAndEditor();
    testLayout();
    testViewInput();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "videocomp: all checks passed\n";
    return 0;
}
