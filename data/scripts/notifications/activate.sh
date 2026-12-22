#!/bin/sh
# D-Bus activation for org.freedesktop.Notifications, linked from
# ~/.local/share/dbus-1/services by install.sh. User service files take
# precedence over /usr/share ones, so an app that notifies before the shell
# owns the name no longer starts Plasma's, mako's, dunst's or swaync's server
# (whose plain popups would then stay in charge for the whole session).
here=$(cd "$(dirname "$0")" && pwd)
bin=$here/../../../../bin/codenamemeep
if [ -n "$HYPRLAND_INSTANCE_SIGNATURE" ] || [ "$XDG_CURRENT_DESKTOP" = Hyprland ]; then
    # codenamemeep takes the name itself once it is up; this only covers the
    # time before it starts (or after a crash).
    pgrep -u "$(id -u)" -x codenamemeep >/dev/null && exit 0
    [ -x "$bin" ] && [ -n "$WAYLAND_DISPLAY" ] && exec "$bin"
    exit 0
fi
# Other desktops: start what the system's own activation file names.
for file in /usr/share/dbus-1/services/*.service; do
    grep -qx 'Name=org.freedesktop.Notifications' "$file" 2>/dev/null || continue
    cmd=$(sed -n 's/^Exec=//p' "$file" | head -n1)
    [ -n "$cmd" ] && exec sh -c "exec $cmd"
done
exit 0
