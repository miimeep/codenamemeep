#include "foundation/hyprsettings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <cstdlib>
#include <map>
#include <sstream>
#include <system_error>

namespace codenamemeep {

namespace {

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string part;
    std::stringstream in(s);
    while (std::getline(in, part, sep)) out.push_back(part);
    if (!s.empty() && s.back() == sep) out.emplace_back();
    return out;
}

bool allOf(const std::string& s, const char* extra) {
    for (unsigned char c : s) {
        if (std::isalnum(c)) continue;
        if (!std::strchr(extra, c)) return false;
    }
    return true;
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string str(const json& obj, const char* key) {
    if (!obj.is_object()) return {};
    const auto it = obj.find(key);
    return it != obj.end() && it->is_string() ? it->get<std::string>() : std::string();
}

double num(const json& obj, const char* key, double fallback) {
    if (!obj.is_object()) return fallback;
    const auto it = obj.find(key);
    if (it == obj.end()) return fallback;
    if (it->is_number()) return it->get<double>();
    if (it->is_string()) {
        try {
            return std::stod(it->get<std::string>());
        } catch (...) {
        }
    }
    return fallback;
}

std::string numberText(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

const std::set<std::string>& modNames() {
    static const std::set<std::string> names = {"SUPER", "SHIFT", "CTRL", "CONTROL", "ALT", "MOD2", "MOD3",
                                                "MOD5", "CAPS", "META", "WIN", "LOGO", "MOD4"};
    return names;
}

}  // namespace

const std::vector<LayoutSwitchOption>& layoutSwitchOptions() {
    static const std::vector<LayoutSwitchOption> options = {
        {"", "None"},
        {"grp:win_space_toggle", "Super + Space"},
        {"grp:alt_shift_toggle", "Alt + Shift"},
        {"grp:ctrl_shift_toggle", "Ctrl + Shift"},
        {"grp:ctrl_alt_toggle", "Ctrl + Alt"},
        {"grp:alt_space_toggle", "Alt + Space"},
        {"grp:caps_toggle", "Caps Lock"},
        {"grp:shift_caps_toggle", "Shift + Caps Lock"},
        {"grp:lalt_lshift_toggle", "Left Alt + Left Shift"},
        {"grp:rctrl_toggle", "Right Ctrl"},
        {"grp:ralt_toggle", "Right Alt"},
        {"grp:menu_toggle", "Menu key"},
    };
    return options;
}

const std::vector<BindActionInfo>& bindActions() {
    static const std::vector<BindActionInfo> actions = {
        {"exec", "Run a command", true},
        {"shell", "Shell shortcut", true},
        {"close", "Close window", false},
        {"float", "Float/tile window", false},
        {"fullscreen", "Fullscreen window", false},
        {"maximize", "Maximize window", false},
        {"pin", "Pin window", false},
    };
    return actions;
}

std::string normalizeBindKeys(const std::string& keys) {
    std::vector<std::string> parts;
    for (const std::string& raw : split(keys, '+')) {
        std::string p = trim(raw);
        if (p.empty()) continue;
        if (modNames().count(upper(p)) || p.size() == 1) p = upper(p);  // mods, and single letters as the cheat sheet shows them
        parts.push_back(p);
    }
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? " + " : "") + parts[i];
    return out;
}

std::string checkUserBind(const UserBind& bind) {
    const std::vector<std::string> parts = split(bind.keys, '+');
    if (trim(bind.keys).empty()) return "Enter the keys, e.g. SUPER + SHIFT + E";
    std::string key;
    for (const std::string& raw : parts) {
        const std::string p = trim(raw);
        if (p.empty() || !allOf(p, "_-:")) return "Keys can only hold letters, digits, _ - : and +";
        if (!modNames().count(upper(p))) {
            if (!key.empty()) return "Only one key besides the modifiers";
            key = p;
        }
    }
    if (key.empty()) return "Add a key after the modifiers";
    const auto& actions = bindActions();
    const auto it = std::find_if(actions.begin(), actions.end(),
                                 [&](const BindActionInfo& a) { return bind.action == a.action; });
    if (it == actions.end()) return "Choose an action";
    if (it->needsArg && trim(bind.arg).empty()) {
        return bind.action == "exec" ? "Enter the command to run" : "Choose a shell shortcut";
    }
    if (bind.action == "shell" && !allOf(bind.arg, "_-")) return "A shell shortcut is a name like overviewToggle";
    if (bind.arg.find('\n') != std::string::npos || bind.description.find('\n') != std::string::npos) {
        return "Use a single line";
    }
    return {};
}

std::vector<UserBind> userBinds(const SettingsStore& config) {
    std::vector<UserBind> out;
    const json* list = config.find("hyprland.binds");
    if (!list || !list->is_array()) return out;
    for (const json& entry : *list) {
        UserBind b{str(entry, "keys"), str(entry, "action"), str(entry, "arg"), str(entry, "description")};
        if (!b.keys.empty()) out.push_back(std::move(b));
    }
    return out;
}

json userBindJson(const UserBind& b) {
    return json{{"keys", b.keys}, {"action", b.action}, {"arg", b.arg}, {"description", b.description}};
}

std::vector<MonitorRule> monitorRules(const SettingsStore& config) {
    std::vector<MonitorRule> out;
    const json* list = config.find("hyprland.monitors");
    if (!list || !list->is_array()) return out;
    for (const json& entry : *list) {
        MonitorRule r;
        r.output = str(entry, "output");
        r.mode = str(entry, "mode");
        r.position = str(entry, "position");
        r.scale = num(entry, "scale", 1);
        r.transform = static_cast<int>(num(entry, "transform", 0));
        r.disabled = entry.is_object() && entry.value("disabled", false);
        r.mirror = str(entry, "mirror");
        if (!r.output.empty()) out.push_back(std::move(r));
    }
    return out;
}

json monitorRuleJson(const MonitorRule& r) {
    json out{{"output", r.output}, {"mode", r.mode}, {"position", r.position}, {"scale", r.scale},
             {"transform", r.transform}};
    if (r.disabled) out["disabled"] = true;
    if (!r.mirror.empty()) out["mirror"] = r.mirror;
    return out;
}

std::vector<std::string> hiddenMonitors(const std::vector<MonitorInfo>& monitors, const std::vector<std::string>& visible) {
    std::vector<std::string> out;
    for (const MonitorInfo& m : monitors) {
        if (m.disabled || !m.mirrorOf.empty() || m.name == "FALLBACK") continue;
        if (std::find(visible.begin(), visible.end(), m.name) == visible.end()) out.push_back(m.name);
    }
    return out;
}

std::string monitorRepairCommand(const std::string& output) {
    if (!validMonitorName(output)) return {};
    return "hyprctl eval 'hl.monitor({ output = \"" + output + "\", disabled = true })' && sleep 1 && hyprctl reload";
}

namespace {

double refreshOf(const std::string& mode) {
    const size_t at = mode.find('@');
    return at == std::string::npos ? 0 : std::strtod(mode.c_str() + at + 1, nullptr);
}

// A mirror repaints at its source's rate. Both show the same picture, so let the
// faster of a pair be the source: cloning a 60 Hz panel onto a 144 Hz screen
// would otherwise hold that screen at 60.
void sourceFromFastest(std::vector<MonitorRule>& rules) {
    for (MonitorRule& copy : rules) {
        if (copy.disabled || copy.mirror.empty()) continue;
        const auto clones = std::count_if(rules.begin(), rules.end(), [&](const MonitorRule& r) { return r.mirror == copy.mirror; });
        for (MonitorRule& source : rules) {
            if (source.output != copy.mirror || source.disabled || !source.mirror.empty() || clones != 1) continue;
            if (refreshOf(copy.mode) <= refreshOf(source.mode) + 1) continue;
            source.mirror = copy.output;
            copy.mirror.clear();
            break;
        }
    }
}

// The screen a laptop (or all-in-one) is built with.
bool builtInPanel(const std::string& output) {
    return output.starts_with("eDP") || output.starts_with("LVDS") || output.starts_with("DSI");
}

std::string monitorLua(const MonitorRule& r) {
    std::ostringstream lua;
    if (r.disabled) {
        lua << "hl.monitor({ output = " << luaQuote(r.output) << ", disabled = true })";
        return lua.str();
    }
    const std::string mode = validMode(r.mode) ? r.mode : "preferred";
    const std::string position = validPosition(r.position) ? r.position : "auto";
    const double scale = std::isfinite(r.scale) ? std::clamp(r.scale, 0.25, 4.0) : 1.0;
    lua << "hl.monitor({ output = " << luaQuote(r.output) << ", mode = " << luaQuote(mode)
        << ", position = " << luaQuote(position) << ", scale = " << numberText(scale);
    if (r.transform > 0 && r.transform <= 7) lua << ", transform = " << r.transform;
    if (r.mirror != r.output && validMonitorName(r.mirror)) lua << ", mirror = " << luaQuote(r.mirror);
    lua << " })";
    return lua.str();
}

// A rule that turns the built-in screen off (or into a copy) holds only while
// another screen is plugged in: unplugged, the laptop would be left dark.
std::string panelGuardLua(const MonitorRule& r) {
    MonitorRule alone = r;
    alone.disabled = false;
    alone.mirror.clear();
    alone.position = "auto";
    if (r.disabled) alone.mode = "preferred";
    return "\n-- " + r.output + " is off or a copy only while another screen is plugged in.\n"
           "do\n"
           "    local function plugged()\n"
           "        for card = 0, 9 do\n"
           "            for _, kind in ipairs({ \"HDMI-A\", \"HDMI-B\", \"DP\", \"DVI-D\", \"DVI-I\", \"VGA\" }) do\n"
           "                for n = 1, 8 do\n"
           "                    local f = io.open(\"/sys/class/drm/card\" .. card .. \"-\" .. kind .. \"-\" .. n .. \"/status\", \"r\")\n"
           "                    if f then\n"
           "                        local status = f:read(\"l\")\n"
           "                        f:close()\n"
           "                        if status == \"connected\" then return true end\n"
           "                    end\n"
           "                end\n"
           "            end\n"
           "        end\n"
           "        return false\n"
           "    end\n"
           "    local last\n"
           "    local function apply()\n"
           "        local other = plugged()\n"
           "        if other == last then return end\n"
           "        last = other\n"
           "        if other then\n"
           "            " + monitorLua(r) + "\n"
           "        else\n"
           "            " + monitorLua(alone) + "\n"
           "        end\n"
           "    end\n"
           "    apply()\n"
           "    hl.on(\"monitor.added\", apply)\n"
           "    hl.on(\"monitor.removed\", apply)\n"
           "end\n";
}

}  // namespace

std::string MonitorInfo::currentMode() const {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%dx%d@%.2f", width, height, refreshRate);
    return buf;
}

std::vector<MonitorInfo> parseMonitorsJson(const std::string& text) {
    std::vector<MonitorInfo> out;
    const json value = json::parse(text, nullptr, false);
    if (!value.is_array()) return out;
    // "mirrorOf" is "none", or the other monitor's id (or name) as text.
    std::map<std::string, std::string> names;
    for (const json& m : value) {
        if (!m.is_object()) continue;
        const std::string name = str(m, "name");
        if (name.empty()) continue;
        names[name] = name;
        if (m.contains("id")) names[std::to_string(static_cast<int>(num(m, "id", -1)))] = name;
    }
    for (const json& m : value) {
        if (!m.is_object()) continue;
        MonitorInfo info;
        info.name = str(m, "name");
        if (info.name.empty()) continue;
        info.description = str(m, "description");
        info.width = static_cast<int>(num(m, "width", 0));
        info.height = static_cast<int>(num(m, "height", 0));
        info.refreshRate = num(m, "refreshRate", 0);
        info.x = static_cast<int>(num(m, "x", 0));
        info.y = static_cast<int>(num(m, "y", 0));
        info.scale = num(m, "scale", 1);
        info.transform = static_cast<int>(num(m, "transform", 0));
        info.disabled = m.value("disabled", false);
        info.focused = m.value("focused", false);
        if (const auto source = names.find(str(m, "mirrorOf")); source != names.end()) info.mirrorOf = source->second;
        if (const auto it = m.find("availableModes"); it != m.end() && it->is_array()) {
            for (const json& mode : *it) {
                if (!mode.is_string()) continue;
                std::string s = mode.get<std::string>();
                if (s.size() > 2 && s.compare(s.size() - 2, 2, "Hz") == 0) s.resize(s.size() - 2);
                if (validMode(s) && std::find(info.modes.begin(), info.modes.end(), s) == info.modes.end()) {
                    info.modes.push_back(s);
                }
            }
        }
        out.push_back(std::move(info));
    }
    return out;
}

std::string modmaskText(int modmask) {
    static const std::pair<int, const char*> kMods[] = {{64, "SUPER"}, {4, "CTRL"}, {8, "ALT"}, {1, "SHIFT"},
                                                       {2, "CAPS"},   {16, "MOD2"}, {32, "MOD3"}, {128, "MOD5"}};
    std::string out;
    for (const auto& [bit, name] : kMods) {
        if (modmask & bit) out += std::string(out.empty() ? "" : " + ") + name;
    }
    return out;
}

std::vector<BindInfo> parseBindList(const std::string& text) {
    std::vector<BindInfo> out;
    const json value = json::parse(text, nullptr, false);
    if (!value.is_array()) return out;
    for (const json& b : value) {
        if (!b.is_object()) continue;
        BindInfo info;
        std::string key = str(b, "key");
        if (key.empty()) continue;
        if (key.size() == 1) key = upper(key);
        const std::string mods = modmaskText(static_cast<int>(num(b, "modmask", 0)));
        info.keys = mods.empty() ? key : mods + " + " + key;
        info.description = str(b, "description");
        info.dispatcher = str(b, "dispatcher");
        if (const auto it = b.find("arg"); it != b.end()) info.arg = it->is_string() ? it->get<std::string>() : it->dump();
        out.push_back(std::move(info));
    }
    return out;
}

std::vector<std::filesystem::path> defaultIconDirs(const std::filesystem::path& home,
                                                   const std::filesystem::path& dataHome) {
    return {home / ".icons", dataHome / "icons", "/usr/local/share/icons", "/usr/share/icons"};
}

std::vector<std::string> cursorThemes(const std::vector<std::filesystem::path>& iconDirs) {
    namespace fs = std::filesystem;
    std::set<std::string> names;
    for (const fs::path& dir : iconDirs) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = it->path().filename().string();
            if (name == "default" || !validCursorTheme(name)) continue;
            std::error_code e2;
            if (fs::is_directory(it->path() / "cursors", e2) || fs::is_directory(it->path() / "hyprcursors", e2)) {
                names.insert(name);
            }
            if (names.size() >= 256) break;  // bounded
        }
    }
    return {names.begin(), names.end()};
}

std::string mergeKbOptions(const std::string& others, const std::string& layoutSwitch) {
    std::vector<std::string> parts;
    for (const std::string& raw : split(others, ',')) {
        const std::string p = trim(raw);
        if (p.empty() || p.compare(0, 4, "grp:") == 0) continue;
        parts.push_back(p);
    }
    if (!trim(layoutSwitch).empty()) parts.push_back(trim(layoutSwitch));
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? "," : "") + parts[i];
    return out;
}

bool validLayoutList(const std::string& text) {
    return text.size() <= 128 && allOf(text, ",_-()");
}

bool validXkbOptions(const std::string& text) {
    return text.size() <= 256 && allOf(text, ",_-:()");
}

bool validCursorTheme(const std::string& text) {
    return !text.empty() && text.size() <= 96 && text[0] != '.' && text[0] != '-' && allOf(text, "_-. +");
}

bool validMonitorName(const std::string& text) {
    return !text.empty() && text.size() <= 64 && allOf(text, "_-");
}

bool validMode(const std::string& text) {
    if (text == "preferred" || text == "highres" || text == "highrr") return true;
    // WxH or WxH@R
    size_t i = 0;
    auto digits = [&](bool allowDot) {
        const size_t start = i;
        bool dot = false;
        while (i < text.size() && (std::isdigit(static_cast<unsigned char>(text[i])) || (allowDot && !dot && text[i] == '.'))) {
            if (text[i] == '.') dot = true;
            ++i;
        }
        return i > start && text[i - 1] != '.';
    };
    if (!digits(false) || i >= text.size() || text[i++] != 'x' || !digits(false)) return false;
    if (i == text.size()) return true;
    if (text[i++] != '@') return false;
    return digits(true) && i == text.size();
}

bool validPosition(const std::string& text) {
    if (text == "auto") return true;
    size_t i = 0;
    auto integer = [&] {
        if (i < text.size() && text[i] == '-') ++i;
        const size_t start = i;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) ++i;
        return i > start && i - start <= 6;
    };
    if (!integer() || i >= text.size() || text[i++] != 'x' || !integer()) return false;
    return i == text.size();
}

std::string luaQuote(const std::string& text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\0': out += "\\0"; break;
            default:
                if (c < 0x20 || c == 0x7f) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\%03d", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out + "\"";
}

std::vector<std::string> splitList(const std::string& text) {
    if (trim(text).empty()) return {};
    std::vector<std::string> out;
    for (const std::string& p : split(text, ',')) out.push_back(trim(p));
    return out;
}

XkbNames parseXkbNames(const std::string& baseLst) {
    XkbNames names;
    std::istringstream lines(baseLst);
    std::string line;
    std::string section;
    while (std::getline(lines, line)) {
        if (line.compare(0, 2, "! ") == 0) {
            section = trim(line.substr(2));
            continue;
        }
        const std::string t = trim(line);
        if (t.empty()) continue;
        const size_t end = t.find_first_of(" \t");
        if (end == std::string::npos) continue;
        const std::string name = t.substr(0, end);
        const std::string rest = trim(t.substr(end));
        if (section == "layout") {
            names.layouts[name] = rest;
        } else if (section == "variant") {
            // "phonetic        ru: Russian (phonetic)"
            const size_t colon = rest.find(':');
            if (colon == std::string::npos) continue;
            names.variants[rest.substr(0, colon) + ":" + name] = trim(rest.substr(colon + 1));
        }
    }
    return names;
}

std::string checkLayouts(const XkbNames& names, const std::string& layouts, const std::string& variants) {
    const std::vector<std::string> ls = splitList(layouts);
    const std::vector<std::string> vs = splitList(variants);
    if (ls.empty()) return {};
    if (!validLayoutList(layouts) || !validLayoutList(variants)) return "Use names like us,ru and ,phonetic";
    if (vs.size() > ls.size()) return "There are more variants than layouts";
    for (size_t i = 0; i < ls.size(); ++i) {
        if (ls[i].empty()) return "A layout is missing between the commas";
        if (!names.empty() && !names.layouts.count(ls[i])) return "Unknown layout: " + ls[i];
        if (i < vs.size() && !vs[i].empty() && !names.empty() && !names.variants.count(ls[i] + ":" + vs[i])) {
            return "Unknown variant for " + ls[i] + ": " + vs[i];
        }
    }
    return {};
}

std::string layoutLabel(const XkbNames& names, const std::string& layouts, const std::string& variants, size_t index) {
    const std::vector<std::string> ls = splitList(layouts);
    const std::vector<std::string> vs = splitList(variants);
    if (index >= ls.size()) return {};
    const std::string& layout = ls[index];
    if (index < vs.size() && !vs[index].empty()) {
        if (const auto it = names.variants.find(layout + ":" + vs[index]); it != names.variants.end()) return it->second;
        return layout + " (" + vs[index] + ")";
    }
    if (const auto it = names.layouts.find(layout); it != names.layouts.end()) return it->second;
    return layout;
}

std::string monitorLines(const std::string& settingsLua) {
    std::string out;
    std::istringstream lines(settingsLua);
    std::string line;
    while (std::getline(lines, line)) {
        // Indented ones too: the laptop screen's rules sit inside a function.
        if (const size_t at = line.find_first_not_of(' '); at != std::string::npos && line.compare(at, 11, "hl.monitor(") == 0) {
            out += line + "\n";
        }
    }
    return out;
}

std::string renderHyprSettings(const SettingsStore& config, const XkbNames* names) {
    std::ostringstream lua;
    lua << "-- Written by codenamemeep from its Settings app (keyboard, cursor, displays,\n"
           "-- keybinds); rewritten whenever those change. Loaded last by init.lua, so it\n"
           "-- wins over user.lua for what it sets. Put your own changes in user.lua.\n";

    // Keyboard: only what Settings has been told, so the rest of the config keeps its say.
    const std::string layout = trim(config.getString("hyprland.input.kbLayout"));
    const std::string variant = trim(config.getString("hyprland.input.kbVariant"));
    const json* others = config.find("hyprland.input.kbOptions");
    const json* layoutSwitch = config.find("hyprland.input.layoutSwitch");
    std::vector<std::string> input;
    const bool layoutOk = validLayoutList(layout) && validLayoutList(variant) &&
                          (!names || checkLayouts(*names, layout, variant).empty());
    if (!layout.empty() && layoutOk) {
        input.push_back("kb_layout = " + luaQuote(layout));
        input.push_back("kb_variant = " + luaQuote(variant));
    }
    if ((others && others->is_string()) || (layoutSwitch && layoutSwitch->is_string())) {
        const std::string sw = layoutSwitch && layoutSwitch->is_string() ? layoutSwitch->get<std::string>() : "";
        const std::string merged = mergeKbOptions(others && others->is_string() ? others->get<std::string>() : "", sw);
        if (validXkbOptions(merged)) input.push_back("kb_options = " + luaQuote(merged));
    }
    if (!input.empty()) {
        lua << "\nhl.config({ input = {\n";
        for (const std::string& line : input) lua << "    " << line << ",\n";
        lua << "} })\n";
    }

    // Cursor: the environment for apps started later, and hyprctl setcursor at
    // login after execs.lua's own.
    const std::string cursor = trim(config.getString("hyprland.cursor.theme"));
    if (validCursorTheme(cursor)) {
        const int size = std::clamp(config.getInt("hyprland.cursor.size", 24), 8, 256);
        const std::string q = luaQuote(cursor);
        const std::string s = luaQuote(std::to_string(size));
        // Also here: an installed env.lua is only replaced by install.sh.
        lua << "\n"
               "-- Cursor themes in ~/.local/share/icons: apps search XCURSOR_PATH, and the\n"
               "-- default built into Gentoo's libXcursor leaves that folder out.\n"
               "do\n"
               "    local home = os.getenv(\"HOME\") or \"\"\n"
               "    local mine = home .. \"/.local/share/icons\"\n"
               "    local path = os.getenv(\"XCURSOR_PATH\") or \"\"\n"
               "    if path == \"\" then\n"
               "        path = home .. \"/.icons:/usr/local/share/icons:/usr/share/icons:/usr/share/pixmaps:/usr/share/cursors/xorg-x11\"\n"
               "    end\n"
               "    if home ~= \"\" and not (\":\" .. path .. \":\"):find(\":\" .. mine .. \":\", 1, true) then\n"
               "        hl.env(\"XCURSOR_PATH\", mine .. \":\" .. path)\n"
               "    end\n"
               "end\n";
        lua << "\nhl.env(\"XCURSOR_THEME\", " << q << ")\nhl.env(\"XCURSOR_SIZE\", " << s << ")\n"
            << "hl.env(\"HYPRCURSOR_THEME\", " << q << ")\nhl.env(\"HYPRCURSOR_SIZE\", " << s << ")\n"
            << "hl.on(\"hyprland.start\", function()\n    hl.exec_cmd("
            << luaQuote("hyprctl setcursor '" + cursor + "' " + std::to_string(size)) << ")\nend)\n";
    }

    // Displays.
    bool monitorHeader = false;
    std::vector<MonitorRule> rules = monitorRules(config);
    sourceFromFastest(rules);
    std::vector<const MonitorRule*> panels;  // built-in ones that are off or a copy
    for (const MonitorRule& r : rules) {
        if (!validMonitorName(r.output)) continue;
        if (builtInPanel(r.output) && (r.disabled || !r.mirror.empty())) {
            panels.push_back(&r);
            continue;
        }
        if (!monitorHeader) {
            lua << "\n";
            monitorHeader = true;
        }
        lua << monitorLua(r) << "\n";
    }
    for (const MonitorRule* r : panels) lua << panelGuardLua(*r);

    // Keybinds.
    bool bindHeader = false;
    for (const UserBind& b : userBinds(config)) {
        if (!checkUserBind(b).empty()) continue;
        std::string dispatcher;
        if (b.action == "exec") dispatcher = "hl.dsp.exec_cmd(" + luaQuote(b.arg) + ")";
        else if (b.action == "shell") dispatcher = "hl.dsp.global(" + luaQuote("quickshell:" + b.arg) + ")";
        else if (b.action == "close") dispatcher = "hl.dsp.window.close()";
        else if (b.action == "float") dispatcher = "hl.dsp.window.float({ action = \"toggle\" })";
        else if (b.action == "fullscreen") dispatcher = "hl.dsp.window.fullscreen({ mode = \"fullscreen\", action = \"toggle\" })";
        else if (b.action == "maximize") dispatcher = "hl.dsp.window.fullscreen({ mode = \"maximized\", action = \"toggle\" })";
        else if (b.action == "pin") dispatcher = "hl.dsp.window.pin()";
        else continue;
        if (!bindHeader) {
            lua << "\n";
            bindHeader = true;
        }
        const std::string description = trim(b.description).empty() ? "Custom: " + b.keys : trim(b.description);
        lua << "hl.bind(" << luaQuote(normalizeBindKeys(b.keys)) << ", " << dispatcher
            << ", { description = " << luaQuote(description) << " })\n";
    }
    return lua.str();
}

}  // namespace codenamemeep
