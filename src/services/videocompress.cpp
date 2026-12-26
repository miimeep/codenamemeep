#include "services/videocompress.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace codenamemeep {

namespace {

constexpr const char* kAcceptedExtensions[] = {"mp4", "webm", "mkv", "avi", "mov", "flv", "wmv", "ts", "m4v"};
constexpr const char* kNameFilter = "Video files (*.mp4 *.webm *.mkv *.avi *.mov *.flv *.wmv *.ts *.m4v)";
// The pass log the QML shares between both passes.
constexpr const char* kPassLog = "${XDG_RUNTIME_DIR:-/tmp}/vidcomp-passlog";  // bash expands it
constexpr size_t kMaxProgressLine = 4096;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isJsSpace(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

std::string trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && isJsSpace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && isJsSpace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

// The length of the StrDecimalLiteral (without sign or Infinity) at the
// start of `s`: digits [. digits] | . digits, then an optional complete exponent.
size_t decimalLiteralLength(std::string_view s) {
    size_t i = 0;
    size_t digits = 0;
    while (i < s.size() && isDigit(s[i])) ++i, ++digits;
    if (i < s.size() && s[i] == '.') {
        size_t j = i + 1;
        size_t frac = 0;
        while (j < s.size() && isDigit(s[j])) ++j, ++frac;
        if (digits == 0 && frac == 0) return 0;
        i = j;
        digits += frac;
    }
    if (digits == 0) return 0;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        size_t j = i + 1;
        if (j < s.size() && (s[j] == '+' || s[j] == '-')) ++j;
        const size_t start = j;
        while (j < s.size() && isDigit(s[j])) ++j;
        if (j > start) i = j;
    }
    return i;
}

double decimalValue(std::string_view s) {
    double v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v, std::chars_format::general);
    if (r.ec == std::errc::result_out_of_range) {
        // Too large → Infinity, too small → 0, as JS rounds.
        const size_t e = s.find_first_of("eE");
        const bool negativeExponent = e != std::string_view::npos && e + 1 < s.size() && s[e + 1] == '-';
        return negativeExponent ? 0.0 : HUGE_VAL;
    }
    return v;
}

}  // namespace

const std::vector<VideoPreset>& videoPresetOptions() {
    static const std::vector<VideoPreset> presets = {
        {"Fast", "fast_forward", "fast"},
        {"Medium", "speed", "medium"},
        {"Slow", "slow_motion_video", "veryslow"},
    };
    return presets;
}

const std::vector<double>& videoSizeOptions() {
    static const std::vector<double> sizes = {10, 20, 50, 100, 200, 250, 300, 400, 500};
    return sizes;
}

bool videoExtensionAccepted(const std::string& path) {
    const size_t dot = path.rfind('.');
    const std::string ext = lower(dot == std::string::npos ? path : path.substr(dot + 1));
    return std::any_of(std::begin(kAcceptedExtensions), std::end(kAcceptedExtensions),
                       [&ext](const char* e) { return ext == e; });
}

double nearestVideoSize(double v) {
    const std::vector<double>& sizes = videoSizeOptions();
    double best = sizes[0];
    double bestDiff = std::abs(v - best);
    for (size_t i = 1; i < sizes.size(); ++i) {
        const double diff = std::abs(v - sizes[i]);
        if (diff < bestDiff) {
            best = sizes[i];
            bestDiff = diff;
        }
    }
    return best;
}

std::string jsNumberToString(double n) {
    if (std::isnan(n)) return "NaN";
    if (std::isinf(n)) return n > 0 ? "Infinity" : "-Infinity";
    if (n == 0) return "0";
    if (n < 0) return "-" + jsNumberToString(-n);
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, n, std::chars_format::scientific);
    const std::string sci(buf, r.ptr);
    const size_t e = sci.find('e');
    std::string digits;
    for (size_t i = 0; i < e; ++i) {
        if (sci[i] != '.') digits += sci[i];
    }
    const int exponent = std::atoi(sci.c_str() + e + 1);
    const int k = static_cast<int>(digits.size());
    const int point = exponent + 1;  // ECMAScript's n
    if (k <= point && point <= 21) return digits + std::string(static_cast<size_t>(point - k), '0');
    if (0 < point && point <= 21) return digits.substr(0, static_cast<size_t>(point)) + "." + digits.substr(static_cast<size_t>(point));
    if (-6 < point && point <= 0) return "0." + std::string(static_cast<size_t>(-point), '0') + digits;
    const int shown = point - 1;
    std::string out = digits.substr(0, 1);
    if (k > 1) out += "." + digits.substr(1);
    return out + "e" + (shown >= 0 ? "+" : "-") + std::to_string(std::abs(shown));
}

std::string videoSizeLabel(double mb) {
    // Math.round: half up (towards +Infinity).
    return jsNumberToString(std::floor(mb * 100 + 0.5) / 100);
}

bool jsNumber(const std::string& text, double& out) {
    const std::string s = trim(text);
    if (s.empty()) {
        out = 0;
        return true;
    }
    // Non-decimal integer literals take no sign.
    if (s.size() > 2 && s[0] == '0') {
        const char p = static_cast<char>(std::tolower(static_cast<unsigned char>(s[1])));
        const int base = p == 'x' ? 16 : p == 'o' ? 8 : p == 'b' ? 2 : 0;
        if (base) {
            double v = 0;
            for (size_t i = 2; i < s.size(); ++i) {
                const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
                const int d = isDigit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : 99;
                if (d >= base) return false;
                v = v * base + d;
            }
            out = v;
            return true;
        }
    }
    size_t i = 0;
    bool negative = false;
    if (s[0] == '+' || s[0] == '-') {
        negative = s[0] == '-';
        i = 1;
    }
    const std::string_view rest = std::string_view(s).substr(i);
    if (rest == "Infinity") {
        out = negative ? -HUGE_VAL : HUGE_VAL;
        return true;
    }
    if (decimalLiteralLength(rest) != rest.size() || rest.empty()) return false;
    const double v = decimalValue(rest);
    out = negative ? -v : v;
    return true;
}

bool jsParseFloat(const std::string& text, double& out) {
    size_t i = 0;
    while (i < text.size() && isJsSpace(static_cast<unsigned char>(text[i]))) ++i;
    bool negative = false;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) negative = text[i++] == '-';
    const std::string_view rest = std::string_view(text).substr(i);
    if (rest.substr(0, 8) == "Infinity") {
        out = negative ? -HUGE_VAL : HUGE_VAL;
        return true;
    }
    const size_t n = decimalLiteralLength(rest);
    if (n == 0) return false;
    const double v = decimalValue(rest.substr(0, n));
    out = negative ? -v : v;
    return true;
}

std::string videoOutputPath(const std::string& inputPath) {
    // /\.[^/.]+$/: a final extension with no '/' or '.' in it.
    std::string base = inputPath;
    const size_t dot = inputPath.rfind('.');
    if (dot != std::string::npos && dot + 1 < inputPath.size() &&
        inputPath.find('/', dot) == std::string::npos) {
        base = inputPath.substr(0, dot);
    }
    return base + "_compressed.mp4";
}

double videoBitrateKbps(double targetMB, double durationSec) {
    // Reserve 128 kbps for AAC audio. 1 MB = 8192 kbit.
    return std::floor(targetMB * 8192 / durationSec - 128);
}

double videoMinimumMB(double durationSec) {
    return std::max(0.1, std::ceil(228 * durationSec / 8192 * 10) / 10);
}

std::vector<std::string> videoEncodeArgv(const std::string& input, const std::string& preset, long long bitrate,
                                         const std::string& output) {
    const std::string passlog = kPassLog;
    // $0=input, $1=preset, $2=bitrate, $3=output (bash -c positional args).
    return {"bash", "-c",
            "ffmpeg -y -i \"$0\" -c:v libx264 -preset \"$1\" -b:v \"$2\"k -pass 1 -passlogfile \"" + passlog +
                "\" -an -f null /dev/null "
                "&& ffmpeg -y -i \"$0\" -c:v libx264 -preset \"$1\" -b:v \"$2\"k -pass 2 -passlogfile \"" + passlog +
                "\" -c:a aac -b:a 128k -movflags +faststart -progress pipe:1 -nostats \"$3\"",
            input, preset, std::to_string(bitrate), output};
}

// ---------------------------------------------------------------- service

VideoCompressorService::VideoCompressorService() {
    converter_.onOutput = [this](std::string_view data) { feedProgress(data); };
}

VideoCompressorService::~VideoCompressorService() = default;

void VideoCompressorService::changed() {
    if (onChanged) onChanged();
}

void VideoCompressorService::setStatus(Status status) {
    if (status == Status::Converting && status_ != Status::Converting) convertingSince_ = Clock::now();
    status_ = status;
}

void VideoCompressorService::startReset() {
    resetPending_ = true;
    resetAt_ = Clock::now() + kResetInterval;
}

void VideoCompressorService::selectPreset(const std::string& value) {
    preset_ = value;
    changed();
}

double VideoCompressorService::sliderPosition() const {
    if (!sliderBound_) return sliderPos_;
    return std::clamp((targetMB_ - kSliderFrom) / (kSliderTo - kSliderFrom), 0.0, 1.0);
}

double VideoCompressorService::sliderValue() const {
    return sliderBound_ ? std::clamp(targetMB_, kSliderFrom, kSliderTo) : sliderValue_;
}

void VideoCompressorService::moveSlider(double position) {
    // Slider (snapMode NoSnap): the handle follows the pointer, the value is
    // rounded to stepSize; the interaction ends the `value:` binding.
    sliderBound_ = false;
    sliderPos_ = std::clamp(position, 0.0, 1.0);
    sliderValue_ = kSliderFrom + std::round(sliderPos_ * (kSliderTo - kSliderFrom));
    targetMB_ = nearestVideoSize(sliderValue_);  // onMoved
    changed();
}

void VideoCompressorService::releaseSlider() {
    if (!sliderBound_) targetMB_ = nearestVideoSize(sliderValue_);  // onPressedChanged
    changed();
}

void VideoCompressorService::beginSizeEdit() {
    sizeEditText_ = sizeLabel();
    sizeEditing_ = true;
    changed();
}

void VideoCompressorService::editSizeText(const std::string& text) {
    sizeEditText_ = text;
    changed();
}

void VideoCompressorService::commitSize() {
    double parsed = 0;
    if (jsNumber(sizeEditText_, parsed) && parsed > 0 && std::isfinite(parsed)) targetMB_ = parsed;
    sizeEditing_ = false;
    changed();
}

void VideoCompressorService::cancelSize() {
    sizeEditing_ = false;
    changed();
}

void VideoCompressorService::dragEntered() {
    setStatus(Status::Hover);
    changed();
}

void VideoCompressorService::dragExited() {
    // QML: hover -> idle. A running queue keeps its indicator.
    if (status_ == Status::Hover) setStatus(busy() ? Status::Converting : Status::Idle);
    changed();
}

void VideoCompressorService::dropFailed() {
    setStatus(Status::Error);
    message_ = "Could not read file path.";
    startReset();
    changed();
}

void VideoCompressorService::enqueueUrls(const std::vector<std::string>& urls) {
    std::vector<std::string> paths;
    paths.reserve(urls.size());
    for (const std::string& url : urls) paths.push_back(fileUrlToPath(url));
    enqueuePaths(paths);
}

void VideoCompressorService::enqueuePaths(const std::vector<std::string>& paths) {
    if (status_ == Status::Converting || status_ == Status::Done || busy()) {
        // The QML checks dropStatus only, which a drag hover overwrites; a
        // drop then would start a second probe over the running encode.
        if (busy()) setStatus(Status::Converting);
        message_ = "Already converting, please wait...";
        startReset();
        changed();
        return;
    }
    std::vector<std::string> valid;
    for (const std::string& path : paths) {
        if (videoExtensionAccepted(path)) valid.push_back(path);
    }
    if (valid.empty()) {
        setStatus(Status::Error);
        message_ = "No supported video files dropped.";
        startReset();
        changed();
        return;
    }
    setStatus(Status::Converting);
    queue_.assign(valid.begin() + 1, valid.end());
    queueTotal_ = static_cast<int>(valid.size());
    queueDone_ = 0;
    message_ = valid.size() > 1 ? "Compressing 0 / " + std::to_string(valid.size()) + "..." : "Compressing...";
    startProbe(valid[0]);
    changed();
}

void VideoCompressorService::startProbe(const std::string& path) {
    probeInput_ = path;
    const std::vector<std::string> argv = {"ffprobe", "-v", "error", "-show_entries", "format=duration",
                                           "-of", "csv=p=0", path};
    if (testSpawn) {
        testProbe_ = true;
        testSpawn(argv);
        return;
    }
    if (!probe_.start(argv, true)) finishProbe(127, {});
}

void VideoCompressorService::finishProbe(int exitCode, const std::string& output) {
    testProbe_ = false;
    double duration = 0;
    const bool valid = jsParseFloat(trim(output), duration) && duration > 0;
    if (exitCode != 0 || !valid) {
        setStatus(Status::Error);
        message_ = "Could not read video duration.";
        queue_.clear();
        startReset();
        changed();
        return;
    }
    durationSec_ = duration;
    startEncode();
    changed();
}

void VideoCompressorService::startEncode() {
    const double bitrate = videoBitrateKbps(targetMB_, durationSec_);
    if (!(bitrate >= 100)) {
        setStatus(Status::Error);
        message_ = "Target size too small \u2014 this video needs at least " +
                   jsNumberToString(videoMinimumMB(durationSec_)) + " MB.";
        queue_.clear();
        startReset();
        return;
    }
    encodeInput_ = probeInput_;
    encodeOutput_ = videoOutputPath(probeInput_);
    const std::vector<std::string> argv =
        videoEncodeArgv(encodeInput_, preset_, static_cast<long long>(bitrate), encodeOutput_);
    encoding_ = true;
    progress_ = 0;
    progressLine_.clear();
    if (testSpawn) {
        testEncode_ = true;
        testSpawn(argv);
        return;
    }
    if (!converter_.start(argv, true)) finishEncode(127);
}

void VideoCompressorService::feedProgress(std::string_view data) {
    // parseProgress(): the last out_time of the pass-2 `-progress` stream.
    // ffmpeg reports out_time_ms in microseconds (as out_time_us).
    bool updated = false;
    size_t start = 0;
    while (start <= data.size()) {
        const size_t nl = data.find('\n', start);
        const std::string_view part = data.substr(start, nl == std::string_view::npos ? std::string_view::npos : nl - start);
        if (progressLine_.size() + part.size() <= kMaxProgressLine) progressLine_.append(part);
        if (nl == std::string_view::npos) break;
        std::string_view line = progressLine_;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.substr(0, 12) == "out_time_us=") {
            const std::string_view digits = line.substr(12);
            long long value = 0;
            const auto r = std::from_chars(digits.data(), digits.data() + digits.size(), value);
            if (r.ec == std::errc{} && r.ptr != digits.data() && value >= 0) {
                const double totalUs = durationSec_ * 1e6;
                const double fraction = totalUs > 0 ? std::min(1.0, static_cast<double>(value) / totalUs) : 0;
                if (fraction != progress_) {
                    progress_ = fraction;
                    updated = true;
                }
            }
        }
        progressLine_.clear();
        start = nl + 1;
    }
    if (updated && encoding_) changed();
}

void VideoCompressorService::clearQueue() {
    queue_.clear();
    queueTotal_ = 0;
    queueDone_ = 0;
}

void VideoCompressorService::finishEncode(int exitCode) {
    testEncode_ = false;
    encoding_ = false;
    progress_ = 0;
    progressLine_.clear();
    if (cancelled_) {
        // Cancelled conversions always end with a non-zero exit code.
        cancelled_ = false;
        setStatus(Status::Done);
        message_ = "Cancelled";
        clearQueue();
        startReset();
        changed();
        return;
    }
    ++queueDone_;
    if (exitCode != 0) {
        setStatus(Status::Error);
        message_ = "Failed: " + baseName(encodeInput_);
        clearQueue();
        startReset();
        changed();
        return;
    }
    if (!queue_.empty()) {
        message_ = "Compressing " + std::to_string(queueDone_) + " / " + std::to_string(queueTotal_) + "...";
        processNext();
    } else {
        setStatus(Status::Done);
        message_ = queueTotal_ == 1 ? "Saved: " + baseName(encodeOutput_)
                                    : std::to_string(queueTotal_) + " videos compressed";
        queueTotal_ = 0;
        queueDone_ = 0;
        startReset();
    }
    changed();
}

void VideoCompressorService::processNext() {
    const std::string next = queue_.front();
    queue_.erase(queue_.begin());
    startProbe(next);
}

void VideoCompressorService::cancel() {
    if (!encoderRunning()) return;
    cancelled_ = true;
    converter_.terminate();  // the whole group: bash and either ffmpeg pass
    clearQueue();
    progress_ = 0;
    encoding_ = false;
    changed();
}

void VideoCompressorService::openFileDialog() {
    dialog_.open(kNameFilter);
    changed();
}

void VideoCompressorService::finishDialog(const std::string& output, int exitCode) {
    const std::vector<std::string> paths = FileDialogProcess::accepted(output, exitCode);
    if (!paths.empty()) enqueuePaths(paths);
    changed();
}

void VideoCompressorService::appendPollFds(std::vector<pollfd>& fds) const {
    probe_.appendPollFds(fds);
    converter_.appendPollFds(fds);
    dialog_.appendPollFds(fds);
}

void VideoCompressorService::dispatch(const std::vector<pollfd>& fds, size_t index) {
    if (probe_.dispatch(fds, index)) finishProbe(probe_.exitCode(), probe_.takeOutput());
    if (converter_.dispatch(fds, index)) finishEncode(converter_.exitCode());
    if (const auto paths = dialog_.dispatch(fds, index)) {
        if (!paths->empty()) enqueuePaths(*paths);
        changed();
    }
}

int VideoCompressorService::timeoutMs(Clock::time_point now) const {
    if (!resetPending_) return -1;
    if (now >= resetAt_) return 0;
    return static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(resetAt_ - now).count());
}

void VideoCompressorService::tick(Clock::time_point now) {
    if (!resetPending_ || now < resetAt_) return;
    resetPending_ = false;
    // resetTimer: dropStatus = "idle" (kept on the indicator while a queue runs).
    setStatus(busy() ? Status::Converting : Status::Idle);
    changed();
}

}  // namespace codenamemeep
