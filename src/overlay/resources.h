// resources/Resources.qml: a SecondaryTabBar (CPU, RAM, Swap; the index is
// Persistent.states.overlay.resources.tabIndex) over a ResourceSummary: the
// latest value, "of <max>" and the Graph of the ResourceUsage history.
#pragma once

#include <string>
#include <vector>

#include "bar/system.h"
#include "overlay/overlay.h"
#include "overlay/util.h"

namespace codenamemeep {

class ResourcesWidget : public OverlayWidget {
public:
    ResourcesWidget(OverlayEnv& env, OverlayHost& host);

    double minimumWidth() const override { return 300; }
    double minimumHeight() const override { return 200; }
    void drawContent(cairo_t* cr, const OverlayFrame& frame, bool overlayOpen) override;
    void contentHover(double x, double y, bool inside) override;
    bool contentPress(double x, double y, uint32_t button) override;
    void contentRelease(double x, double y, uint32_t button) override;
    void contentCancel() override;
    bool contentWheel(double x, double y, double steps, bool isWheel) override;
    void resourcesSampled() override { requestRedraw(); }
    void configChanged() override { requestRedraw(); }

    struct Layout {
        Rect background;
        SecondaryTabLayout tabs;
        Rect summary;
        Rect percent;
        Rect of;
        Rect graph;
    };
    Layout layout(const OverlayFrame& frame) const;
    int tabIndex() const;
    std::string percentText() const;
    std::string ofText() const;
    const std::vector<double>& history() const;

private:
    std::vector<SecondaryTab> tabs() const;
    void setTabIndex(int index);

    std::string maxCpu_;  // maxAvailableCpuString
    int hovered_ = -1;
    int pressed_ = -1;
    TabIndexPair tabIndicator_;
};

// Graph { alignment: Right }: the stroke and fill paths of `values` over
// `points` points in `box`.
void drawResourceGraph(cairo_t* cr, const Rect& box, const std::vector<double>& values, int points,
                       const Color& color);

}  // namespace codenamemeep
