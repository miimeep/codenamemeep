#include "ui/blur.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace codenamemeep {

namespace {

struct Plane {
    int w = 0;
    int h = 0;
    int channels = 0;
    std::vector<float> data;

    // Linear filtering, transparent outside; u and v in 0..1.
    void add(double u, double v, float weight, float* out) const {
        const double x = u * w - 0.5;
        const double y = v * h - 0.5;
        const int x0 = static_cast<int>(std::floor(x));
        const int y0 = static_cast<int>(std::floor(y));
        const auto fx = static_cast<float>(x - x0);
        const auto fy = static_cast<float>(y - y0);
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                const int px = x0 + i;
                const int py = y0 + j;
                if (px < 0 || py < 0 || px >= w || py >= h) continue;
                const float f = weight * (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
                const float* p = &data[static_cast<size_t>((py * w + px) * channels)];
                for (int c = 0; c < channels; ++c) out[c] += f * p[c];
            }
        }
    }
};

}  // namespace

std::vector<float> multiEffectBlur(const std::vector<float>& pixels, int width, int height, int channels, int outW,
                                   int outH, double blur, int blurMax, int extraX) {
    // The item grows by blurMax on every side; each step halves
    // the size, reading four points around each pixel (bluritems.frag).
    const int fullW = width + blurMax * 2;
    const int fullH = height + blurMax * 2;
    Plane source{fullW, fullH, channels, std::vector<float>(static_cast<size_t>(fullW * fullH * channels))};
    for (int y = 0; y < height; ++y) {
        std::copy_n(&pixels[static_cast<size_t>(y * width * channels)], width * channels,
                    &source.data[static_cast<size_t>(((y + blurMax) * fullW + blurMax) * channels)]);
    }
    // getBlurWeights: how much of the source and of each level.
    const double lod = std::sqrt(std::max(blur, 0.0) * blurMax / 64) * 1.2 - 0.2;
    std::array<float, 6> weights{};
    float sum = 0;
    for (size_t i = 0; i < weights.size(); ++i) {
        weights[i] = static_cast<float>(std::clamp(1 - std::abs(lod - (0.1 + 0.2 * static_cast<double>(i))) * 2, 0.0, 1.0));
        sum += weights[i];
    }
    if (sum <= 0) weights.back() = sum = 1;
    for (float& weight : weights) weight /= sum;
    // The shader variant for a small blurMax leaves the last levels out, and their share.
    const int steps = blurMax > 32 ? 5 : blurMax > 16 ? 4 : blurMax > 8 ? 3 : blurMax > 2 ? 2 : 1;

    std::vector<Plane> levels;
    double w = std::ceil(fullW / 16.0) * 8;
    double h = std::ceil(fullH / 16.0) * 8;
    for (int i = 0; i < steps; ++i, w /= 2, h /= 2) {
        const Plane& from = i ? levels.back() : source;
        Plane to{static_cast<int>(std::ceil(w)), static_cast<int>(std::ceil(h)), channels, {}};
        to.data.resize(static_cast<size_t>(to.w * to.h * channels));
        const double ox = 1 / w;
        const double oy = 1 / h;
        constexpr double dither = 0.33;
        for (int y = 0; y < to.h; ++y) {
            for (int x = 0; x < to.w; ++x) {
                const double u = (x + 0.5) / to.w;
                const double v = (y + 0.5) / to.h;
                float* out = &to.data[static_cast<size_t>((y * to.w + x) * channels)];
                from.add(u + ox, v + oy * dither, 0.25F, out);
                from.add(u + ox * dither, v - oy, 0.25F, out);
                from.add(u - ox * dither, v + oy, 0.25F, out);
                from.add(u - ox, v - oy * dither, 0.25F, out);
            }
        }
        levels.push_back(std::move(to));
        if (i == 0 && weights[0] == 0) source.data = {};
    }
    std::vector<float> result(static_cast<size_t>(outW * outH * channels));
    for (int y = 0; y < outH; ++y) {
        for (int x = 0; x < outW; ++x) {
            const double u = (blurMax - extraX + (x + 0.5) * (width + extraX * 2) / outW) / fullW;
            const double v = (blurMax + (y + 0.5) * height / outH) / fullH;
            float* out = &result[static_cast<size_t>((y * outW + x) * channels)];
            if (weights[0] > 0) source.add(u, v, weights[0], out);
            for (size_t i = 0; i < levels.size(); ++i) {
                if (weights[i + 1] > 0) levels[i].add(u, v, weights[i + 1], out);
            }
        }
    }
    return result;
}

}  // namespace codenamemeep
