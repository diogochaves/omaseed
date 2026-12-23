# Which of Deluge's upload totals outlive a restart (#396)

`probe.py` against the Deluge and qBittorrent playgrounds (`scripts/dev/test-server.sh start`, plain and
`--deluge`), under a minute: an 8 MiB torrent of its own in `/tmp`, given to qBittorrent over loopback before
and after a restart of deluged. Removed from both after.

Deluge 2.2.0, 2026-12-22:

| | torrent `total_uploaded` | session `total_payload_upload` |
|---|---|---|
| given once | 8388608 | 8388608 |
| just after a restart | 8388608 | 0 |
| given again | 16777216 | 8388608 |

The torrent's own total stays and counts the same bytes as the session's, so it says what a session that
ended had given.
