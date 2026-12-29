# 415-point-in-error: a torrent in error pointed at its files and rechecked at once

DECISIONS C50 GT2 (`do locate`, "download the rest there"): the recheck goes as soon as the re-point is
answered. [402-shared-pair](../402-shared-pair/README.md) saw such a check never end when the torrent was in
error and not stopped. Which order ends it, and does the torrent run after?

    scripts/dev/test-server.sh start                  # qBittorrent :8081
    scripts/dev/research/415-point-in-error/point.py [asis|start|late|damaged|recheck|stop|restart|stopped|
                                                         halt|short|part|missing|missingshort|settled|
                                                         settledshort|gone|back|backshort|
                                                         asked|askederror ...]
    scripts/dev/test-server.sh stop
    scripts/dev/research/415-point-in-error/transmission.py [asis|first|between|twice|cycle|settled|waited|home|person ...]
    scripts/dev/research/415-point-in-error/deluge.py [seeding|gone|person ...]   # :8085 and :8086, started the same way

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

## Stopped first, started once read (2026-12-29, the same version)

    halt          stop, recheck, where it was          error 0 → 1.0 s: stoppedUP 1 → start → stalledUP 1
    short         as stop, one byte changed            error 0 → 0.9 s: stoppedDL 0.938, the copy untouched
    part          halt, a torrent that had 94 %        error 0 → stoppedDL 0.938 → start → stalledDL 0.938
    missing       missingFiles: stop, set location,    checkingResumeData 0 → stoppedDL 0 (twice; its file is
                  recheck at once                      whole) → start → stalledUP 1
    missingshort  the same, one byte changed           checkingResumeData 0 → stoppedDL 0 → start → stalledDL 0.938
    settled       missing, the recheck 3 s later       checkingResumeData 0 → stoppedUP 1 → recheck → stoppedUP 1
    settledshort  the same, one byte changed           checkingResumeData 0 → stoppedUP 1 (!) → recheck → stoppedDL 0.938
    gone          missingFiles, a recheck alone        1.3 s: stalledDL 0: it runs, with nothing there
    back          missingFiles, the file back: stop,   1.4 s: stoppedUP 1 → start → stalledUP 1
                  recheck
    backshort     the same, one byte changed           1.4 s: stoppedDL 0.938

4. **Stopped, checked, then started works**, for a torrent in error and for one missing its files.
5. **Re-pointed, one missing its files first reads 100 % without having read anything** (settledshort). Only a
   recheck asked after that says the truth; one asked before reads 0 %.
6. **In error or missing it reads 0 %, whatever it had.** Its completion date tells one that was whole from one
   that was downloading (set in every case but `part`).

## A stopped one, rechecked (2026-12-29, the same version; its state, and the filter that has it)

    asked       stopped by a person, recheck     running, checkingUP → 0.8 s: stopped, checkingUP → stoppedUP (twice)
    askederror  the same, its file unreadable    running, checkingUP → running, error, for good (twice)
                then stop, the file readable,    stopped, error → running, error → 0.4 to 0.8 s: stopped, error
                recheck                          → stoppedUP

7. **A recheck takes a stopped torrent off the `stopped` filter until it ends, and for good if it ends in
   error.** So "not stopped" doesn't say that nobody stopped it.

## Transmission 4.1.4 (2026-12-29)

The file gone, noticed by a verify or by a start, then the re-point (`move: false`) at a changed copy. What
it reads after the verify (0 stopped, 4 downloading):

                                               noticed by a verify    by a start ("No data found!")
    asis     set, verify                       0 0.938                4 0.938
    first    stop, set, verify                 0 0.938                4 0.938
    between  set, stop, verify                 0 0.938                4 0.938
    waited   stop, set, 0.7 s, verify          0 0.938                4 0.938
    cycle    set, start, stop, verify          4 0.938                4 0.938
    settled  the same, the verify once it      0 0.938                0 0.938
             reads stopped (0.1 to 0.4 s)
    home     settled with no re-point          0 0.938                0 0.938

8. **One that was asked to start while its files were gone starts by itself after the verify**, whatever it
   read. A stop doesn't change that; a start and a stop do, if the verify waits for the stop to land.

## Deluge 2.2.0 (2026-12-29)

    as it is      move_storage, recheck            Downloading 93.8, over the changed copy
    paused first  pause, move_storage, recheck     Downloading 93.8 for 50 ms, then Paused 93.8

9. **Paused first, it is paused again after the check.**

## A check that was cut, and files that aren't there (2026-12-29, qBittorrent 5.3.1, Deluge 2.2.0)

    scripts/dev/research/415-point-in-error/cut.py [qbittorrent|deluge ...]

Two sparse files of zeros in RAM, 1 GiB and 512 MiB; the last reading while it checks, then what it says after:

                                             qBittorrent                    Deluge
    whole    left to end                     0.885, stoppedUP 1             0.999, Paused 1
    cut      stopped 0.3, 0.6, 0.9 s later   stoppedDL 0, 0.322, 0.809      0.390, Paused 0.394
    absent   the second file gone            0.117, stoppedDL 0.667         0.654, Paused 0.667

10. **On both, a cut check reads below 100 % after it**: what it had read whole by then. So 100 % after a check
    is the check's own. On Transmission it isn't ([379](../379-cut-verify/README.md)).
11. **Files that aren't there are jumped in one step** (libtorrent's `on_piece_hashed`: on "no such file" it goes on
    at the first piece after that file), so a check with an absent end leaves far from 100 %, at any pace.
