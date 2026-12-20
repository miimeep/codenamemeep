#include "foundation/persistent.h"

#include <cstdlib>

namespace codenamemeep {

bool Persistent::loadDefault(const Paths& paths) {
    const bool ok = load(paths.stateFile(), paths.defaultsDir() / "states.default.json", 100);
    if (!loaded()) return ok;

    // Persistent.qml onReadyChanged: remember the stored signature, then store
    // the current Hyprland instance signature.
    previousHyprlandInstanceSignature_ = getString("hyprlandInstanceSignature");
    const char* env = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
    set("hyprlandInstanceSignature", env ? env : "");
    return ok;
}

bool Persistent::isNewHyprlandInstance() const {
    return previousHyprlandInstanceSignature_ != getString("hyprlandInstanceSignature");
}

}  // namespace codenamemeep
