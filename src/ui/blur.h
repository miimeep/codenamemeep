// QtQuick's MultiEffect blur (its BlurHelper), on the CPU. For small or rarely
// drawn pictures.
#pragma once

#include <vector>

namespace codenamemeep {

// MultiEffect { blurEnabled: true; blur; blurMax } on `pixels` (width x height,
// `channels` floats each, transparent around it), sampled at outW x outH points
// of the same area, made wider by `extraX` pixels on the left and right.
std::vector<float> multiEffectBlur(const std::vector<float>& pixels, int width, int height, int channels, int outW,
                                   int outH, double blur = 1, int blurMax = 100, int extraX = 0);

}  // namespace codenamemeep
