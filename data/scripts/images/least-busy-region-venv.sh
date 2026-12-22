#!/usr/bin/env bash
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

VENV="${CODENAMEMEEP_VENV:-${ILLOGICAL_IMPULSE_VIRTUAL_ENV:-${XDG_STATE_HOME:-$HOME/.local/state}/codenamemeep/venv}}"
source "$(eval echo "$VENV")/bin/activate" || exit 1
"$SCRIPT_DIR/least_busy_region.py" "$@"
deactivate
