# omaseed: the library's answers

Every answer is one JSON object with "v": 1; fields are only added within it.
Times: UTC ISO 8601; sizes, speeds: integers.

## Exit codes

  0  answered (status: even when the server doesn't)
  1  unreadable: that skin doesn't read; drawn as Omarchy's
  2  usage, unknown-server, ambiguous: fix the command; omaseed help <word>
     unknown-skin, bad-name, skin-exists, no-theme: the same, for skins
  3  not-running, too-old, no-bus, no-reply: can't be asked now
  4  not-current, unreachable, no-log, unknown-torrent, first-sync
  5  not done (do): not-allowed, never, refused, no-answer (2 min),
     not-removable, not-found, shares-files, splits-shared,
     lands-on-same-file, queueing-off, not-offered, no-room
     not-written: a file omaseed would write can't be
  6  failed: the server refused some of a do; done[]: the rest

A failure: {"error": {"code", "message"}}.

## What the answers hold

- status: server {name, engine, address, reachable, connection, problem},
  speed {down, up}, questions {all, needsYou, arriving,
  landedToday, givingBack, resting}, moves, paused, queueing {on,
  downloads, uploads, torrents, ignoreSlow}, servers[] as last seen.
- errors: torrents[]: kind, cause, fact, sentence, since, state, savePath,
  fix {words, do, needs} and up to 3 log lines.
  errors, log: only omaseed's server.
- log: qBittorrent only. lines[] oldest first, each
  {id, at, level, message, torrent}; --since <next>: what's new.
  fromStart (null: unknown), oldest: how far back.
- moves: running[] (state, pausedFor, headline, line, torrents {of, there,
  failed, leftOut}, bytes; paused for room: room {drive, free, keep,
  waiting {hash, name, needs}, choices}), landed[] with back (goBack,
  movedAgain, movedOutside, gone; null off omaseed's server). --server.
- files, space: ref: space.md

## do: acting

Settings › General › Agents (omaseed help agents).
do --list --json: lines[] {kind, level, actions}.
  fixes   retry, start-here, recheck, reannounce, dismiss, locate,
          stop, start, top, bottom, up, down;
          pause, resume (whole server, no hashes)       off, ask, allow
  moves   move HASH... --to FOLDER, move-back MOVE      off, ask
          move-resume, move-end MOVE: paused for room
  remove  remove HASH...                                off, ask
  delete  delete HASH... (remove --delete-files)        off, ask
  queueing on|off, --downloads etc. N|none             off, ask
HASH: errors' hash or its first 8+ chars. MOVE: moves' id.
Never: rename, categories, tags, adds, other settings, servers, quit.

- locate HASH... --to FOLDER: for missing files. FOLDER holds its own
  folder or file (its name); nothing moves, then a recheck. Every
  wanted file must be there at its size, else not-found. Partial:
  the rest is set location, in the window.
- remove HASH...: never its files; if they're gone (placeholders
  too) or all seeded by one that stays (keptFor[] as with[]), else
  not-removable. Kept 30 days.
- delete HASH...: torrents and their files, for good; other files
  there stay (kept[] {path, size}), unless foldersUnchecked.
- Torrents on the same files go in one delete or move line, else
  shares-files or splits-shared; two landing on one file:
  lands-on-same-file. refused[] {hash, name, with[]}.
- stop spares checking or moving torrents; start goes through the
  queue. top, bottom (given order), up, down need queueing on,
  else queueing-off. A set first: queueing on, top in order, start.
- --dry-run: all checks, nothing asked or done; would: run or ask;
  the real run's exit.

The answer: action, asked, answer (allowed, refused, no-answer,
not-asked), done[], failed[] {hash, name, code, message}, outcome; a
move adds job and room[], locate found and files, remove kept,
delete bytes, freed (on disk);
move, stop to down skipped[] {hash, name, why}. A move's why:
exists-at-destination (set it aside, move, merge),
already-there, spans, moved-since, into-itself, no-place. room[]
{drive, needs, room}: incomplete at full size if
preallocated, summed per plan; over room: no-room.

## A plan: one ask for many

  omaseed do --plan FILE|- [--dry-run] --json
  {"lines": [{"action": "locate", "torrents": ["71ad02bc"], "to": "/x"},
  {"action": "remove", "torrents": ["9c40e7a2"]}]}
Every line is checked first: one off or refused runs none
(lines[].would; torrents[] with why). Else one window asks; they may
untick some. The answer: lines[]
{action, done, failed, unticked, outcome}.

## Missing files, sorted out

1. errors --json: kind missing-files; savePath. Drive not mounted:
   plugged in, then recheck.
2. Find each with your shell: name, size.
3. A plan: locate where found, remove only what is nowhere. --dry-run,
   fix what it refuses, tell the person; one window asks.
