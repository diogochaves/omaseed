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
