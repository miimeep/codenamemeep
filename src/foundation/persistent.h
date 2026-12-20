// Persistent.qml equivalent: $XDG_STATE_HOME/user/states.json with the exact
// state keys/defaults from the rice (including idle.inhibit = true).
#pragma once

#include <string>

#include "foundation/paths.h"
#include "foundation/store.h"

namespace codenamemeep {

class Persistent : public SettingsStore {
public:
    bool loadDefault(const Paths& paths);

    bool isNewHyprlandInstance() const;

private:
    std::string previousHyprlandInstanceSignature_;
};

}  // namespace codenamemeep
