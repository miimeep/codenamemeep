#include "overlay/resources.h"

#include <cmath>

#include "foundation/i18n.h"

namespace codenamemeep {

namespace {

constexpr double kPadding = 4;   // contentItem.padding
constexpr double kSpacing = 8;   // ColumnLayout spacing
constexpr double kSummaryMargins = 8;
constexpr double kSummarySpacing = 12;

const std::vector<double>& emptyHistory() {
    static const std::vector<double> empty;
    return empty;
}

}  // namespace

ResourcesWidget::ResourcesWidget(OverlayEnv& env, OverlayHost& host)
    : OverlayWidget(env, host, "resources"), maxCpu_(maxCpuString()) {}

std::vector<SecondaryTab> ResourcesWidget::tabs() const {
    const auto tr = [this](const char* text) {
        return env_.translation ? env_.translation->tr(text) : std::string(text);
    };
    return {{"planner_review", tr("CPU")}, {"memory", tr("RAM")}, {"swap_horiz", tr("Swap")}};
}

int ResourcesWidget::tabIndex() const {
    const double index = persistentNumber("tabIndex", 0);
    return std::isfinite(index) ? static_cast<int>(index) : 0;
}

void ResourcesWidget::setTabIndex(int index) {
    if (index == tabIndex()) return;
    setPersistent("tabIndex", index);
    requestRedraw();
}

const std::vector<double>& ResourcesWidget::history() const {
    const ResourceHistory* r = env_.resources;
    if (!r) return emptyHistory();
    switch (tabIndex()) {
        case 0: return r->cpu;
        case 1: return r->memory;
        case 2: return r->swap;
        default: return emptyHistory();  // root.resources[i]?.history ?? []
    }
}

std::string ResourcesWidget::percentText() const {
    const std::vector<double>& h = history();
    // history[length - 1] is undefined when empty: NaN.
    const double value = h.empty() ? std::nan("") : h.back() * 100;
    return jsToFixed(value, 1) + "%";
}

std::string ResourcesWidget::ofText() const {
    std::string max = "--";
    const ResourceHistory* r = env_.resources;
    switch (tabIndex()) {
        case 0: max = maxCpu_; break;
        case 1: max = kbToGbString(r ? r->last.memoryTotalKb : 1); break;
        case 2: max = kbToGbString(r ? r->last.swapTotalKb : 1); break;
        default: break;
    }
    std::string pattern = env_.translation ? env_.translation->tr("of %1") : "of %1";
    const size_t at = pattern.find("%1");
    if (at != std::string::npos) pattern.replace(at, 2, max);
    return pattern;
}

ResourcesWidget::Layout ResourcesWidget::layout(const OverlayFrame& frame) const {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    Layout l;
    l.background = frame.content;
    const Rect column{l.background.x + kPadding, l.background.y + kPadding, l.background.w - kPadding * 2,
                      l.background.h - kPadding * 2};
    l.tabs = layoutSecondaryTabBar(theme, m, {column.x, column.y, column.w, kSecondaryTabBarHeight}, tabs());
    const double top = column.y + kSecondaryTabBarHeight + kSpacing + kSummaryMargins;
    l.summary = {column.x + kSummaryMargins, top, column.w - kSummaryMargins * 2,
                 std::max(0.0, column.bottom() - kSummaryMargins - top)};

    const std::string percent = percentText();
    const TextStyle percentStyle{theme.fontFamily.numbers, static_cast<double>(theme.pixelSize.huge),
                                 theme.variableAxes.numbers};
    const std::string of = ofText();
    const TextStyle ofStyle = styledText(theme, of, theme.pixelSize.smallie);
    const double percentW = m.naturalWidth(percent, percentStyle);
    const double ofW = of.empty() ? 0 : m.naturalWidth(of, ofStyle);
    const double percentH = textHeight(m, percentStyle);
    const double ofH = textHeight(m, ofStyle);
    const double leftW = std::max(cell(percentW), cell(ofW));
    l.percent = {l.summary.x, l.summary.y, percentW, percentH};
    l.of = {l.summary.x, l.summary.y + percentH + 2, ofW, ofH};
    l.graph = {l.summary.x + leftW + kSummarySpacing, l.summary.y,
               std::max(0.0, l.summary.w - leftW - kSummarySpacing), l.summary.h};
    return l;
}

void drawResourceGraph(cairo_t* cr, const Rect& box, const std::vector<double>& values, int points,
                       const Color& color) {
    if (values.size() < 2) return;
    const int n = points;
    const double dx = box.w / (n - 1);
    cairo_save(cr);
    cairo_translate(cr, box.x, box.y);
    cairo_new_path(cr);
    const long length = static_cast<long>(values.size());
    for (int i = 0; i < n; ++i) {
        const long valueIndex = length - n + i;  // Alignment.Right
        if (valueIndex < 0 || valueIndex >= length) continue;
        const double x = i * dx;
        const double y = box.h - values[static_cast<size_t>(valueIndex)] * box.h;
        if (valueIndex == 0) {
            cairo_move_to(cr, x, box.h);
            cairo_line_to(cr, x, y);
        } else {
            cairo_line_to(cr, x, y);
        }
    }
    cairo_set_line_width(cr, 2);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    setColor(cr, color);
    cairo_stroke_preserve(cr);
    cairo_line_to(cr, box.w, box.h);
    cairo_close_path(cr);
    setColor(cr, withAlpha(color, 0.5));
    cairo_fill(cr);
    cairo_restore(cr);
}

void ResourcesWidget::drawContent(cairo_t* cr, const OverlayFrame& frame, bool) {
    const Theme& theme = env_.theme;
    const Layout l = layout(frame);
    fillRounded(cr, l.background, theme.rounding.windowRounding - kOverlayPadding, theme.m3("m3surfaceContainer"));
    drawSecondaryTabBar(cr, theme, l.tabs, tabs(), tabIndex(), hovered_, pressed_, contentFx, tabIndicator_,
                        pressX, pressY);

    const std::string percent = percentText();
    drawText(cr, percent,
             {theme.fontFamily.numbers, static_cast<double>(theme.pixelSize.huge), theme.variableAxes.numbers},
             l.percent, theme.m3("m3onBackground"), HAlign::Left, false);
    const std::string of = ofText();
    drawText(cr, of, styledText(theme, of, theme.pixelSize.smallie), l.of, theme.color("colSubtext"), HAlign::Left,
             false);

    // graphBg (radius small, colSecondaryContainer, OpacityMask clip).
    const double radius = theme.rounding.small;
    cairo_save(cr);
    roundedRect(cr, l.graph, radius);
    cairo_clip(cr);
    setColor(cr, theme.color("colSecondaryContainer"));
    cairo_paint(cr);
    const int points = std::max(0, env_.config.getInt("resources.historyLength", 60));
    drawResourceGraph(cr, l.graph, history(), points, theme.color("colPrimary"));
    cairo_restore(cr);
}

void ResourcesWidget::contentHover(double x, double y, bool inside) {
    const int hovered = inside ? secondaryTabAt(layout(frame).tabs, x, y) : -1;
    if (hovered != hovered_) {
        hovered_ = hovered;
        requestRedraw();
    }
}

bool ResourcesWidget::contentPress(double x, double y, uint32_t button) {
    if (button != kOverlayLeftButton) return false;
    const int index = secondaryTabAt(layout(frame).tabs, x, y);
    if (index < 0) return false;
    // SecondaryTabButton's MouseArea clicks on press.
    pressed_ = index;
    setTabIndex(index);
    requestRedraw();
    return true;
}

void ResourcesWidget::contentRelease(double, double, uint32_t) {
    if (pressed_ < 0) return;
    pressed_ = -1;
    requestRedraw();
}

void ResourcesWidget::contentCancel() {
    pressed_ = hovered_ = -1;
    requestRedraw();
}

bool ResourcesWidget::contentWheel(double x, double y, double steps, bool) {
    const Layout l = layout(frame);
    if (!l.tabs.bar.contains(x, y)) return false;
    const int next = secondaryTabWheel(tabIndex(), static_cast<int>(l.tabs.buttons.size()), steps);
    setTabIndex(next);
    return true;
}

}  // namespace codenamemeep
