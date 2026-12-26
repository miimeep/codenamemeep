#include "lock/locker.h"

#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wayland-client.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "bar/hyprland.h"
#include "bar/process.h"
#include "bar/system.h"
#include "cursor-shape-v1-client-protocol.h"
#include "ext-session-lock-v1-client-protocol.h"
#include "foundation/config.h"
#include "foundation/i18n.h"
#include "foundation/paths.h"
#include "foundation/sysinfo.h"
#include "foundation/theme.h"
#include "lock/auth.h"
#include "lock/view.h"
#include "services/wallpaper.h"
#include "ui/keyboard.h"
#include "ui/shm.h"

namespace codenamemeep {

namespace {

constexpr int kExitUnlocked = 0;
constexpr int kExitRefused = 2;  // no protocol, or another locker holds the session
constexpr int kExitBroken = 3;

constexpr const char* kBaseLst = "/usr/share/X11/xkb/rules/base.lst";

struct Locker;

struct LockOutput {
    Locker* locker = nullptr;
    uint32_t globalName = 0;
    wl_output* output = nullptr;
    int scale = 1;
    int transform = 0;
    int modeWidth = 0, modeHeight = 0;
    wl_surface* surface = nullptr;
    ext_session_lock_surface_v1* lockSurface = nullptr;
    wl_callback* frame = nullptr;
    ShmBufferSet buffers;
    int width = 0, height = 0;  // logical, from the configure
    bool dirty = false;
    std::unique_ptr<LockView> view;
    std::unique_ptr<WallpaperDecoder> decoder;
    cairo_surface_t* wallpaper = nullptr;
    Clock::time_point nextDraw{};

    ~LockOutput();
};

struct Locker {
    wl_display* display = nullptr;
    wl_compositor* compositor = nullptr;
    wl_shm* shm = nullptr;
    wl_seat* seat = nullptr;
    wl_keyboard* keyboard = nullptr;
    wl_pointer* pointer = nullptr;
    wp_cursor_shape_manager_v1* cursorShape = nullptr;
    wp_cursor_shape_device_v1* cursorDevice = nullptr;
    ext_session_lock_manager_v1* manager = nullptr;
    ext_session_lock_v1* lock = nullptr;
    bool locked = false;
    bool finished = false;
    bool done = false;  // unlocked by us
    std::vector<std::unique_ptr<LockOutput>> outputs;

    Paths paths = Paths::detect();
    Config config;
    Theme theme;
    Translation translation;
    std::unique_ptr<TextMeasurer> measurer;
    LockViewConfig viewConfig;
    LockModel model;
    LockStatus status;
    XkbKeyboard xkb;
    XkbState layout;
    std::string baseLst;

    LockOutput* keyboardFocus = nullptr;
    LockOutput* pointerFocus = nullptr;
    double pointerX = 0, pointerY = 0;
    int32_t repeatRate = 25, repeatDelay = 600;
    bool repeating = false;
    uint32_t repeatKey = 0;
    Clock::time_point repeatDue{};

    AuthProcess password;
    AuthProcess finger;
    ChildProcess fingerCheck;
    int fingerRetries = 0;
    Clock::time_point statusDue{};
    time_t minute = 0;

    void markAll() {
        for (auto& o : outputs) o->dirty = true;
    }
};

LockOutput::~LockOutput() {
    view.reset();
    if (wallpaper) cairo_surface_destroy(wallpaper);
    if (frame) wl_callback_destroy(frame);
    buffers.clear();
    if (lockSurface) ext_session_lock_surface_v1_destroy(lockSurface);
    if (surface) wl_surface_destroy(surface);
    if (output) wl_output_release(output);
}

// ---------------------------------------------------------------- actions

void closeAllWindows(const Locker& lk) {
    const nlohmann::json clients =
        nlohmann::json::parse(hyprlandRequest(lk.paths.runtimeDir, "j/clients"), nullptr, false);
    if (!clients.is_array()) return;
    for (const auto& client : clients) {
        const int pid = client.value("pid", -1);
        if (pid > 1 && pid != static_cast<int>(getpid())) spawnDetached({"kill", std::to_string(pid)});
    }
}

void powerAction(Locker& lk, LockAction action) {
    closeAllWindows(lk);
    const char* verb = action == LockAction::Reboot ? "reboot" : "poweroff";
    spawnDetached({"bash", "-c", std::string("systemctl ") + verb + " || loginctl " + verb});
}

// LockScreen.qml onUnlocked: a password-guarded power action leaves the screen
// locked; otherwise unlock, then keep the system awake if Ctrl asked.
void authenticated(Locker& lk) {
    if (lk.model.target() != LockAction::Unlock) {
        powerAction(lk, lk.model.target());
        return;
    }
    lk.finger.abort();
    ext_session_lock_v1_unlock_and_destroy(lk.lock);
    lk.lock = nullptr;
    wl_display_roundtrip(lk.display);  // the compositor has it before we exit
    if (lk.model.keepAwake()) spawnDetached({selfExecutable(), "idle", "on"});
    lk.done = true;
}

void startFingerprint(Locker& lk) {
    if (!lk.status.fingerprint || lk.finger.running()) return;
    lk.finger.start("fingerprint", (lk.paths.dataDir() / "lock" / "pam").string(), {});
}

void act(Locker& lk, LockRequest request) {
    switch (request) {
    case LockRequest::None: break;
    case LockRequest::Authenticate: {
        const bool keyring = lk.config.getBool("lock.security.unlockKeyring", true);
        if (!lk.password.start("password", keyring ? "--keyring" : "--no-keyring", lk.model.password())) {
            lk.model.authFailed(Clock::now());
        }
        break;
    }
    case LockRequest::Poweroff: powerAction(lk, LockAction::Poweroff); break;
    case LockRequest::Reboot: powerAction(lk, LockAction::Reboot); break;
    case LockRequest::Suspend: spawnDetached({"bash", "-c", "systemctl suspend || loginctl suspend"}); break;
    }
    lk.markAll();
}

// ---------------------------------------------------------------- drawing

void draw(Locker& lk, LockOutput& o);

void frameDone(void* data, wl_callback* callback, uint32_t) {
    auto& o = *static_cast<LockOutput*>(data);
    wl_callback_destroy(callback);
    o.frame = nullptr;
    if (o.view && o.view->animating(Clock::now())) o.dirty = true;
}
const wl_callback_listener kFrameListener = {frameDone};

void draw(Locker& lk, LockOutput& o) {
    if (!o.view || o.width <= 0 || o.height <= 0) return;
    ShmBuffer* buffer = o.buffers.acquire(lk.shm, o.width * o.scale, o.height * o.scale);
    if (!buffer) return;
    const auto now = Clock::now();
    cairo_surface_set_device_scale(buffer->surface, o.scale, o.scale);
    cairo_t* cr = cairo_create(buffer->surface);
    o.view->draw(cr, now);
    cairo_destroy(cr);
    cairo_surface_flush(buffer->surface);
    wl_surface_set_buffer_scale(o.surface, o.scale);
    wl_surface_attach(o.surface, buffer->buffer, 0, 0);
    wl_surface_damage_buffer(o.surface, 0, 0, buffer->width, buffer->height);
    o.frame = wl_surface_frame(o.surface);
    wl_callback_add_listener(o.frame, &kFrameListener, &o);
    wl_surface_commit(o.surface);
    buffer->busy = true;
    o.dirty = false;
    const int wait = o.view->timeoutMs(now);
    o.nextDraw = wait < 0 ? Clock::time_point::max() : now + std::chrono::milliseconds(wait);
}

// The wallpaper at a quarter of the screen when it will be blurred, decoded by
// the wallpaper helper so that locking does not wait for the picture.
void startWallpaper(Locker& lk, LockOutput& o) {
    WallpaperSource source = wallpaperSource(lk.config, (lk.paths.dataDir() / "wallpapers" / "default.jpg").string());
    const std::string configured = lk.config.getString("background.wallpaperPath");
    if (wallpaperIsVideo(configured)) source.path = lk.config.getString("background.thumbnailPath");
    if (source.path.empty()) return;
    const int shrink = lk.viewConfig.blur ? 4 : 1;
    o.decoder = std::make_unique<WallpaperDecoder>();
    if (!o.decoder->start(source.path, std::max(1, o.width * o.scale / shrink), std::max(1, o.height * o.scale / shrink),
                          source.zoom)) {
        o.decoder.reset();
    }
}

void takeWallpaper(Locker& lk, LockOutput& o) {
    const int shrink = lk.viewConfig.blur ? 4 : 1;
    const int w = std::max(1, o.width * o.scale / shrink);
    const int h = std::max(1, o.height * o.scale / shrink);
    const int fd = o.decoder->takeMemory();
    o.decoder.reset();
    if (fd < 0) return;
    const size_t size = static_cast<size_t>(w) * h * 4;
    struct stat st{};
    if (fstat(fd, &st) == 0 && static_cast<size_t>(st.st_size) == size) {
        void* memory = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (memory != MAP_FAILED) {
            cairo_surface_t* picture = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
            unsigned char* out = cairo_image_surface_get_data(picture);
            const int stride = cairo_image_surface_get_stride(picture);
            for (int y = 0; y < h; ++y) {
                std::memcpy(out + static_cast<ptrdiff_t>(y) * stride,
                            static_cast<const char*>(memory) + static_cast<size_t>(y) * w * 4, static_cast<size_t>(w) * 4);
            }
            cairo_surface_mark_dirty(picture);
            munmap(memory, size);
            // GaussianBlur { radius }: a deviation of (radius + 1) / 3.3333.
            if (lk.viewConfig.blur) {
                blurPicture(picture, (lk.viewConfig.blurRadius + 1) / 3.3333 * o.scale / shrink);
            }
            if (o.wallpaper) cairo_surface_destroy(o.wallpaper);
            o.wallpaper = picture;
            o.view->setWallpaper(picture, Clock::now());
            o.dirty = true;
        }
    }
    close(fd);
}

// ---------------------------------------------------------------- surfaces

void lockSurfaceConfigure(void* data, ext_session_lock_surface_v1* surface, uint32_t serial, uint32_t width,
                          uint32_t height) {
    auto& o = *static_cast<LockOutput*>(data);
    Locker& lk = *o.locker;
    ext_session_lock_surface_v1_ack_configure(surface, serial);
    const bool resized = static_cast<int>(width) != o.width || static_cast<int>(height) != o.height;
    o.width = static_cast<int>(width);
    o.height = static_cast<int>(height);
    o.view->setSize(o.width, o.height, o.scale);
    // The compositor waits for this buffer before it reports `locked`.
    if (o.frame) {
        wl_callback_destroy(o.frame);
        o.frame = nullptr;
    }
    draw(lk, o);
    if (resized) startWallpaper(lk, o);
}
const ext_session_lock_surface_v1_listener kLockSurfaceListener = {lockSurfaceConfigure};

void createSurface(Locker& lk, LockOutput& o) {
    if (!lk.lock || o.surface) return;
    o.surface = wl_compositor_create_surface(lk.compositor);
    o.view = std::make_unique<LockView>(lk.theme, *lk.measurer, lk.translation, lk.viewConfig, lk.model, lk.status);
    o.lockSurface = ext_session_lock_v1_get_lock_surface(lk.lock, o.surface, o.output);
    ext_session_lock_surface_v1_add_listener(o.lockSurface, &kLockSurfaceListener, &o);
}

void lockLocked(void* data, ext_session_lock_v1*) {
    static_cast<Locker*>(data)->locked = true;
}
void lockFinished(void* data, ext_session_lock_v1*) {
    static_cast<Locker*>(data)->finished = true;
}
const ext_session_lock_v1_listener kLockListener = {lockLocked, lockFinished};

// ---------------------------------------------------------------- input

LockOutput* outputOf(Locker& lk, wl_surface* surface) {
    for (auto& o : lk.outputs) {
        if (o->surface == surface) return o.get();
    }
    return nullptr;
}

void refreshLayout(Locker& lk) {
    if (parseDevicesJson(hyprlandRequest(lk.paths.runtimeDir, "j/devices"), lk.layout)) {
        resolveLayoutCode(lk.layout, lk.baseLst);
        lk.status.layout = lk.layout.currentLayoutCode;
        lk.markAll();
    }
}

void pressKey(Locker& lk, uint32_t key) {
    act(lk, lk.model.key(lk.xkb.keysym(key), lk.xkb.utf8(key), lk.xkb.modifiers(), Clock::now()));
}

void keymap(void* data, wl_keyboard*, uint32_t format, int fd, uint32_t size) {
    auto& lk = *static_cast<Locker*>(data);
    if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) lk.xkb.setKeymap(fd, size);
    else close(fd);
}
void keyboardEnter(void* data, wl_keyboard*, uint32_t, wl_surface* surface, wl_array*) {
    auto& lk = *static_cast<Locker*>(data);
    lk.keyboardFocus = outputOf(lk, surface);
}
void keyboardLeave(void* data, wl_keyboard*, uint32_t, wl_surface*) {
    auto& lk = *static_cast<Locker*>(data);
    lk.keyboardFocus = nullptr;
    lk.repeating = false;
}
void keyboardKey(void* data, wl_keyboard*, uint32_t, uint32_t, uint32_t key, uint32_t state) {
    auto& lk = *static_cast<Locker*>(data);
    if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
        if (lk.repeatKey == key) lk.repeating = false;
        return;
    }
    lk.repeating = lk.repeatRate > 0 && lk.xkb.repeats(key);
    lk.repeatKey = key;
    lk.repeatDue = Clock::now() + std::chrono::milliseconds(lk.repeatDelay);
    pressKey(lk, key);
}
void keyboardModifiers(void* data, wl_keyboard*, uint32_t, uint32_t depressed, uint32_t latched, uint32_t locked,
                       uint32_t group) {
    auto& lk = *static_cast<Locker*>(data);
    lk.xkb.updateModifiers(depressed, latched, locked, group);
    lk.model.setCtrl(lk.xkb.modifiers().ctrl);
    refreshLayout(lk);
    lk.markAll();
}
void keyboardRepeatInfo(void* data, wl_keyboard*, int32_t rate, int32_t delay) {
    auto& lk = *static_cast<Locker*>(data);
    lk.repeatRate = std::max(0, rate);
    lk.repeatDelay = std::max(0, delay);
}
const wl_keyboard_listener kKeyboardListener = {keymap,      keyboardEnter,     keyboardLeave,
                                                keyboardKey, keyboardModifiers, keyboardRepeatInfo};

void pointerEnter(void* data, wl_pointer*, uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y) {
    auto& lk = *static_cast<Locker*>(data);
    lk.pointerFocus = outputOf(lk, surface);
    lk.pointerX = wl_fixed_to_double(x);
    lk.pointerY = wl_fixed_to_double(y);
    if (lk.cursorShape) {
        if (!lk.cursorDevice) lk.cursorDevice = wp_cursor_shape_manager_v1_get_pointer(lk.cursorShape, lk.pointer);
        wp_cursor_shape_device_v1_set_shape(lk.cursorDevice, serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    }
}
void pointerLeave(void* data, wl_pointer*, uint32_t, wl_surface*) {
    auto& lk = *static_cast<Locker*>(data);
    if (lk.pointerFocus && lk.pointerFocus->view) {
        lk.pointerFocus->view->pointerLeave();
        lk.pointerFocus->dirty = true;
    }
    lk.pointerFocus = nullptr;
}
void pointerMotion(void* data, wl_pointer*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
    auto& lk = *static_cast<Locker*>(data);
    lk.pointerX = wl_fixed_to_double(x);
    lk.pointerY = wl_fixed_to_double(y);
    if (lk.pointerFocus && lk.pointerFocus->view) {
        lk.pointerFocus->view->pointerMotion(lk.pointerX, lk.pointerY);
        lk.pointerFocus->dirty = true;
    }
}
void pointerButton(void* data, wl_pointer*, uint32_t, uint32_t, uint32_t button, uint32_t state) {
    auto& lk = *static_cast<Locker*>(data);
    if (!lk.pointerFocus || !lk.pointerFocus->view || button != BTN_LEFT) return;
    LockView& view = *lk.pointerFocus->view;
    view.pointerMotion(lk.pointerX, lk.pointerY);
    if (state == WL_POINTER_BUTTON_STATE_PRESSED) view.press(lk.pointerX, lk.pointerY);
    else act(lk, view.release(lk.pointerX, lk.pointerY, Clock::now()));
    lk.markAll();
}
void pointerAxis(void*, wl_pointer*, uint32_t, uint32_t, wl_fixed_t) {}
void pointerFrame(void*, wl_pointer*) {}
void pointerAxisSource(void*, wl_pointer*, uint32_t) {}
void pointerAxisStop(void*, wl_pointer*, uint32_t, uint32_t) {}
void pointerAxisDiscrete(void*, wl_pointer*, uint32_t, int32_t) {}
const wl_pointer_listener kPointerListener = {pointerEnter,      pointerLeave,        pointerMotion,
                                              pointerButton,     pointerAxis,         pointerFrame,
                                              pointerAxisSource, pointerAxisStop,     pointerAxisDiscrete,
                                              nullptr,           nullptr,             nullptr};

void seatCapabilities(void* data, wl_seat* seat, uint32_t capabilities) {
    auto& lk = *static_cast<Locker*>(data);
    if ((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) && !lk.keyboard) {
        lk.keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(lk.keyboard, &kKeyboardListener, &lk);
    } else if (!(capabilities & WL_SEAT_CAPABILITY_KEYBOARD) && lk.keyboard) {
        wl_keyboard_release(lk.keyboard);
        lk.keyboard = nullptr;
        lk.repeating = false;
    }
    if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !lk.pointer) {
        lk.pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(lk.pointer, &kPointerListener, &lk);
    } else if (!(capabilities & WL_SEAT_CAPABILITY_POINTER) && lk.pointer) {
        if (lk.cursorDevice) wp_cursor_shape_device_v1_destroy(lk.cursorDevice);
        lk.cursorDevice = nullptr;
        wl_pointer_release(lk.pointer);
        lk.pointer = nullptr;
        lk.pointerFocus = nullptr;
    }
}
void seatName(void*, wl_seat*, const char*) {}
const wl_seat_listener kSeatListener = {seatCapabilities, seatName};

// ---------------------------------------------------------------- outputs

void outputGeometry(void* data, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*,
                    int32_t transform) {
    static_cast<LockOutput*>(data)->transform = transform;
}
void outputMode(void* data, wl_output*, uint32_t flags, int32_t width, int32_t height, int32_t) {
    auto& o = *static_cast<LockOutput*>(data);
    if (!(flags & WL_OUTPUT_MODE_CURRENT)) return;
    o.modeWidth = width;
    o.modeHeight = height;
}
void outputDone(void*, wl_output*) {}
void outputScale(void* data, wl_output*, int32_t factor) {
    auto& o = *static_cast<LockOutput*>(data);
    o.scale = std::max(1, factor);
    if (o.view && o.width > 0) {
        o.view->setSize(o.width, o.height, o.scale);
        o.dirty = true;
    }
}
void outputName(void*, wl_output*, const char*) {}
void outputDescription(void*, wl_output*, const char*) {}
const wl_output_listener kOutputListener = {outputGeometry, outputMode, outputDone,
                                            outputScale,    outputName, outputDescription};

void registryGlobal(void* data, wl_registry* registry, uint32_t name, const char* interface, uint32_t version) {
    auto& lk = *static_cast<Locker*>(data);
    const std::string i = interface;
    if (i == wl_compositor_interface.name) {
        lk.compositor = static_cast<wl_compositor*>(
            wl_registry_bind(registry, name, &wl_compositor_interface, std::min(version, 4u)));
    } else if (i == wl_shm_interface.name) {
        lk.shm = static_cast<wl_shm*>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (i == wl_seat_interface.name && !lk.seat && version >= 5) {
        lk.seat = static_cast<wl_seat*>(wl_registry_bind(registry, name, &wl_seat_interface, 5));
        wl_seat_add_listener(lk.seat, &kSeatListener, &lk);
    } else if (i == wp_cursor_shape_manager_v1_interface.name) {
        lk.cursorShape = static_cast<wp_cursor_shape_manager_v1*>(
            wl_registry_bind(registry, name, &wp_cursor_shape_manager_v1_interface, 1));
    } else if (i == ext_session_lock_manager_v1_interface.name) {
        lk.manager = static_cast<ext_session_lock_manager_v1*>(
            wl_registry_bind(registry, name, &ext_session_lock_manager_v1_interface, 1));
    } else if (i == wl_output_interface.name && version >= 4) {
        auto o = std::make_unique<LockOutput>();
        o->locker = &lk;
        o->globalName = name;
        o->output = static_cast<wl_output*>(wl_registry_bind(registry, name, &wl_output_interface, 4));
        wl_output_add_listener(o->output, &kOutputListener, o.get());
        lk.outputs.push_back(std::move(o));
        // Plugged in while locked (the view needs the loaded config).
        if (lk.lock) createSurface(lk, *lk.outputs.back());
    }
}
void registryRemove(void* data, wl_registry*, uint32_t name) {
    auto& lk = *static_cast<Locker*>(data);
    std::erase_if(lk.outputs, [&](const std::unique_ptr<LockOutput>& o) {
        if (o->globalName != name) return false;
        if (lk.pointerFocus == o.get()) lk.pointerFocus = nullptr;
        if (lk.keyboardFocus == o.get()) lk.keyboardFocus = nullptr;
        return true;
    });
}
const wl_registry_listener kRegistryListener = {registryGlobal, registryRemove};

// ---------------------------------------------------------------- loop

void readStatus(Locker& lk) {
    const BatteryInfo battery = readBatteryInfo();
    const bool low = battery.available && battery.percentage <= lk.config.getDouble("battery.low", 20) / 100;
    if (battery.available != lk.status.battery || battery.percentage != lk.status.percentage
        || battery.charging != lk.status.charging || low != lk.status.low) {
        lk.status.battery = battery.available;
        lk.status.percentage = battery.percentage;
        lk.status.charging = battery.charging;
        lk.status.low = low;
        lk.markAll();
    }
}

bool load(Locker& lk) {
    if (!lk.config.loadDefault(lk.paths)) return false;
    lk.theme.applyConfig(lk.config);
    if (!lk.theme.loadGenerated(lk.paths.generatedColorsFile())) {
        lk.theme.loadGenerated(lk.paths.dataDir() / "colors.default.json");
    }
    std::error_code ec;
    std::filesystem::path generated = lk.paths.configHome / "codenamemeep" / "translations";
    if (!std::filesystem::is_directory(generated, ec)) {
        generated = lk.paths.configHome / "illogical-impulse" / "translations";
    }
    lk.translation.load(lk.paths.translationsDir(), generated, languageFromConfig(lk.config));
    lk.measurer = std::make_unique<TextMeasurer>();
    lk.viewConfig = LockViewConfig::read(lk.config);
    lk.status.username = loadSystemInfo().username;
    std::ifstream in(kBaseLst);
    lk.baseLst.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

int msUntil(Clock::time_point now, Clock::time_point then) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(then - now).count();
    return static_cast<int>(std::clamp<long long>(ms + 1, 0, 60000));
}

// The screen itself: 0 once unlocked.
int runLockScreen() {
    const rlimit noCore{0, 0};
    setrlimit(RLIMIT_CORE, &noCore);
    Locker lk;
    lk.display = wl_display_connect(nullptr);
    if (!lk.display) return kExitBroken;
    wl_registry* registry = wl_display_get_registry(lk.display);
    wl_registry_add_listener(registry, &kRegistryListener, &lk);
    if (!load(lk)) return kExitBroken;
    wl_display_roundtrip(lk.display);
    if (!lk.compositor || !lk.shm || !lk.manager) {
        std::fputs("codenamemeep lock: the compositor offers no ext-session-lock-v1\n", stderr);
        return kExitRefused;
    }
    lk.lock = ext_session_lock_manager_v1_lock(lk.manager);
    ext_session_lock_v1_add_listener(lk.lock, &kLockListener, &lk);
    readStatus(lk);
    refreshLayout(lk);
    for (auto& o : lk.outputs) createSurface(lk, *o);
    lk.fingerCheck.start({"bash", "-c", "command -v fprintd-list >/dev/null && fprintd-list \"$(whoami)\""}, true);
    lk.statusDue = Clock::now() + std::chrono::seconds(5);
    lk.minute = std::time(nullptr) / 60;

    while (!lk.done) {
        wl_display_dispatch_pending(lk.display);
        if (lk.finished) {
            // Refused, or the compositor ended the lock: nothing left to guard.
            std::fputs("codenamemeep lock: the session is not ours to lock\n", stderr);
            return kExitRefused;
        }
        auto now = Clock::now();
        if (lk.repeating && now >= lk.repeatDue) {
            lk.repeatDue = now + std::chrono::milliseconds(1000 / std::max(1, lk.repeatRate));
            pressKey(lk, lk.repeatKey);
        }
        if (lk.model.tick(now)) lk.markAll();
        if (now >= lk.statusDue) {
            readStatus(lk);
            lk.statusDue = now + std::chrono::seconds(5);
        }
        if (const time_t minute = std::time(nullptr) / 60; minute != lk.minute) {
            lk.minute = minute;
            lk.markAll();
        }
        if (lk.done) break;
        for (auto& o : lk.outputs) {
            if (o->view && now >= o->nextDraw) o->dirty = true;
            if (o->dirty && !o->frame) draw(lk, *o);
        }

        while (wl_display_prepare_read(lk.display) != 0) wl_display_dispatch_pending(lk.display);
        if (wl_display_flush(lk.display) < 0 && errno != EAGAIN) {
            wl_display_cancel_read(lk.display);
            return kExitBroken;
        }
        std::vector<pollfd> fds{{wl_display_get_fd(lk.display), POLLIN, 0}};
        const size_t passwordAt = fds.size();
        if (lk.password.running()) fds.push_back({lk.password.fd(), POLLIN, 0});
        const size_t fingerAt = fds.size();
        if (lk.finger.running()) fds.push_back({lk.finger.fd(), POLLIN, 0});
        const size_t childrenAt = fds.size();
        if (lk.fingerCheck.running()) lk.fingerCheck.appendPollFds(fds);
        for (auto& o : lk.outputs) {
            if (o->decoder) o->decoder->appendPollFds(fds);
        }

        now = Clock::now();
        int timeout = msUntil(now, lk.statusDue);
        const auto consider = [&](int ms) {
            if (ms >= 0) timeout = std::min(timeout, ms);
        };
        consider(msUntil(now, Clock::time_point(now + std::chrono::seconds(60 - std::time(nullptr) % 60))));
        consider(lk.model.timeoutMs(now));
        if (lk.repeating) consider(msUntil(now, lk.repeatDue));
        for (auto& o : lk.outputs) {
            if (!o->view) continue;
            if (o->dirty && !o->frame && o->width > 0) consider(0);  // not before the first configure
            if (o->nextDraw != Clock::time_point::max() && !o->frame) consider(msUntil(now, o->nextDraw));
        }

        if (poll(fds.data(), fds.size(), timeout) < 0 && errno != EINTR) {
            wl_display_cancel_read(lk.display);
            return kExitBroken;
        }
        if (fds[0].revents & (POLLIN | POLLERR | POLLHUP)) {
            if (wl_display_read_events(lk.display) < 0) return kExitBroken;
        } else {
            wl_display_cancel_read(lk.display);
        }

        // Children, in the order their fds were appended. Before any event is
        // dispatched: that could add or remove outputs.
        size_t index = childrenAt;
        if (lk.fingerCheck.running() && lk.fingerCheck.dispatch(fds, index)) {
            lk.status.fingerprint = lk.fingerCheck.exitCode() == 0
                                    && lk.fingerCheck.takeOutput().find("Fingerprints for user") != std::string::npos;
            startFingerprint(lk);
            lk.markAll();
        }
        for (auto& o : lk.outputs) {
            if (o->decoder && o->decoder->running() && o->decoder->dispatch(fds, index)) takeWallpaper(lk, *o);
        }
        if (fingerAt > passwordAt && fds[passwordAt].revents) {
            if (const auto code = lk.password.finish()) {
                if (*code == kAuthOk) authenticated(lk);
                else lk.model.authFailed(Clock::now());
                lk.markAll();
            }
        }
        if (!lk.done && childrenAt > fingerAt && fds[fingerAt].revents) {
            if (const auto code = lk.finger.finish()) {
                if (*code == kAuthOk) authenticated(lk);
                else if (*code == kAuthUnavailable && ++lk.fingerRetries < 20) startFingerprint(lk);
            }
        }
    }
    return kExitUnlocked;
}

}  // namespace

int lockMain() {
    const Paths paths = Paths::detect();
    const char* display = std::getenv("WAYLAND_DISPLAY");
    const std::string name = std::string("codenamemeep-lock-") + (display ? display : "wayland-0") + ".lock";
    const int guard = open((paths.runtimeDir / std::filesystem::path(name).filename()).c_str(),
                           O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (guard >= 0 && flock(guard, LOCK_EX | LOCK_NB) != 0) return 0;  // already on screen

    {
        Config config;
        if (config.loadDefault(paths) && config.getBool("lock.useHyprlock", false)) {
            execlp("hyprlock", "hyprlock", static_cast<char*>(nullptr));
            // Not installed: lock with our own rather than not at all.
        }
    }

    for (int attempt = 0; attempt < 5; ++attempt) {
        const pid_t child = fork();
        if (child < 0) return runLockScreen();
        if (child == 0) _exit(runLockScreen());
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
        if (WIFEXITED(status) && (WEXITSTATUS(status) == kExitUnlocked || WEXITSTATUS(status) == kExitRefused)) {
            return WEXITSTATUS(status);
        }
        std::fputs("codenamemeep lock: the lock screen died; starting it again\n", stderr);
        sleep(1);
    }
    return kExitBroken;
}

}  // namespace codenamemeep
