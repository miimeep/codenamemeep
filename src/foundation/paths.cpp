#include "foundation/paths.h"

#include <cstdlib>

namespace codenamemeep {

#ifndef CODENAMEME_SOURCE_ROOT
#define CODENAMEME_SOURCE_ROOT ""
#endif
#ifndef CODENAMEME_DATADIR
#define CODENAMEME_DATADIR ""
#endif

namespace fs = std::filesystem;

fs::path Paths::envOr(const char* name, const fs::path& fallback) {
    const char* value = std::getenv(name);
    return value && *value ? fs::path(value) : fallback;
}

Paths Paths::detect() {
    Paths p;
    p.home = envOr("HOME", fs::path("/tmp"));
    p.configHome = envOr("XDG_CONFIG_HOME", p.home / ".config");
    p.stateHome = envOr("XDG_STATE_HOME", p.home / ".local" / "state");
    p.cacheHome = envOr("XDG_CACHE_HOME", p.home / ".cache");
    p.runtimeDir = envOr("XDG_RUNTIME_DIR", fs::path("/tmp"));
    return p;
}

fs::path Paths::configFile() const {
    return configHome / "illogical-impulse" / "config.json";
}

fs::path Paths::stateFile() const {
    return stateHome / "user" / "states.json";
}

fs::path Paths::generatedColorsFile() const {
    return stateHome / "user" / "generated" / "colors.json";
}

fs::path Paths::videosDir() const {
    return envOr("XDG_VIDEOS_DIR", home / "Videos");
}

fs::path Paths::ipcSocket() const {
    return runtimeDir / "codenamemeep.sock";
}

fs::path Paths::dataDir() const {
    const fs::path installed(CODENAMEME_DATADIR);
    if (!installed.empty() && fs::is_directory(installed)) return installed;
    return fs::path(CODENAMEME_SOURCE_ROOT) / "data";
}

fs::path Paths::defaultsDir() const {
    return dataDir();
}

fs::path Paths::translationsDir() const {
    return dataDir() / "translations";
}

}  // namespace codenamemeep
