#!/bin/sh
set -eu

MAX_BIN=/app/opt/max/bin/max

if [ ! -x "$MAX_BIN" ]; then
    echo "MAX-S01: MAX binary not found at $MAX_BIN" >&2
    exit 1
fi

export QT_QPA_PLATFORM=xcb

# Host session manager is not reachable from the sandbox.
unset SESSION_MANAGER || true

for lib in libnetlink-stub.so libmax-audio.so; do
    if [ ! -r "/app/lib/$lib" ]; then
        echo "MAX-S02: Missing wrapper library $lib" >&2
        exit 1
    fi
done
export LD_PRELOAD="/app/lib/libnetlink-stub.so${LD_PRELOAD:+:$LD_PRELOAD}"

exec "$MAX_BIN" "$@"
