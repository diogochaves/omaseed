# What Transmission says after a verify that was cut short (#379)

`cut.py REPO` against the Transmission playground (`scripts/dev/test-server.sh start --transmission`),
about half a minute. One sparse file, so nothing much is written; its own torrent and folder
(`/tmp/omaseed-379`) are removed after.

Transmission 4.1.4, 2026-12-22. A complete torrent pointed (`move: false`) at a copy with one bad piece
near its end, then verified:

1. Cut by `torrent-stop`, a clean restart or `kill -9`: stopped, 100 %, no error. The verify isn't resumed.
2. Left to end: stopped, 99.8 %, one piece left.

While it verifies, `percentDone` stays at the old 1.0 and only `recheckProgress` moves. So "was checking,
now isn't, 100 %" doesn't prove a copy.
