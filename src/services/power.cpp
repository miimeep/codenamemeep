#include "services/power.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <system_error>

#include "foundation/hyprsettings.h"  // luaQuote

namespace codenamemeep {

namespace fs = std::filesystem;

namespace {

std::string firstLine(const fs::path& file) {
    std::ifstream in(file);
    std::string line;
    std::getline(in, line);
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
    return line;
}

std::vector<std::string> entries(const fs::path& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        names.push_back(it->path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool isCard(const std::string& name) {
    return name.size() > 4 && name.starts_with("card") &&
           std::all_of(name.begin() + 4, name.end(), [](unsigned char c) { return std::isdigit(c); });
}

}  // namespace

const char* powerModeName(PowerMode mode) {
    switch (mode) {
        case PowerMode::Saver: return "saver";
        case PowerMode::Performance: return "performance";
        case PowerMode::Balanced: break;
    }
    return "balanced";
}

std::optional<PowerMode> parsePowerMode(const std::string& name) {
    for (const PowerMode mode : {PowerMode::Saver, PowerMode::Balanced, PowerMode::Performance}) {
        if (name == powerModeName(mode)) return mode;
    }
    return std::nullopt;
}

bool isLaptop(const fs::path& sys) {
    for (const std::string& name : entries(sys / "class" / "power_supply")) {
        // BAT0, BAT1, ...: not a wireless mouse's hidpp_battery_0.
        if (name.starts_with("BAT") && firstLine(sys / "class" / "power_supply" / name / "type") == "Battery") return true;
    }
    // SMBIOS: portable, laptop, notebook, hand held, sub notebook, tablet, convertible, detachable.
    const std::string chassis = firstLine(sys / "class" / "dmi" / "id" / "chassis_type");
    for (const char* portable : {"8", "9", "10", "11", "14", "30", "31", "32"}) {
        if (chassis == portable) return true;
    }
    return false;
}

Machine detectMachine(const fs::path& sys) {
    Machine machine;
    machine.laptop = isLaptop(sys);
    const fs::path drm = sys / "class" / "drm";
    const std::vector<std::string> names = entries(drm);
    for (const std::string& name : names) {
        if (!isCard(name)) continue;
        const fs::path device = drm / name / "device";
        Gpu gpu;
        gpu.card = name;
        gpu.vendor = firstLine(device / "vendor");
        gpu.device = firstLine(device / "device");
        if (gpu.vendor.empty()) continue;  // not a PCI device
        gpu.bootVga = firstLine(device / "boot_vga") == "1";
        std::error_code ec;
        gpu.driver = fs::read_symlink(device / "driver", ec).filename().string();
        for (const std::string& connector : names) {
            if (connector.starts_with(name + "-eDP") || connector.starts_with(name + "-LVDS") ||
                connector.starts_with(name + "-DSI")) {
                gpu.panel = true;
            }
        }
        machine.gpus.push_back(std::move(gpu));
    }
    return machine;
}

const Gpu* Machine::integrated() const {
    if (gpus.size() < 2) return nullptr;
    // The one wired to the built-in screen; in a mux's other position, Intel, then the boot GPU.
    for (const Gpu& gpu : gpus) {
        if (gpu.vendor == "0x8086" && gpu.panel) return &gpu;
    }
    for (const Gpu& gpu : gpus) {
        if (gpu.vendor == "0x8086" && gpu.bootVga) return &gpu;
    }
    for (const Gpu& gpu : gpus) {
        if (gpu.panel && gpu.vendor != "0x10de") return &gpu;
    }
    for (const Gpu& gpu : gpus) {
        if (gpu.bootVga && gpu.vendor != "0x10de") return &gpu;
    }
    return nullptr;
}

const Gpu* Machine::discrete() const {
    const Gpu* own = integrated();
    if (!own) return nullptr;
    for (const Gpu& gpu : gpus) {
        if (&gpu != own) return &gpu;
    }
    return nullptr;
}

std::vector<std::pair<std::string, std::string>> gpuEnvironment(const Machine& machine, PowerMode mode,
                                                                const fs::path& usrShare) {
    const Gpu* dgpu = machine.discrete();
    if (!dgpu) return {};
    const bool fast = mode == PowerMode::Performance;
    const bool saver = mode == PowerMode::Saver;
    const bool nvidia = dgpu->vendor == "0x10de";
    const bool proprietary = nvidia && dgpu->driver != "nouveau";
    // Every mode names every variable: a Hyprland reload cannot unset one.
    std::vector<std::pair<std::string, std::string>> env = {
        {"DRI_PRIME", fast && !proprietary ? "1" : "0"},
        {"__NV_PRIME_RENDER_OFFLOAD", fast && proprietary ? "1" : "0"},
        {"__VK_LAYER_NV_optimus", fast && proprietary ? "NVIDIA_only" : saver ? "non_NVIDIA_only" : ""},
        {"__GLX_VENDOR_LIBRARY_NAME", fast && proprietary ? "nvidia" : "mesa"},
    };
    // Vulkan and EGL loaders open every driver they find, which wakes the card.
    const char* dgpuDriver = nvidia ? "*nvidia*,*nouveau*"
                             : dgpu->vendor == "0x1002" && machine.integrated()->vendor != "0x1002" ? "*radeon*"
                                                                                                    : "";
    env.emplace_back("VK_LOADER_DRIVERS_DISABLE", saver ? dgpuDriver : "");
    if (proprietary) {
        const fs::path vendors = usrShare / "glvnd" / "egl_vendor.d";
        std::error_code ec;
        if (fs::exists(vendors / "50_mesa.json", ec) && fs::exists(vendors / "10_nvidia.json", ec)) {
            const std::string mesa = (vendors / "50_mesa.json").string();
            env.emplace_back("__EGL_VENDOR_LIBRARY_FILENAMES",
                             saver ? mesa : (vendors / "10_nvidia.json").string() + ":" + mesa);
        }
    }
    return env;
}

std::string powerSettingsLua(const Machine& machine, PowerMode mode, const fs::path& usrShare) {
    std::string out = std::string("\n-- power: ") + powerModeName(mode) + "\n";
    const Gpu* own = machine.integrated();
    const Gpu* dgpu = machine.discrete();
    if (!own || !dgpu) return out;
    const auto env = gpuEnvironment(machine, mode, usrShare);
    if (mode == PowerMode::Balanced) {
        // Only over what a profile set earlier in this session (DRI_PRIME is in all of them).
        out += "if os.getenv(\"DRI_PRIME\") then\n";
        for (const auto& [name, value] : env) out += "  hl.env(" + luaQuote(name) + ", " + luaQuote(value) + ")\n";
        return out + "end\n";
    }
    for (const auto& [name, value] : env) out += "hl.env(" + luaQuote(name) + ", " + luaQuote(value) + ")\n";
    // Card numbers move between boots, so they are looked up as Hyprland starts.
    out += R"(do
  local function read(path)
    local f = io.open(path, "r")
    if not f then return nil end
    local line = f:read("l")
    f:close()
    return line
  end
  local function card(vendor, device)
    for i = 0, 15 do
      local dir = "/sys/class/drm/card" .. i .. "/device/"
      if read(dir .. "vendor") == vendor and read(dir .. "device") == device then return i end
    end
  end
)";
    out += "  local own = card(" + luaQuote(own->vendor) + ", " + luaQuote(own->device) + ")\n";
    out += "  local dgpu = card(" + luaQuote(dgpu->vendor) + ", " + luaQuote(dgpu->device) + ")\n";
    if (mode == PowerMode::Performance) {
        out += R"(  if own and dgpu then hl.env("AQ_DRM_DEVICES", "/dev/dri/card" .. dgpu .. ":/dev/dri/card" .. own) end
end
)";
    } else {
        out += R"(  -- The discrete GPU only when a screen is plugged into it at login, or that screen stays dark.
  local external = false
  for _, kind in ipairs({ "HDMI-A-", "DP-", "DVI-D-", "DVI-I-" }) do
    for n = 1, 8 do
      if dgpu and read("/sys/class/drm/card" .. dgpu .. "-" .. kind .. n .. "/status") == "connected" then external = true end
    end
  end
  if own then
    hl.env("AQ_DRM_DEVICES", "/dev/dri/card" .. own .. (external and ":/dev/dri/card" .. dgpu or ""))
  end
end
)";
    }
    return out;
}

std::string powerModeIn(const std::string& settingsLua) {
    for (const char* mode : {"saver", "balanced", "performance"}) {
        if (settingsLua.find(std::string("\n-- power: ") + mode + "\n") != std::string::npos) return mode;
    }
    return {};
}

fs::path gpuKeptAwake(const Machine& machine, const fs::path& sys) {
    const Gpu* dgpu = machine.discrete();
    if (!dgpu) return {};
    const fs::path control = sys / "class" / "drm" / dgpu->card / "device" / "power" / "control";
    return firstLine(control) == "on" ? control : fs::path{};
}

}  // namespace codenamemeep
