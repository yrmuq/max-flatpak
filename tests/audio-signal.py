"""Verify the Qt test player's stream on the private PulseAudio sink."""
from array import array
import os
import select
import subprocess
import sys
import time


def has_signal():
    recorder = subprocess.Popen(
        ["parec", "--device=max_test.monitor", "--raw", "--format=s16le",
         "--channels=1", "--rate=44100", "--latency-msec=20"],
        stdout=subprocess.PIPE,
    )
    try:
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            if not select.select([recorder.stdout], [], [], 0.1)[0]:
                continue
            data = os.read(recorder.stdout.fileno(), 4096)
            if not data:
                break
            samples = array("h", data[:len(data) // 2 * 2])
            if sum(abs(v) > 500 for v in samples) > 32:
                return True
        return False
    finally:
        recorder.terminate()
        recorder.wait()


def released():
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        streams = subprocess.check_output(["pactl", "list", "short", "sink-inputs"]).splitlines()
        if not streams:
            return True
        time.sleep(0.05)
    print(f"{len(streams)} test streams still open after 6 seconds", file=sys.stderr)
    return False


player = subprocess.Popen(sys.argv[1:], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
try:
    for phase in ("playing", "paused", "resumed", "restarted", "stopped", "finished"):
        ready = player.stdout.readline().strip() == phase.encode()
        active = phase in ("playing", "resumed", "restarted")
        if not ready or not (has_signal() if active else released()):
            raise SystemExit(f"MAX-T02: unexpected test stream while {phase}, "
                             f"ready={ready}, player exit={player.poll()}")
        player.stdin.write(b"1")
        player.stdin.flush()
    sys.exit(player.wait())
finally:
    if player.poll() is None:
        player.terminate()
        player.wait()
