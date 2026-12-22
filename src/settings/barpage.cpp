#include "settings/barpage.h"

#include <algorithm>
#include <cmath>

#include "overlay/util.h"
#include "sidebar/converter.h"  // qtCenterOffset, qtSymbolWidth

namespace codenamemeep {

namespace {

constexpr double kRowHeight = 40;     // ConfigSwitch: the switch's 24 + 2 * 8
constexpr double kRowSpacing = 4;     // the section's content ColumnLayout
constexpr double kHeaderSpacing = 6;  // ContentSection's ColumnLayout and header row
constexpr double kSwitchWidth = 39;   // StyledSwitch: 52 x 32 at 0.75
constexpr double kSwitchHeight = 24;

// The RippleButton's own font has no variable axes, so Qt applies optical
// sizing (opsz = the pixel size): wider and heavier than StyledText.
TextStyle rowTextStyle(const Theme& theme, const std::string& text) {
    TextStyle style = styledText(theme, text, theme.pixelSize.small);
    style.variations = "opsz=" + std::to_string(static_cast<int>(style.pixelSize));
    return style;
}

}  // namespace

void drawSettingsSwitch(cairo_t* cr, Effects& fx, FxKey key, const Rect& r, bool checked, bool down, const Theme& theme) {
    const double scale = r.h / 32;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const Color track = fx.color(key, theme.color(checked ? "colPrimary" : "colSurfaceContainerHighest"), fast);
    const Color border = fx.color(key + 1, checked ? theme.color("colPrimary") : theme.m3("m3outline"), fast);
    fillRounded(cr, r, r.h / 2, track);
    strokeInside(cr, r, r.h / 2, 2 * scale, border);
    const double size = fx.value(key + 2, (down ? 28 : checked ? 24 : 16) * scale, theme.animation.elementMoveSmall);
    const double margin = fx.value(key + 3, (checked ? (down ? 22 : 24) : (down ? 2 : 8)) * scale, theme.animation.elementMoveSmall);
    fillRounded(cr, {r.x + margin, r.y + (r.h - size) / 2, size, size}, size / 2,
                fx.color(key + 4, checked ? theme.m3("m3onPrimary") : theme.m3("m3outline"), fast));
}

BarPage::BarPage(const SettingsEnv& env, SettingsHost& host) : SettingsPage(env, host) {
    SettingsSection tray;
    tray.symbol = "shelf_auto_hide";
    tray.title = tr("Tray");
    tray.rows = {
        {{}, {}, {}, {}, "keep", tr("Make icons pinned by default"), "tray.invertPinnedItems", true},
        {{}, {}, {}, {}, "colors", tr("Tint icons"), "tray.monochromeIcons", true},
    };
    sections_ = {tray};
}

bool BarPage::checked(const SettingsSwitchRow& row) const {
    return env_.config.getBool(row.key, row.fallback);
}

double BarPage::layoutColumn(double x, double y, double width) {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    double top = y;
    for (SettingsSection& section : sections_) {
        // Header RowLayout: OptionalMaterialSymbol (hugeass) and the larger title (see AboutPage).
        const TextStyle titleStyle = styledText(theme, section.title, theme.pixelSize.larger);
        const double headerH = textHeight(m, titleStyle);
        const TextStyle headerSymbol = materialSymbol(theme, theme.pixelSize.hugeass, 0);
        const double symbolW = qtSymbolWidth(m, section.symbol, headerSymbol);
        const double symbolH = textHeight(m, headerSymbol);
        // OptionalMaterialSymbol: a Loader whose Item has no implicit height, so the
        // row is the title's height and the symbol hangs centred on its middle.
        section.headerIcon = {x, top + qtCenterOffset(headerH, symbolH), symbolW, symbolH};
        section.headerText = {x + cell(symbolW) + kHeaderSpacing, top, m.naturalWidth(section.title, titleStyle), headerH};
        double rowY = top + headerH + kHeaderSpacing;
        const double textH = textHeight(m, rowTextStyle(theme, "Abc"));
        for (SettingsSwitchRow& row : section.rows) {
            row.rect = {x, rowY, width, kRowHeight};
            // The same contentItem as the right sidebar's ConfigSwitch rows.
            row.icon = {x + 9, rowY + 8, 19, 24};
            row.text = {x + 37, rowY + std::floor((kRowHeight - textH) / 2), width - 37 - 57, textH};
            row.toggle = {x + width - 8 - kSwitchWidth, rowY + 8, kSwitchWidth, kSwitchHeight};
            rowY += kRowHeight + kRowSpacing;
        }
        top = (section.rows.empty() ? rowY : rowY - kRowSpacing) + 30;  // ContentPage spacing
    }
    return sections_.empty() ? 0 : top - 30 - y;
}

const std::vector<SettingsSection>& BarPage::sections() {
    maxContentY();  // lays the column out at the current viewport
    return sections_;
}

BarPage::Target BarPage::targetAt(double x, double y) const {
    if (!viewport().contains(x, y)) return {};
    for (size_t s = 0; s < sections_.size(); ++s) {
        for (size_t r = 0; r < sections_[s].rows.size(); ++r) {
            if (sections_[s].rows[r].rect.contains(x, y)) return {static_cast<int>(s), static_cast<int>(r)};
        }
    }
    return {};
}

void BarPage::drawColumn(cairo_t* cr, int) {
    const Theme& theme = env_.theme;
    const Color onSecondary = theme.color("colOnSecondaryContainer");
    const Color hover = theme.color("colLayer1Hover");
    for (size_t s = 0; s < sections_.size(); ++s) {
        const SettingsSection& section = sections_[s];
        // ContentSection's header: glyphs on Qt's baselines.
        drawTextOnQtBaseline(cr, env_.measurer, section.symbol, materialSymbol(theme, theme.pixelSize.hugeass, 0),
                             section.headerIcon, onSecondary);
        drawTextOnQtBaseline(cr, env_.measurer, section.title, styledText(theme, section.title, theme.pixelSize.larger),
                             section.headerText, onSecondary);
        for (size_t r = 0; r < section.rows.size(); ++r) {
            const SettingsSwitchRow& row = section.rows[r];
            const bool isHovered = hovered_.section == static_cast<int>(s) && hovered_.row == static_cast<int>(r);
            const bool down = pressed_.section == static_cast<int>(s) && pressed_.row == static_cast<int>(r);
            const FxKey key = fxKey(1, s, r * 8);
            fx_.rippleButton(cr, key, row.rect, theme.rounding.small, withAlpha(hover, 0),
                             isHovered ? hover : withAlpha(hover, 0), theme.color("colLayer1Active"), down, pressX_,
                             pressY_, theme);
            drawSymbol(cr, row.symbol, theme, theme.pixelSize.larger, row.icon, onSecondary);
            drawText(cr, row.label, rowTextStyle(theme, row.label), row.text, onSecondary, HAlign::Left, true);
            drawSettingsSwitch(cr, fx_, key + 1, row.toggle, checked(row), down, theme);
        }
    }
}

void BarPage::columnHover(double x, double y) {
    hovered_ = targetAt(x, y);
}

void BarPage::columnPress(double x, double y, uint32_t button) {
    if (button != kSettingsLeftButton) return;
    pressed_ = targetAt(x, y);
    pressX_ = x;
    pressY_ = y;
}

void BarPage::columnRelease(double x, double y, uint32_t button) {
    if (button != kSettingsLeftButton) return;
    const Target was = pressed_;
    pressed_ = {};
    if (was.section < 0) return;
    // onClicked (released over the row): checked = !checked writes the option.
    if (targetAt(x, y).section != was.section || targetAt(x, y).row != was.row) return;
    const SettingsSwitchRow& row = sections_[static_cast<size_t>(was.section)].rows[static_cast<size_t>(was.row)];
    if (host_.setBool) host_.setBool(row.key, !checked(row));
}

}  // namespace codenamemeep
