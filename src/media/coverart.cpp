#include "media/coverart.h"
#include "ui/blur.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "ui/cover.h"

namespace codenamemeep {
namespace {

constexpr double kCardRadius = 19;

// The helper's result: thumb, glow, scrim, average (r, g, b, valid).
size_t resultSize(int thumb) {
    return static_cast<size_t>(thumb) * static_cast<size_t>(thumb) * 4
         + static_cast<size_t>(kGlowWidth * kGlowHeight) * 5 + 4;
}

uint8_t toByte(double v) {
    return static_cast<uint8_t>(std::clamp(v + 0.5, 0.0, 255.0));
}

// Coverage of a pixel by the card's rounded rectangle.
double cardCoverage(int x, int y) {
    const double cx = std::clamp(x + 0.5, kCardRadius, kCardWidth - kCardRadius);
    const double cy = std::clamp(y + 0.5, kCardRadius, kCardHeight - kCardRadius);
    return std::clamp(kCardRadius + 0.5 - std::hypot(x + 0.5 - cx, y + 0.5 - cy), 0.0, 1.0);
}

}  // namespace

bool CoverArtDecoder::start(const std::string& path, int thumbSize) {
    if (child_.running() || thumbSize <= 0) return false;
    closeMemory();
    result_.reset();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    memory_ = memfd_create("codenamemeep-cover", MFD_CLOEXEC);
    if (memory_ < 0) return false;
    if (ftruncate(memory_, static_cast<off_t>(resultSize(thumbSize))) != 0) {
        closeMemory();
        return false;
    }
    thumbSize_ = thumbSize;
    const std::string memory = "/proc/" + std::to_string(getpid()) + "/fd/" + std::to_string(memory_);
    return child_.start({"/proc/self/exe", kDecodeCoverArg, memory, std::to_string(thumbSize), path});
}

bool CoverArtDecoder::dispatch(const std::vector<pollfd>& fds, size_t& index) {
    if (!child_.dispatch(fds, index)) return false;
    if (child_.exitCode() == 0) {
        std::vector<uint8_t> data(resultSize(thumbSize_));
        if (pread(memory_, data.data(), data.size(), 0) == static_cast<ssize_t>(data.size())) {
            CoverArt art;
            art.thumbSize = thumbSize_;
            auto from = data.begin();
            const auto take = [&from](size_t n) {
                std::vector<uint8_t> part(from, from + static_cast<ptrdiff_t>(n));
                from += static_cast<ptrdiff_t>(n);
                return part;
            };
            art.thumb = take(static_cast<size_t>(thumbSize_) * static_cast<size_t>(thumbSize_) * 4);
            art.glow = take(static_cast<size_t>(kGlowWidth * kGlowHeight) * 4);
            art.scrim = take(static_cast<size_t>(kGlowWidth * kGlowHeight));
            if (from[3]) art.average = Color{from[0] / 255.0, from[1] / 255.0, from[2] / 255.0, 1};
            result_ = std::move(art);
        }
    }
    closeMemory();
    return true;
}

void CoverArtDecoder::closeMemory() {
    if (memory_ >= 0) close(memory_);
    memory_ = -1;
}

int decodeCoverMain(int argc, char** argv) {
    if (argc != 5) return 2;
    const int thumb = std::atoi(argv[3]);
    if (thumb <= 0 || thumb > 4096) return 2;
    const std::string path = argv[4];
    std::vector<uint8_t> out(resultSize(thumb));
    CoverResult info;
    if (!decodeImageCover(path, out.data(), thumb * 4, thumb, thumb, 1, info)) return 1;
    uint8_t* glow = out.data() + static_cast<ptrdiff_t>(thumb) * thumb * 4;
    uint8_t* scrim = glow + kGlowWidth * kGlowHeight * 4;
    uint8_t* average = scrim + kGlowWidth * kGlowHeight;

    {
        // Image.PreserveAspectCrop over the card, under the scrim.
        std::vector<uint8_t> card(static_cast<size_t>(kCardWidth * kCardHeight) * 4);
        CoverResult ignored;
        if (!decodeImageCover(path, card.data(), kCardWidth * 4, kCardWidth, kCardHeight, 1, ignored)) return 1;
        std::vector<float> planes(static_cast<size_t>(kCardWidth * kCardHeight) * 5);
        for (int y = 0; y < kCardHeight; ++y) {
            for (int x = 0; x < kCardWidth; ++x) {
                const auto i = static_cast<size_t>(y * kCardWidth + x);
                const double over = kScrimAlpha * cardCoverage(x, y);
                for (size_t c = 0; c < 4; ++c) planes[i * 5 + c] = static_cast<float>(card[i * 4 + c] * (1 - over));
                planes[i * 5 + 4] = static_cast<float>(255 * over);
            }
        }
        const std::vector<float> blurred =
            multiEffectBlur(planes, kCardWidth, kCardHeight, 5, kGlowWidth, kGlowHeight);
        for (size_t i = 0; i < static_cast<size_t>(kGlowWidth * kGlowHeight); ++i) {
            for (size_t c = 0; c < 4; ++c) glow[i * 4 + c] = toByte(blurred[i * 5 + c]);
            scrim[i] = toByte(blurred[i * 5 + 4]);
        }
    }

    // The average of the whole picture; a square one is all in the thumbnail.
    std::vector<uint8_t> whole;
    const uint8_t* pixels = out.data();
    size_t count = static_cast<size_t>(thumb) * static_cast<size_t>(thumb);
    if (info.imageW > 0 && info.imageH > 0 && info.imageW != info.imageH) {
        constexpr int kSize = 64;
        whole.resize(kSize * kSize * 4);
        const double zoom = static_cast<double>(std::min(info.imageW, info.imageH)) / std::max(info.imageW, info.imageH);
        CoverResult ignored;
        if (!decodeImageCover(path, whole.data(), kSize * 4, kSize, kSize, zoom, ignored)) return 1;
        pixels = whole.data();
        count = kSize * kSize;
    }
    double sum[4] = {};
    for (size_t i = 0; i < count; ++i) {
        for (size_t c = 0; c < 4; ++c) sum[c] += pixels[i * 4 + c];
    }
    if (sum[3] > 0) {
        for (size_t c = 0; c < 3; ++c) average[c] = toByte(sum[2 - c] / sum[3] * 255);
        average[3] = 1;
    }

    const int fd = open(argv[2], O_WRONLY | O_CLOEXEC);
    if (fd < 0) return 1;
    const bool ok = pwrite(fd, out.data(), out.size(), 0) == static_cast<ssize_t>(out.size());
    close(fd);
    return ok ? 0 : 1;
}

std::string localPathFromUrl(const std::string& url) {
    if (!url.starts_with("file://")) return {};
    const size_t start = url.find('/', 7);  // past an optional host
    if (start == std::string::npos) return {};
    std::string path;
    for (size_t i = start; i < url.size(); ++i) {
        if (url[i] == '%' && i + 2 < url.size() && std::isxdigit(static_cast<unsigned char>(url[i + 1]))
            && std::isxdigit(static_cast<unsigned char>(url[i + 2]))) {
            const char c = static_cast<char>(std::strtol(url.substr(i + 1, 2).c_str(), nullptr, 16));
            if (c == '\0') return {};
            path += c;
            i += 2;
        } else {
            path += url[i];
        }
    }
    return path;
}

}  // namespace codenamemeep
