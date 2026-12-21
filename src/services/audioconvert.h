// The non-visual half of AudioConverter.qml: format detection (`which
// lame`, `ffmpeg -hide_banner -encoders`), the selected format, the
// dropStatus/statusMessage state machine with its 3.5 s reset timer, and the
// sequential ffmpeg (or ffmpeg | lame) queue.
//
// In the QML the Converter item is created once with the sidebar content
// and survives closing the sidebar, so a conversion keeps running and its
// status stays. This object plays that part: it is created the first time the
// Converter tab is shown and then kept (a few hundred bytes when idle), while
// the drawn page is freed with the sidebar window.
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"
#include "services/filedialog.h"

namespace codenamemeep {

// dropStatus of the converter components: idle | hover | converting | done | error.
enum class ConvertStatus { Idle, Hover, Converting, Done, Error };

struct AudioFormat {
    std::string displayName;
    std::string icon;
    std::string value;    // output extension
    std::string encoder;  // ffmpeg encoder name searched in `-encoders`
};

// allFormatOptions, in the QML's order.
const std::vector<AudioFormat>& allAudioFormats();
// acceptedExtensions.
bool audioExtensionAccepted(const std::string& path);

// encoderCheck: formats whose encoder name occurs anywhere in the output
// (indexOf), MP3 only with lame. Empty when nothing matched, in which case
// the QML keeps the full list.
std::vector<AudioFormat> detectAudioFormats(const std::string& encodersOutput, bool hasLame);

// `path.replace(/\.[^/.]+$/, "") + "_converted." + format`
std::string audioOutputPath(const std::string& inputPath, const std::string& format);
// startConversion(): the converter Process command.
std::vector<std::string> audioConvertArgv(const std::string& inputPath, const std::string& outputPath,
                                          const std::string& format);
// `decodeURIComponent(url.toString().replace(/^file:\/\//, ""))`
std::string fileUrlToPath(const std::string& url);
// text/uri-list (RFC 2483): one URI per line, '#' comments, CRLF.
std::vector<std::string> parseUriList(const std::string& text);
// `s.replace(/.*\//, "")`
std::string baseName(const std::string& path);

class AudioConverterService {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kResetInterval{3500};  // resetTimer

    using Status = ConvertStatus;

    AudioConverterService();
    ~AudioConverterService();
    AudioConverterService(const AudioConverterService&) = delete;
    AudioConverterService& operator=(const AudioConverterService&) = delete;

    // Component.onCompleted: lameCheck + encoderCheck. Runs ffmpeg once.
    void detectFormats();

    const std::vector<AudioFormat>& formatOptions() const { return formats_; }
    std::string formatLabel() const;  // "MP3 · OGG · ..."
    const std::string& selectedFormat() const { return selected_; }
    void selectFormat(const std::string& value) { selected_ = value; }
    bool hasLame() const { return hasLame_; }

    Status status() const { return status_; }
    const std::string& statusMessage() const { return message_; }
    int queueTotal() const { return queueTotal_; }
    int queueDone() const { return queueDone_; }
    size_t queued() const { return queue_.size(); }
    bool busy() const { return converter_.running() || testBusy_; }

    // DropArea: onEntered / onExited.
    void dragEntered();
    void dragExited();
    // DropArea.onDropped without usable URLs.
    void dropFailed();
    // enqueueFiles(urls) for file:// URLs (drops) and plain paths (dialog).
    void enqueueUrls(const std::vector<std::string>& urls);
    void enqueuePaths(const std::vector<std::string>& paths);

    // FileDialog: `kdialog` (the KDE dialog Qt shows with the kde platform
    // theme), `zenity` as a fallback. fileDialogActive while it is open.
    void openFileDialog();
    bool fileDialogActive() const { return dialog_.active(); }

    // Main-loop plumbing.
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t index);
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);
    Clock::time_point convertingSince() const { return convertingSince_; }

    std::function<void()> onChanged;

    // Tests: run conversions through this instead of a process, then report
    // the exit with finishConversion().
    std::function<void(const std::vector<std::string>& argv)> testSpawn;
    void finishConversion(int exitCode);
    void finishDialog(const std::string& output, int exitCode);

private:
    void setStatus(Status status);
    void startConversion(const std::string& in, const std::string& out);
    void processNext();
    void startReset();
    void changed();

    std::vector<AudioFormat> formats_;
    std::string selected_ = "mp3";
    bool hasLame_ = false;
    Status status_ = Status::Idle;
    std::string message_;
    std::vector<std::string> queue_;
    int queueTotal_ = 0;
    int queueDone_ = 0;
    std::string inputPath_;
    std::string outputPath_;
    bool resetPending_ = false;
    Clock::time_point resetAt_{};
    Clock::time_point convertingSince_{};
    bool testBusy_ = false;

    ChildProcess encoderCheck_;
    ChildProcess converter_;
    FileDialogProcess dialog_;
};

}  // namespace codenamemeep
