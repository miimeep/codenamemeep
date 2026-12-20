// Theme mirror of modules/common/Appearance.qml and
// services/MaterialThemeLoader.qml. No styling is taken from end4pC.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "foundation/color.h"
#include "foundation/store.h"

namespace codenamemeep {

struct MaterialColors {
    std::map<std::string, Color, std::less<>> roles;
    bool darkmode = true;
    bool transparent = false;

    Color get(std::string_view name) const;
    void set(std::string_view name, const Color& value);
};

struct AnimationSpec {
    int duration = 0;
    double velocity = 0;
    std::vector<double> bezier;
};

class Theme {
public:
    using ColorMap = std::map<std::string, Color, std::less<>>;

    MaterialColors m3colors;  // exact m3* property names
    ColorMap colors;          // exact col* property names

    struct Rounding {
        int unsharpen = 2;
        int unsharpenmore = 6;
        int verysmall = 8;
        int small = 12;
        int normal = 17;
        int large = 23;
        int verylarge = 30;
        int full = 9999;
        int screenRounding = 23;
        int windowRounding = 18;
    } rounding;

    struct FontFamilies {
        std::string main = "Google Sans Flex";
        std::string numbers = "Google Sans Flex";
        std::string title = "Google Sans Flex";
        std::string iconMaterial = "Material Symbols Rounded";
        std::string iconNerd = "JetBrains Mono NF";
        std::string monospace = "JetBrains Mono NF";
        std::string reading = "Readex Pro";
        std::string expressive = "Space Grotesk";
    } fontFamily;

    // Appearance.font.variableAxes, as fontconfig/Pango variation strings.
    struct VariableAxes {
        std::string main = "wght=450,wdth=100";
        std::string numbers = "wght=450";
        std::string title = "wght=550";
    } variableAxes;

    struct PixelSizes {
        int smallest = 10;
        int smaller = 12;
        int smallie = 13;
        int small = 15;
        int normal = 16;
        int large = 17;
        int larger = 19;
        int huge = 22;
        int hugeass = 23;
        int title = 22;
    } pixelSize;

    struct Sizes {
        double baseBarHeight = 40;
        double barHeight = 40;
        double barCenterSideModuleWidth = 360;
        double barCenterSideModuleWidthShortened = 280;
        double barCenterSideModuleWidthHellaShortened = 190;
        double barShortenScreenWidthThreshold = 1200;
        double barHellaShortenScreenWidthThreshold = 1000;
        double elevationMargin = 10;
        double fabShadowRadius = 5;
        double fabHoveredShadowRadius = 7;
        double hyprlandGapsOut = 5;
        double mediaControlsWidth = 440;
        double mediaControlsHeight = 160;
        double notificationPopupWidth = 410;
        double osdWidth = 180;
        double searchWidthCollapsed = 210;
        double searchWidth = 360;
        double sidebarWidth = 460;
        double sidebarWidthExtended = 750;
        double baseVerticalBarWidth = 46;
        double verticalBarWidth = 46;
        double wallpaperSelectorWidth = 1200;
        double wallpaperSelectorHeight = 690;
        double wallpaperSelectorItemMargins = 8;
        double wallpaperSelectorItemPadding = 6;
    } sizes;

    struct Curves {
        std::vector<double> expressiveFastSpatial = {0.42, 1.67, 0.21, 0.90, 1, 1};
        std::vector<double> expressiveDefaultSpatial = {0.38, 1.21, 0.22, 1.00, 1, 1};
        std::vector<double> expressiveSlowSpatial = {0.39, 1.29, 0.35, 0.98, 1, 1};
        std::vector<double> expressiveEffects = {0.34, 0.80, 0.34, 1.00, 1, 1};
        std::vector<double> emphasized = {0.05, 0, 2.0 / 15, 0.06, 1.0 / 6, 0.4, 5.0 / 24, 0.82, 0.25, 1, 1, 1};
        std::vector<double> emphasizedFirstHalf = {0.05, 0, 2.0 / 15, 0.06, 1.0 / 6, 0.4, 5.0 / 24, 0.82};
        std::vector<double> emphasizedLastHalf = {5.0 / 24, 0.82, 0.25, 1, 1, 1};
        std::vector<double> emphasizedAccel = {0.3, 0, 0.8, 0.15, 1, 1};
        std::vector<double> emphasizedDecel = {0.05, 0.7, 0.1, 1, 1, 1};
        std::vector<double> standard = {0.2, 0, 0, 1, 1, 1};
        std::vector<double> standardAccel = {0.3, 0, 1, 1, 1, 1};
        std::vector<double> standardDecel = {0, 0, 0, 1, 1, 1};
    } animationCurves;

    struct Animation {
        AnimationSpec elementMove;
        AnimationSpec elementMoveSmall;
        AnimationSpec elementMoveEnter;
        AnimationSpec elementMoveExit;
        AnimationSpec elementMoveFast;
        AnimationSpec elementResize;
        AnimationSpec clickBounce;
        AnimationSpec scroll;
        AnimationSpec menuDecel;
    } animation;

    Theme();

    void applyConfig(const SettingsStore& config);
    bool loadGenerated(const std::filesystem::path& file);
    void recompute();
    void setWallpaperVibrancy(double value);

    Color m3(std::string_view name) const { return m3colors.get(name); }
    Color color(std::string_view name) const;

    double backgroundTransparency() const { return backgroundTransparency_; }
    double contentTransparency() const { return contentTransparency_; }
    double wallpaperVibrancy() const { return wallpaperVibrancy_; }
    std::string syntaxHighlightingTheme() const;

private:
    bool extraBackgroundTint_ = true;
    double wallpaperVibrancy_ = 0.0;
    double backgroundTransparency_ = 0.0;
    double contentTransparency_ = 0.0;

    void initDefaults();
    double autoBackgroundTransparency() const;
};

}  // namespace codenamemeep
