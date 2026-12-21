// services/Idle.qml: "Keep system awake" (IdleInhibitor.enabled), on by
// default, restored from Persistent.states.idle.inhibit unless Hyprland was
// restarted (then the default is written back). The inhibitor itself is a
// Wayland object of the daemon: zwp_idle_inhibitor_v1 on a mapped 1x1
// transparent layer surface (the live config's fix: a 0x0 window is never
// mapped, so the inhibit never reached hypridle).
#pragma once

#include <optional>

#include "foundation/store.h"

namespace codenamemeep {

class IdleInhibit {
public:
    // Connections { target: Persistent; onReadyChanged }
    void load(SettingsStore& persistent, bool isNewHyprlandInstance);
    // toggleInhibit(active): sets or flips it and persists the value.
    void toggle(SettingsStore& persistent, std::optional<bool> active = std::nullopt);
    bool inhibit() const { return inhibit_; }

private:
    bool inhibit_ = true;  // `inhibit: true`
};

}  // namespace codenamemeep
