# 257: hybrid and v2 torrents crossing into Transmission and Deluge

Research for board 73 (`docs/73-what-a-crossing-cant-carry.html`, #257, #259). Run against the
playgrounds (`scripts/dev/test-server.sh start --transmission` and `--deluge`, with
`DELUGE_TEST_PASS` from dev.env); each script makes its own fixtures under
`~/.cache/omaseed-research-73` and removes what it adds. Needs python-libtorrent.

- `probe.py`: v1, hybrid (with and without repeated padding names) and v2-only torrents, data
  laid out as qBittorrent leaves it (no padding files), added to both engines; then the same
  with zero-filled `.pad/` files written beside the data.
- `rename.py`, `rename2.py`: #259's flat-saved torrent added into the parent folder on
  Transmission with its top folder renamed to the save folder's name.
