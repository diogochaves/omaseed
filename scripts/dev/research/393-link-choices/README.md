# A link that waits for its details on qBittorrent (#393)

`probe.py` against the playground (`scripts/dev/test-server.sh start`), a few seconds: a KiB torrent added by
its magnet with `stopCondition=MetadataReceived`, its details from `scripts/dev/metadata-peer.py` on
127.0.0.1. Removed after.

qBittorrent 5.3.1, 2026-12-22:

- Added started, it fetches the details and stops there; a rename and `filePrio 0` then hold, and a recheck
  reads the renamed file at 100 % and skips the other.
- Added stopped, it asks nobody for anything (`has_metadata` false, `total_size` -1). Started by hand later
  it does not stop at its details: it goes on to download.
