#!/usr/bin/env bash
# sudo -A asks here when the updater has no terminal (SUDO_ASKPASS).
prompt=${1:-Password for the codenamemeep update}
if command -v zenity >/dev/null 2>&1; then exec zenity --password --title="$prompt"; fi
exec kdialog --password "$prompt"
