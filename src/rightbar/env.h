// What the right sidebar's parts need from the daemon.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "bar/system.h"
#include "foundation/i18n.h"
#include "foundation/store.h"
#include "foundation/theme.h"
#include "services/bluez.h"
#include "services/brightness.h"
#include "services/idle.h"
#include "services/nightlight.h"
#include "notifications/popup.h"
#include "services/notifications.h"
#include "services/timer.h"
#include "services/wifi.h"

namespace codenamemeep {

class ToggleService;

// One list for every part: they share one Effects.
enum RightFx : unsigned {
    kRightNone,
    kRightHeader,
    kRightToggle,
    kRightToggleIcon,
    kRightToggleFx,
    kRightPanel,
    kRightSlider,
    kRightDialog,
    kRightWifi,
    kRightBluetooth,
    kRightNight,
    kRightVolume,
    kRightNotifications,
    kRightBottom,
    kRightCalendar,
    kRightTodo,
    kRightTimer,
};

struct RightEnv {
    const Theme& theme;
    const Translation& translation;
    SettingsStore& config;
    SettingsStore& persistent;
    const NetworkInfo& network;
    const BluetoothInfo& bluetooth;  // until Bluez has answered
    const AudioInfo& audio;
    const bool& oskOpen;
    IdleInhibit& idle;
    NightLight& nightLight;
    Brightness& brightness;
    Notifications& notifications;
    Wifi& wifi;
    Bluez& bluez;
    ToggleService& toggles;
    std::string screen;  // the output's name
    std::filesystem::path iconsDir;
    std::string distroIcon;
    std::filesystem::path shellDir;  // Quickshell.shellPath("")

    std::function<void()> close;  // sidebarRightOpen = false
    std::function<void()> openSettings;
    std::function<void()> openSession;
    std::function<void()> toggleKeyboard;  // oskOpen
    std::function<void()> toggleIdle;
    std::function<void(const std::vector<std::string>&)> spawn;           // execDetached
    std::function<void(const std::vector<std::string>&)> spawnAfterClose;  // the 300 ms delayedActionTimer
    std::function<void(bool sink)> toggleMute;
    std::function<void(bool sink, double volume)> setVolume;
    std::function<void()> requestPaste;
    std::function<NotificationPopup::Env()> notificationEnv;  // the list's icons and actions
    std::filesystem::path home;
    std::filesystem::path todoFile;  // Directories.todoPath
    TimerService* timer = nullptr;
    // DateTime.uptime's source; tests give a fixed one, since the redraw is
    // timed to the next minute of the real uptime.
    std::filesystem::path uptimeFile = "/proc/uptime";
};

}  // namespace codenamemeep
