// Module 6 verification: Converter.qml / AudioConverter.qml logic. Layout
// numbers come from the QML item tree (rendered offscreen at the sidebar's
// 425x958 page); the queue runs against a fake spawner; ChildProcess is
// exercised with real short-lived shells.
#include <linux/input-event-codes.h>

#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <unistd.h>

#include "bar/process.h"
#include "services/audioconvert.h"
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

bool same(const Rect& r, double x, double y, double w, double h) {
    return r.x == x && r.y == y && r.w == w && r.h == h;
}

void testHelpers() {
    CHECK(qtCenterOffset(409, 31.984375) == 189);  // music_note in the drop zone
    CHECK(qtCenterOffset(100, 39) == 30);
    CHECK(qtCenterOffset(37, 36.375) == 1);  // FLAC text in its 37 px cell
    CHECK(qtCenterOffset(40, 39.34375) == 0);
    CHECK(qtCenterOffset(0, 23) == -12);

    // ColumnLayout spare space (inner heights 303, 302, 317 from the QML).
    std::vector<double> ys = distributeColumn({15, 100, 19, 68}, 0, 303, 8);
    CHECK(ys == (std::vector<double>{3, 48, 179, 222}));
    ys = distributeColumn({15, 100, 19, 68}, 0, 302, 8);
    CHECK(ys == (std::vector<double>{3, 48, 178, 221}));
    ys = distributeColumn({15, 100, 19, 68}, 0, 317, 8);
    CHECK(ys == (std::vector<double>{4, 53, 187, 234}));

    CHECK(audioExtensionAccepted("/a/b.FLAC"));
    CHECK(audioExtensionAccepted("x.m4a"));
    CHECK(!audioExtensionAccepted("/a/notes.txt"));
    CHECK(!audioExtensionAccepted("/a.mp3dir/file"));

    CHECK(audioOutputPath("/m/song.flac", "mp3") == "/m/song_converted.mp3");
    CHECK(audioOutputPath("/m/a.b/song", "ogg") == "/m/a.b/song_converted.ogg");
    CHECK(audioOutputPath("/m/my.song.wav", "opus") == "/m/my.song_converted.opus");

    CHECK(audioConvertArgv("/i.wav", "/o.mp3", "mp3")
          == (std::vector<std::string>{"bash", "-c", "ffmpeg -y -i \"$0\" -f wav - | lame - \"$1\"", "/i.wav",
                                       "/o.mp3"}));
    CHECK(audioConvertArgv("/i.wav", "/o.ogg", "ogg")
          == (std::vector<std::string>{"ffmpeg", "-y", "-i", "/i.wav", "/o.ogg"}));

    CHECK(fileUrlToPath("file:///home/a%20b/%C3%A9.mp3") == "/home/a b/\xC3\xA9.mp3");
    CHECK(fileUrlToPath("/plain/path.mp3") == "/plain/path.mp3");
    CHECK(fileUrlToPath("file:///x%zz.mp3") == "/x%zz.mp3");
    CHECK(parseUriList("# comment\r\nfile:///a.mp3\r\n\r\n  file:///b.ogg  \r\n")
          == (std::vector<std::string>{"file:///a.mp3", "file:///b.ogg"}));
    CHECK(baseName("/a/b/c.mp3") == "c.mp3");
    CHECK(baseName("c.mp3") == "c.mp3");

    const std::string encoders =
        " A....D aac AAC\n A....D flac FLAC\n A....D libmp3lame MP3\n A....D pcm_s16le PCM\n";
    std::vector<AudioFormat> f = detectAudioFormats(encoders, true);
    CHECK(f.size() == 4 && f[0].value == "mp3" && f[1].value == "flac" && f[3].value == "m4a");
    f = detectAudioFormats(encoders, false);
    CHECK(f.size() == 3 && f[0].value == "flac");
    CHECK(detectAudioFormats("nothing", true).empty());
}

void testQueue() {
    using Status = AudioConverterService::Status;
    AudioConverterService s;
    std::vector<std::vector<std::string>> spawned;
    s.testSpawn = [&spawned](const std::vector<std::string>& argv) { spawned.push_back(argv); };
    CHECK(s.formatLabel() == "MP3 · OGG · FLAC · WAV · AAC · OPUS");
    CHECK(s.status() == Status::Idle);

    s.enqueuePaths({"/x/readme.txt"});
    CHECK(s.status() == Status::Error && s.statusMessage() == "No supported files dropped.");
    CHECK(spawned.empty());
    const auto later = AudioConverterService::Clock::now() + std::chrono::seconds(4);
    CHECK(s.timeoutMs(AudioConverterService::Clock::now()) > 3000);
    s.tick(later);
    CHECK(s.status() == Status::Idle);

    s.selectFormat("ogg");
    s.enqueueUrls({"file:///m/a%20b.flac", "file:///m/skip.txt", "file:///m/c.wav"});
    CHECK(s.status() == Status::Converting && s.statusMessage() == "Converting 0 / 2...");
    CHECK(spawned.size() == 1 && spawned[0][3] == "/m/a b.flac" && spawned[0][4] == "/m/a b_converted.ogg");
    CHECK(s.busy());

    // A drag over the running queue shows "hover"; leaving restores the indicator.
    s.dragEntered();
    CHECK(s.status() == Status::Hover);
    s.dragExited();
    CHECK(s.status() == Status::Converting);
    // A drop while busy is refused without starting a second converter.
    s.dragEntered();
    s.enqueuePaths({"/m/other.mp3"});
    CHECK(s.status() == Status::Converting && s.statusMessage() == "Already converting, please wait...");
    CHECK(spawned.size() == 1);

    s.finishConversion(0);
    CHECK(s.statusMessage() == "Converting 1 / 2...");
    CHECK(spawned.size() == 2 && spawned[1][3] == "/m/c.wav");
    s.finishConversion(0);
    CHECK(s.status() == Status::Done && s.statusMessage() == "2 files converted");
    CHECK(!s.busy() && s.queueTotal() == 0);

    s.tick(AudioConverterService::Clock::now() + std::chrono::seconds(4));
    s.selectFormat("mp3");
    s.enqueuePaths({"/m/one.wav"});
    CHECK(s.statusMessage() == "Converting...");
    CHECK(spawned.back()[0] == "bash");
    s.finishConversion(0);
    CHECK(s.statusMessage() == "Saved: one_converted.mp3");

    s.tick(AudioConverterService::Clock::now() + std::chrono::seconds(4));
    s.enqueuePaths({"/m/x.flac", "/m/y.flac"});
    s.finishConversion(1);
    CHECK(s.status() == Status::Error && s.statusMessage() == "Failed: x.flac");
    CHECK(s.queued() == 0 && s.queueTotal() == 0);

    s.dropFailed();
    CHECK(s.statusMessage() == "Could not read file path.");

    // The dialog's accepted output (one path per line) and a cancel.
    s.tick(AudioConverterService::Clock::now() + std::chrono::seconds(4));
    s.finishDialog("/d/a.mp3\n/d/b.wav\n", 1);
    CHECK(s.status() == Status::Idle);
    s.finishDialog("/d/a.mp3\n/d/b.wav\n", 0);
    CHECK(s.status() == Status::Converting && s.queueTotal() == 2);
}

void testLayout() {
    Theme theme;
    TextMeasurer measurer;
    AudioConverterService audio;
    ImageConverterService image("/nonexistent/realesrgan-ncnn-vulkan", "/nonexistent/models");
    VideoCompressorService video;
    ImageConverterService editor("/nonexistent/realesrgan-ncnn-vulkan", "/nonexistent/models");
    ConverterTab tab({theme, measurer, audio, image, video, editor}, {});
    tab.setPage({15, 67, 425, 958}, 1);
    // Convert is on top, on its Images sub-tab; audio is one click away.
    CHECK(tab.subTab() == ConverterTab::SubTab::Images);
    const ConverterLayout first = tab.layout();
    CHECK(tab.hitTest(first.buttons[0].rect.cx(), first.buttons[0].rect.cy()).kind == ConverterTab::HitKind::None);
    CHECK(same(first.subTabs[0].rect, 27, 75, 200, 33));
    CHECK(same(first.subTabs[1].rect, 229, 75, 199, 33));
    CHECK(same(first.convert, 19, 108, 417, 274));
    tab.pointerButton(first.subTabs[1].rect.cx(), first.subTabs[1].rect.cy(), BTN_LEFT, true);
    tab.pointerButton(first.subTabs[1].rect.cx(), first.subTabs[1].rect.cy(), BTN_LEFT, false);
    CHECK(tab.subTab() == ConverterTab::SubTab::Audio);
    const ConverterLayout l = tab.layout();
    // Page-relative numbers from the QML item tree, shifted by the page origin.
    CHECK(same(l.slots[0], 19, 71, 417, 311));
    CHECK(same(l.lines[0], 19, 386, 417, 1));
    CHECK(same(l.slots[1], 19, 391, 417, 310));
    CHECK(same(l.lines[1], 19, 705, 417, 1));
    CHECK(same(l.slots[2], 19, 710, 417, 311));
    CHECK(same(l.formatLabel, 27, 116, 401, 15));
    CHECK(same(l.dropZone, 27, 141, 401, 100));
    CHECK(same(l.convertLabel, 27, 251, 77, 19));
    CHECK(same(l.flow, 27, 278, 401, 68));
    const double widths[] = {78, 83, 84, 79, 78, 87};
    CHECK(l.buttons.size() == 6);
    for (size_t i = 0; i < l.buttons.size() && i < 6; ++i) CHECK(l.buttons[i].rect.w == widths[i]);
    CHECK(same(l.buttons[0].rect, 27, 278, 78, 33));
    CHECK(same(l.buttons[1].rect, 107, 278, 83, 33));
    CHECK(same(l.buttons[4].rect, 27, 313, 78, 33));
    CHECK(l.buttons[0].leftmost && !l.buttons[0].rightmost);
    CHECK(l.buttons[3].rightmost && l.buttons[4].leftmost && l.buttons[5].rightmost);
    CHECK(!l.buttons[1].leftmost && !l.buttons[1].rightmost);
    CHECK(l.buttons[0].iconBox.x == 27 + 13);  // QML: symbol at 21 for a button at 8
    CHECK(l.buttons[0].textBox.x == 27 + 36);  // QML: text at 44
    CHECK(same(l.dropIcon, 27 + 185, 141 + 16, l.dropIcon.w, l.dropIcon.h));

    // Both sub-tabs sit on the same metrics: nothing moves between them.
    tab.setSubTab(ConverterTab::SubTab::Images);
    const ImageConvLayout images = tab.image().layout();
    const auto equal = [](const Rect& a, const Rect& b) { return same(a, b.x, b.y, b.w, b.h); };
    CHECK(equal(images.formatLabel, l.formatLabel));
    CHECK(equal(images.dropZone, l.dropZone));
    CHECK(equal(images.convertLabel, l.convertLabel));
    CHECK(equal(images.flow, l.flow));
    CHECK(!images.formats.empty() && equal(images.formats[0].rect, {27, 278, images.formats[0].rect.w, 33}));
    tab.setSubTab(ConverterTab::SubTab::Audio);

    // Clicking the OGG button selects it; a press that leaves does not.
    const Rect ogg = l.buttons[1].rect;
    tab.pointerButton(ogg.cx(), ogg.cy(), BTN_LEFT, true);
    tab.pointerButton(ogg.cx(), ogg.cy(), BTN_LEFT, false);
    CHECK(audio.selectedFormat() == "ogg");
    const Rect wav = l.buttons[3].rect;
    tab.pointerButton(wav.cx(), wav.cy(), BTN_LEFT, true);
    tab.pointerButton(10, 10, BTN_LEFT, false);
    CHECK(audio.selectedFormat() == "ogg");

    // DropArea: only text/uri-list drags over the drop zone are accepted.
    CHECK(!tab.dragMotion(l.dropZone.cx(), l.dropZone.cy(), false));
    CHECK(audio.status() == AudioConverterService::Status::Idle);
    CHECK(tab.dragMotion(l.dropZone.cx(), l.dropZone.cy(), true));
    CHECK(audio.status() == AudioConverterService::Status::Hover);
    CHECK(!tab.dragMotion(l.flow.cx(), l.flow.cy(), true));
    CHECK(audio.status() == AudioConverterService::Status::Idle);
    tab.dragMotion(l.dropZone.cx(), l.dropZone.cy(), true);
    tab.dragLeave();
    CHECK(audio.status() == AudioConverterService::Status::Idle);
    std::vector<std::vector<std::string>> spawned;
    audio.testSpawn = [&spawned](const std::vector<std::string>& argv) { spawned.push_back(argv); };
    tab.dragMotion(l.dropZone.cx(), l.dropZone.cy(), true);
    tab.dropBegin();
    tab.drop({"file:///m/a.flac"});
    CHECK(audio.status() == AudioConverterService::Status::Converting && spawned.size() == 1);
    CHECK(tab.animating());
    // The drop zone's MouseArea is disabled while converting.
    CHECK(tab.hitTest(l.dropZone.cx(), l.dropZone.cy()).kind == ConverterTab::HitKind::None);

    // Every one of the three QML heights splits like Qt does.
    tab.setPage({15, 67, 425, 957}, 1);
    CHECK(tab.layout().slots[0].h == 310);
    tab.setPage({15, 67, 425, 1000}, 1);
    CHECK(tab.layout().slots[0].h == 325 && tab.layout().formatLabel.y == 116);
}

// Drives a ChildProcess through poll() until it finishes (or 5 s pass).
bool runToEnd(ChildProcess& p) {
    for (int i = 0; i < 500; ++i) {
        std::vector<pollfd> fds;
        p.appendPollFds(fds);
        poll(fds.data(), fds.size(), 10);
        size_t index = 0;
        if (p.dispatch(fds, index)) return true;
    }
    return false;
}

void testChildProcess() {
    ChildProcess p;
    CHECK(p.start({"sh", "-c", "printf hello; exit 3"}, true));
    CHECK(runToEnd(p));
    CHECK(p.exitCode() == 3);
    CHECK(p.takeOutput() == "hello");
    CHECK(!p.running());

    CHECK(p.start({"codenamemeep-no-such-program"}));
    CHECK(runToEnd(p));
    CHECK(p.exitCode() == 127);

    // terminate() reaches the whole group (the grandchild `sleep` too).
    CHECK(p.start({"sh", "-c", "sleep 30 & wait"}));
    const pid_t group = p.pid();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    p.terminate();
    CHECK(runToEnd(p));
    CHECK(p.exitCode() != 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(kill(-group, 0) != 0);  // no process left in the group

    // Destroying a running process terminates its group.
    pid_t destroyed = -1;
    {
        ChildProcess q;
        CHECK(q.start({"sh", "-c", "sleep 30 & wait"}));
        destroyed = q.pid();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(kill(-destroyed, 0) != 0);
}

}  // namespace

int main() {
    testHelpers();
    testQueue();
    testLayout();
    testChildProcess();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "converter: all checks passed\n";
    return 0;
}
