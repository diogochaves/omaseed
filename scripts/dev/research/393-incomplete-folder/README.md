# Where a qBittorrent looks for an unfinished torrent's files (#393)

`probe.py` against the playground (`scripts/dev/test-server.sh start`), a few seconds, KiB torrents in
`/tmp` removed after. Each is added stopped with a save path and an incomplete folder, its half-right
file in one of the two, then checked.

qBittorrent 5.3.1, 2026-12-22: 50 % either way, and the torrent is then in its incomplete folder. So naming
an incomplete folder that a torrent wasn't in loses nothing; not naming the one it was in reads 0 %.
