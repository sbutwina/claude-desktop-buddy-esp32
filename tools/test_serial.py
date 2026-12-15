#!/usr/bin/env python3
"""Prove the buddy reacts to serial JSON. Cycles states every 3s."""
import json, time, serial, glob, sys

# ESP32-S3 native USB shows up as usbmodem on macOS (usbserial = old M5Stick UART).
ports = glob.glob('/dev/cu.usbmodem*') + glob.glob('/dev/cu.usbserial-*')
if not ports: sys.exit("no buddy found (looked for /dev/cu.usbmodem* and /dev/cu.usbserial-*)")
s = serial.Serial(ports[0], 115200)
print(f"writing to {ports[0]} — watch the buddy\n")

states = [
    {"total": 0, "running": 0, "waiting": 0},  # → sleep
    {"total": 2, "running": 1, "waiting": 0},  # → idle
    {"total": 4, "running": 3, "waiting": 0},  # → busy
    {"total": 2, "running": 1, "waiting": 1},  # → attention, red border flashes
]
for i in range(20):
    st = states[i % len(states)]
    s.write((json.dumps(st) + "\n").encode())
    print(f"  → {st}")
    time.sleep(3)
