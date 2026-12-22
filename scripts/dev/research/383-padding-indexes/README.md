# 383: a torrent's padding in each engine's file numbers

Research for #383 and #386 (`docs/DECISIONS.md` C73). `probe.py` adds KiB torrents (a hybrid, a
padded v1 with and without padding at its end or under other names, a v2-only) to the three
playgrounds and prints what each lists, by number, and what it makes of file priorities; then
whether a skipped file's padding, left wanted, counts as missing. It removes what it adds. Needs
`test-server.sh start` plain, `--transmission` and `--deluge`, `DELUGE_TEST_PASS` from dev.env and
python-libtorrent.

Seen on 2026-12-22 (Transmission 4.1, Deluge 2.2.0, qBittorrent 5.3.1):

- qBittorrent lists the real files only. Transmission and Deluge list the padding too, in the
  info's order, whatever its name; a v2-only torrent has padding on Deluge though its info names
  none (Transmission refuses the torrent).
- Deluge ignores `file_priorities` of any other length than its list, without a word.
- On Transmission, a skipped file whose padding stays wanted leaves the torrent short: that padding
  is in the file's last piece. On Deluge it makes no difference.
