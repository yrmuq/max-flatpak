#!/bin/bash
set -euo pipefail
pulseaudio --start --exit-idle-time=-1
pactl info
bash tests/check.sh ru.max.Unofficial
xvfb-run -a dbus-run-session -- bash tests/launch.sh
