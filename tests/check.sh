#!/bin/bash
set -euo pipefail
tmp=$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/max-test.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
inc=${QT_HEADERS:-/usr/include/x86_64-linux-gnu/qt6}
libs=${MAX_LIBS:-/usr/lib/x86_64-linux-gnu}
flags=(-std=c++20 -O2 -Wall -Wextra -Werror -fPIC -I"$inc" -I"$inc/QtCore" -I"$inc/QtGui")
gcc -shared -fPIC -O2 -Wall -Wextra -Werror -o "$tmp/stub.so" netlink_stub.c -ldl
gcc -Wall -Wextra -Werror tests/locks.c -o "$tmp/locks" -pthread
LD_PRELOAD="$tmp/stub.so" "$tmp/locks"
g++ "${flags[@]}" -shared audio.cpp -o "$tmp/libmax-audio.so"
g++ "${flags[@]}" tests/audio.cpp -L"$libs" -Wl,--allow-shlib-undefined -l:libQt6Multimedia.so.6 -l:libQt6Core.so.6 -o "$tmp/audio"
python3 - "$tmp/input.wav" <<'PY'
import sys, wave
with wave.open(sys.argv[1], 'wb') as f:
    f.setparams((1, 2, 44100, 0, 'NONE', ''))
    f.writeframes(bytes(44100 * 2 * 3))
PY
if [[ $# -eq 1 ]]; then
    # Expand inside the sandbox.
    # shellcheck disable=SC2016
    timeout 60 flatpak run --user --filesystem="$tmp:ro" --command=sh "$1" -ec '
        export QT_MEDIA_BACKEND=ffmpeg QT_PLUGIN_PATH=/app/opt/max/plugins
        export LD_LIBRARY_PATH=/app/opt/max/lib64:$LD_LIBRARY_PATH
        export LD_PRELOAD=/app/lib/libnetlink-stub.so
        exec "$1/audio" "$1/input.wav"
    ' test "$tmp"
    exit
fi
timeout 45 env LD_PRELOAD="$tmp/stub.so" LD_LIBRARY_PATH="$libs:${LD_LIBRARY_PATH:-}" QT_MEDIA_BACKEND=ffmpeg "$tmp/audio" "$tmp/input.wav"
