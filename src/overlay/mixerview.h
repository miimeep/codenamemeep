// What the overlay's volume mixer and the right sidebar's volume dialogs
// share: the streams and devices (pactl), their icons, and drawing a
// VolumeMixerEntry, the "No applications" placeholder and a StyledComboBox.
#pragma once

#include <cairo.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "foundation/theme.h"
#include "overlay/appicons.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

inline constexpr double kMixerIconSize = 36;

struct MixerStream {
    uint32_t index = 0;
    std::string iconName;     // application.icon-name
    std::string nodeName;     // node.name
    std::string displayName;  // Audio.appNodeDisplayName
    std::optional<std::string> mediaName;
    double volume = 0;        // the channels' mean, 1 = 100 %
    bool muted = false;
};

struct MixerDevice {
    std::string name;      // node.name
    std::string friendly;  // Audio.friendlyDeviceName
};

struct MixerData {
    // [0] Output (sinks, sink inputs), [1] Input (sources, source outputs).
    std::vector<MixerStream> streams[2];
    std::vector<MixerDevice> devices[2];
    std::string defaults[2];
    int currentDevice(int page) const;
};

// `list`: pactl -f json list; `info`: pactl -f json info. Monitor sources
// are not Pipewire nodes and are left out.
MixerData parseMixerData(const std::string& list, const std::string& info);
// The entry's StyledText: "app • media" or "app".
std::string mixerEntryText(const MixerStream& stream);

// The current state (two short pactl runs, ~10 ms).
MixerData readMixerData();

// The streams' icons, loaded on first use.
class MixerIcons {
public:
    explicit MixerIcons(std::filesystem::path home) : home_(std::move(home)) {}
    ~MixerIcons();
    MixerIcons(const MixerIcons&) = delete;
    MixerIcons& operator=(const MixerIcons&) = delete;

    cairo_surface_t* get(const MixerStream& stream);
    void prune(const MixerData& data);  // drops those of streams that went away

private:
    std::filesystem::path home_;
    std::unique_ptr<AppIconResolver> resolver_;
    std::map<std::string, cairo_surface_t*> surfaces_;  // "<icon>|<node>"
};

struct MixerEntryRects {
    Rect row;
    Rect icon;
    Rect text;
    Rect slider;
};
// `page`: 0 output, 1 input.
void drawMixerEntry(cairo_t* cr, const Theme& theme, const TextMeasurer& m, const MixerEntryRects& e,
                    const MixerStream& stream, cairo_surface_t* icon, int page, double value, bool dragging);
void drawMixerPlaceholder(cairo_t* cr, const Theme& theme, const TextMeasurer& m, const Rect& list,
                          const std::string& title);
void drawComboBox(cairo_t* cr, const Theme& theme, const TextMeasurer& m, const Rect& r, const std::string* text,
                  const Color& bg, bool open);

}  // namespace codenamemeep
