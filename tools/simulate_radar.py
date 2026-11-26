#!/usr/bin/env python3
"""Fake HLK-LD2450 stream for bench testing TargetSweep.

The ESP32 cannot tell these frames from a real module, so you can tune target
selection, deadband and sweep behaviour without a person (or a radar) in the
room.

Wiring
------
    USB-TTL TX  ->  ESP32 GPIO16 (radar RX)
    USB-TTL GND ->  ESP32 GND
    ESP32 GPIO17 (radar TX) -> leave unconnected (or to the TTL RX if you want
    to see module commands; the simulator ignores them)

Disconnect the real LD2450's TX line first: two drivers on one UART RX pin will
fight.

Usage
-----
    python simulate_radar.py --port COM7 --scenario walk
    python simulate_radar.py --port /dev/ttyUSB0 --scenario two --rate 10
    python simulate_radar.py --port COM7 --scenario lost --quiet
"""

from __future__ import annotations

import argparse
import math
import struct
import sys
import time

try:
    import serial
except ImportError:  # pragma: no cover
    sys.exit("pyserial is required:  pip install pyserial")

HEADER = b"\xaa\xff\x03\x00"
TAIL = b"\x55\xcc"
NO_TARGET = b"\x00" * 8
DEFAULT_BAUD = 256000


def target_frame(targets):
    """targets: list of (x_mm, y_mm, speed_cm_s, distance_mm), max 3."""
    payload = b"".join(
        struct.pack("<hhhH", int(x), int(y), int(v), int(d))
        for (x, y, v, d) in targets[:3]
    )
    payload += NO_TARGET * (3 - len(targets))
    return HEADER + payload + TAIL


def polar(r_mm, bearing_deg, radial_cm_s=0.0):
    """Build a target from polar coordinates (handy for scenarios)."""
    rad = math.radians(bearing_deg)
    x = r_mm * math.sin(rad)
    y = r_mm * math.cos(rad)
    return (x, y, radial_cm_s, r_mm)


def scenario_walk(t):
    """One person walking a slow arc across the field of view."""
    bearing = 42.0 * math.sin(0.45 * t)
    r = 2300.0 + 250.0 * math.sin(0.11 * t)
    return [polar(r, bearing)]


def scenario_two(t):
    """Two people; useful for the 'locked' target policy."""
    bearing_a = 38.0 * math.sin(0.40 * t)
    bearing_b = 30.0 * math.sin(0.40 * t + 1.4) - 18.0
    return [polar(1900.0, bearing_a), polar(3100.0, bearing_b)]


def scenario_lost(t):
    """Target present for 5 s, gone for 3 s, repeat."""
    if (t % 8.0) > 5.0:
        return []
    bearing = 35.0 * math.sin(0.5 * t)
    return [polar(2400.0, bearing)]


SCENARIOS = {
    "walk": scenario_walk,
    "two": scenario_two,
    "lost": scenario_lost,
}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True, help="serial port, e.g. COM7")
    ap.add_argument("--baud", type=int, default=DEFAULT_BAUD)
    ap.add_argument("--scenario", choices=sorted(SCENARIOS), default="walk")
    ap.add_argument("--rate", type=float, default=10.0, help="frames per second")
    ap.add_argument("--duration", type=float, default=0.0,
                    help="seconds to run (0 = forever)")
    ap.add_argument("--quiet", action="store_true", help="no per-frame output")
    args = ap.parse_args()

    if args.rate <= 0:
        sys.exit("--rate must be positive")

    fn = SCENARIOS[args.scenario]
    period = 1.0 / args.rate
    start = time.monotonic()
    next_tx = start
    sent = 0

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.1)
    except serial.SerialException as exc:
        sys.exit(f"cannot open {args.port}: {exc}")

    print(f"simulating '{args.scenario}' on {args.port} at {args.rate:.0f} Hz "
          f"({args.baud} baud). Ctrl+C to stop.")

    try:
        while True:
            now = time.monotonic()
            if args.duration and (now - start) >= args.duration:
                break

            if now < next_tx:
                time.sleep(min(next_tx - now, 0.005))
                continue

            t = now - start
            targets = fn(t)
            frame = target_frame(targets)
            ser.write(frame)
            ser.flush()
            sent += 1

            if not args.quiet and sent % max(1, int(args.rate)) == 0:
                summary = ", ".join(
                    f"({x:+.0f},{y:.0f})" for (x, y, _v, _d) in targets
                ) or "no target"
                print(f"t={t:6.1f}s  frame#{sent:6d}  {summary}")

            next_tx += period
            if next_tx < now:          # fell behind, resynchronise
                next_tx = now + period
    except KeyboardInterrupt:
        print("\nstopped")
    finally:
        ser.close()

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
