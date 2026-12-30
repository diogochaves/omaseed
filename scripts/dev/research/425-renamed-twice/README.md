# When does qBittorrent log a rename that worked as failed? (#425)

`twice.py` against the playground (`scripts/dev/test-server.sh start`), about a minute: a torrent whose first file
is on disk under its new name, given that name, then its last file skipped a while after the server
lists the new name. All in `/tmp` (RAM), removed after.

qBittorrent v5.3.1 (API 2.16.2, libtorrent 2.1.3), refresh interval 1.5 s, 2026-12-30:

| the last file skipped | runs with a failed rename in the log |
|---|---|
| at once | 6 of 6 |
| 0.3 s after | 6 of 6 |
| 0.8 s after | 2 of 6 |
| 1.7 s or 2.5 s after | 0 of 6 |
| never | 0 of 6 |

`File rename failed. Torrent: "r410-pack", file: "r410-pack/01x", reason: "File exists"`: the file is named by its
**new** name. A rename asked for that did fail names it by the old one. (Read in its code, not run: qBittorrent's own later
renames, `.!qB` off a whole file for one, are to the name it lists, so one that fails names the file by that too.)

A change of file priorities has qBittorrent look for files whose place on disk isn't the one it wants
(`TorrentImpl::manageActualFilePaths`), and it reads that place from its last status update, which can
still have the old one. So it renames the file again, onto itself. Nothing on disk changes, and the names
listed and the check are right.
