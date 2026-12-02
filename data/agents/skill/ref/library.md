# omaseed: the library's answers

Every answer is one JSON object with "v": 1; fields are only added within it.
Times: UTC (ISO 8601); sizes and speeds: plain integers.

## Exit codes

  0  answered (status answers even when the server doesn't)
  1  unreadable: that skin doesn't read; it is drawn as Omarchy's
  2  usage, unknown-server, ambiguous: fix the command; omaseed help <word>
     unknown-skin, bad-name, skin-exists, no-theme: the same, for skins
  3  not-running, too-old, no-bus, no-reply: omaseed can't be asked now
  4  not-current, unreachable, no-log, unknown-torrent, first-sync
  5  not done (do): not-allowed (their setting), never, refused,
     no-answer (the window, 2 min), not-removable, not-found,
     shares-files, queueing-off, not-offered
     not-written: a file omaseed would write can't be, or would replace
     one that doesn't parse: nothing written
  6  failed: the server refused some of a do; done[] holds the rest

Exit 3: say omaseed isn't running; don't start it unless asked.
A failure is {"error": {"code", "message"}}; message: for the person.

## What the answers hold

- status: server {name, engine, address, reachable, connection, problem},
  speed {down, up} in bytes/s, questions {all, needsYou, arriving,
  landedToday, givingBack, resting}, moves, paused, queueing {on,
  downloads, uploads, torrents, ignoreSlow}, servers[] as last seen.
- errors: torrents[] with kind, cause, fact, sentence, since, state, savePath,
  fix {words, do, needs} and up to 3 log lines; fix.do: its do action.
  errors and log: only the server omaseed is on (another: exit 4).
- log: qBittorrent only (else no-log). lines[] oldest first, each
  {id, at, level, message, torrent}; --since <next>: what came after.
  fromStart: its memory reaches its start (null: can't tell);
  oldest: when the read's first line was logged.
- moves: running[] (state, pausedFor, headline, line, torrents {of, there,
  failed, leftOut}, bytes) and landed[], each with back: what a move back
  would do (goBack, movedAgain, movedOutside, gone), null for a server
  omaseed isn't on. Any server's: --server.

## do: acting

The person sets it in Settings › General › Agents; binds only
omaseed's words (omaseed help agents).
do --list --json: lines[] {kind, level, actions}.
  fixes   retry, start-here, recheck, reannounce, dismiss, locate,
          stop, start, top, bottom, up, down;
          pause, resume (whole server, no hashes)       off, ask, allow
  moves   move HASH... --to FOLDER, move-back MOVE      off, ask
  remove  remove HASH...                                off, ask
  delete  delete HASH... (remove --delete-files)        off, ask
  queueing on|off, --downloads etc. N|none             off, ask
HASH: errors' hash or its first 8+ chars. MOVE: moves' id.
Never through do: rename, categories, tags, adds, other settings,
servers, quit.

- locate HASH... --to FOLDER: for missing files. FOLDER holds the
  torrent's own folder or file (its name); nothing moves, then a
  recheck. Every wanted file must be there at its size, else not-found.
- remove HASH...: the torrent, never its files; only if its files are
  gone (server and disk), else not-removable. Kept 30 days to add back.
- delete HASH...: torrents and their files, for good.
  Another torrent on the same files: shares-files, refused[] {hash,
  name, with[]}: delete those too in one call, or neither.
- stop spares checking or moving torrents; start goes through the
  queue. top, bottom (in the order given), up, down need queueing on,
  else queueing-off. A set first: queueing on, top in order, start.
- --dry-run: all checks, nothing asked or done; would: run or ask,
  and the real run's exit.

The answer: action, asked, answer (allowed, refused, no-answer,
not-asked), done[], failed[] {hash, name, code, message}, outcome; a
move adds job, locate found and files, remove kept, stop to down
skipped[] {hash, name, why}.

## A plan: one ask for many

  omaseed do --plan FILE|- [--dry-run] --json
  {"lines": [{"action": "locate", "torrents": ["71ad02bc"], "to": "/x"},
             {"action": "remove", "torrents": ["9c40e7a2"]}]}
Each line is checked first: one off or refused runs nothing
(lines[].would; torrents[] with why). Else one window asks for the lot;
the person may untick some. The answer: lines[]
{action, done, failed, unticked, outcome}.

## Missing files, sorted out

1. errors --json: kind missing-files; savePath. Drive not mounted: the
   person plugs it in, then recheck.
2. Find each on disk with your shell: its name, then its size.
3. A plan: locate where you found it, remove only what is nowhere.
4. do --plan --dry-run, fix what it refuses (has files: locate or
   recheck), tell the person what it will do.
5. The plan, once: one window asks. Then errors again.
