#include "ui/types.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace codenamemeep {

namespace {

bool allDigits(const std::string& text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

}  // namespace

bool Rect::contains(double px, double py) const {
    return w > 0 && h > 0 && px >= x && px < x + w && py >= y && py < y + h;
}

TextStyle styledText(const Theme& theme, const std::string& text, double pixelSize) {
    if (allDigits(text)) return {theme.fontFamily.numbers, pixelSize, ""};
    return {theme.fontFamily.main, pixelSize, theme.variableAxes.main};
}

TextStyle materialSymbol(const Theme& theme, double iconSize, double fill, int weightOverride) {
    const double truncatedFill = std::round(fill * 10) / 10;
    const int weight = weightOverride > 0 ? weightOverride
                                          : static_cast<int>(std::lround(400 + (600 - 400) * truncatedFill));
    std::ostringstream variations;
    variations << "FILL=" << truncatedFill << ",opsz=" << iconSize << ",wght=" << weight;
    return {theme.fontFamily.iconMaterial, iconSize, variations.str()};
}

}  // namespace codenamemeep
