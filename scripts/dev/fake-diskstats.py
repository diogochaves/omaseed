#!/usr/bin/env python3
"""Play a busy hard disk for omaseed without writing to any drive (DECISIONS C63).

    scripts/dev/fake-diskstats.py OUT DEVICE [--busy PCT] [--writes N] [--mbps M] [--seconds S]

Every second, OUT gets /proc/diskstats as it is, with DEVICE's line ("nvme0n1p2", "dm-0") made
to advance as a disk PCT % busy (io_ticks), doing N writes and M MB a second. Point omaseed at it
with OMASEED_TEST_DISKSTATS=OUT, and name DEVICE in OMASEED_TEST_ROTATIONAL so it is read as a
hard disk. OUT must be on a tmpfs (RAM): the point is that no drive wears for a test. Runs until
killed, or for S seconds. Started again on the same OUT (a walk changing --busy), DEVICE's
counters go on from what OUT holds: a disk's counters never go back while it runs.
"""
import argparse
import os
import sys
import time


def on_tmpfs(path):
    # statvfs has no f_type; /proc/self/mountinfo's longest matching mount point says it.
    path = os.path.realpath(path)
    best, kind = "", ""
    with open("/proc/self/mountinfo") as f:
        for line in f:
            left, _, right = line.partition(" - ")
            mount = left.split()[4].replace("\\040", " ")
            if (path == mount or path.startswith(mount.rstrip("/") + "/")) and len(mount) > len(best):
                best, kind = mount, right.split()[0]
    return kind in ("tmpfs", "ramfs")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("out")
    ap.add_argument("device")
    ap.add_argument("--busy", type=float, default=95.0)
    ap.add_argument("--writes", type=int, default=120)
    ap.add_argument("--mbps", type=float, default=4.0)
    ap.add_argument("--seconds", type=float, default=0)
    a = ap.parse_args()

    folder = os.path.dirname(os.path.abspath(a.out))
    if not on_tmpfs(folder):
        sys.exit(f"fake-diskstats: {folder} is not a tmpfs; use $XDG_RUNTIME_DIR, so no drive is written")

    writes = sectors = ticks = 0
    try:
        with open(a.out) as f:
            for line in f:
                fields = line.split()
                if fields[2:3] == [a.device] and len(fields) >= 13:
                    writes, sectors, ticks = int(fields[7]), int(fields[9]), int(fields[12])
    except FileNotFoundError:
        pass
    started = time.monotonic()
    while True:
        with open("/proc/diskstats") as f:
            lines = [l for l in f.read().splitlines() if l.split()[2:3] != [a.device]]
        # major minor name reads rmerged rsectors rms writes wmerged wsectors wms inflight io_ticks wtime
        lines.append(f" 259 99 {a.device} 0 0 0 0 {writes} 0 {sectors} 0 1 {ticks} 0")
        tmp = a.out + ".new"
        with open(tmp, "w") as f:
            f.write("\n".join(lines) + "\n")
        os.replace(tmp, a.out)
        time.sleep(1)
        writes += a.writes
        sectors += int(a.mbps * 1024 * 1024 / 512)
        ticks += int(a.busy * 10)
        if a.seconds and time.monotonic() - started >= a.seconds:
            return


if __name__ == "__main__":
    main()
