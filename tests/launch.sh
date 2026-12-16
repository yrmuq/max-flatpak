#!/bin/bash
set -euo pipefail
app=ru.max.Unofficial
log=$(mktemp)
trap 'flatpak kill "$app" 2>/dev/null || true; cat "$log"; rm -f "$log"' EXIT
flatpak run --user --env=QT_QPA_PLATFORM=wayland "$app" >"$log" 2>&1 &
pid=$!
for _ in {1..60}; do
    kill -0 "$pid" || break
    if window=$(xdotool search --onlyvisible --class '^max$' | head -1) && [[ -n "$window" ]]; then
        xprop -id "$window" WM_CLASS
        sleep 5
        kill -0 "$pid"
        if grep -Eq 'MAX-[AS]0[12]|symbol lookup error|cannot be preloaded|error while loading shared libraries' "$log"; then
            exit 1
        fi
        exit 0
    fi
    sleep 1
done
xwininfo -root -tree
echo 'MAX-S03: no visible MAX window' >&2
exit 1
