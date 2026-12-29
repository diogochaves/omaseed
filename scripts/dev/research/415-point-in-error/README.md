# 415-point-in-error: a torrent in error pointed at its files and rechecked at once

DECISIONS C50 GT2 (`do locate`, "download the rest there"): the recheck goes as soon as the re-point is
answered. [402-shared-pair](../402-shared-pair/README.md) saw such a check never end when the torrent was in
error and not stopped. Which order ends it, and does the torrent run after?

    scripts/dev/test-server.sh start                  # qBittorrent :8081
    scripts/dev/research/415-point-in-error/point.py [asis|start|late|damaged|recheck|stop|restart|stopped ...]
    scripts/dev/test-server.sh stop

One 256 KiB file in RAM (/dev/shm), put in error by a recheck while it can't be read; all removed at the end.

## What it printed (2026-12-29, qBittorrent 5.3.1, API 2.16.2)

    asis     set location, recheck               error 0 → checkingUP 0, still so 10 s later (twice)
    start    set location, recheck, start        error 0 → 0.9 s: stalledUP 1 (four times)
    late     the start 1.5 s after the recheck   checkingUP 0 → 0.8 s: stalledUP 1
    damaged  as start, one byte changed          error 0 → 0.9 s: stalledDL 0.938 (it did read the files)
    recheck  a recheck alone, where it was       error 0 → checkingUP 0, still so 10 s later
    stop     stop, set location, recheck         error 0 → 0.8 s: stoppedUP 1 (twice)
    restart  stop, set location, recheck, start  error 0 → 0.9 s: stoppedUP 1 (twice: the start is lost)
    stopped  a person stopped it a while before  error 0 → 0.5 s: stoppedUP 1

1. **Not stopped, the check waits for a start.** The start, at once or late, clears the error; the files are
   read and the torrent runs.
2. **Stopped, the check ends and the torrent stays stopped.** A start sent during that check is lost.
3. **A plain recheck of a torrent in error waits for ever too**, with no re-point at all.
