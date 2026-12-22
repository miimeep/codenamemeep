#include "foundation/config.h"

namespace codenamemeep {

bool Config::loadDefault(const Paths& paths) {
    paths.migrateLegacyConfig();
    const bool ok = load(paths.configFile(), paths.defaultsDir() / "config.default.json", 50);
    if (!loaded()) return ok;

    // Directories.qml resolves Directories.videos (file:// stripped). The
    // default JSON cannot store that runtime path, so resolve it the same way.
    if (getString("screenRecord.savePath").empty()) {
        set("screenRecord.savePath", paths.videosDir().string());
    }
    return ok;
}

}  // namespace codenamemeep
