# omaseed: where the space is

  omaseed space [--by drive|folder|tracker] [--then drive|folder|tracker|none]
                [--seeders N] [--group KEY [--top N]] [--server NAME] --json

Reads the server omaseed is on, from its last sync; exits as status's
reads do (ref: library.md): 4 for not-current or first-sync.

## What it holds

- drives[]: each drive this machine sees under a torrent's folder:
  {root, fileSystem, bytes, free, used, torrents, torrentBytes,
  notTorrents}. notTorrents is used less the torrents' bytes on it (files
  two torrents share, once): about what no torrent can download again,
  their own files (a media library, books). A folder this machine can't
  see (a remote server, a container's path with no map) is the drive
  "elsewhere", with no line in drives[].
- groups[]: by --by (drive), the biggest first, each {key, count, bytes,
  onDisk, private, health, then[]}. then[] is the same by --then (tracker;
  drive under --by tracker); --then none leaves it out. A tracker's key
  is its host; "trackerless" has none.
- health: {wellSeeded, thin, alone, notCounted, unknown, incomplete},
  each {count, bytes}. wellSeeded: --seeders (10) or more seeders in the
  swarm; thin: fewer; alone: 1, only them; notCounted: 0, so the tracker
  isn't counting them; unknown: no count; incomplete: not whole yet,
  whatever its swarm.
- group: null, or with --group KEY (a first-level key) {key, found,
  torrents[], more}: its torrents the biggest first, up to --top (50),
  each {hash, name, size, onDisk, seeders, health, private, seedingTime
  (seconds), ratio, tracker, folder, drive, hint}. hint is null, except
  on notCounted: "replaced?" when private, "no count" when public.

Sums carry no torrent names; ask --group only for the group the question
needs.

## Before suggesting a delete

- Fetched again means downloaded again: wellSeeded on a tracker they can
  still reach. alone and thin may not come back.
- notCounted and private: the tracker most likely dropped it (a better
  release, a season pack, removed). Nothing fetches it there again: look
  for its replacement, don't park it. Public: the tracker gives no count;
  its swarm is likely alive (its ratio says), neither alone nor dead.
- A private tracker's rules: a torrent under its minimum seeding time may
  count against them when it stops (seedingTime, private).
- notTorrents is theirs alone: never suggest deleting it.
- Deleting: do delete, if they let agents (ref: library.md), else in
  omaseed's window.
