#!/bin/bash
set -euo pipefail
tmp=$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/max-locks.XXXXXXXX")
trap 'rm -r -- "$tmp"' EXIT
stub=$(realpath -e "$1")
cc=(gcc -Wall -Wextra -Werror -O2 -pthread)
"${cc[@]}" -shared -fPIC tests/locks-helper.c -o "$tmp/helper.so"
"${cc[@]}" -shared -fPIC tests/locks-shim.c -o "$tmp/shim.so" -ldl
"${cc[@]}" -shared -fPIC tests/locks-qt.c -Wl,-soname,libQt6Multimedia.so.6 -o "$tmp/libQt6Multimedia.so.6"
"${cc[@]}" -shared -fPIC "-DMAX_EXECUTABLE=\"$tmp/max\"" netlink_stub.c -ldl -o "$tmp/preload.so"
driver=(tests/locks.c -L"$tmp" -l:helper.so "-Wl,-rpath,\$ORIGIN" -ldl)
"${cc[@]}" "${driver[@]}" -o "$tmp/other"
timeout 10 env LD_PRELOAD="$stub" "$tmp/other" native
timeout 10 env LD_PRELOAD="$tmp/preload.so" "$tmp/other" native
check_output() {
    local expected=$1
    shift
    if ! timeout 10 env "$@" 2>"$tmp/result" || ! grep -q "$expected" "$tmp/result"; then
        cat "$tmp/result" >&2
        exit 1
    fi
}
for style in -fplt -fno-plt; do
    "${cc[@]}" "$style" "${driver[@]}" -o "$tmp/max"
    check_output MAX-L02 LD_PRELOAD="$tmp/preload.so" "$tmp/max" max
    check_output MAX-L01 LD_PRELOAD="$tmp/preload.so:$tmp/shim.so" "$tmp/max" errors
done
audio=(LD_LIBRARY_PATH="$tmp" LD_PRELOAD="$stub" "$tmp/other")
check_output MAX-A02 "${audio[@]}" missing
timeout 10 env "${audio[@]}" local
check_output MAX-A01 "${audio[@]}" global
