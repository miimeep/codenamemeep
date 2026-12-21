// recorder/Recorder.qml: four BigRecorderButtons (screenshot region,
// screenshot, record region, record screen) and "Open recordings folder".
// Every action closes the overlay and starts a detached command.
#pragma once

#include <string>
#include <vector>

#include "overlay/overlay.h"

namespace codenamemeep {

class RecorderWidget : public OverlayWidget {
public:
    // `shellDir`: Quickshell.shellPath("") of the rice (its region selector
    // and scripts/videos/record.sh).
    RecorderWidget(OverlayEnv& env, OverlayHost& host, std::string shellDir);

    double minimumWidth() const override { return 310; }
    double minimumHeight() const override { return 130; }
    void drawContent(cairo_t* cr, const OverlayFrame& frame, bool overlayOpen) override;
    void contentHover(double x, double y, bool inside) override;
    bool contentPress(double x, double y, uint32_t button) override;
    void contentRelease(double x, double y, uint32_t button) override;
    void contentCancel() override;
    std::optional<OverlayToolTip> contentToolTip() const override;

    struct Layout {
        Rect background;
        Rect column;
        Rect buttons[4];
        Rect buttonIcons[4];  // the MaterialSymbol contentItems
        Rect folderButton;
        Rect folderIcon;
        Rect folderText;
    };
    Layout layout(const OverlayFrame& frame) const;
    // The command of button `index` (0-3), or of the folder button (4).
    std::vector<std::string> command(int index) const;

private:
    void activate(int index);
    int buttonAt(double x, double y) const;

    std::string shellDir_;
    int hovered_ = -1;
    int pressed_ = -1;
};

}  // namespace codenamemeep
