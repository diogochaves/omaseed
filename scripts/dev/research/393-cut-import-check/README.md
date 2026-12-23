# What Deluge does with a check cut by a restart (#393)

`cut.py [bad]` against the Deluge playground (`scripts/dev/test-server.sh start --deluge`,
`DELUGE_TEST_PASS` from dev.env), under two minutes. One sparse file of 8 GiB (nothing much written; `bad`:
its last piece wrong), added paused as an import adds it and asked to check; its own torrent and folder
are removed after.

Deluge 2.2.0, 2026-12-22, its daemon stopped and started, or killed, at 6 % of the check:

1. It goes on with the check by itself and what it says then is true: 99.8 % with the bad piece, 100 %
   without.
2. It no longer knows that the torrent was paused before the check: once over, the short one is
   Downloading and the complete one Seeding.

Transmission forgets the check instead and reads the old 100 % (`../379-cut-verify`).
