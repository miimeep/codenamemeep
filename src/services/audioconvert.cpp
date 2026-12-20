#include "services/audioconvert.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace codenamemeep {

namespace {

constexpr const char* kAcceptedExtensions[] = {"mp3", "ogg",  "flac", "wav", "aac", "m4a", "opus",
                                               "wma", "alac", "aiff", "ape", "ac3", "dts"};

// FileDialog.nameFilters
constexpr const char* kNameFilter =
    "Audio files (*.mp3 *.ogg *.flac *.wav *.aac *.m4a *.opus *.wma *.alac *.aiff *.ape *.ac3 *.dts)";

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

}  // namespace

const std::vector<AudioFormat>& allAudioFormats() {
    static const std::vector<AudioFormat> formats = {
        {"MP3", "music_note", "mp3", "libmp3lame"}, {"OGG", "music_note", "ogg", "libvorbis"},
        {"FLAC", "music_note", "flac", "flac"},     {"WAV", "music_note", "wav", "pcm_s16le"},
        {"AAC", "music_note", "m4a", "aac"},        {"OPUS", "music_note", "opus", "libopus"},
    };
    return formats;
}

bool audioExtensionAccepted(const std::string& path) {
    // cleanPath.split(".").pop().toLowerCase(): text after the last dot anywhere.
    const size_t dot = path.rfind('.');
    const std::string ext = lower(dot == std::string::npos ? path : path.substr(dot + 1));
    return std::any_of(std::begin(kAcceptedExtensions), std::end(kAcceptedExtensions),
                       [&ext](const char* e) { return ext == e; });
}

std::vector<AudioFormat> detectAudioFormats(const std::string& encodersOutput, bool hasLame) {
    std::vector<AudioFormat> available;
    for (const AudioFormat& format : allAudioFormats()) {
        if (encodersOutput.find(format.encoder) == std::string::npos) continue;
        if (format.value == "mp3" && !hasLame) continue;
        available.push_back(format);
    }
    return available;
}

std::string audioOutputPath(const std::string& inputPath, const std::string& format) {
    std::string stem = inputPath;
    const size_t dot = stem.rfind('.');
    // /\.[^/.]+$/: a dot followed by at least one character, none of them '/'.
    if (dot != std::string::npos && dot + 1 < stem.size() && stem.find('/', dot) == std::string::npos) {
        stem.erase(dot);
    }
    return stem + "_converted." + format;
}

std::vector<std::string> audioConvertArgv(const std::string& inputPath, const std::string& outputPath,
                                          const std::string& format) {
    if (format == "mp3") {
        return {"bash", "-c", "ffmpeg -y -i \"$0\" -f wav - | lame - \"$1\"", inputPath, outputPath};
    }
    return {"ffmpeg", "-y", "-i", inputPath, outputPath};
}

std::string fileUrlToPath(const std::string& url) {
    std::string s = url.rfind("file://", 0) == 0 ? url.substr(7) : url;
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            const int hi = hexValue(s[i + 1]);
            const int lo = hexValue(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>(hi * 16 + lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::vector<std::string> parseUriList(const std::string& text) {
    std::vector<std::string> out;
    for (std::string& line : splitLines(text)) {
        size_t a = 0;
        while (a < line.size() && std::isspace(static_cast<unsigned char>(line[a]))) ++a;
        size_t b = line.size();
        while (b > a && std::isspace(static_cast<unsigned char>(line[b - 1]))) --b;
        if (b == a || line[a] == '#') continue;
        out.push_back(line.substr(a, b - a));
    }
    return out;
}

std::string baseName(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// ------------------------------------------------------------------ service

AudioConverterService::AudioConverterService() : formats_(allAudioFormats()) {}

AudioConverterService::~AudioConverterService() = default;  // ChildProcess kills its group

void AudioConverterService::detectFormats() {
    // lameCheck (`which lame`): a PATH lookup, finished before encoderCheck
    // reads it (the QML races the two processes).
    hasLame_ = commandExists("lame");
    if (!encoderCheck_.running() && commandExists("ffmpeg")) {
        encoderCheck_.start({"ffmpeg", "-hide_banner", "-encoders"}, true);
    }
}

std::string AudioConverterService::formatLabel() const {
    std::string label;
    for (size_t i = 0; i < formats_.size(); ++i) {
        if (i > 0) label += " · ";
        label += formats_[i].displayName;
    }
    return label;
}

void AudioConverterService::changed() {
    if (onChanged) onChanged();
}

void AudioConverterService::setStatus(Status status) {
    if (status == Status::Converting && status_ != Status::Converting) convertingSince_ = Clock::now();
    status_ = status;
}

void AudioConverterService::startReset() {
    resetPending_ = true;
    resetAt_ = Clock::now() + kResetInterval;
}

void AudioConverterService::dragEntered() {
    setStatus(Status::Hover);
    changed();
}

void AudioConverterService::dragExited() {
    // QML: hover -> idle. A conversion that is still running keeps its
    // indicator instead of dropping to idle mid-queue.
    if (status_ == Status::Hover) setStatus(busy() ? Status::Converting : Status::Idle);
    changed();
}

void AudioConverterService::dropFailed() {
    setStatus(Status::Error);
    message_ = "Could not read file path.";
    startReset();
    changed();
}

void AudioConverterService::enqueueUrls(const std::vector<std::string>& urls) {
    std::vector<std::string> paths;
    paths.reserve(urls.size());
    for (const std::string& url : urls) paths.push_back(fileUrlToPath(url));
    enqueuePaths(paths);
}

void AudioConverterService::enqueuePaths(const std::vector<std::string>& paths) {
    if (status_ == Status::Converting || busy()) {
        // A drop over a running queue (the QML only checks dropStatus, which a
        // drag hover overwrites) must not start a second converter.
        if (busy()) setStatus(Status::Converting);
        message_ = "Already converting, please wait...";
        startReset();
        changed();
        return;
    }
    std::vector<std::string> valid;
    for (const std::string& path : paths) {
        if (audioExtensionAccepted(path)) valid.push_back(path);
    }
    if (valid.empty()) {
        setStatus(Status::Error);
        message_ = "No supported files dropped.";
        startReset();
        changed();
        return;
    }
    setStatus(Status::Converting);
    queue_.assign(valid.begin() + 1, valid.end());
    queueTotal_ = static_cast<int>(valid.size());
    queueDone_ = 0;
    message_ = valid.size() > 1 ? "Converting 0 / " + std::to_string(valid.size()) + "..." : "Converting...";
    startConversion(valid[0], audioOutputPath(valid[0], selected_));
    changed();
}

void AudioConverterService::startConversion(const std::string& in, const std::string& out) {
    inputPath_ = in;
    outputPath_ = out;
    const std::vector<std::string> argv = audioConvertArgv(in, out, selected_);
    if (testSpawn) {
        testBusy_ = true;
        testSpawn(argv);
        return;
    }
    if (!converter_.start(argv)) finishConversion(127);
}

void AudioConverterService::processNext() {
    const std::string next = queue_.front();
    queue_.erase(queue_.begin());
    startConversion(next, audioOutputPath(next, selected_));
}

void AudioConverterService::finishConversion(int exitCode) {
    testBusy_ = false;
    ++queueDone_;
    if (exitCode != 0) {
        setStatus(Status::Error);
        message_ = "Failed: " + baseName(inputPath_);
        queue_.clear();
        queueTotal_ = 0;
        queueDone_ = 0;
        startReset();
        changed();
        return;
    }
    if (!queue_.empty()) {
        message_ = "Converting " + std::to_string(queueDone_) + " / " + std::to_string(queueTotal_) + "...";
        processNext();
    } else {
        setStatus(Status::Done);
        message_ = queueTotal_ == 1 ? "Saved: " + baseName(outputPath_)
                                    : std::to_string(queueTotal_) + " files converted";
        queueTotal_ = 0;
        queueDone_ = 0;
        startReset();
    }
    changed();
}

void AudioConverterService::openFileDialog() {
    if (dialog_.running()) return;  // FileDialog.open() on an open dialog
    const char* home = std::getenv("HOME");
    const std::string start = home ? home : "/";
    if (commandExists("kdialog")) {
        dialogIsZenity_ = false;
        // KDE filter syntax: "patterns|label".
        std::string filter = kNameFilter;
        const size_t open = filter.find('(');
        filter = filter.substr(open + 1, filter.size() - open - 2) + "|" + filter.substr(0, open - 1);
        dialog_.start({"kdialog", "--getopenfilename", "--multiple", "--separate-output", start, filter}, true);
    } else if (commandExists("zenity")) {
        dialogIsZenity_ = true;
        std::string patterns = kNameFilter;
        patterns = patterns.substr(patterns.find('(') + 1);
        patterns.pop_back();
        dialog_.start({"zenity", "--file-selection", "--multiple", "--separator=\n",
                       "--file-filter=Audio files | " + patterns},
                      true);
    }
    changed();
}

void AudioConverterService::finishDialog(const std::string& output, int exitCode) {
    // onAccepted only: a cancelled dialog (non-zero exit) changes nothing.
    if (exitCode == 0) {
        const std::vector<std::string> paths = splitLines(output);
        if (!paths.empty()) enqueuePaths(paths);
    }
    changed();
}

void AudioConverterService::appendPollFds(std::vector<pollfd>& fds) const {
    encoderCheck_.appendPollFds(fds);
    converter_.appendPollFds(fds);
    dialog_.appendPollFds(fds);
}

void AudioConverterService::dispatch(const std::vector<pollfd>& fds, size_t index) {
    if (encoderCheck_.dispatch(fds, index)) {
        const std::vector<AudioFormat> available = detectAudioFormats(encoderCheck_.takeOutput(), hasLame_);
        if (!available.empty()) {
            formats_ = available;
            const bool found = std::any_of(formats_.begin(), formats_.end(),
                                           [this](const AudioFormat& f) { return f.value == selected_; });
            if (!found) selected_ = formats_.front().value;
        }
        changed();
    }
    if (converter_.dispatch(fds, index)) finishConversion(converter_.exitCode());
    if (dialog_.dispatch(fds, index)) {
        const int code = dialog_.exitCode();
        finishDialog(dialog_.takeOutput(), code);
    }
}

int AudioConverterService::timeoutMs(Clock::time_point now) const {
    if (!resetPending_) return -1;
    if (now >= resetAt_) return 0;
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(resetAt_ - now).count()) + 1;
}

void AudioConverterService::tick(Clock::time_point now) {
    if (!resetPending_ || now < resetAt_) return;
    resetPending_ = false;
    // resetTimer: dropStatus = "idle" (kept on the indicator while a queue runs).
    setStatus(busy() ? Status::Converting : Status::Idle);
    changed();
}

}  // namespace codenamemeep
