// FloatingImage.qml: an image (remote, downloaded once into
// Directories.tempImages by ImageDownloaderProcess's short-lived
// curl/file job, or a local file) shown in a resizable overlay widget, with
// a transparency slider, wheel zoom and AnimatedImage playback.
//
// Memory: a GIF is played by GifStream (one source-size canvas, frames
// decoded from the file as they are shown); other formats are decoded once
// at the size they are shown at. Everything is freed with the widget.
#pragma once

#include <cairo.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "bar/process.h"
#include "overlay/overlay.h"
#include "ui/gif.h"

namespace codenamemeep {

// StringUtils.shellSingleQuoteEscape
std::string shellSingleQuoteEscape(const std::string& text);
// ImageDownloaderProcess.command
std::vector<std::string> imageDownloaderArgv(const std::string& filePath, const std::string& sourceUrl,
                                             const std::string& userAgent);
// The /(\d+)\s*x\s*(\d+)/ match in `file`'s output.
std::optional<std::pair<int, int>> parseImageDimensions(const std::string& output);
// reloadImage()'s local path: trimmed, "~/" expanded, "file://" removed.
std::string floatingImageLocalPath(const std::string& raw, const std::string& home);
// Qt.md5
std::string md5Hex(const std::string& text);

class FloatingImageWidget : public OverlayWidget {
public:
    FloatingImageWidget(OverlayEnv& env, OverlayHost& host);
    ~FloatingImageWidget() override;

    Traits traits() const override;
    double minimumWidth() const override { return 48; }
    double minimumHeight() const override { return 48; }
    double contentOpacity() const override;
    void setContentOpacity(double value) override;

    void drawContent(cairo_t* cr, const OverlayFrame& frame, bool overlayOpen) override;
    bool contentWheel(double x, double y, double dy, bool isWheel) override;
    void configChanged() override;
    int timeoutMs(Clock::time_point now) const override;
    bool tick(Clock::time_point now) override;
    void appendPollFds(std::vector<pollfd>& fds) const override;
    bool dispatch(const std::vector<pollfd>& fds, size_t& index) override;

    // State for IPC/tests.
    const std::string& filePath() const { return filePath_; }
    const std::vector<std::string>& downloaderArgv() const { return argv_; }
    bool downloading() const { return downloader_ && downloader_->running(); }
    int imageWidth() const { return imageWidth_; }
    int imageHeight() const { return imageHeight_; }
    bool hasImage() const { return gif_ || still_; }
    bool animated() const { return gif_ && gif_->animated(); }
    // ImageDownloaderProcess's onStreamFinished with `output`.
    void finishDownload(const std::string& output);

private:
    void reload();
    void initSizeIfUnset();
    void loadImage(const std::string& path);
    void freeImage();

    std::string imageSource_;
    std::string localImagePath_;
    bool useLocalFile_ = false;
    double scaleFactor_ = 0.5;

    std::unique_ptr<ChildProcess> downloader_;  // exists while the job runs
    std::string output_;
    std::vector<std::string> argv_;
    std::string filePath_;
    int imageWidth_ = 0;
    int imageHeight_ = 0;

    std::unique_ptr<GifStream> gif_;
    Clock::time_point nextFrame_{};
    cairo_surface_t* still_ = nullptr;  // decoded at the shown size
    std::string stillPath_;
    int stillTargetW_ = 0;
    int stillTargetH_ = 0;
    int deviceScale_ = 1;
};

}  // namespace codenamemeep
