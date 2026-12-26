// Module 7 verification: ImageConverter.qml. The state machine runs against
// a fake spawner (every Process command checked); layout numbers come from
// the QML item tree of an offscreen Quickshell instance (Basic style, the
// 425x958 page), shifted by the page origin used here (15, 67).
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "services/filedialog.h"
#include "services/imageconvert.h"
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

using Job = ImageConverterService::Job;
using Mode = ImageConverterService::Mode;
using Status = ConvertStatus;

bool near(double a, double b) {
    return std::fabs(a - b) < 0.02;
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

struct Spawned {
    Job job;
    std::vector<std::string> argv;
};

struct Fixture {
    ImageConverterService s{"/nonexistent/realesrgan-ncnn-vulkan", "/nonexistent/models"};
    std::vector<Spawned> spawned;
    Fixture() {
        s.testSpawn = [this](Job job, const std::vector<std::string>& argv) { spawned.push_back({job, argv}); };
    }
    const Spawned& last() const { return spawned.back(); }
};

void testHelpers() {
    CHECK(imageExtensionAccepted("/a/b.PNG", false));
    CHECK(imageExtensionAccepted("/a/b.tif", false));
    CHECK(!imageExtensionAccepted("/a/b.svg", false));
    CHECK(imageExtensionAccepted("/a/b.webp", true));
    CHECK(!imageExtensionAccepted("/a/b.gif", true));
    CHECK(!imageExtensionAccepted("/a/b.avif", true));
    CHECK(stripExtension("/x/photo.final.jpg") == "/x/photo.final");
    CHECK(stripExtension("/x.d/noext") == "/x.d/noext");
    CHECK(lastDotSuffix("/x.d/noext") == "d/noext");  // split(".").pop()
    CHECK(splitFrameExt("jpg") == "jpg" && splitFrameExt("webp") == "png" && splitFrameExt("pdf") == "png");
    long long v = 0;
    CHECK(jsParseInt("  12px", v) && v == 12);
    CHECK(jsParseInt("-3", v) && v == -3);
    CHECK(!jsParseInt("abc", v) && !jsParseInt("", v));
    CHECK(kdialogFilter("Image files (*.png *.jpg)") == "*.png *.jpg|Image files");
    CHECK(zenityFilter("Image files (*.png *.jpg)") == "Image files | *.png *.jpg");
    CHECK(FileDialogProcess::accepted("/a.png\n/b.jpg\n", 0).size() == 2);
    CHECK(FileDialogProcess::accepted("/a.png\n", 1).empty());
    CHECK(imageFormatOptions().size() == 8 && imageFormatOptions()[7].value == "pdf");
}

void testConvertQueue() {
    Fixture f;
    ImageConverterService& s = f.s;
    CHECK(s.mode() == Mode::Convert && s.selectedFormat() == "png" && !s.upscaleProbePassed());
    s.enqueueUrls({"file:///p/a%20b.jpg", "file:///p/c.webp", "file:///p/readme.txt"});
    CHECK(s.status() == Status::Converting && s.statusMessage() == "Converting 0 / 2...");
    CHECK(f.spawned.size() == 1 && f.last().job == Job::Convert);
    CHECK((f.last().argv == std::vector<std::string>{"ffmpeg", "-y", "-i", "/p/a b.jpg", "/p/a b_converted.png"}));
    s.enqueueUrls({"file:///p/d.png"});
    CHECK(s.statusMessage() == "Already converting, please wait..." && f.spawned.size() == 1);
    s.finishJob(Job::Convert, 0);
    CHECK(s.statusMessage() == "Converting 1 / 2..." && f.last().argv[3] == "/p/c.webp");
    s.finishJob(Job::Convert, 0);
    CHECK(s.status() == Status::Done && s.statusMessage() == "2 files converted");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    CHECK(s.status() == Status::Idle);

    s.enqueuePaths({"/p/one.bmp"});
    s.finishJob(Job::Convert, 1);
    CHECK(s.status() == Status::Error && s.statusMessage() == "Failed: one.bmp");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));

    s.enqueuePaths({"/p/notes.txt"});
    CHECK(s.status() == Status::Error && s.statusMessage() == "No supported files dropped.");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));

    // PDF: one ImageMagick call for the whole batch.
    s.selectFormat("pdf");
    s.enqueuePaths({"/p/a.png", "/p/b.jpg"});
    CHECK(s.statusMessage() == "Merging 2 images into PDF..." && f.last().job == Job::Pdf);
    CHECK((f.last().argv == std::vector<std::string>{"convert", "/p/a.png", "/p/b.jpg", "/p/a_merged.pdf"}));
    s.finishJob(Job::Pdf, 0);
    CHECK(s.status() == Status::Done && s.statusMessage() == "2 pages \u2192 a_merged.pdf");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    s.enqueuePaths({"/p/a.png"});
    CHECK(s.statusMessage() == "Converting to PDF..." && f.last().argv.back() == "/p/a_converted.pdf");
    s.finishJob(Job::Pdf, 1);
    CHECK(s.statusMessage() == "PDF failed.\nIs ImageMagick installed?");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));

    // GIF from several frames, with the slider's delay.
    s.selectFormat("gif");
    s.moveDelaySlider(35.4);
    CHECK(s.gifDelay() == 35);
    s.enqueuePaths({"/p/1.png", "/p/2.png", "/p/3.png"});
    CHECK(s.statusMessage() == "Creating animated GIF from 3 frames..." && f.last().job == Job::GifMake);
    CHECK((f.last().argv == std::vector<std::string>{"convert", "-delay", "35", "-loop", "0", "/p/1.png", "/p/2.png",
                                                      "/p/3.png", "/p/1_animated.gif"}));
    s.finishJob(Job::GifMake, 0);
    CHECK(s.statusMessage() == "3 frames \u2192 1_animated.gif");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    // A single file to GIF goes through ffmpeg.
    s.enqueuePaths({"/p/1.png"});
    CHECK(f.last().job == Job::Convert && f.last().argv.back() == "/p/1_converted.gif");
    s.finishJob(Job::Convert, 0);
    CHECK(s.statusMessage() == "Saved: 1_converted.gif");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
}

void testGifSplit() {
    Fixture f;
    ImageConverterService& s = f.s;
    s.selectFormat("webp");  // not a frame format: frames come out as PNG
    s.enqueuePaths({"/g/a.gif", "/g/x.jpg", "/g/b.GIF", "/g/y.png"});
    CHECK(s.statusMessage() == "Frames extracted as PNG \u2014 Splitting GIF into frames...");
    CHECK(f.last().job == Job::GifSplit);
    CHECK((f.last().argv == std::vector<std::string>{
               "bash", "-c",
               "mkdir -p \"$0\" && rm -f \"$3\"* && ffmpeg -y -i \"$1\" -fps_mode vfr \"$2\" && ls -1 \"$3\"* | wc -l",
               "/g/a", "/g/a.gif", "/g/a/a_%04d.png", "/g/a/a_"}));
    s.finishJob(Job::GifSplit, 0, "  12\n");
    CHECK(s.statusMessage() == "Splitting GIFs 1 / 2..." && f.last().argv[3] == "/g/b");
    s.finishJob(Job::GifSplit, 0, "8\n");
    // Then the non-GIFs convert in order, the split summary overwritten at once.
    CHECK(s.status() == Status::Converting && s.statusMessage() == "Converting 0 / 2...");
    CHECK(f.last().job == Job::Convert && f.last().argv[3] == "/g/x.jpg" && f.last().argv[4] == "/g/x_converted.webp");
    s.finishJob(Job::Convert, 0);
    CHECK(f.last().argv[3] == "/g/y.png");
    s.finishJob(Job::Convert, 0);
    CHECK(s.statusMessage() == "2 files converted");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));

    s.selectFormat("jpg");
    s.enqueuePaths({"/g/only.gif"});
    CHECK(s.statusMessage() == "Splitting GIF into frames..." && f.last().argv[5] == "/g/only/only_%04d.jpg");
    s.finishJob(Job::GifSplit, 0, "5\n");
    CHECK(s.status() == Status::Done && s.statusMessage() == "Saved 5 frames \u2192 only/");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    s.enqueuePaths({"/g/bad.gif"});
    s.finishJob(Job::GifSplit, 1, "");
    CHECK(s.status() == Status::Error && s.statusMessage() == "GIF split failed: bad.gif");
}

void testResize() {
    Fixture f;
    ImageConverterService& s = f.s;
    s.setMode(Mode::Resize);
    s.enqueuePaths({"/r/wide.png", "/r/tall.jpg"});
    CHECK(s.status() == Status::Idle && f.last().job == Job::DimProbe);
    CHECK((f.last().argv == std::vector<std::string>{"ffprobe", "-v", "error", "-select_streams", "v:0",
                                                      "-show_entries", "stream=width,height", "-of", "csv=p=0:s=x",
                                                      "/r/wide.png"}));
    s.finishJob(Job::DimProbe, 0, "1920x1080\n");
    CHECK(s.imLoaded() && s.origX() == 1920 && s.targetX() == 1920 && s.targetY() == 1080);
    CHECK(s.fieldText('x') == "1920" && s.fieldText('y') == "1080" && s.previewSource() == "/r/wide.png");

    // Typing: tmp follows the text; Lock keeps the original ratio.
    s.editField('x', "960");
    CHECK(s.tmpX() == 960 && s.tmpY() == 1080 && s.targetX() == 1920);
    s.toggleLock();
    s.editField('x', "960");
    CHECK(s.tmpY() == 540 && s.fieldText('y') == "540");
    s.commitDim('x');
    CHECK(s.targetX() == 960 && s.targetY() == 540);
    s.editField('y', "abc");
    CHECK(s.tmpX() == 2);  // round(1 * 16/9)
    s.commitDim('y');
    CHECK(s.fieldText('y') == "540" && s.targetY() == 540);

    s.startResize();
    CHECK(s.status() == Status::Converting && s.statusMessage() == "Resizing 0 / 2..." && s.resizeActive());
    CHECK(f.last().job == Job::DimProbe && f.last().argv.back() == "/r/wide.png");
    s.startResize();  // a second click keeps the running batch
    s.finishJob(Job::DimProbe, 0, "1920x1080");
    CHECK(f.last().job == Job::Resize);
    CHECK((f.last().argv == std::vector<std::string>{"bash", "-c", "ffmpeg -y -i \"$0\" -vf \"scale=$1:$2\" \"$3\"",
                                                      "/r/wide.png", "960", "540", "/r/wide_resized.png"}));
    s.finishJob(Job::Resize, 0);
    CHECK(s.statusMessage() == "Resizing 1 / 2..." && f.last().job == Job::DimProbe);
    // Locked: the next image keeps the width and takes its own ratio.
    s.finishJob(Job::DimProbe, 0, "800x1200");
    CHECK(s.targetX() == 960 && s.targetY() == 1440 && f.last().argv[5] == "1440");
    CHECK(f.last().argv.back() == "/r/tall_resized.jpg");
    s.finishJob(Job::Resize, 0);
    CHECK(s.status() == Status::Done && s.statusMessage() == "2 images resized" && !s.resizeActive());

    // Cancel while resizing.
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    s.startResize();
    s.finishJob(Job::DimProbe, 0, "800x1200");
    s.cancelResize();
    CHECK(!s.imLoaded() && s.status() == Status::Idle && s.pendingFiles().empty());
    s.finishJob(Job::Resize, 143);
    CHECK(s.status() == Status::Done && s.statusMessage() == "Cancelled");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));

    s.enqueuePaths({"/r/broken.png"});
    s.finishJob(Job::DimProbe, 1, "");
    CHECK(s.status() == Status::Error && s.statusMessage() == "Could not read image dimensions." && !s.imLoaded());

    // Mode changes reset an idle converter.
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    s.enqueuePaths({"/r/x.png"});
    s.finishJob(Job::DimProbe, 0, "10x10");
    CHECK(s.imLoaded());
    s.setMode(Mode::Convert);
    CHECK(!s.imLoaded() && s.pendingFiles().empty() && s.previewSource().empty());
}

void testUpscale() {
    Fixture f;
    ImageConverterService& s = f.s;
    s.setMode(Mode::Upscale);
    s.enqueuePaths({"/u/a.png"});
    CHECK(s.status() == Status::Error && s.statusMessage() == "Real-ESRGAN not found: run install.sh or install realesrgan-ncnn-vulkan.");
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    s.setUpscaleProbeForTest(true);
    s.enqueuePaths({"/u/a.png", "/u/b.gif", "/u/c.jpg"});  // GIFs are not upscaled
    CHECK(s.pendingFiles().size() == 2 && f.last().job == Job::DimProbe);
    s.finishJob(Job::DimProbe, 0, "800x1200");
    CHECK(s.imLoaded() && s.previewSource() == "/u/a.png");

    CHECK(s.upscaleFixedX4() && s.upscaleScaleChoices().size() == 1);
    s.setUpscaleModel("realesr-animevideov3");
    CHECK(!s.upscaleFixedX4() && s.upscaleScaleChoices().size() == 3);
    s.setUpscaleScale(2);
    s.setUpscaleFormat("webp");
    s.setUpscaleTta(true);
    s.startUpscale();
    CHECK(s.upscaleActive() && s.statusMessage() == "Upscaling 0 / 2..." && f.last().job == Job::Upscale);
    CHECK((f.last().argv == std::vector<std::string>{
               "/nonexistent/realesrgan-ncnn-vulkan", "-i", "/u/a.png", "-o", "/u/a_upscaled_x2.webp", "-m",
               "/nonexistent/models", "-n", "realesr-animevideov3", "-s", "2", "-f", "webp", "-t", "0", "-j", "1:2:2",
               "-x"}));
    s.finishJob(Job::Upscale, 0);
    CHECK(s.statusMessage() == "Upscaling 1 / 2..." && f.last().argv[2] == "/u/c.jpg");
    s.finishJob(Job::Upscale, 0);
    CHECK(s.status() == Status::Done && s.statusMessage() == "2 images upscaled" && !s.upscaleActive());
    // x4plus models force x4.
    s.setUpscaleModel("realesrgan-x4plus");
    CHECK(s.upscaleScale() == 4);

    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    s.startUpscale();
    s.cancelUpscale();
    CHECK(!s.upscaleActive());
    s.startUpscale();  // the cancelled run has not exited yet
    CHECK(!s.upscaleActive());
    s.finishJob(Job::Upscale, 143);
    CHECK(s.status() == Status::Done && s.statusMessage() == "Cancelled");
    s.startUpscale();
    s.finishJob(Job::Upscale, 1);
    CHECK(s.status() == Status::Error && s.statusMessage() == "Upscale failed: a.png");

    // Drag hover over a running job keeps the indicator.
    s.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    s.startUpscale();
    s.dragEntered();
    CHECK(s.status() == Status::Hover);
    s.dragExited();
    CHECK(s.status() == Status::Converting);
    s.enqueuePaths({"/u/z.png"});
    CHECK(s.statusMessage() == "Already converting, please wait...");
}

struct View {
    Theme theme;
    TextMeasurer measurer;
    AudioConverterService audio;
    ImageConverterService image{"/nonexistent/realesrgan-ncnn-vulkan", "/nonexistent/models"};
    VideoCompressorService video;
    ImageConverterService editor{"/nonexistent/realesrgan-ncnn-vulkan", "/nonexistent/models"};
    std::vector<Spawned> spawned;
    ConverterTab tab{{theme, measurer, audio, image, video, editor}, {}};
    View() {
        image.testSpawn = [this](Job job, const std::vector<std::string>& argv) { spawned.push_back({job, argv}); };
        editor.testSpawn = image.testSpawn;
        tab.setPage({15, 67, 425, 958}, 1);
    }
    ImageConvLayout layout() { return tab.image().layout(); }
    ImageConvLayout editorLayout() { return tab.editor().layout(); }
    void click(const Rect& r) {
        tab.pointerButton(r.cx(), r.cy(), BTN_LEFT, true);
        tab.pointerButton(r.cx(), r.cy(), BTN_LEFT, false);
    }
};

void testLayoutConvert() {
    View v;
    ImageConvLayout l = v.layout();
    // Under the Images | Audio buttons, without mode buttons of its own.
    CHECK_RECT(l.slot, 19, 108, 417, 274);
    CHECK(near(l.contentHeight, 274) && !l.scrollable);
    CHECK_RECT(l.formatLabel, 27, 117, 401, 15);
    for (const GroupButtonGeometry& mode : l.modes) CHECK(mode.rect.w == 0);
    CHECK_RECT(l.dropZone, 27, 150, 401, 100);
    CHECK_RECT(l.convertLabel, 27, 273, 77, 19);
    CHECK_RECT(l.flow, 27, 300, 401, 68);
    const double xs[] = {27, 108, 186, 276, 27, 108, 181, 259};
    const double ws[] = {79, 76, 88, 78, 79, 71, 76, 75};
    for (size_t i = 0; i < 8 && i < l.formats.size(); ++i) {
        CHECK_RECT(l.formats[i].rect, xs[i], i < 4 ? 300 : 335, ws[i], 33);
    }
    CHECK(l.formats[3].rightmost && l.formats[4].leftmost && !l.formats[5].leftmost);
    CHECK(near(l.formats[0].iconBox.x, 40) && near(l.formats[0].textBox.x, 62));

    // GIF: the delay row makes the column taller than the slot; it scrolls.
    v.image.selectFormat("gif");
    l = v.layout();
    CHECK(near(l.contentHeight, 299) && l.scrollable);
    CHECK_RECT(l.formatLabel, 27, 116, 401, 15);
    CHECK_RECT(l.dropZone, 27, 141, 401, 100);
    CHECK_RECT(l.convertLabel, 27, 251, 77, 19);
    CHECK_RECT(l.slider, 77, 354, 303, 45);
    CHECK_RECT(l.delayLabel, 27, 367, 42, 19);
    CHECK_RECT(l.delayValue, 388, 367, 40, 19);
    // The slider takes a press as a move.
    // (Its lower part is below the viewport until scrolled: press at y + 10.)
    const Rect slider = l.slider;
    const double sx = slider.x + 4 + 0.75 + 0.5 * (slider.w - 8 - 1.5);
    v.tab.pointerMotion(sx, slider.y + 10);
    v.tab.pointerButton(sx, slider.y + 10, BTN_LEFT, true);
    v.tab.pointerButton(sx, slider.y + 10, BTN_LEFT, false);
    CHECK(v.image.gifDelay() == 51);  // 1 + 0.5 * 99, rounded
    // Wheel scrolling over the slot moves the content, clamped to the end.
    v.tab.pointerMotion(l.slot.cx(), l.slot.cy());
    v.tab.scroll(0, 1, true);
    l = v.layout();
    CHECK(near(l.contentY, 25) && near(l.formatLabel.y, 116 - 25));
    {
        // A reopened sidebar: a new view takes the old one's scroll.
        View again;
        again.image.selectFormat("gif");
        again.tab.image().restoreContentY(v.tab.image().contentY());
        CHECK(near(again.layout().contentY, 25));
    }

    // Format click; the drop zone opens the dialog (kdialog is not run here:
    // the click only reaches the service).
    v.image.selectFormat("png");
    l = v.layout();
    v.click(l.formats[1].rect);
    CHECK(v.image.selectedFormat() == "jpg");
    // The editor below has only Upscale and Resize, and its own state.
    const ImageConvLayout e = v.editorLayout();
    CHECK(v.editor.mode() == Mode::Upscale && e.modes[0].rect.w == 0);
    CHECK_RECT(e.modes[1].rect, 27, 424, 208, 33);
    CHECK_RECT(e.modes[2].rect, 243, 424, 185, 33);
    v.click(e.modes[2].rect);
    CHECK(v.editor.mode() == Mode::Resize && v.image.mode() == Mode::Convert);
    // Audio takes the converter's place; the editor stays.
    v.tab.setSubTab(ConverterTab::SubTab::Audio);
    CHECK(v.tab.dragMotion(v.layout().dropZone.cx(), v.layout().dropZone.y + 10, true));
    CHECK(v.audio.status() == AudioConverterService::Status::Hover && v.image.status() == Status::Idle);
    v.tab.dragLeave();
    v.click(e.modes[1].rect);
    CHECK(v.editor.mode() == Mode::Upscale);
}

void testLayoutResize() {
    View v;
    v.editor.setMode(Mode::Resize);
    ImageConvLayout l = v.editorLayout();
    CHECK(l.dropArea);
    CHECK_RECT(l.formatLabel, 27, 399, 401, 15);
    CHECK_RECT(l.modes[1].rect, 27, 424, 208, 33);
    CHECK_RECT(l.dropZone, 27, 467, 401, 226);

    // DropArea: hover and drop.
    CHECK(v.tab.dragMotion(l.dropZone.cx(), l.dropZone.cy(), true));
    CHECK(v.editor.status() == Status::Hover);
    v.tab.dropBegin();
    v.tab.drop({"file:///r/wide.png"});
    CHECK(v.spawned.size() == 1 && v.spawned.back().job == Job::DimProbe);
    v.editor.finishJob(Job::DimProbe, 0, "1920x1080");
    l = v.editorLayout();
    CHECK(l.resizeLoaded);
    CHECK_RECT(l.xField, 43, 485, 52, 24);
    CHECK_RECT(l.yField, 43, 519, 52, 24);
    CHECK_RECT(l.xLabel, 27, 488, 10, 19);
    CHECK_RECT(l.xPx, 101, 488, 18, 19);
    CHECK_RECT(l.lockItem, 93, 553, 48, 20);
    CHECK_RECT(l.resizeButton, 27, 583, 180, 36);
    CHECK_RECT(l.cancelButton, 27, 629, 180, 36);
    CHECK_RECT(l.statusRow, 27, 675, 180, 0);
    CHECK_RECT(l.previewRect, 217, 467, 211, 226);
    CHECK_RECT(l.ratioBox, 223, 524, 199, 111.94);

    // Field focus, typing and commit on losing focus to a Button.
    v.click(l.xField);
    CHECK(v.tab.editor().focusedField() == 'x');
    KeyModifiers none;
    v.tab.key(XKB_KEY_End, "", none);
    v.tab.key(XKB_KEY_BackSpace, "", none);
    v.tab.key(XKB_KEY_BackSpace, "", none);
    CHECK(v.editor.fieldText('x') == "19" && v.editor.tmpX() == 19 && v.editor.targetX() == 1920);
    v.tab.key(XKB_KEY_0, "0", none);
    CHECK(v.editor.tmpX() == 190);
    CHECK(!v.tab.key(XKB_KEY_Escape, "", none));  // left to the sidebar
    v.click(l.lockItem);  // a MouseArea: focus stays
    CHECK(v.editor.lockAspect() && v.tab.editor().focusedField() == 'x' && v.editor.targetX() == 1920);
    v.click(l.resizeButton);  // a Button takes focus: commitDim("x"), then startResize
    CHECK(v.tab.editor().focusedField() == 0 && v.editor.targetX() == 190 && v.editor.targetY() == 107);
    CHECK(v.editor.status() == Status::Converting && v.editor.resizeActive());

    // A done message: the status row (19) joins the centred column.
    v.editor.finishJob(Job::DimProbe, 0, "800x1200");
    v.editor.cancelResize();
    v.editor.finishJob(Job::Resize, 143);
    v.editor.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    v.tab.drop({});
    v.editor.tick(std::chrono::steady_clock::now() + std::chrono::seconds(4));
    v.editor.enqueuePaths({"/r/tall.jpg"});
    v.editor.finishJob(Job::DimProbe, 0, "800x1200");
    v.editor.startResize();
    v.editor.finishJob(Job::DimProbe, 0, "800x1200");
    v.editor.finishJob(Job::Resize, 0);
    CHECK(v.editor.statusMessage() == "Saved: tall_resized.jpg");
    l = v.editorLayout();
    CHECK(near(l.contentHeight, 310));
    CHECK_RECT(l.xField, 43, 476, 52, 24);
    CHECK_RECT(l.statusRow, 27, 666, 180, 19);
    CHECK_RECT(l.ratioBox, 252, 473, 142.67, 214);
}

void testLayoutUpscale() {
    View v;
    v.editor.setUpscaleProbeForTest(true);
    v.editor.setMode(Mode::Upscale);
    v.editor.setUpscaleProbeForTest(true);
    ImageConvLayout l = v.editorLayout();
    CHECK(l.dropArea);
    CHECK_RECT(l.dropZone, 27, 467, 401, 226);
    v.editor.enqueuePaths({"/u/tall.jpg", "/u/wide.png"});
    v.editor.finishJob(Job::DimProbe, 0, "800x1200");
    l = v.editorLayout();
    CHECK(l.upscaleLoaded);
    CHECK_RECT(l.combos[0], 81, 467, 156, 34);
    CHECK_RECT(l.combos[1], 81, 507, 156, 34);
    CHECK_RECT(l.combos[2], 81, 547, 156, 34);
    CHECK_RECT(l.comboLabels[0], 27, 475, 46, 19);
    CHECK_RECT(l.ttaSwitch, 205, 587, 32, 20);
    CHECK_RECT(l.ttaText, 81, 590, 116, 15);
    CHECK_RECT(l.upscaleButton, 27, 635, 166, 36);
    CHECK_RECT(l.upscaleCancel, 201, 635, 36, 36);
    CHECK_RECT(l.statusRow, 27, 677, 210, 16);
    CHECK_RECT(l.infoText, 247, 467, 181, 15);
    CHECK_RECT(l.frame, 270, 488, 136.67, 205);

    // Popup of the Model combo: 3 items of 40 + 2 spacing + 8 padding.
    v.click(l.combos[0]);
    CHECK(v.tab.editor().popupOpen());
    const std::string summary = v.tab.editor().summary();
    CHECK(summary.find("popup=81,505 156x140") != std::string::npos);
    // Pick "x4plus" (the second item).
    v.click({81 + 8, 505 + 8 + 42, 140, 40});
    CHECK(!v.tab.editor().popupOpen() && v.editor.upscaleModel() == "realesrgan-x4plus");
    // A press outside closes the popup; it still reaches what is under it.
    v.click(l.combos[0]);
    v.click(l.frame);
    CHECK(!v.tab.editor().popupOpen());
    v.click(l.combos[2]);
    v.click(l.combos[0]);  // above the Format popup: closes it and opens Model's
    CHECK(v.tab.editor().summary().find("popup=0") != std::string::npos);
    v.click(l.combos[0]);  // its own ComboBox closes it
    CHECK(!v.tab.editor().popupOpen());
    v.click(l.ttaSwitch);
    CHECK(v.editor.upscaleTta());

    v.click(l.upscaleButton);
    CHECK(v.editor.upscaleActive() && v.spawned.back().job == Job::Upscale);
    l = v.editorLayout();
    CHECK_RECT(l.upscaleButton, 27, 632, 166, 36);
    CHECK_RECT(l.statusRow, 27, 674, 210, 19);
    v.click(l.upscaleCancel);
    CHECK(!v.editor.upscaleActive());
}

}  // namespace

int main() {
    testHelpers();
    testConvertQueue();
    testGifSplit();
    testResize();
    testUpscale();
    testLayoutConvert();
    testLayoutResize();
    testLayoutUpscale();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "imageconv: all checks passed\n";
    return 0;
}
