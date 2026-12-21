#include "services/idle.h"

namespace codenamemeep {

void IdleInhibit::load(SettingsStore& persistent, bool isNewHyprlandInstance) {
    if (!isNewHyprlandInstance) {
        inhibit_ = persistent.getBool("idle.inhibit", true);
    } else {
        persistent.set("idle.inhibit", inhibit_);
    }
}

void IdleInhibit::toggle(SettingsStore& persistent, std::optional<bool> active) {
    inhibit_ = active ? *active : !inhibit_;
    persistent.set("idle.inhibit", inhibit_);
}

}  // namespace codenamemeep
