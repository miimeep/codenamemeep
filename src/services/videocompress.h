// The non-visual half of VideoCompressor.qml: the preset and target size,
// the dropStatus/statusMessage state machine with its 3.5 s reset timer, and
// the sequential queue. Each file runs ffprobe (duration), then one
// `bash -c` child for both libx264 passes. Stdout carries the pass-2
// `-progress pipe:1` stream, parsed line by line as it arrives.
//
// Like the audio and image services, it is created the first time the
// Converter tab is shown and outlives the closed sidebar, as the QML item
// does. The size editor's state and the Slider's own value live here too,
// because they are part of the same QML component.
#pragma once

#include <chrono>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <poll.h>

#include "bar/process.h"
#include "services/audioconvert.h"
#include "services/filedialog.h"

namespace codenamemeep {

struct VideoPreset {
    std::string displayName;
    std::string icon;
    std::string value;  // x264 -preset
};

// presetOptions and sizeOptions, in the QML's order.
const std::vector<VideoPreset>& videoPresetOptions();
const std::vector<double>& videoSizeOptions();
// acceptedExtensions: `path.split(".").pop().toLowerCase()`.
bool videoExtensionAccepted(const std::string& path);
// nearestSize(v): the first of the closest sizeOptions.
double nearestVideoSize(double v);
// String(n) for a JS number (shortest round trip, exponent past 1e21).
std::string jsNumberToString(double n);
// formatSizeLabel(): String(Math.round(mb * 100) / 100).
std::string videoSizeLabel(double mb);
// Number(text.trim()); false for NaN.
bool jsNumber(const std::string& text, double& out);
// parseFloat(text); false for NaN.
bool jsParseFloat(const std::string& text, double& out);
// `path.replace(/\.[^/.]+$/, "") + "_compressed.mp4"`
std::string videoOutputPath(const std::string& inputPath);
// startEncode(): floor(targetMB * 8192 / duration - 128) kbit/s.
double videoBitrateKbps(double targetMB, double durationSec);
// The "needs at least" size: max(0.1, ceil(228 * duration / 8192 * 10) / 10).
double videoMinimumMB(double durationSec);
// The converter command (without the QML's `setsid`: ChildProcess already
// leads its own process group).
std::vector<std::string> videoEncodeArgv(const std::string& input, const std::string& preset, long long bitrate,
                                         const std::string& output);

class VideoCompressorService {
public:
    using Clock = std::chrono::steady_clock;
    using Status = ConvertStatus;
    static constexpr std::chrono::milliseconds kResetInterval{3500};  // resetTimer
    // StyledSlider { from: 10; to: 500; stepSize: 1 }
    static constexpr double kSliderFrom = 10;
    static constexpr double kSliderTo = 500;

    VideoCompressorService();
    ~VideoCompressorService();
    VideoCompressorService(const VideoCompressorService&) = delete;
    VideoCompressorService& operator=(const VideoCompressorService&) = delete;

    const std::string& selectedPreset() const { return preset_; }
    void selectPreset(const std::string& value);

    double targetSizeMB() const { return targetMB_; }
    std::string sizeLabel() const { return videoSizeLabel(targetMB_); }

    // The Slider: `value: root.targetSizeMB` until the first interaction,
    // which (as in Qt Quick Controls) replaces the binding with the
    // pointer's value; onMoved/onPressedChanged snap the target to the
    // nearest size option either way.
    double sliderPosition() const;  // visualPosition, 0..1
    double sliderValue() const;
    void moveSlider(double position);  // a press or drag at this position
    void releaseSlider();              // onPressedChanged(false)
    bool sliderBound() const { return sliderBound_; }

    // The inline size editor (sizeEditing / sizeEditText).
    bool sizeEditing() const { return sizeEditing_; }
    const std::string& sizeEditText() const { return sizeEditText_; }
    void beginSizeEdit();                       // the label's onClicked
    void editSizeText(const std::string& text);  // onTextEdited
    void commitSize();                          // Enter, focus loss, click-away
    void cancelSize();                          // Esc

    Status status() const { return status_; }
    const std::string& statusMessage() const { return message_; }
    double progressFraction() const { return progress_; }
    bool encoding() const { return encoding_; }
    int queueTotal() const { return queueTotal_; }
    int queueDone() const { return queueDone_; }
    size_t queued() const { return queue_.size(); }
    bool busy() const { return probe_.running() || converter_.running() || testProbe_ || testEncode_; }
    bool encoderRunning() const { return converter_.running() || testEncode_; }
    double durationSec() const { return durationSec_; }
    Clock::time_point convertingSince() const { return convertingSince_; }

    // DropArea: onEntered / onExited / onDropped without URLs.
    void dragEntered();
    void dragExited();
    void dropFailed();
    // enqueueFiles(urls) for file:// URLs (drops) and plain paths (dialog).
    void enqueueUrls(const std::vector<std::string>& urls);
    void enqueuePaths(const std::vector<std::string>& paths);
    // cancelConversion(): ends the encoder's process group.
    void cancel();

    void openFileDialog();
    bool fileDialogActive() const { return dialog_.active(); }

    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);

    std::function<void()> onChanged;

    // Tests: jobs go through testSpawn instead of a process and finish with
    // finishProbe/finishEncode; progress lines go through feedProgress.
    std::function<void(const std::vector<std::string>& argv)> testSpawn;
    void finishProbe(int exitCode, const std::string& output);
    void finishEncode(int exitCode);
    void feedProgress(std::string_view data);
    void finishDialog(const std::string& output, int exitCode);

private:
    void setStatus(Status status);
    void startReset();
    void changed();
    void startProbe(const std::string& path);
    void startEncode();
    void processNext();
    void clearQueue();

    std::string preset_ = "fast";
    double targetMB_ = 10;
    bool sliderBound_ = true;
    double sliderPos_ = 0;
    double sliderValue_ = kSliderFrom;
    bool sizeEditing_ = false;
    std::string sizeEditText_;

    Status status_ = Status::Idle;
    std::string message_;
    double progress_ = 0;
    bool encoding_ = false;
    bool cancelled_ = false;
    std::vector<std::string> queue_;
    int queueTotal_ = 0;
    int queueDone_ = 0;
    std::string probeInput_;
    double durationSec_ = 0;
    std::string encodeInput_;
    std::string encodeOutput_;
    std::string progressLine_;  // the unfinished last line of the progress stream

    bool resetPending_ = false;
    Clock::time_point resetAt_{};
    Clock::time_point convertingSince_{};
    bool testProbe_ = false;
    bool testEncode_ = false;

    ChildProcess probe_;
    ChildProcess converter_;
    FileDialogProcess dialog_;
};

}  // namespace codenamemeep
