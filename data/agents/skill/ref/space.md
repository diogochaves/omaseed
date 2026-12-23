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
  their own files (media, books). A folder this machine can't
  see (a remote server, a container's unmapped path) is the drive
  "elsewhere", with no line in drives[].
- note: "reading drives…" if a drive didn't answer: drives[] is as read
  before, unread folders are "elsewhere". Ask again.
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
  (seconds), ratio, tracker, folder, contentPath, drive, hint}. hint is null, except
  on notCounted: "replaced?" when private, "no count" when public.

Sums carry no torrent names; ask --group only for the group needed.

The window shows the same: Space groups by folder, drive or tracker (b),
paints its blocks by state or by health (B), and a group's strip is its
health split. To point the person at some torrents, give them a filter:
seeds:well|thin|alone|nocount|unknown|incomplete keeps one health (at 10
seeders, as here), in any display, beside is: and words. A click on a
strip's piece types it for that group.

## A slow drive: status

status --json: drives[] {folder, kind (hdd, ssd, unknown), busy (% over
30 s; null at first), writesPerSecond, mbPerSecond, saturated, torrents
{downloading, checking, moving, uploading}}: each drive under an active
torrent this machine sees. saturated: a hard disk 90 % busy while
something downloads or checks there. whySlow: null, or that drive's
{folder, busy, sentence, torrents, somethingElse, queueing, ways[]}:
{way: queueing, downloads} is do queueing on --downloads N; {way:
stop-downloads, torrents, hashes, more} is do stop on its downloads,
the window's "show the N": hashes holds at most 50 of the torrents,
more: true when there are more. somethingElse: omaseed writes little
of it; no do helps: wait, or find what writes there. Each do is gated
as ever (ref: library.md); never act unasked.

  omaseed do stop HASH... --dry-run --json   the way's hashes, checked
  omaseed do stop HASH... --json             stops them (the Fixes line)

## Whose files

  omaseed files HASH... [--server NAME] --json
  omaseed files --under FOLDER [--server NAME] --json

Paths as the server writes them. torrents[]: {hash, name, contentPath,
files[] {path, size, done}, sharesWith[] {hash, name}, seen, capped,
notOwned[] {path, size}}. contentPath is where its files are: a renamed
file, or one file in a folder of its own, isn't folder/name. sharesWith:
torrents whose files overlap (one release, two trackers). notOwned: what
no torrent lists in its folders (subtitles, screenshots, a stray video).
--under FOLDER: {under, seen, capped, notOwned[]}. seen false: this
machine can't see the server's disks, so nothing was read. capped: the
walk stopped at 100,000 files.
Copying or emptying a drive: notOwned is what no torrent brings back.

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
