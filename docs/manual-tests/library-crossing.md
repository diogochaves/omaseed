# Manual test: a library crossing engines

What the walks can't judge: whether a library moving from a qBittorrent to a Transmission, on to
a Deluge and back reads well and feels right, and whether what a crossing can't carry is said
clearly before and after. Run the walks first, on the same commit (they check the same steps on
the daemons and on disk):

```sh
OMASEED_BACKUP_WALK_FROM=crossing scripts/dev/backup-walk.sh   # qBittorrent → Transmission → Deluge → qBittorrent
OMASEED_BACKUP_WALK_FROM=hybrids scripts/dev/backup-walk.sh    # what can't cross into a Transmission
OMASEED_TRANSMISSION_WALK_FROM=podman scripts/dev/transmission-walk.sh  # Backup's "their folder…"
```

Covers board 57 (DECISIONS C40) and board 73 (C62): the import sheet's "can't be kept" lines
(can't be added, padding, short, no top folder), the hybrids' result, and the first save-path
row (XC5). About 30 minutes. Keep [board 73](../73-what-a-crossing-cant-carry.html) open beside
the box. A conflicting padding file (a hybrid left short in the result) is the hybrids walk's
alone.

## Setup (about 10 minutes)

```sh
scripts/dev/app-box.sh up --qbt --and-transmission --and-deluge --interactive
```

A window on workspace 9 with omaseed started on the box's own, empty qBittorrent ("box"), and
two more servers saved: "transmission" (the Transmission playground, `:8085`) and "deluge" (the
Deluge playground, `:8086`). All three read the one copy of the files, the box's `~/Torrents`:
the two playgrounds through a path map. Click into the window, **SUPER+ALT+ESC** (SUPER keys go
to the box; again to give them back). A terminal in the box: **SUPER+RETURN**. Every command
below runs there, so it writes only the box's files (KiB of them).

The files of five small torrents:

```sh
cd ~/Torrents
mkdir -p "Plain One" "Hybrid Three" "Hybrid Twins" "V2 Only" shelf
head -c 30000 /dev/urandom > "Plain One/notes.bin"
head -c 20000 /dev/urandom > "Hybrid Three/a.bin"; head -c 50000 /dev/urandom > "Hybrid Three/b.bin"
head -c 70000 /dev/urandom > "Hybrid Three/c.bin"
head -c 20000 /dev/urandom > "Hybrid Twins/a.bin"; head -c 20000 /dev/urandom > "Hybrid Twins/b.bin"
head -c 5000 /dev/urandom > "Hybrid Twins/c.bin"
head -c 20000 /dev/urandom > "V2 Only/a.bin"; head -c 30000 /dev/urandom > "V2 Only/b.bin"
mkdir -p ~/make/"Flat Pack"
head -c 9000 /dev/urandom > ~/make/"Flat Pack"/one.bin; head -c 7000 /dev/urandom > ~/make/"Flat Pack"/two.bin
```

Then in omaseed, **+ add ▾ › create a torrent** for each folder, pieces 16 KiB:

- Plain One as **v1**, Hybrid Three and Hybrid Twins as **hybrid · v1 + v2**, V2 Only as **v2**:
  create and seed.
- `~/make/Flat Pack` as **v1**, **save .torrent** only. Then `cp ~/make/"Flat Pack"/*.bin
  ~/Torrents/shelf/` and add that `.torrent` through the add sheet, saved to `~/Torrents/shelf`,
  layout **No subfolder**.

All five read 100 %. Give Plain One and Hybrid Three a category ("films") and Plain One a tag
("kept"), so the crossing has something to carry.

| Torrent | On a Transmission |
|---|---|
| Plain One | crosses whole |
| Hybrid Three | a hybrid of three files of different sizes: omaseed writes its padding |
| Hybrid Twins | two files of one size, so two paddings of one name: can't be added |
| V2 Only | v2-only: can't be added |
| Flat Pack | saved without its top folder: added, stays stopped |

## Steps

Each: what to do, then what you should see. Note OK, or what you saw instead.

1. **Export the qBittorrent.** **,** (Settings) › qBittorrent › Backup, **export…**, keep the
   name the save dialog proposes. One line says how many were exported and where. Judge: is it
   clear what the file holds and what it doesn't (the files themselves)?
2. **The sheet into the Transmission.** Switch to "transmission" (the rail's server menu),
   Settings › Transmission › Backup › **import…**, the file from step 1. The plan's "to import"
   count leaves out two, with a dim "left out, see below" row. Under "can't be kept on
   Transmission", in this order: a red line "2 can't be added: Transmission reads no v2-only
   torrent, nor a hybrid whose padding repeats a name"; a yellow "1 is a hybrid of several files:
   Transmission counts its padding, which qBittorrent never writes. omaseed writes it beside its
   files (zeros, N KB, sparse) so its check passes"; a yellow "1 is saved without its top folder:
   Transmission keeps one, so it stays stopped"; then the names and settings left behind (the
   category and tag become labels). Judge: does the order read by weight, and is the red one
   plainly the worst?
3. **The short line, without importing.** On the same sheet, change the save-path row's "to" to
   a folder the box can't see (`/nowhere`). The padding line becomes "1 is a hybrid of several
   files: … It stays stopped short of 100 %; started, it fetches it from peers" (the wording may
   differ in number). Put the row back as it was: the padding line returns. Judge: is the
   difference between the two lines clear?
4. **Import, and the result.** Import. The note under the rows names, by name and never as "Not
   done": the 2 that weren't sent (Hybrid Twins, V2 Only), "1 hybrid got its padding written
   (zeros, N KB, sparse): Hybrid Three.", and Flat Pack as saved without its top folder. In the
   table: Plain One and Hybrid Three at 100 % and seeding, with labels films (and kept), Flat
   Pack stopped, the other two absent. `ls -a ~/Torrents/"Hybrid Three"/.pad` shows the padding
   files; `du -k` on them reads 0 (sparse). Judge: does the result say what happened in words a
   person would use?
5. **On to the Deluge.** Switch back to "transmission", Settings › Transmission › Backup ›
   **export…**. Switch to "deluge", Settings › Deluge › Backup › **import…** that file. The
   sheet's labels block keeps each torrent's first label and says the others are left behind;
   **no** padding, can't-be-added or top-folder line (a Deluge takes hybrids whole). Import: the
   labels it needs are made first; Plain One and Hybrid Three reach 100 %. Note what Flat Pack
   does (it comes as the Transmission left it).
6. **Back to the qBittorrent, and the first save-path row.** Settings › Deluge › Backup ›
   **export…**. Switch to "box"; delete Plain One, Hybrid Three and Flat Pack **without** their
   files. Settings › qBittorrent › Backup › **import…** the Deluge's file. The "box"
   qBittorrent has no path map, so the sheet has one save-path row: its "from" is the folder most
   of the torrents are saved in (the playgrounds' view of `~/Torrents`), not the Deluge's
   default folder, which none of them uses (C62 XC5). Set its "to" to `/home/sbx/Torrents`,
   import. Plain One and Hybrid Three back at 100 %, in category films (Plain One's tag was left
   behind at the Deluge, as its sheet said). Judge: did the row start where you would have typed
   it?
7. **Nothing moved.** `ls -la ~/Torrents ~/Torrents/shelf`: the same files as in the setup, plus
   Hybrid Three's `.pad/` folder, which no torrent on a qBittorrent owns (a delete with files
   keeps it, C56 RF2).

Done: in omaseed, remove the torrents from "transmission" and "deluge" without their files, then
`scripts/dev/app-box.sh down`. The Deluge keeps the labels it made until removed in its
Settings › Deluge (or `scripts/dev/test-server.sh reset --deluge`).
