// The laptop power profiles (services/power.h) against a made-up /sys.
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>

#include "services/power.h"

namespace fs = std::filesystem;
using namespace codenamemeep;

static int failures = 0;
#define CHECK(expr)                                                        \
    do {                                                                   \
        if (!(expr)) {                                                     \
            std::cerr << "FAIL line " << __LINE__ << ": " << #expr << "\n"; \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text << "\n";
}

static void card(const fs::path& sys, const std::string& name, const std::string& vendor, const std::string& driver,
                 bool boot, const std::string& connector) {
    const fs::path device = sys / "class/drm" / name / "device";
    write(device / "vendor", vendor);
    write(device / "device", "0x1234");
    write(device / "boot_vga", boot ? "1" : "0");
    fs::create_directories(sys / "drivers" / driver);
    fs::create_directory_symlink(sys / "drivers" / driver, device / "driver");
    write(sys / "class/drm" / (name + "-" + connector) / "status", "disconnected");
}

static std::map<std::string, std::string> asMap(const std::vector<std::pair<std::string, std::string>>& env) {
    return {env.begin(), env.end()};
}

int main() {
    const fs::path root = fs::temp_directory_path() / ("codenamemeep-power-" + std::to_string(getpid()));
    fs::remove_all(root);

    // A desktop: a wireless mouse's battery is not the machine's.
    const fs::path desktop = root / "desktop";
    write(desktop / "class/dmi/id/chassis_type", "3");
    write(desktop / "class/power_supply/hidpp_battery_0/type", "Battery");
    CHECK(!isLaptop(desktop));
    write(desktop / "class/power_supply/BAT0/type", "Battery");
    CHECK(isLaptop(desktop));

    // Intel panel plus an NVIDIA card that has the HDMI port, NVIDIA listed first.
    const fs::path sys = root / "sys";
    write(sys / "class/dmi/id/chassis_type", "10");
    card(sys, "card0", "0x10de", "nvidia", false, "HDMI-A-1");
    card(sys, "card1", "0x8086", "i915", true, "eDP-1");
    write(root / "share/glvnd/egl_vendor.d/50_mesa.json", "{}");
    write(root / "share/glvnd/egl_vendor.d/10_nvidia.json", "{}");
    const Machine m = detectMachine(sys);
    CHECK(m.laptop && m.gpus.size() == 2);
    CHECK(m.integrated() && m.integrated()->vendor == "0x8086");
    CHECK(m.discrete() && m.discrete()->vendor == "0x10de" && m.discrete()->driver == "nvidia");

    auto saver = asMap(gpuEnvironment(m, PowerMode::Saver, root / "share"));
    auto fast = asMap(gpuEnvironment(m, PowerMode::Performance, root / "share"));
    CHECK(saver["__NV_PRIME_RENDER_OFFLOAD"] == "0" && fast["__NV_PRIME_RENDER_OFFLOAD"] == "1");
    CHECK(saver["__GLX_VENDOR_LIBRARY_NAME"] == "mesa" && fast["__GLX_VENDOR_LIBRARY_NAME"] == "nvidia");
    CHECK(saver["VK_LOADER_DRIVERS_DISABLE"] == "*nvidia*,*nouveau*" && fast["VK_LOADER_DRIVERS_DISABLE"].empty());
    CHECK(saver["__EGL_VENDOR_LIBRARY_FILENAMES"].find("nvidia") == std::string::npos);
    CHECK(saver.size() == fast.size());  // a reload cannot unset a variable
    // Balanced forces nothing: both GPUs' drivers stay visible, no compositor order.
    auto usual = asMap(gpuEnvironment(m, PowerMode::Balanced, root / "share"));
    CHECK(usual.size() == fast.size() && usual["VK_LOADER_DRIVERS_DISABLE"].empty() && usual["__VK_LAYER_NV_optimus"].empty());
    CHECK(usual["__NV_PRIME_RENDER_OFFLOAD"] == "0" && usual["__EGL_VENDOR_LIBRARY_FILENAMES"].find("nvidia") != std::string::npos);
    const std::string neutral = powerSettingsLua(m, PowerMode::Balanced, root / "share");
    CHECK(powerModeIn(neutral) == "balanced" && neutral.find("AQ_DRM") == std::string::npos);
    CHECK(neutral.find("if os.getenv(\"DRI_PRIME\")") != std::string::npos);
    CHECK(parsePowerMode("balanced") == PowerMode::Balanced && !parsePowerMode("turbo"));

    const std::string lua = powerSettingsLua(m, PowerMode::Performance, root / "share");
    CHECK(powerModeIn(lua) == "performance" && powerModeIn("hl.env(\"A\", \"b\")\n").empty());
    CHECK(lua.find("/dev/dri/card0\"") == std::string::npos);  // no card number written out

    // Run the generated Lua as Hyprland would, on this fake /sys.
    if (std::system("command -v lua >/dev/null 2>&1") == 0) {
        const auto devices = [&](PowerMode mode) {
            std::string text = powerSettingsLua(m, mode, root / "share");
            const std::string real = "/sys/class";
            const std::string fake = (sys / "class").string();
            for (size_t at = 0; (at = text.find(real, at)) != std::string::npos; at += fake.size()) {
                text.replace(at, real.size(), fake);
            }
            std::ofstream(root / "run.lua") << "local seen = ''\nhl = { env = function(n, v) if n == 'AQ_DRM_DEVICES' then "
                                               "seen = v end end }\n"
                                            << text << "io.write(seen)\n";
            const std::string command = "lua '" + (root / "run.lua").string() + "' >'" + (root / "out").string() + "'";
            CHECK(std::system(command.c_str()) == 0);
            std::string out;
            std::ifstream(root / "out") >> out;
            return out;
        };
        CHECK(devices(PowerMode::Performance) == "/dev/dri/card0:/dev/dri/card1");
        CHECK(devices(PowerMode::Balanced).empty());  // and it is valid Lua
        CHECK(devices(PowerMode::Saver) == "/dev/dri/card1");
        write(sys / "class/drm/card0-HDMI-A-1/status", "connected");
        CHECK(devices(PowerMode::Saver) == "/dev/dri/card1:/dev/dri/card0");
    }

    write(sys / "class/drm/card0/device/power/control", "on");
    CHECK(!gpuKeptAwake(m, sys).empty());
    write(sys / "class/drm/card0/device/power/control", "auto");
    CHECK(gpuKeptAwake(m, sys).empty());

    // AMD APU plus AMD card; one GPU gets the profile line and nothing else.
    const fs::path amd = root / "amd";
    card(amd, "card0", "0x1002", "amdgpu", false, "DP-1");
    card(amd, "card1", "0x1002", "amdgpu", true, "eDP-1");
    const Machine a = detectMachine(amd);
    CHECK(a.integrated() && a.integrated()->card == "card1" && a.discrete()->card == "card0");
    CHECK(asMap(gpuEnvironment(a, PowerMode::Performance))["DRI_PRIME"] == "1");
    const fs::path one = root / "one";
    card(one, "card0", "0x8086", "i915", true, "eDP-1");
    CHECK(!detectMachine(one).discrete() && gpuEnvironment(detectMachine(one), PowerMode::Saver).empty());
    CHECK(powerSettingsLua(detectMachine(one), PowerMode::Saver) == "\n-- power: saver\n");

    if (failures) return 1;
    fs::remove_all(root);
    std::cout << "power: all checks passed\n";
    return 0;
}
