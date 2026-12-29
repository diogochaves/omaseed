# 402-shared-pair: the second of two torrents that share their files, once the first moved with them

DECISIONS C55 SF2, as amended (#402): "move both" moves the first with the files, then points the
second at them and rechecks it. By then the second may be in error or missing its files. Does that
clear, and what does it read until its recheck?

    scripts/dev/test-server.sh start                  # qBittorrent :8081
    scripts/dev/research/402-shared-pair/pair.py [quiet|error|gone|missing ...]
    scripts/dev/test-server.sh stop

Two torrents of one 256 KiB file in RAM (/dev/shm), differing only in their `source`; all removed at the
end. `missing` restarts the playground.

## What it printed (2026-12-29, qBittorrent 5.3.1, API 2.16.2)

The second one's state and progress, each case pointed as it was and stopped first:

    quiet    stalledUP 1 at old   stopped first: stoppedUP 1 at new → 0.3 s: stoppedDL 0 → recheck → stoppedUP 1
    error    error 0 at old       stopped first: error 0 at new → 0.3 s: stoppedDL 0 → recheck → stoppedUP 1
                                  not stopped:   error 0 at new → checkingUP 0, still so 20 s later (twice)
    gone     stalledDL 0 at old   stopped first: stoppedDL 0 at new → recheck → stoppedUP 1
    missing  missingFiles 0       stopped first: checkingResumeData → stoppedUP 1 → recheck → stoppedUP 1

1. **The error clears once it is pointed at the files**, within 0.4 s, and the recheck reads 100 %.
2. **Stop it first.** In error and not stopped, its check never ends.
3. **Until the check runs it reads anything**: error, 0 % stopped, or 100 %. For up to 0.4 s after the
   recheck was taken it still reads what it did before, so a reading counts only once the check was seen,
   or after a few quiet polls (MoveJob's kCheckQuietPolls).
4. Nothing was left at the old folder, and the first one kept seeding.
5. **In error or missing its files it says 0 bytes downloaded too** (`completed`), from the moment it goes into
   error to its check in the new folder.
