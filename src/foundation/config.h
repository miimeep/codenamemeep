// Config.qml equivalent: reads $XDG_CONFIG_HOME/illogical-impulse/config.json,
// deep-merged with the exact defaults transcribed from the QML JsonAdapter.
#pragma once

#include "foundation/paths.h"
#include "foundation/store.h"

namespace codenamemeep {

class Config : public SettingsStore {
public:
    bool loadDefault(const Paths& paths);
};

}  // namespace codenamemeep
