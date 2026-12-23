#!/usr/bin/env python3
"""Runs a command when one of a pool's slots is free: slot.py <pool> <slots> -- command...

Shared by everything building at once on this machine, so that together they
stay within it. Refuses to start anything when the disk is running low."""
import fcntl, os, shutil, subprocess, sys, time

MIN_FREE_GB = 100
here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
pool, slots = sys.argv[1], int(sys.argv[2])
command = sys.argv[sys.argv.index("--") + 1:]
free = shutil.disk_usage(here).free / 2**30
if free < MIN_FREE_GB:
    sys.exit(f"STOP: only {free:.0f} GB free on the disk (limit {MIN_FREE_GB}). Do not work around this; report it.")
os.makedirs(f"{here}/.locks", exist_ok=True)
while True:
    for i in range(slots):
        lock = open(f"{here}/.locks/{pool}{i}", "w")
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            lock.close()
            continue
        sys.exit(subprocess.call(command))
    time.sleep(0.15)
