#!/bin/bash
set -euo pipefail
app=ru.max.Unofficial
source tests/audio-session.sh --require
log="$MAX_TEST_PROFILE/launch.log"
instance="$MAX_TEST_PROFILE/instance"
pid=
cleanup_launch() {
    if [[ -n ${pid:-} ]]; then
        if kill -0 "$pid" 2>/dev/null && [[ -s $instance && $(<"$instance") =~ ^[0-9]+$ ]]; then
            flatpak kill "$(<"$instance")" 2>/dev/null || true
        fi
        kill "$pid" 2>/dev/null || true
        wait "$pid" || true
    fi
    kill "$keyring_pid" 2>/dev/null || true
    wait "$keyring_pid" || true
}
export GNOME_KEYRING_CONTROL="$XDG_RUNTIME_DIR/keyring"
mkdir -m 700 "$GNOME_KEYRING_CONTROL"
openssl rand -hex 24 | gnome-keyring-daemon --foreground --unlock --components=secrets \
    --control-directory="$GNOME_KEYRING_CONTROL" &
keyring_pid=$!
trap cleanup_launch EXIT
if ! gdbus wait --session --timeout=10 org.freedesktop.secrets ||
   ! printf '%s' smoke | timeout 10 secret-tool store --label=MAX-CI app max-test ||
   [[ $(timeout 10 secret-tool lookup app max-test) != smoke ]]; then
    echo "MAX-T03: isolated Secret Service failed" >&2
    exit 1
fi
secret-tool clear app max-test

flatpak run --user --instance-id-fd=3 --env=QT_QPA_PLATFORM=wayland "$app" \
    3>"$instance" >"$log" 2>&1 &
pid=$!
for _ in {1..60}; do
    kill -0 "$pid" || break
    if window=$(xdotool search --onlyvisible --class '^max$' | head -1) && [[ -n "$window" ]]; then
        xprop -id "$window" WM_CLASS
        sleep 5
        kill -0 "$pid"
        if grep -E 'MAX-[AS][0-9]{2}|symbol lookup error|cannot be preloaded|error while loading shared libraries' "$log"; then
            exit 1
        fi
        exit 0
    fi
    sleep 1
done
xwininfo -root -tree
echo 'MAX-S03: no visible MAX window' >&2
exit 1
