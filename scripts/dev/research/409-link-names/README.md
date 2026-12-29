# 409: a link's renames on a Deluge that already runs it

Research for #409 (`docs/DECISIONS.md` C85 RC2). An imported link must run to get its details, and its
renames can only be sent after them. `probe.py` adds KiB links to the Deluge playground, gives them
their details and their bytes from a peer in the script, and prints what the daemon says around a
pause, a rename and a recheck. Files are in `/dev/shm`; what it adds is removed. Needs `test-server.sh
start --deluge` and `DELUGE_TEST_PASS` (dev.env); about 4 minutes, or name the parts: `probe.py nothing
some restart race old_name allocated again`.

Seen on 2026-12-29 (Deluge 2.2.0 with its own libtorrent 2.0.14):

- **The pause lands within 0.1 s.** Sent as soon as the files show, with a peer that answers at once, it
  came before any byte in 6 of 6: nothing on disk, every counter 0. Until it lands the torrent reads
  Downloading; once it reads Paused, no counter moved again.
- **No one field says "nothing downloaded".** With 16 or 80 KiB in and paused before the next second,
  `all_time_download` said 0 and still did later; `total_done`, `total_payload_download` and `file_progress`
  had them. After a restart of the daemon `total_payload_download` is 0 and the other two keep theirs.
  A recheck drops an unfinished piece from `total_done`, its bytes still in the file. So: all three
  counters 0, read while it says Paused.
- **A file already there under the old name** is checked by itself once the details are in: whole it reads
  Seeding, half of it `total_done` 50 %, the other two counters 0. One with nothing of the torrent in
  it reads as nothing downloaded: Deluge doesn't say that it is there.
- **A file already there under the new name** isn't looked at until the rename. With nothing under the old
  name the rename is taken, the file isn't touched, and the recheck adopts it at 100 %.
- **A rename onto a file, with one under the old name too**, isn't done here: `files` never shows the new
  name, and both files stay as they were ("File exists" from libtorrent). That is libtorrent 2.0.12 and
  later ("don't overwrite existing files when renaming", its ChangeLog); before it, the old name's file
  takes the other's place.
- Pre-allocation writes nothing before the first byte. A recheck of a paused torrent ends paused; of a
  running one, running. A resume after it runs.
