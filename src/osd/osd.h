// modules/ii/onScreenDisplay: the volume, brightness and gamma indicator
// pill, and Audio.qml's volume protection whose message it shows.
//
// OsdState is always there but only a few bytes with one deadline while the
// OSD is open; OsdView (animations, text metrics) lives with the window.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <optional>
#include <string>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/types.h"

namespace codenamemeep {

enum class OsdIndicator { Volume, Brightness, Gamma };

// GlobalStates.osdVolumeOpen, currentIndicator, protectionMessage and osdTimeout.
class OsdState {
public:
    using Clock = std::chrono::steady_clock;

    bool open() const { return open_; }
    OsdIndicator indicator() const { return indicator_; }
    const std::string& message() const { return message_; }

    // A change of `indicator`'s value; brightness and gamma clear the
    // protection message, volume keeps it.
    void changed(OsdIndicator indicator, Clock::time_point now, int timeoutMs);
    void protectionTriggered(const std::string& reason, Clock::time_point now, int timeoutMs);
    // triggerOsd(): opens and restarts the timer, showing the last indicator.
    void trigger(Clock::time_point now, int timeoutMs);
    // These leave the timer alone, like the QML: without a running one a
    // toggled OSD stays open, and one still running from before closes it.
    void hide() { open_ = false; }
    void toggle() { open_ = !open_; }
    void tick(Clock::time_point now);
    std::optional<Clock::time_point> deadline() const { return deadline_; }

private:
    bool open_ = false;
    OsdIndicator indicator_ = OsdIndicator::Volume;
    std::string message_;
    std::optional<Clock::time_point> deadline_;
};

// Audio.qml's "Protection against sudden volume changes" (audio.protection).
class VolumeProtection {
public:
    struct Verdict {
        const char* reason = nullptr;   // the message (untranslated), or none
        std::optional<double> restore;  // the volume to set instead
    };
    Verdict volumeChanged(double volume, bool enabled, double maxAllowed, double maxAllowedIncrease);

private:
    bool ready_ = false;
    double last_ = 0;
};

// What the indicators bind to.
struct OsdValues {
    double volume = 0;  // 1 = 100 %, may be more
    bool muted = false;
    double brightness = 0;
    double gamma = 1;
    bool temperatureActive = false;
    bool operator==(const OsdValues&) const = default;
};

struct OsdLayout {
    TextSize size;    // the surface
    Rect pill;
    Rect icon;        // 30x30, the symbol is centred in it
    Rect name;
    Rect bar;
    Rect message;     // protectionMessageBackground
    Rect messageIcon;
    Rect messageText;
};

class OsdView {
public:
    using Clock = Effects::Clock;

    OsdView(const Theme& theme, const Translation& translation) : theme_(theme), translation_(translation) {}

    void update(OsdIndicator indicator, const OsdValues& values, const std::string& message);
    void themeChanged() { dirty_ = true; }
    bool needsDraw() const { return dirty_ || fx_.running(); }
    OsdLayout layout() const;
    void draw(cairo_t* cr, Clock::time_point now);

private:
    const Theme& theme_;
    const Translation& translation_;
    TextMeasurer measurer_;
    Effects fx_;
    OsdIndicator indicator_ = OsdIndicator::Volume;
    OsdValues values_;
    std::string message_;
    bool dirty_ = true;
};

}  // namespace codenamemeep
