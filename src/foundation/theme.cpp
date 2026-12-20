#include "foundation/theme.h"

#include <algorithm>
#include <fstream>

namespace codenamemeep {

Color MaterialColors::get(std::string_view name) const {
    const auto it = roles.find(name);
    return it == roles.end() ? Color{} : it->second;
}

void MaterialColors::set(std::string_view name, const Color& value) {
    roles[std::string(name)] = value;
}

namespace {

std::string snakeToCamel(std::string_view key) {
    std::string out;
    out.reserve(key.size());
    for (size_t i = 0; i < key.size(); ++i) {
        if (key[i] == '_' && i + 1 < key.size() && key[i + 1] >= 'a' && key[i + 1] <= 'z') {
            out += static_cast<char>(key[i + 1] - 'a' + 'A');
            ++i;
        } else {
            out += key[i];
        }
    }
    return out;
}

}  // namespace

Theme::Theme() {
    initDefaults();

    animation.elementMove = {500, 650, animationCurves.expressiveDefaultSpatial};
    animation.elementMoveSmall = {350, 650, animationCurves.expressiveFastSpatial};
    animation.elementMoveEnter = {400, 650, animationCurves.emphasizedDecel};
    animation.elementMoveExit = {200, 650, animationCurves.emphasizedAccel};
    animation.elementMoveFast = {200, 850, animationCurves.expressiveEffects};
    animation.elementResize = {300, 650, animationCurves.emphasized};
    animation.clickBounce = {400, 850, animationCurves.expressiveDefaultSpatial};
    animation.scroll = {200, 0, animationCurves.standardDecel};
    animation.menuDecel = {350, 0, {}};

    recompute();
}

void Theme::initDefaults() {
    auto s = [&](const char* name, const char* hex) {
        Color c;
        if (Color::parse(hex, c)) m3colors.set(name, c);
    };

    m3colors.darkmode = true;
    m3colors.transparent = false;
    s("m3background", "#141313");
    s("m3onBackground", "#e6e1e1");
    s("m3surface", "#141313");
    s("m3surfaceDim", "#141313");
    s("m3surfaceBright", "#3a3939");
    s("m3surfaceContainerLowest", "#0f0e0e");
    s("m3surfaceContainerLow", "#1c1b1c");
    s("m3surfaceContainer", "#201f20");
    s("m3surfaceContainerHigh", "#2b2a2a");
    s("m3surfaceContainerHighest", "#363435");
    s("m3onSurface", "#e6e1e1");
    s("m3surfaceVariant", "#49464a");
    s("m3onSurfaceVariant", "#cbc5ca");
    s("m3inverseSurface", "#e6e1e1");
    s("m3inverseOnSurface", "#313030");
    s("m3outline", "#948f94");
    s("m3outlineVariant", "#49464a");
    s("m3shadow", "#000000");
    s("m3scrim", "#000000");
    s("m3surfaceTint", "#cbc4cb");
    s("m3primary", "#cbc4cb");
    s("m3onPrimary", "#322f34");
    s("m3primaryContainer", "#2d2a2f");
    s("m3onPrimaryContainer", "#bcb6bc");
    s("m3inversePrimary", "#615d63");
    s("m3secondary", "#cac5c8");
    s("m3onSecondary", "#323032");
    s("m3secondaryContainer", "#4d4b4d");
    s("m3onSecondaryContainer", "#ece6e9");
    s("m3tertiary", "#d1c3c6");
    s("m3onTertiary", "#372e30");
    s("m3tertiaryContainer", "#31292b");
    s("m3onTertiaryContainer", "#c1b4b7");
    s("m3error", "#ffb4ab");
    s("m3onError", "#690005");
    s("m3errorContainer", "#93000a");
    s("m3onErrorContainer", "#ffdad6");
    s("m3primaryFixed", "#e7e0e7");
    s("m3primaryFixedDim", "#cbc4cb");
    s("m3onPrimaryFixed", "#1d1b1f");
    s("m3onPrimaryFixedVariant", "#49454b");
    s("m3secondaryFixed", "#e6e1e4");
    s("m3secondaryFixedDim", "#cac5c8");
    s("m3onSecondaryFixed", "#1d1b1d");
    s("m3onSecondaryFixedVariant", "#484648");
    s("m3tertiaryFixed", "#eddfe1");
    s("m3tertiaryFixedDim", "#d1c3c6");
    s("m3onTertiaryFixed", "#211a1c");
    s("m3onTertiaryFixedVariant", "#4e4447");
    s("m3success", "#B5CCBA");
    s("m3onSuccess", "#213528");
    s("m3successContainer", "#374B3E");
    s("m3onSuccessContainer", "#D1E9D6");
    s("term0", "#EDE4E4");
    s("term1", "#B52755");
    s("term2", "#A97363");
    s("term3", "#AF535D");
    s("term4", "#A67F7C");
    s("term5", "#B2416B");
    s("term6", "#8D76AD");
    s("term7", "#272022");
    s("term8", "#0E0D0D");
    s("term9", "#B52755");
    s("term10", "#A97363");
    s("term11", "#AF535D");
    s("term12", "#A67F7C");
    s("term13", "#B2416B");
    s("term14", "#8D76AD");
    s("term15", "#221A1A");
}

void Theme::setWallpaperVibrancy(double value) {
    wallpaperVibrancy_ = value;
    recompute();
}

double Theme::autoBackgroundTransparency() const {
    // Appearance.qml: y = 0.5768x^2 - 0.759x + 0.2896, clamped to [0, 0.22],
    // with a 0.12 reduction in light mode.
    const double x = wallpaperVibrancy_;
    const double y = 0.5768 * x * x - 0.759 * x + 0.2896;
    return std::min(0.22, std::max(0.0, y)) - 0.12 * (m3colors.darkmode ? 0 : 1);
}

void Theme::applyConfig(const SettingsStore& config) {
    extraBackgroundTint_ = config.getBool("appearance.extraBackgroundTint", true);

    const bool enable = config.getBool("appearance.transparency.enable", false);
    const bool automatic = config.getBool("appearance.transparency.automatic", true);
    backgroundTransparency_ = enable
        ? (automatic ? autoBackgroundTransparency()
                     : config.getDouble("appearance.transparency.backgroundTransparency", 0.11))
        : 0.0;
    contentTransparency_ = automatic ? 0.9
        : config.getDouble("appearance.transparency.contentTransparency", 0.57);

    fontFamily.main = config.getString("appearance.fonts.main", fontFamily.main);
    fontFamily.numbers = config.getString("appearance.fonts.numbers", fontFamily.numbers);
    fontFamily.title = config.getString("appearance.fonts.title", fontFamily.title);
    fontFamily.iconNerd = config.getString("appearance.fonts.iconNerd", fontFamily.iconNerd);
    fontFamily.monospace = config.getString("appearance.fonts.monospace", fontFamily.monospace);
    fontFamily.reading = config.getString("appearance.fonts.reading", fontFamily.reading);
    fontFamily.expressive = config.getString("appearance.fonts.expressive", fontFamily.expressive);

    const int cornerStyle = config.getInt("bar.cornerStyle", 0);
    const double extra = cornerStyle == 1 ? sizes.hyprlandGapsOut * 2 : 0;
    sizes.barHeight = sizes.baseBarHeight + extra;
    sizes.verticalBarWidth = sizes.baseVerticalBarWidth + extra;
    sizes.barCenterSideModuleWidth = config.getBool("bar.verbose", true) ? 360 : 140;

    recompute();
}

bool Theme::loadGenerated(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) return false;
    json data;
    try {
        in >> data;
    } catch (const json::exception&) {
        return false;
    }
    if (!data.is_object()) return false;

    // MaterialThemeLoader.qml: snake_case -> CamelCase, then prefixed with "m3".
    for (auto it = data.begin(); it != data.end(); ++it) {
        if (!it.value().is_string()) continue;
        Color c;
        if (!Color::parse(it.value().get<std::string>(), c)) continue;
        m3colors.set("m3" + snakeToCamel(it.key()), c);
    }
    m3colors.darkmode = m3colors.get("m3background").hslLightness() < 0.5;
    recompute();
    return true;
}

Color Theme::color(std::string_view name) const {
    const auto it = colors.find(name);
    return it == colors.end() ? Color{} : it->second;
}

std::string Theme::syntaxHighlightingTheme() const {
    return m3colors.darkmode ? "Monokai" : "ayu Light";
}

void Theme::recompute() {
    const auto m = [&](const char* name) { return m3colors.get(name); };
    const auto& mix = Color::mix;
    const auto& fade = Color::transparentize;
    const auto& solve = Color::solveOverlayColor;
    const double ct = contentTransparency_;
    const double inv = 1.0 - ct;

    auto& c = colors;
    c.clear();

    c["colSubtext"] = m("m3outline");

    // Layer 0
    c["colLayer0Base"] = mix(m("m3background"), m("m3primary"), extraBackgroundTint_ ? 0.99 : 1.0);
    c["colLayer0"] = fade(c["colLayer0Base"], backgroundTransparency_);
    c["colOnLayer0"] = m("m3onBackground");
    // QML passes a redundant fourth argument to ColorUtils.mix here; JS ignores it.
    c["colLayer0Hover"] = fade(mix(c["colLayer0"], c["colOnLayer0"], 0.9), ct);
    c["colLayer0Active"] = fade(mix(c["colLayer0"], c["colOnLayer0"], 0.8), ct);
    c["colLayer0Border"] = mix(m("m3outlineVariant"), c["colLayer0"], 0.4);

    // Layer 1
    c["colLayer1Base"] = m("m3surfaceContainerLow");
    c["colLayer1"] = solve(c["colLayer0Base"], c["colLayer1Base"], inv);
    c["colOnLayer1"] = m("m3onSurfaceVariant");
    c["colOnLayer1Inactive"] = mix(c["colOnLayer1"], c["colLayer1"], 0.45);
    c["colLayer1Hover"] = fade(mix(c["colLayer1"], c["colOnLayer1"], 0.92), ct);
    c["colLayer1Active"] = fade(mix(c["colLayer1"], c["colOnLayer1"], 0.85), ct);

    // Layer 2 (QML declares colOnLayer2 after using it; compute it first here.)
    c["colOnLayer2"] = m("m3onSurface");
    c["colLayer2Base"] = m("m3surfaceContainer");
    c["colLayer2"] = solve(c["colLayer1Base"], c["colLayer2Base"], inv);
    c["colLayer2Hover"] = solve(c["colLayer1Base"], mix(c["colLayer2Base"], c["colOnLayer2"], 0.90), inv);
    c["colLayer2Active"] = solve(c["colLayer1Base"], mix(c["colLayer2Base"], c["colOnLayer2"], 0.80), inv);
    c["colLayer2Disabled"] = solve(c["colLayer1Base"], mix(c["colLayer2Base"], m("m3background"), 0.8), inv);
    c["colOnLayer2Disabled"] = mix(c["colOnLayer2"], m("m3background"), 0.4);

    // Layer 3
    c["colOnLayer3"] = m("m3onSurface");
    c["colLayer3Base"] = m("m3surfaceContainerHigh");
    c["colLayer3"] = solve(c["colLayer2Base"], c["colLayer3Base"], inv);
    c["colLayer3Hover"] = solve(c["colLayer2Base"], mix(c["colLayer3Base"], c["colOnLayer3"], 0.90), inv);
    c["colLayer3Active"] = solve(c["colLayer2Base"], mix(c["colLayer3Base"], c["colOnLayer3"], 0.80), inv);

    // Layer 4
    c["colOnLayer4"] = m("m3onSurface");
    c["colLayer4Base"] = m("m3surfaceContainerHighest");
    c["colLayer4"] = solve(c["colLayer3Base"], c["colLayer4Base"], inv);
    c["colLayer4Hover"] = solve(c["colLayer3Base"], mix(c["colLayer4Base"], c["colOnLayer4"], 0.90), inv);
    c["colLayer4Active"] = solve(c["colLayer3Base"], mix(c["colLayer4Base"], c["colOnLayer4"], 0.80), inv);

    // Primary
    c["colPrimary"] = m("m3primary");
    c["colOnPrimary"] = m("m3onPrimary");
    c["colPrimaryHover"] = mix(c["colPrimary"], c["colLayer1Hover"], 0.87);
    c["colPrimaryActive"] = mix(c["colPrimary"], c["colLayer1Active"], 0.7);
    c["colPrimaryContainer"] = m("m3primaryContainer");
    c["colOnPrimaryContainer"] = m("m3onPrimaryContainer");
    c["colPrimaryContainerHover"] = mix(c["colPrimaryContainer"], c["colOnPrimaryContainer"], 0.9);
    c["colPrimaryContainerActive"] = mix(c["colPrimaryContainer"], c["colOnPrimaryContainer"], 0.8);

    // Secondary
    c["colSecondary"] = m("m3secondary");
    c["colOnSecondary"] = m("m3onSecondary");
    c["colSecondaryHover"] = mix(m("m3secondary"), c["colLayer1Hover"], 0.85);
    c["colSecondaryActive"] = mix(m("m3secondary"), c["colLayer1Active"], 0.4);
    c["colSecondaryContainer"] = m("m3secondaryContainer");
    c["colOnSecondaryContainer"] = m("m3onSecondaryContainer");
    c["colSecondaryContainerHover"] = mix(m("m3secondaryContainer"), m("m3onSecondaryContainer"), 0.90);
    c["colSecondaryContainerActive"] = mix(m("m3secondaryContainer"), m("m3onSecondaryContainer"), 0.54);

    // Tertiary
    c["colTertiary"] = m("m3tertiary");
    c["colOnTertiary"] = m("m3onTertiary");
    c["colTertiaryHover"] = mix(m("m3tertiary"), c["colLayer1Hover"], 0.85);
    c["colTertiaryActive"] = mix(m("m3tertiary"), c["colLayer1Active"], 0.4);
    c["colTertiaryContainer"] = m("m3tertiaryContainer");
    c["colOnTertiaryContainer"] = m("m3onTertiaryContainer");
    c["colTertiaryContainerHover"] = mix(m("m3tertiaryContainer"), m("m3onTertiaryContainer"), 0.90);
    // Appearance.qml uses colLayer1Active as the mix partner here (line 171).
    c["colTertiaryContainerActive"] = mix(m("m3tertiaryContainer"), c["colLayer1Active"], 0.54);

    // Surface
    c["colBackgroundSurfaceContainer"] = fade(m("m3surfaceContainer"), backgroundTransparency_);
    c["colSurfaceContainerLow"] = solve(m("m3background"), m("m3surfaceContainerLow"), inv);
    c["colSurfaceContainer"] = solve(m("m3surfaceContainerLow"), m("m3surfaceContainer"), inv);
    c["colSurfaceContainerHigh"] = solve(m("m3surfaceContainer"), m("m3surfaceContainerHigh"), inv);
    c["colSurfaceContainerHighest"] = solve(m("m3surfaceContainerHigh"), m("m3surfaceContainerHighest"), inv);
    c["colSurfaceContainerHighestHover"] = mix(m("m3surfaceContainerHighest"), m("m3onSurface"), 0.95);
    c["colSurfaceContainerHighestActive"] = mix(m("m3surfaceContainerHighest"), m("m3onSurface"), 0.85);
    c["colOnSurface"] = m("m3onSurface");
    c["colOnSurfaceVariant"] = m("m3onSurfaceVariant");

    // Misc
    c["colTooltip"] = m("m3inverseSurface");
    c["colOnTooltip"] = m("m3inverseOnSurface");
    c["colScrim"] = fade(m("m3scrim"), 0.5);
    c["colShadow"] = fade(m("m3shadow"), 0.7);
    c["colOutline"] = m("m3outline");
    c["colOutlineVariant"] = m("m3outlineVariant");
    c["colError"] = m("m3error");
    c["colErrorHover"] = mix(m("m3error"), c["colLayer1Hover"], 0.85);
    c["colErrorActive"] = mix(m("m3error"), c["colLayer1Active"], 0.7);
    c["colOnError"] = m("m3onError");
    c["colErrorContainer"] = m("m3errorContainer");
    c["colErrorContainerHover"] = mix(m("m3errorContainer"), m("m3onErrorContainer"), 0.90);
    c["colErrorContainerActive"] = mix(m("m3errorContainer"), m("m3onErrorContainer"), 0.70);
    c["colOnErrorContainer"] = m("m3onErrorContainer");
}

}  // namespace codenamemeep
