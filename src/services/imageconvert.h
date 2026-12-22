// The non-visual half of ImageConverter.qml: the convert / upscale / resize
// modes, the dropStatus/statusMessage state machine with its 3.5 s reset
// timer, and the jobs the QML runs as Processes:
//   converter    ffmpeg -y -i IN OUT                  (sequential queue)
//   gifSplitter  bash -c 'mkdir … ffmpeg -fps_mode vfr … | wc -l'
//   pdfMaker     convert IN… OUT.pdf                  (ImageMagick)
//   gifMaker     convert -delay D -loop 0 IN… OUT.gif
//   dimProbe     ffprobe … stream=width,height
//   resizer      bash -c 'ffmpeg -y -i "$0" -vf "scale=$1:$2" "$3"'
//   upscaler     scripts/realesrgan/realesrgan-ncnn-vulkan …
// Every job is a short-lived child in its own process group; no image or
// encoder library is loaded into the daemon.
//
// Like the QML item (created once with the sidebar content), this object is
// created the first time the Converter tab is shown and then kept: a few
// strings when idle. Jobs keep running while the sidebar is closed.
#pragma once

#include <poll.h>

#include <chrono>
#include <functional>
#include <string>
#include <vector>

#include "bar/process.h"
#include "services/audioconvert.h"
#include "services/filedialog.h"

namespace codenamemeep {

struct ImageOption {
    std::string displayName;
    std::string icon;
    std::string value;
};

struct UpscaleScaleOption {
    std::string displayName;
    std::string icon;
    int value = 0;
};

const std::vector<ImageOption>& imageFormatOptions();    // formatOptions
const std::vector<ImageOption>& upscaleModelOptions();   // upscaleModelOptions
const std::vector<UpscaleScaleOption>& upscaleScaleOptions();
const std::vector<ImageOption>& upscaleFormatOptions();  // upscaleFormatOptions

// acceptedExtensions / upscaleExtensions (`split(".").pop().toLowerCase()`).
bool imageExtensionAccepted(const std::string& path, bool upscale);
// `path.split(".").pop()`: the text after the last dot (the whole path
// when there is none).
std::string lastDotSuffix(const std::string& path);
// `path.replace(/\.[^/.]+$/, "")`
std::string stripExtension(const std::string& path);
// splitFrameExt(): the frame format of a GIF split.
std::string splitFrameExt(const std::string& selectedFormat);
// JS parseInt(s, 10) for the size fields; false when NaN.
bool jsParseInt(const std::string& s, long long& out);

class ImageConverterService {
public:
    using Clock = std::chrono::steady_clock;
    using Status = ConvertStatus;
    static constexpr std::chrono::milliseconds kResetInterval{3500};  // resetTimer

    enum class Mode { Convert, Upscale, Resize };
    enum class Job { Convert, GifSplit, Pdf, GifMake, DimProbe, Resize, Upscale };

    // `upscaleDir`: Quickshell.shellPath("scripts/realesrgan").
    // Real-ESRGAN's binary and models folder (Paths::findRealEsrgan); empty
    // when it is not installed.
    ImageConverterService(std::string upscaleBinary, std::string upscaleModels);
    ~ImageConverterService();
    ImageConverterService(const ImageConverterService&) = delete;
    ImageConverterService& operator=(const ImageConverterService&) = delete;

    // --- state (the QML root's properties)
    Mode mode() const { return mode_; }
    void setMode(Mode mode);
    const std::string& selectedFormat() const { return selectedFormat_; }
    void selectFormat(const std::string& value) { selectedFormat_ = value; changed(); }
    Status status() const { return status_; }
    const std::string& statusMessage() const { return message_; }
    Clock::time_point convertingSince() const { return convertingSince_; }

    // Upscale settings.
    const std::string& upscaleModel() const { return upscaleModel_; }
    void setUpscaleModel(const std::string& value);
    int upscaleScale() const { return upscaleScale_; }
    void setUpscaleScale(int value) { upscaleScale_ = value; changed(); }
    const std::string& upscaleFormat() const { return upscaleFormat_; }
    void setUpscaleFormat(const std::string& value) { upscaleFormat_ = value; changed(); }
    bool upscaleTta() const { return upscaleTta_; }
    void setUpscaleTta(bool value) { upscaleTta_ = value; changed(); }
    bool upscaleFixedX4() const { return upscaleModel_.find("x4plus") != std::string::npos; }
    std::vector<UpscaleScaleOption> upscaleScaleChoices() const;
    bool upscaleProbePassed() const { return upscaleProbePassed_; }
    // upscaleProbe: `test -x BIN && test -d MODELS`, done with stat().
    void probeUpscaler();
    bool upscaleActive() const { return upscaleActive_; }
    const std::string& upscaleBinary() const { return upscaleBinary_; }

    // Resize state.
    int targetX() const { return targetX_; }
    int targetY() const { return targetY_; }
    int tmpX() const { return tmpX_; }
    int tmpY() const { return tmpY_; }
    bool lockAspect() const { return lockAspect_; }
    void toggleLock() { lockAspect_ = !lockAspect_; changed(); }
    bool imLoaded() const { return imLoaded_; }
    int origX() const { return origX_; }
    int origY() const { return origY_; }
    bool resizeActive() const { return resizeActive_; }
    double pvRatio() const;
    const std::string& previewSource() const { return previewSource_; }
    const std::vector<std::string>& pendingFiles() const { return pendingFiles_; }
    // xField.text / yField.text.
    const std::string& fieldText(char axis) const { return axis == 'x' ? xText_ : yText_; }
    // onTextEdited.
    void editField(char axis, const std::string& text);
    // onAccepted / onEditingFinished.
    void commitDim(char axis);

    // GIF delay (centiseconds) and the slider's own (unrounded) value.
    int gifDelay() const { return gifDelay_; }
    double delaySliderValue() const { return sliderValue_; }
    // delaySlider.onMoved.
    void moveDelaySlider(double value);

    // Queues.
    int queueTotal() const { return queueTotal_; }
    int queueDone() const { return queueDone_; }
    size_t queued() const { return fileQueue_.size(); }
    // Any job that belongs to a conversion is running.
    bool busy() const;
    bool jobRunning(Job job) const;

    // --- actions
    // DropArea onEntered / onExited, and onDropped without usable URLs.
    void dragEntered();
    void dragExited();
    void dropFailed();
    // enqueueFiles(urls) for file:// URLs (drops) and plain paths (dialog).
    void enqueueUrls(const std::vector<std::string>& urls);
    void enqueuePaths(const std::vector<std::string>& paths);
    void startResize();
    void cancelResize();
    void startUpscale();
    void cancelUpscale();

    void openFileDialog();
    bool fileDialogActive() const { return dialog_.active(); }

    // --- main-loop plumbing
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);

    std::function<void()> onChanged;

    // Tests: jobs go through this instead of a process; report their exit
    // with finishJob() (`output` is the captured stdout).
    std::function<void(Job job, const std::vector<std::string>& argv)> testSpawn;
    void finishJob(Job job, int exitCode, const std::string& output = {});
    void finishDialog(const std::string& output, int exitCode);
    void setUpscaleProbeForTest(bool passed) { upscaleProbePassed_ = passed; }

private:
    ChildProcess& process(Job job);
    const ChildProcess& process(Job job) const;
    void spawn(Job job, const std::vector<std::string>& argv, bool captureStdout = false);
    void onExited(Job job, int exitCode, const std::string& output);

    void setStatus(Status status);
    void startReset();
    void changed();
    void error(const std::string& message);

    void startConverter(const std::string& input);
    void processNext();
    void splitNextGif();
    void startNonGifQueue();
    void probeFile(const std::string& path);
    void resizeNext();
    void setDim(char axis, long long value);
    void upscaleStartFile(const std::string& path);
    void upscaleNext();

    void converterExited(int exitCode);
    void gifSplitterExited(int exitCode, const std::string& output);
    void pdfMakerExited(int exitCode);
    void gifMakerExited(int exitCode);
    void dimProbeExited(int exitCode, const std::string& output);
    void resizerExited(int exitCode);
    void upscalerExited(int exitCode);

    std::string upscaleBinary_;
    std::string upscaleModels_;
    Mode mode_ = Mode::Convert;
    std::string selectedFormat_ = "png";
    Status status_ = Status::Idle;
    std::string message_;
    Clock::time_point convertingSince_{};
    bool resetPending_ = false;
    Clock::time_point resetAt_{};

    std::string upscaleModel_ = "realesrgan-x4plus-anime";
    int upscaleScale_ = 4;
    std::string upscaleFormat_ = "png";
    bool upscaleTta_ = false;
    bool upscaleProbePassed_ = false;
    std::vector<std::string> upscaleQueue_;
    int upscaleTotal_ = 0;
    int upscaleDone_ = 0;
    bool upscaleActive_ = false;
    bool upscaleCancelled_ = false;

    int targetX_ = 0;
    int targetY_ = 0;
    int tmpX_ = 1;
    int tmpY_ = 1;
    bool lockAspect_ = false;
    bool imLoaded_ = false;
    bool origInitPending_ = false;
    bool resizeActive_ = false;
    bool cancelled_ = false;
    int origX_ = 1;
    int origY_ = 1;
    std::string probePath_;
    std::string previewSource_;
    std::vector<std::string> pendingFiles_;
    std::string xText_;
    std::string yText_;

    std::vector<std::string> fileQueue_;
    int queueTotal_ = 0;
    int queueDone_ = 0;
    std::vector<std::string> batchPaths_;
    int gifDelay_ = 20;
    double sliderValue_ = 20;
    std::vector<std::string> gifQueue_;
    std::vector<std::string> nonGifQueue_;
    int gifQueueTotal_ = 0;
    int gifQueueDone_ = 0;
    int gifFramesTotal_ = 0;

    // Per-job arguments the exit handlers read (the Processes' properties).
    std::string converterIn_, converterOut_;
    std::string splitIn_, splitFolder_;
    std::string pdfOut_, gifOut_;
    std::string probeIn_;
    std::string resizerIn_, resizerOut_;
    std::string upscalerIn_, upscalerOut_;

    static constexpr int kJobs = 7;
    ChildProcess processes_[kJobs];
    bool testRunning_[kJobs] = {};
    FileDialogProcess dialog_;
};

}  // namespace codenamemeep
