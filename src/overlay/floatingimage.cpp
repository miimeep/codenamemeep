#include "overlay/floatingimage.h"

#include <glib.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <regex>

#include "ui/image.h"

namespace codenamemeep {

std::string shellSingleQuoteEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out;
}

std::vector<std::string> imageDownloaderArgv(const std::string& filePath, const std::string& sourceUrl,
                                             const std::string& userAgent) {
    const std::string file = shellSingleQuoteEscape(filePath);
    const std::string url = shellSingleQuoteEscape(sourceUrl);
    std::string ua;
    if (!userAgent.empty()) ua = " -H 'User-Agent: " + shellSingleQuoteEscape(userAgent) + "'";
    return {"bash", "-c",
            "mkdir -p $(dirname '" + file + "'); [ -f '" + file + "' ] || curl -sSL --proto '=http,https' --proto-redir '=http,https' '" + url + "'" + ua + " -o '" +
                file + "' && file '" + file + "'"};
}

std::optional<std::pair<int, int>> parseImageDimensions(const std::string& output) {
    static const std::regex pattern(R"((\d+)\s*x\s*(\d+))");
    std::smatch match;
    if (!std::regex_search(output, match, pattern)) return std::nullopt;
    // Number(): digits only, so this cannot fail; huge values saturate.
    const auto toInt = [](const std::string& s) {
        const double v = std::strtod(s.c_str(), nullptr);
        return static_cast<int>(std::min(v, 2147483647.0));
    };
    return std::make_pair(toInt(match[1].str()), toInt(match[2].str()));
}

std::string floatingImageLocalPath(const std::string& raw, const std::string& home) {
    // String.trim(): JS whitespace (ASCII subset is what matters here).
    const auto isSpace = [](unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    size_t begin = 0;
    size_t end = raw.size();
    while (begin < end && isSpace(static_cast<unsigned char>(raw[begin]))) ++begin;
    while (end > begin && isSpace(static_cast<unsigned char>(raw[end - 1]))) --end;
    std::string path = raw.substr(begin, end - begin);
    if (path.rfind("~/", 0) == 0) path = home + path.substr(1);
    if (path.rfind("file://", 0) == 0) path = path.substr(7);
    return path;
}

std::string md5Hex(const std::string& text) {
    gchar* hex = g_compute_checksum_for_string(G_CHECKSUM_MD5, text.data(), static_cast<gssize>(text.size()));
    std::string out = hex ? hex : "";
    g_free(hex);
    return out;
}

namespace {

bool isGifFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    char magic[6] = {};
    if (!in.read(magic, sizeof magic)) return false;
    return std::string(magic, 6) == "GIF87a" || std::string(magic, 6) == "GIF89a";
}

}  // namespace

FloatingImageWidget::FloatingImageWidget(OverlayEnv& env, OverlayHost& host)
    : OverlayWidget(env, host, "floatingImage") {
    imageSource_ = env_.config.getString("overlay.floatingImage.imageSource");
    localImagePath_ = env_.config.getString("overlay.floatingImage.localImagePath");
    useLocalFile_ = env_.config.getBool("overlay.floatingImage.useLocalFile", false);
    scaleFactor_ = env_.config.getDouble("overlay.floatingImage.scale", 0.5);
    reload();
}

FloatingImageWidget::~FloatingImageWidget() {
    freeImage();
}

OverlayWidget::Traits FloatingImageWidget::traits() const {
    Traits t;
    t.showClickabilityButton = false;
    t.showTransparencySlider = true;
    t.resizable = true;
    t.fixedOpacity = true;  // opacity: 1
    return t;
}

double FloatingImageWidget::contentOpacity() const {
    // contentOpacity: Persistent.states.overlay.floatingImage.opacity
    return persistentNumber("opacity", 1);
}

void FloatingImageWidget::setContentOpacity(double value) {
    setPersistent("opacity", value);
}

void FloatingImageWidget::freeImage() {
    gif_.reset();
    if (still_) cairo_surface_destroy(still_);
    still_ = nullptr;
    stillPath_.clear();
    stillTargetW_ = stillTargetH_ = 0;
}

void FloatingImageWidget::reload() {
    // imageDownloader.running = false; animatedImage.source = ""
    downloader_.reset();  // terminates a running job's process group
    bumpFdGeneration();
    output_.clear();
    freeImage();
    std::string sourceUrl;
    if (useLocalFile_) {
        filePath_ = floatingImageLocalPath(localImagePath_, env_.home.string());
        sourceUrl = filePath_;
    } else {
        filePath_ = (env_.tempImages / md5Hex(imageSource_)).string();
        sourceUrl = imageSource_;
    }
    argv_ = imageDownloaderArgv(filePath_, sourceUrl, env_.config.getString("networking.userAgent"));
    if (env_.testSpawn) {
        env_.testSpawn(argv_);
        return;
    }
    downloader_ = std::make_unique<ChildProcess>();
    downloader_->onOutput = [this](std::string_view chunk) {
        // StdioCollector: the output is small (`file`'s one line).
        if (output_.size() < 64 * 1024) output_.append(chunk.substr(0, 64 * 1024 - output_.size()));
    };
    if (!downloader_->start(argv_, true)) downloader_.reset();
}

void FloatingImageWidget::initSizeIfUnset() {
    if (imageWidth_ <= 0 || imageHeight_ <= 0) return;
    if (persistentNumber("width") <= 0 || persistentNumber("height") <= 0) {
        setPersistent("width", std::max(1.0, std::floor(imageWidth_ * scaleFactor_ + 0.5)));
        setPersistent("height", std::max(1.0, std::floor(imageHeight_ * scaleFactor_ + 0.5)));
    }
}

void FloatingImageWidget::finishDownload(const std::string& output) {
    // onStreamFinished: output.trim().match(/(\d+)\s*x\s*(\d+)/)
    const auto size = parseImageDimensions(output);
    if (!size) return;
    imageWidth_ = size->first;
    imageHeight_ = size->second;
    initSizeIfUnset();
    loadImage(filePath_);
    requestRedraw();
}

void FloatingImageWidget::loadImage(const std::string& path) {
    freeImage();
    if (isGifFile(path)) {
        auto gif = std::make_unique<GifStream>();
        if (gif->open(path)) {
            gif_ = std::move(gif);
            nextFrame_ = Clock::now() + std::chrono::milliseconds(gif_->delayMs());
            return;
        }
    }
    // Decoded lazily in drawContent at the size it is shown at.
    stillPath_ = path;
}

void FloatingImageWidget::drawContent(cairo_t* cr, const OverlayFrame& frame, bool) {
    const Theme& theme = env_.theme;
    const Rect c = frame.content;
    const double radius = theme.rounding.windowRounding - kOverlayPadding;  // contentRadius
    // OverlayBackground: transparent while actuallyPinned; OpacityMask clip.
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, c, radius);
    cairo_clip(cr);
    if (!pinned()) fillRounded(cr, c, radius, theme.m3("m3surfaceContainer"));

    // AnimatedImage { anchors.margins: 2; sourceSize: size * dpr }: the
    // frames are scaled to sourceSize, which fills the item.
    const Rect img{c.x + 2, c.y + 2, std::max(0.0, c.w - 4), std::max(0.0, c.h - 4)};
    double dx = 1;
    double dy = 0;
    cairo_user_to_device_distance(cr, &dx, &dy);
    deviceScale_ = std::max(1, static_cast<int>(std::lround(dx)));
    cairo_surface_t* source = nullptr;
    if (gif_) {
        source = gif_->canvas();
    } else if (!stillPath_.empty() && img.w >= 1 && img.h >= 1) {
        const int tw = static_cast<int>(std::ceil(img.w * deviceScale_));
        const int th = static_cast<int>(std::ceil(img.h * deviceScale_));
        if (!still_ || tw != stillTargetW_ || th != stillTargetH_) {
            if (still_) cairo_surface_destroy(still_);
            still_ = decodeImageFile(stillPath_, tw, th);
            stillTargetW_ = tw;
            stillTargetH_ = th;
        }
        source = still_;
    }
    if (source && img.w >= 1 && img.h >= 1) {
        const double sw = cairo_image_surface_get_width(source);
        const double sh = cairo_image_surface_get_height(source);
        if (sw > 0 && sh > 0) {
            cairo_save(cr);
            cairo_translate(cr, img.x, img.y);
            cairo_scale(cr, img.w / sw, img.h / sh);
            cairo_set_source_surface(cr, source, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
            cairo_rectangle(cr, 0, 0, sw, sh);
            cairo_fill(cr);
            cairo_restore(cr);
        }
    }
    cairo_restore(cr);
}

bool FloatingImageWidget::contentWheel(double, double, double dy, bool) {
    if (dy == 0) return false;
    // WheelHandler: angleDelta.y < 0 (scrolling down) shrinks by 1.1.
    const double factor = dy > 0 ? 1 / 1.1 : 1.1;
    const double maxWidth = screenWidth * 0.95;
    const double maxHeight = screenHeight * 0.95;
    const double w = std::min(maxWidth, std::max(minimumWidth(), std::floor(frame.widget.w * factor + 0.5)));
    const double h = std::min(maxHeight, std::max(minimumHeight(), std::floor(frame.widget.h * factor + 0.5)));
    setPersistent("width", w);
    setPersistent("height", h);
    requestRedraw();
    return true;
}

void FloatingImageWidget::configChanged() {
    const std::string source = env_.config.getString("overlay.floatingImage.imageSource");
    const std::string local = env_.config.getString("overlay.floatingImage.localImagePath");
    const bool useLocal = env_.config.getBool("overlay.floatingImage.useLocalFile", false);
    const double scale = env_.config.getDouble("overlay.floatingImage.scale", 0.5);
    const bool reloadNeeded = source != imageSource_ || local != localImagePath_ || useLocal != useLocalFile_;
    imageSource_ = source;
    localImagePath_ = local;
    useLocalFile_ = useLocal;
    if (reloadNeeded) reload();
    if (scale != scaleFactor_) {
        scaleFactor_ = scale;
        initSizeIfUnset();
    }
}

int FloatingImageWidget::timeoutMs(Clock::time_point now) const {
    if (!gif_ || !gif_->animated()) return -1;
    if (now >= nextFrame_) return 0;
    return static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(nextFrame_ - now).count());
}

bool FloatingImageWidget::tick(Clock::time_point now) {
    if (!gif_ || !gif_->animated() || now < nextFrame_) return false;
    if (!gif_->advance()) {
        gif_.reset();
        return true;
    }
    // Keep the cadence; after a stall, restart it from now.
    nextFrame_ += std::chrono::milliseconds(gif_->delayMs());
    if (nextFrame_ < now) nextFrame_ = now + std::chrono::milliseconds(gif_->delayMs());
    return true;
}

void FloatingImageWidget::appendPollFds(std::vector<pollfd>& fds) const {
    if (downloader_) downloader_->appendPollFds(fds);
}

bool FloatingImageWidget::dispatch(const std::vector<pollfd>& fds, size_t& index) {
    if (!downloader_ || !downloader_->dispatch(fds, index)) return false;
    downloader_.reset();
    bumpFdGeneration();
    const std::string output = std::move(output_);
    output_.clear();
    finishDownload(output);
    return true;
}

}  // namespace codenamemeep
