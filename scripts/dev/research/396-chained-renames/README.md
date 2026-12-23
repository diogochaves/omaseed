# Is a chained rename refused when each request goes as soon as the last one is answered? (#396)

`chain.py` against the playground (`scripts/dev/test-server.sh start`), about 5 s: a torrent of its own in
`/tmp/omaseed-396`, 40 small files and a sparse one of 6 GB, whose names shift by one, the last first, so
each target is the name the request before it gave up. Removed after.

qBittorrent v5.3.1 (API 2.16.2), 2026-12-22, two runs:

| | refused | longest until taken |
|---|---|---|
| at rest | 0 and 1 of 40 | 0.05 s |
| while the torrent is checked | 39 of 40, both | 0.08 s and 0.05 s |

The refusal is `409 The file already exists: 'r396-chain/Ep 03'.`: qBittorrent answers before it renames, and
lists the old name until it has. The same request is taken a moment later (asked again every 50 ms here).
