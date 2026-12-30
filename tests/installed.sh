#!/bin/bash
set -euo pipefail
source tests/audio-session.sh
dbus-run-session -- bash tests/check.sh ru.max.Unofficial
xvfb-run -a dbus-run-session -- bash tests/launch.sh
