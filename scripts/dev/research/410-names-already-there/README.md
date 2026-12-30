# What does a chained rename do to files that already have the new names? (#410)

`there.py` against the playground (`scripts/dev/test-server.sh start`), about 30 s: a torrent of three
32 KiB files, `01`, `02` and `03`, once renamed to `02`, `03` and `kept`, which is how the folder has
them, as an import or an add again finds it. All in `/tmp` (RAM), removed after.

qBittorrent v5.3.1 (API 2.16.2, libtorrent 2.1.3), 2026-12-29:

| the names given back, the last first | the names after | the check |
|---|---|---|
| in place, as it is added | refused: `03` to `kept` fails on disk, so the rest wait for ever | 0 % |
| from the layout without the torrent's folder (`NoSubfolder`) | as asked | 100 % |
| in a folder that isn't there, then `setLocation` to the real one | as asked | 100 % |
| `01` and `02` traded, from `NoSubfolder` | as asked | 100 % |
| `01` and `02` traded in a folder that isn't there, through a third name | as asked | 100 % |

A rename moves the file that has the old name on disk, and that file is another's here. Its failure is
only in the log (`File rename failed … "File exists"`); the API said OK. This libtorrent doesn't rename over
a file; one before 2.0.12 does, and there the first row loses a file for each rename.

No name of the other layout is on disk, so nothing is moved from it and any order will do. The folder
that isn't there needs no name to be free, but it needs a move, its answer, and a way back from a cut
between them.

## What omaseed's own calls do with it

`there.py` asks for its own recheck, and omaseed's "add it again" asked for none. `sent.py` (about 7 minutes
for `--only now`, 12 for `--only fixed`) has the server rename the files first, then sends what the product
sends, no more. Seen 2026-12-29 on the same qBittorrent, whole and half-done torrents alike:

- **A new torrent's files are looked for once, as it is added, under the names it has then.** With none
  there it isn't checked: it reads 0 %, and still does once its files have their new names. Started then, it
  downloads all of them again. So "add it again" did for a chain, for a pack whose every file was renamed and
  for a renamed torrent of one file. With one file of three renamed it read 100 %, but 67 % with "Append .!qB
  extension to incomplete files" on.
- **With none of its files in the save path it goes to its incomplete folder**, when it is given one, and
  `download_path` names that folder for a finished torrent too, whose files left it. An import then reads
  0 % there, and stays stopped without a word; an add again downloads into it. The same for a torrent that
  was finished without a file which was then ticked again: its files stay in the save path
  (`content_path` says so) and `progress` is under 1.
- **`fixed`: 88 of 88 as they were**, chains, swaps and every kind above, both settings on and off: the
  incomplete folder is named only for a torrent whose files are in it, and nothing starts before a
  recheck that is asked after the names.

`deluge.py` (seconds; Deluge 2.2.0, libtorrent 2.0.14): `core.rename_files` does its renames in the order they
are listed. A chain on files under their first names comes out right with the last first; with the first
first, two of the three names are refused on disk, unsaid.

`transmission.py` (seconds; Transmission 4.1.4, "Add .part to unfinished files" on, 2026-12-30, #422): three files whose
names each moved down by one, given those names in that order. Every `torrent_rename_path` is answered as done.

| on disk before (A, B and C are the first, second and third file) | after | the check |
|---|---|---|
| the new names, the first absent: 2 is B, 3 is C | 1.part is B, 2.part is C | 0 % |
| the new names, all there: 1 is A, 2 is B, 3 is C | 1 is A, 1.part is B, 2.part is C | 33 % |
| the .torrent's own names: 2 is A, 3 is B, 4 is C | 1 is A, 2 is B, 3 is C | 100 % |
| folders, the first absent | the same as with files | 0 % |
| folders, all there | nothing moved | 100 % |
| folders, the .torrent's own names | right | 100 % |
| the incomplete folder on and the files in it, the new names, the first absent | the same as in the save path | 0 % |
| the same, the .torrent's own names | right, and moved to the save path once checked | 100 % |
