#!/bin/bash
# Keep the installed Flatpak available, but give each test a new home and runtime.
set -euo pipefail
if [[ ${1:-} == --require ]]; then
    if [[ -z ${MAX_TEST_PROFILE:-} || $HOME != "$MAX_TEST_PROFILE/home" ||
          ${XDG_RUNTIME_DIR:-} != "$MAX_TEST_PROFILE/run" ||
          ${PULSE_SERVER:-} != "unix:$MAX_TEST_PROFILE/p/native" ||
          ! -S "$MAX_TEST_PROFILE/p/native" ]]; then
        echo "MAX-T04: missing isolated test profile" >&2
        exit 1
    fi
    return
fi
profile=$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/max.XXXXXXXX")
export MAX_TEST_PROFILE="$profile"
export FLATPAK_USER_DIR="${FLATPAK_USER_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/flatpak}"
export HOME="$profile/home" XDG_RUNTIME_DIR="$profile/run"
export XDG_DATA_HOME="$HOME/.local/share" XDG_CONFIG_HOME="$HOME/.config"
export XDG_CACHE_HOME="$HOME/.cache" XDG_STATE_HOME="$HOME/.local/state"
export PULSE_RUNTIME_PATH="$profile/p" PULSE_STATE_PATH="$profile/state"
export PULSE_SERVER="unix:$PULSE_RUNTIME_PATH/native"
export PIPEWIRE_REMOTE=max-audio-test
export DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/disabled"
pulse_pid=
cleanup_session() {
    if [[ -n ${pulse_pid:-} ]]; then
        kill "$pulse_pid" 2>/dev/null || true
        wait "$pulse_pid" || true
    fi
    rm -rf -- "$profile"
}
trap cleanup_session EXIT
mkdir -m 700 "$HOME" "$XDG_RUNTIME_DIR" "$PULSE_RUNTIME_PATH"
pulseaudio --daemonize=no --use-pid-file=false --exit-idle-time=120 -n \
    --load=module-native-protocol-unix --load="module-null-sink sink_name=max_test" &
pulse_pid=$!
for _ in {1..100}; do
    [[ -S "$PULSE_RUNTIME_PATH/native" ]] && break
    kill -0 "$pulse_pid" 2>/dev/null || break
    sleep .05
done
if ! pactl list short sinks | grep -qw max_test; then
    echo "MAX-T01: private test sink unavailable" >&2
    exit 1
fi
