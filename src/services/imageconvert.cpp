#include "services/imageconvert.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace codenamemeep {

namespace {

constexpr const char* kAcceptedExtensions[] = {"png", "jpg", "jpeg", "webp", "avif", "bmp", "gif", "tiff", "tif"};
constexpr const char* kUpscaleExtensions[] = {"png", "jpg", "jpeg", "webp"};
constexpr const char* kSplitFrameExtensions[] = {"png", "jpg", "jpeg", "bmp", "tiff", "tif"};

// FileDialog.nameFilters
constexpr const char* kNameFilter = "Image files (*.png *.jpg *.jpeg *.webp *.avif *.bmp *.gif *.tiff *.tif)";

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

template <size_t N>
bool contains(const char* const (&list)[N], const std::string& value) {
    return std::any_of(std::begin(list), std::end(list), [&value](const char* e) { return value == e; });
}

// JS Math.round for the positive values used here.
long long jsRound(double v) {
    return static_cast<long long>(std::floor(v + 0.5));
}

int clampDim(long long v) {
    return static_cast<int>(std::clamp<long long>(v, -1000000000LL, 1000000000LL));
}

}  // namespace

const std::vector<ImageOption>& imageFormatOptions() {
    static const std::vector<ImageOption> options = {
        {"PNG", "image", "png"},           {"JPG", "photo", "jpg"},       {"WEBP", "motion_photos_on", "webp"},
        {"AVIF", "hd", "avif"},            {"BMP", "grid_on", "bmp"},     {"GIF", "gif", "gif"},
        {"TIFF", "photo_library", "tiff"}, {"PDF", "picture_as_pdf", "pdf"},
    };
    return options;
}

const std::vector<ImageOption>& upscaleModelOptions() {
    static const std::vector<ImageOption> options = {
        {"AnimeVideo v3", "animation", "realesr-animevideov3"},
        {"x4plus", "photo", "realesrgan-x4plus"},
        {"x4plus Anime", "auto_awesome", "realesrgan-x4plus-anime"},
    };
    return options;
}

const std::vector<UpscaleScaleOption>& upscaleScaleOptions() {
    static const std::vector<UpscaleScaleOption> options = {
        {"x2", "zoom_in", 2},
        {"x3", "zoom_in", 3},
        {"x4", "zoom_in", 4},
    };
    return options;
}

const std::vector<ImageOption>& upscaleFormatOptions() {
    static const std::vector<ImageOption> options = {
        {"PNG", "image", "png"},
        {"WEBP", "motion_photos_on", "webp"},
        {"JPG", "photo", "jpg"},
    };
    return options;
}

std::string lastDotSuffix(const std::string& path) {
    const size_t dot = path.rfind('.');
    return dot == std::string::npos ? path : path.substr(dot + 1);
}

std::string stripExtension(const std::string& path) {
    const size_t dot = path.rfind('.');
    // /\.[^/.]+$/: a dot followed by at least one character, none of them '/'.
    if (dot != std::string::npos && dot + 1 < path.size() && path.find('/', dot) == std::string::npos) {
        return path.substr(0, dot);
    }
    return path;
}

bool imageExtensionAccepted(const std::string& path, bool upscale) {
    const std::string ext = lower(lastDotSuffix(path));
    return upscale ? contains(kUpscaleExtensions, ext) : contains(kAcceptedExtensions, ext);
}

std::string splitFrameExt(const std::string& selectedFormat) {
    return contains(kSplitFrameExtensions, selectedFormat) ? selectedFormat : "png";
}

bool jsParseInt(const std::string& s, long long& out) {
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) negative = s[i++] == '-';
    const size_t start = i;
    long long value = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
        if (value < 1000000000000LL) value = value * 10 + (s[i] - '0');
        ++i;
    }
    if (i == start) return false;
    out = negative ? -value : value;
    return true;
}

// ------------------------------------------------------------------ service

ImageConverterService::ImageConverterService(std::string upscaleBinary, std::string upscaleModels)
    : upscaleBinary_(std::move(upscaleBinary)), upscaleModels_(std::move(upscaleModels)) {
    probeUpscaler();  // upscaleProbe: Component.onCompleted
}

ImageConverterService::~ImageConverterService() = default;  // each ChildProcess kills its group

ChildProcess& ImageConverterService::process(Job job) {
    return processes_[static_cast<int>(job)];
}

const ChildProcess& ImageConverterService::process(Job job) const {
    return processes_[static_cast<int>(job)];
}

bool ImageConverterService::jobRunning(Job job) const {
    return process(job).running() || testRunning_[static_cast<int>(job)];
}

bool ImageConverterService::busy() const {
    return jobRunning(Job::Convert) || jobRunning(Job::GifSplit) || jobRunning(Job::Pdf) ||
           jobRunning(Job::GifMake) || jobRunning(Job::Resize) || jobRunning(Job::Upscale) ||
           (resizeActive_ && jobRunning(Job::DimProbe));
}

void ImageConverterService::spawn(Job job, const std::vector<std::string>& argv, bool captureStdout) {
    // `running = true` on a running Process does nothing.
    if (jobRunning(job)) return;
    if (testSpawn) {
        testRunning_[static_cast<int>(job)] = true;
        testSpawn(job, argv);
        return;
    }
    if (!process(job).start(argv, captureStdout)) onExited(job, 127, {});
}

void ImageConverterService::finishJob(Job job, int exitCode, const std::string& output) {
    testRunning_[static_cast<int>(job)] = false;
    onExited(job, exitCode, output);
}

void ImageConverterService::onExited(Job job, int exitCode, const std::string& output) {
    switch (job) {
        case Job::Convert: converterExited(exitCode); break;
        case Job::GifSplit: gifSplitterExited(exitCode, output); break;
        case Job::Pdf: pdfMakerExited(exitCode); break;
        case Job::GifMake: gifMakerExited(exitCode); break;
        case Job::DimProbe: dimProbeExited(exitCode, output); break;
        case Job::Resize: resizerExited(exitCode); break;
        case Job::Upscale: upscalerExited(exitCode); break;
    }
    changed();
}

void ImageConverterService::changed() {
    if (onChanged) onChanged();
}

void ImageConverterService::setStatus(Status status) {
    if (status == Status::Converting && status_ != Status::Converting) convertingSince_ = Clock::now();
    status_ = status;
}

void ImageConverterService::startReset() {
    resetPending_ = true;
    resetAt_ = Clock::now() + kResetInterval;
}

void ImageConverterService::error(const std::string& message) {
    setStatus(Status::Error);
    message_ = message;
    startReset();
}

// ------------------------------------------------------------------ state

void ImageConverterService::setMode(Mode mode) {
    if (mode == mode_) return;
    mode_ = mode;
    // onModeChanged
    if (status_ != Status::Converting && !busy()) {
        cancelled_ = false;
        imLoaded_ = false;
        pendingFiles_.clear();
        previewSource_.clear();
        setStatus(Status::Idle);
        message_.clear();
        upscaleQueue_.clear();
        upscaleTotal_ = 0;
        upscaleDone_ = 0;
        upscaleActive_ = false;
        upscaleCancelled_ = false;
    }
    if (mode_ == Mode::Upscale) probeUpscaler();
    changed();
}

void ImageConverterService::setUpscaleModel(const std::string& value) {
    if (value == upscaleModel_) return;
    upscaleModel_ = value;
    // onUpscaleModelChanged: x4plus models only support x4.
    if (upscaleFixedX4()) upscaleScale_ = 4;
    changed();
}

std::vector<UpscaleScaleOption> ImageConverterService::upscaleScaleChoices() const {
    if (!upscaleFixedX4()) return upscaleScaleOptions();
    std::vector<UpscaleScaleOption> choices;
    for (const UpscaleScaleOption& o : upscaleScaleOptions()) {
        if (o.value == 4) choices.push_back(o);
    }
    return choices;
}

void ImageConverterService::probeUpscaler() {
    const std::string& bin = upscaleBinary_;
    const std::string& models = upscaleModels_;
    struct stat st {};
    const bool binOk = !bin.empty() && ::stat(bin.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(bin.c_str(), X_OK) == 0;
    const bool modelsOk = !models.empty() && ::stat(models.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    upscaleProbePassed_ = binOk && modelsOk;
}

double ImageConverterService::pvRatio() const {
    if (lockAspect_ && imLoaded_ && origY_ > 0) return static_cast<double>(origX_) / origY_;
    return static_cast<double>(tmpX_) / std::max(1, tmpY_);
}

void ImageConverterService::moveDelaySlider(double value) {
    sliderValue_ = std::clamp(value, 1.0, 100.0);
    gifDelay_ = static_cast<int>(jsRound(sliderValue_));
    changed();
}

// ------------------------------------------------------------------ size fields

void ImageConverterService::editField(char axis, const std::string& text) {
    long long v = 0;
    const bool ok = jsParseInt(text, v);
    if (axis == 'x') {
        xText_ = text;
        tmpX_ = (!ok || v < 1) ? 1 : clampDim(v);
        if (lockAspect_ && imLoaded_) {
            tmpY_ = clampDim(std::max(1LL, jsRound(tmpX_ / pvRatio())));
            yText_ = std::to_string(tmpY_);
        }
    } else {
        yText_ = text;
        tmpY_ = (!ok || v < 1) ? 1 : clampDim(v);
        if (lockAspect_ && imLoaded_) {
            tmpX_ = clampDim(std::max(1LL, jsRound(tmpY_ * pvRatio())));
            xText_ = std::to_string(tmpX_);
        }
    }
    changed();
}

void ImageConverterService::setDim(char axis, long long v) {
    const long long value = v;
    if (!(value >= 1)) return;
    if (axis == 'x') {
        targetX_ = clampDim(value);
        if (lockAspect_ && imLoaded_) targetY_ = clampDim(std::max(1LL, jsRound(targetX_ / pvRatio())));
    } else {
        targetY_ = clampDim(value);
        if (lockAspect_ && imLoaded_) targetX_ = clampDim(std::max(1LL, jsRound(targetY_ * pvRatio())));
    }
    tmpX_ = targetX_;
    tmpY_ = targetY_;
    xText_ = std::to_string(targetX_);
    yText_ = std::to_string(targetY_);
}

void ImageConverterService::commitDim(char axis) {
    std::string text = axis == 'x' ? xText_ : yText_;
    long long v = 0;
    if (!jsParseInt(text, v) || v < 1) {
        (axis == 'x' ? xText_ : yText_) = std::to_string(axis == 'x' ? targetX_ : targetY_);
        changed();
        return;
    }
    setDim(axis, v);
    changed();
}

// ------------------------------------------------------------------ drops

void ImageConverterService::dragEntered() {
    setStatus(Status::Hover);
    changed();
}

void ImageConverterService::dragExited() {
    // QML: hover -> idle. A running job keeps its indicator.
    if (status_ == Status::Hover) setStatus(busy() ? Status::Converting : Status::Idle);
    changed();
}

void ImageConverterService::dropFailed() {
    error("Could not read file path.");
    changed();
}

void ImageConverterService::enqueueUrls(const std::vector<std::string>& urls) {
    std::vector<std::string> paths;
    paths.reserve(urls.size());
    for (const std::string& url : urls) paths.push_back(fileUrlToPath(url));
    enqueuePaths(paths);
}

void ImageConverterService::enqueuePaths(const std::vector<std::string>& paths) {
    if (status_ == Status::Converting || busy()) {
        // A drag hover overwrites dropStatus in the QML; a running job must
        // still refuse a second batch.
        if (busy()) setStatus(Status::Converting);
        message_ = "Already converting, please wait...";
        startReset();
        changed();
        return;
    }
    if (mode_ == Mode::Upscale && !upscaleProbePassed_) {
        error("Real-ESRGAN not found: run install.sh or install realesrgan-ncnn-vulkan.");
        changed();
        return;
    }
    std::vector<std::string> valid;
    for (const std::string& path : paths) {
        if (imageExtensionAccepted(path, mode_ == Mode::Upscale)) valid.push_back(path);
    }
    if (valid.empty()) {
        error("No supported files dropped.");
        changed();
        return;
    }

    if (mode_ == Mode::Upscale) {
        pendingFiles_ = valid;
        upscaleActive_ = false;
        upscaleCancelled_ = false;
        upscaleQueue_.clear();
        upscaleTotal_ = 0;
        upscaleDone_ = 0;
        origInitPending_ = true;
        imLoaded_ = false;
        probePath_.clear();
        setStatus(Status::Idle);
        message_.clear();
        probeFile(valid[0]);
        changed();
        return;
    }

    if (mode_ == Mode::Resize) {
        pendingFiles_ = valid;
        resizeActive_ = false;
        cancelled_ = false;
        fileQueue_.clear();
        queueTotal_ = 0;
        queueDone_ = 0;
        origInitPending_ = true;
        imLoaded_ = false;
        probePath_.clear();
        setStatus(Status::Idle);
        message_.clear();
        probeFile(valid[0]);
        changed();
        return;
    }

    std::vector<std::string> gifFiles;
    std::vector<std::string> nonGifFiles;
    for (const std::string& path : valid) {
        (lower(lastDotSuffix(path)) == "gif" ? gifFiles : nonGifFiles).push_back(path);
    }

    if (!gifFiles.empty()) {
        pendingFiles_ = valid;
        gifQueue_ = gifFiles;
        nonGifQueue_ = nonGifFiles;
        gifQueueTotal_ = static_cast<int>(gifFiles.size());
        gifQueueDone_ = 0;
        gifFramesTotal_ = 0;
        setStatus(Status::Converting);
        const std::string frameExt = splitFrameExt(selectedFormat_);
        message_ = std::string(frameExt != selectedFormat_ ? "Frames extracted as PNG \u2014 " : "") +
                   "Splitting GIF into frames...";
        splitNextGif();
        changed();
        return;
    }

    pendingFiles_ = valid;
    setStatus(Status::Converting);
    const std::string count = std::to_string(valid.size());

    if (selectedFormat_ == "pdf") {
        batchPaths_ = valid;
        message_ = valid.size() == 1 ? "Converting to PDF..." : "Merging " + count + " images into PDF...";
        pdfOut_ = stripExtension(valid[0]) + (valid.size() > 1 ? "_merged" : "_converted") + ".pdf";
        std::vector<std::string> argv = {"convert"};
        argv.insert(argv.end(), valid.begin(), valid.end());
        argv.push_back(pdfOut_);
        spawn(Job::Pdf, argv);
        changed();
        return;
    }

    if (selectedFormat_ == "gif" && valid.size() > 1) {
        batchPaths_ = valid;
        message_ = "Creating animated GIF from " + count + " frames...";
        gifOut_ = stripExtension(valid[0]) + "_animated.gif";
        std::vector<std::string> argv = {"convert", "-delay", std::to_string(gifDelay_), "-loop", "0"};
        argv.insert(argv.end(), valid.begin(), valid.end());
        argv.push_back(gifOut_);
        spawn(Job::GifMake, argv);
        changed();
        return;
    }

    fileQueue_.assign(valid.begin() + 1, valid.end());
    queueTotal_ = static_cast<int>(valid.size());
    queueDone_ = 0;
    message_ = valid.size() > 1 ? "Converting 0 / " + count + "..." : "Converting...";
    startConverter(valid[0]);
    changed();
}

// ------------------------------------------------------------------ convert

void ImageConverterService::startConverter(const std::string& input) {
    converterIn_ = input;
    converterOut_ = stripExtension(input) + "_converted." + selectedFormat_;
    spawn(Job::Convert, {"ffmpeg", "-y", "-i", converterIn_, converterOut_});
}

void ImageConverterService::processNext() {
    const std::string next = fileQueue_.front();
    fileQueue_.erase(fileQueue_.begin());
    startConverter(next);
}

void ImageConverterService::converterExited(int exitCode) {
    ++queueDone_;
    if (exitCode != 0) {
        error("Failed: " + baseName(converterIn_));
        fileQueue_.clear();
        queueTotal_ = 0;
        queueDone_ = 0;
        return;
    }
    if (!fileQueue_.empty()) {
        message_ = "Converting " + std::to_string(queueDone_) + " / " + std::to_string(queueTotal_) + "...";
        processNext();
    } else {
        setStatus(Status::Done);
        message_ = queueTotal_ == 1 ? "Saved: " + baseName(converterOut_)
                                    : std::to_string(queueTotal_) + " files converted";
        queueTotal_ = 0;
        queueDone_ = 0;
        startReset();
    }
}

void ImageConverterService::splitNextGif() {
    const std::string next = gifQueue_.front();
    gifQueue_.erase(gifQueue_.begin());
    const std::string folder = stripExtension(next);
    const std::string prefix = folder + "/" + baseName(folder) + "_";
    const std::string pattern = prefix + "%04d." + splitFrameExt(selectedFormat_);
    splitIn_ = next;
    splitFolder_ = folder;
    spawn(Job::GifSplit,
          {"bash", "-c",
           "mkdir -p \"$0\" && rm -f \"$3\"* && ffmpeg -y -i \"$1\" -fps_mode vfr \"$2\" && ls -1 \"$3\"* | wc -l",
           folder, next, pattern, prefix},
          true);
}

void ImageConverterService::startNonGifQueue() {
    if (nonGifQueue_.empty()) return;
    setStatus(Status::Converting);
    const std::string first = nonGifQueue_.front();
    fileQueue_.assign(nonGifQueue_.begin() + 1, nonGifQueue_.end());
    nonGifQueue_.clear();
    queueTotal_ = static_cast<int>(fileQueue_.size()) + 1;
    queueDone_ = 0;
    message_ = "Converting 0 / " + std::to_string(queueTotal_) + "...";
    startConverter(first);
}

void ImageConverterService::gifSplitterExited(int exitCode, const std::string& output) {
    long long frames = 0;
    if (!jsParseInt(output, frames)) frames = 0;  // parseInt(text.trim(), 10) || 0
    if (exitCode != 0) {
        error("GIF split failed: " + baseName(splitIn_));
        gifQueue_.clear();
        nonGifQueue_.clear();
        gifQueueTotal_ = 0;
        gifQueueDone_ = 0;
        gifFramesTotal_ = 0;
        return;
    }
    gifFramesTotal_ += static_cast<int>(frames);
    ++gifQueueDone_;
    if (!gifQueue_.empty()) {
        message_ = "Splitting GIFs " + std::to_string(gifQueueDone_) + " / " + std::to_string(gifQueueTotal_) + "...";
        splitNextGif();
    } else if (!nonGifQueue_.empty()) {
        setStatus(Status::Done);
        message_ = std::to_string(gifQueueDone_) + " GIFs split \u2192 " + std::to_string(gifFramesTotal_) + " frames";
        startNonGifQueue();
    } else {
        setStatus(Status::Done);
        message_ = gifQueueDone_ == 1 ? "Saved " + std::to_string(gifFramesTotal_) + " frames \u2192 " +
                                            baseName(splitFolder_) + "/"
                                      : std::to_string(gifFramesTotal_) + " frames split into " +
                                            std::to_string(gifQueueDone_) + " folders";
        gifQueueTotal_ = 0;
        gifQueueDone_ = 0;
        gifFramesTotal_ = 0;
        startReset();
    }
}

void ImageConverterService::pdfMakerExited(int exitCode) {
    if (exitCode == 0) {
        setStatus(Status::Done);
        message_ = batchPaths_.size() == 1 ? "Saved: " + baseName(pdfOut_)
                                           : std::to_string(batchPaths_.size()) + " pages \u2192 " + baseName(pdfOut_);
    } else {
        setStatus(Status::Error);
        message_ = "PDF failed.\nIs ImageMagick installed?";
    }
    batchPaths_.clear();
    startReset();
}

void ImageConverterService::gifMakerExited(int exitCode) {
    if (exitCode == 0) {
        setStatus(Status::Done);
        message_ = std::to_string(batchPaths_.size()) + " frames \u2192 " + baseName(gifOut_);
    } else {
        setStatus(Status::Error);
        message_ = "GIF creation failed.\nIs ImageMagick installed?";
    }
    batchPaths_.clear();
    startReset();
}

// ------------------------------------------------------------------ resize

void ImageConverterService::probeFile(const std::string& path) {
    probeIn_ = path;
    spawn(Job::DimProbe,
          {"ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height", "-of",
           "csv=p=0:s=x", path},
          true);
}

void ImageConverterService::dimProbeExited(int exitCode, const std::string& output) {
    if (cancelled_) {
        cancelled_ = false;
        return;
    }
    // rawDims = text.trim(); parts = rawDims.split("x")
    std::string raw = output;
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.pop_back();
    size_t start = 0;
    while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start]))) ++start;
    raw = raw.substr(start);
    std::vector<std::string> parts;
    size_t from = 0;
    for (;;) {
        const size_t x = raw.find('x', from);
        parts.push_back(raw.substr(from, x == std::string::npos ? std::string::npos : x - from));
        if (x == std::string::npos) break;
        from = x + 1;
    }
    long long w = 0;
    long long h = 0;
    const bool ok = parts.size() == 2 && jsParseInt(parts[0], w) && jsParseInt(parts[1], h) && w > 0 && h > 0;
    if (exitCode != 0 || !ok) {
        probePath_.clear();
        fileQueue_.clear();
        queueTotal_ = 0;
        queueDone_ = 0;
        resizeActive_ = false;
        error("Could not read image dimensions.");
        imLoaded_ = false;
        return;
    }
    origX_ = clampDim(w);
    origY_ = clampDim(h);
    imLoaded_ = true;
    if (!pendingFiles_.empty()) previewSource_ = pendingFiles_[0];
    if (origInitPending_) {
        targetX_ = origX_;
        targetY_ = origY_;
        origInitPending_ = false;
    } else if (lockAspect_) {
        targetY_ = clampDim(std::max(1LL, jsRound(targetX_ / pvRatio())));
    }
    tmpX_ = targetX_;
    tmpY_ = targetY_;
    xText_ = std::to_string(targetX_);
    yText_ = std::to_string(targetY_);
    if (resizeActive_) {
        probePath_ = probeIn_;
        resizeNext();
    }
}

void ImageConverterService::resizeNext() {
    if (!probePath_.empty()) {
        const std::string src = probePath_;
        probePath_.clear();
        resizerIn_ = src;
        resizerOut_ = stripExtension(src) + "_resized." + lastDotSuffix(src);
        spawn(Job::Resize, {"bash", "-c", "ffmpeg -y -i \"$0\" -vf \"scale=$1:$2\" \"$3\"", resizerIn_,
                            std::to_string(targetX_), std::to_string(targetY_), resizerOut_});
        return;
    }
    if (!fileQueue_.empty()) {
        const std::string next = fileQueue_.front();
        fileQueue_.erase(fileQueue_.begin());
        probeFile(next);
    }
}

void ImageConverterService::startResize() {
    if (pendingFiles_.empty() || targetX_ < 1 || targetY_ < 1) return;
    // The QML restarts a running batch here (its Processes ignore the second
    // start and the queue is rebuilt under them); a running batch is kept.
    if (resizeActive_ || busy()) return;
    // As in startUpscale: a cancelled resize still exiting would count for this batch.
    if (jobRunning(Job::Resize)) return;
    resizeActive_ = true;
    cancelled_ = false;
    fileQueue_.assign(pendingFiles_.begin() + 1, pendingFiles_.end());
    queueTotal_ = static_cast<int>(pendingFiles_.size());
    queueDone_ = 0;
    origInitPending_ = false;
    probePath_.clear();
    setStatus(Status::Converting);
    message_ = queueTotal_ > 1 ? "Resizing 0 / " + std::to_string(queueTotal_) + "..." : "Resizing...";
    probeFile(pendingFiles_[0]);
    changed();
}

void ImageConverterService::cancelResize() {
    if (resizeActive_) {
        cancelled_ = true;
        // kill -TERM -- -PGID
        if (process(Job::Resize).running()) process(Job::Resize).terminate();
    }
    resizeActive_ = false;
    fileQueue_.clear();
    queueTotal_ = 0;
    queueDone_ = 0;
    pendingFiles_.clear();
    probePath_.clear();
    imLoaded_ = false;
    previewSource_.clear();
    origInitPending_ = true;
    targetX_ = 0;
    targetY_ = 0;
    tmpX_ = 1;
    tmpY_ = 1;
    lockAspect_ = false;
    setStatus(Status::Idle);
    message_.clear();
    changed();
}

void ImageConverterService::resizerExited(int exitCode) {
    if (cancelled_) {
        cancelled_ = false;
        resizeActive_ = false;
        setStatus(Status::Done);
        message_ = "Cancelled";
        fileQueue_.clear();
        queueTotal_ = 0;
        queueDone_ = 0;
        startReset();
        return;
    }
    ++queueDone_;
    if (exitCode != 0) {
        resizeActive_ = false;
        error("Resize failed: " + baseName(resizerIn_));
        fileQueue_.clear();
        queueTotal_ = 0;
        queueDone_ = 0;
        return;
    }
    if (!fileQueue_.empty()) {
        message_ = "Resizing " + std::to_string(queueDone_) + " / " + std::to_string(queueTotal_) + "...";
        resizeNext();
    } else {
        resizeActive_ = false;
        setStatus(Status::Done);
        message_ = queueTotal_ == 1 ? "Saved: " + baseName(resizerOut_)
                                    : std::to_string(queueTotal_) + " images resized";
        queueTotal_ = 0;
        queueDone_ = 0;
        startReset();
    }
}

// ------------------------------------------------------------------ upscale

void ImageConverterService::upscaleStartFile(const std::string& path) {
    upscalerIn_ = path;
    upscalerOut_ = stripExtension(path) + "_upscaled_x" + std::to_string(upscaleScale_) + "." + upscaleFormat_;
    std::vector<std::string> argv = {upscaleBinary_,
                                     "-i", upscalerIn_, "-o", upscalerOut_,
                                     "-m", upscaleModels_, "-n", upscaleModel_,
                                     "-s", std::to_string(upscaleScale_), "-f", upscaleFormat_,
                                     "-t", "0", "-j", "1:2:2"};
    if (upscaleTta_) argv.push_back("-x");
    spawn(Job::Upscale, argv);
}

void ImageConverterService::startUpscale() {
    if (pendingFiles_.empty() || upscaleActive_) return;
    // A cancelled run that has not exited yet would take the new batch's
    // exit as its own; wait for it.
    if (jobRunning(Job::Upscale)) return;
    upscaleQueue_.assign(pendingFiles_.begin() + 1, pendingFiles_.end());
    upscaleTotal_ = static_cast<int>(pendingFiles_.size());
    upscaleDone_ = 0;
    upscaleActive_ = true;
    upscaleCancelled_ = false;
    setStatus(Status::Converting);
    message_ = upscaleTotal_ > 1 ? "Upscaling 0 / " + std::to_string(upscaleTotal_) + "..." : "Upscaling...";
    upscaleStartFile(pendingFiles_[0]);
    changed();
}

void ImageConverterService::upscaleNext() {
    if (upscaleQueue_.empty()) return;
    const std::string next = upscaleQueue_.front();
    upscaleQueue_.erase(upscaleQueue_.begin());
    upscaleStartFile(next);
}

void ImageConverterService::cancelUpscale() {
    if (!upscaleActive_) return;
    upscaleCancelled_ = true;
    if (process(Job::Upscale).running()) process(Job::Upscale).terminate();
    upscaleQueue_.clear();
    upscaleTotal_ = 0;
    upscaleDone_ = 0;
    upscaleActive_ = false;
    changed();
}

void ImageConverterService::upscalerExited(int exitCode) {
    if (upscaleCancelled_) {
        upscaleCancelled_ = false;
        upscaleActive_ = false;
        setStatus(Status::Done);
        message_ = "Cancelled";
        upscaleQueue_.clear();
        upscaleTotal_ = 0;
        upscaleDone_ = 0;
        startReset();
        return;
    }
    ++upscaleDone_;
    if (exitCode != 0) {
        upscaleActive_ = false;
        error("Upscale failed: " + baseName(upscalerIn_));
        upscaleQueue_.clear();
        upscaleTotal_ = 0;
        upscaleDone_ = 0;
        return;
    }
    if (!upscaleQueue_.empty()) {
        message_ = "Upscaling " + std::to_string(upscaleDone_) + " / " + std::to_string(upscaleTotal_) + "...";
        upscaleNext();
    } else {
        upscaleActive_ = false;
        setStatus(Status::Done);
        message_ = upscaleTotal_ == 1 ? "Saved: " + baseName(upscalerOut_)
                                      : std::to_string(upscaleTotal_) + " images upscaled";
        upscaleTotal_ = 0;
        upscaleDone_ = 0;
        startReset();
    }
}

// ------------------------------------------------------------------ dialog / loop

void ImageConverterService::openFileDialog() {
    dialog_.open(kNameFilter);
    changed();
}

void ImageConverterService::finishDialog(const std::string& output, int exitCode) {
    const std::vector<std::string> paths = FileDialogProcess::accepted(output, exitCode);
    if (!paths.empty()) enqueuePaths(paths);
    changed();
}

void ImageConverterService::appendPollFds(std::vector<pollfd>& fds) const {
    for (const ChildProcess& p : processes_) p.appendPollFds(fds);
    dialog_.appendPollFds(fds);
}

void ImageConverterService::dispatch(const std::vector<pollfd>& fds, size_t index) {
    for (int i = 0; i < kJobs; ++i) {
        ChildProcess& p = processes_[i];
        if (p.dispatch(fds, index)) {
            const int code = p.exitCode();
            onExited(static_cast<Job>(i), code, p.takeOutput());
        }
    }
    if (const auto paths = dialog_.dispatch(fds, index)) {
        if (!paths->empty()) enqueuePaths(*paths);
        changed();
    }
}

int ImageConverterService::timeoutMs(Clock::time_point now) const {
    if (!resetPending_) return -1;
    if (now >= resetAt_) return 0;
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(resetAt_ - now).count()) + 1;
}

void ImageConverterService::tick(Clock::time_point now) {
    if (!resetPending_ || now < resetAt_) return;
    resetPending_ = false;
    // resetTimer: dropStatus = "idle" (kept on the indicator while a job runs).
    setStatus(busy() ? Status::Converting : Status::Idle);
    changed();
}

}  // namespace codenamemeep
