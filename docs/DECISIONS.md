# Decisions

Rulings the code cites by number, kept here so the comments lead somewhere. `Q` numbers were
design questions; `N` and `S` came from a visual pass over the app, `M` from a manual pass over
the running app, and `C` records a board's whole ruling that the code leans on. Each is settled and built. Bigger designs live in the numbered boards (see
[ARCHITECTURE.md](ARCHITECTURE.md)).

## Q1 — The window's alpha

The window's ground defaults to the shell's `[launcher] background-alpha` from `shell.toml`
(0.95 on a stock Omarchy), so omaseed sits on the wallpaper the way the launcher does.
Settings → Appearance overrides it. Sheets, palettes and popups stay opaque.

Changed by C24 H13 (v0.5.0): the ground is opaque by default; this alpha is Appearance's
"translucent" choice.

## Q16 — Formatting, states and notices

- Sizes and speeds print three significant digits everywhere (`641 MB`).
- `stoppedUP` / `pausedUP` show as green "completed"; `stoppedDL` as grey "stopped".
- The low-disk notice's threshold is a setting (Notifications, 2 GiB by default). It watches
  `free_space_on_disk`, which qBittorrent reports for its default save path only; other disks
  and per-category paths are not covered, and the setting's caption says so.
- Tracker health is a badge and a filter, never a desktop notice. That is what qBittorrent,
  qui, Transmission, Deluge and Flood all do.
- While the sync engine polls, the HTTP client does not retry reads on its own: the engine's
  visible countdown is the only retry, so a lost server shows after one failure. *v0.17.1
  (#306):* the countdown starts at 1 s and doubles to the steady 10 s (1, 2, 4, 8, 10…), and a
  refused connection on this computer holds at 2 s, so a restarted qBittorrent (it answers within
  ~50 ms of starting) is seen back within a second or two, not after up to 10 s. The loss is
  still reported once; the retries that fail again say nothing.

*Engines (board 36 §7, C14; 2026-11-06, E5):* The rail groups are read from the neutral phase and
flags (`TorrentStatus`, `Torrent.cpp`); each engine maps its own states to them (qBittorrent's word
for word, Transmission's from `status`, `error` and the rates), so these rules hold on any engine.

## Q17 — The Status column is 116 px

The design's 104 px cannot hold `downloading` beside its glyph in JetBrains Mono. The column
is 116 px, taken from the flexible Name column, and the word is never cut.

## Q19 — Text stays readable on every theme

In about half of Omarchy's themes `dark_foreground` is under 3:1 against `background`
(everforest 1.72, white 1.82, miasma 2.13, Tokyo Night 2.76), which made captions and column
headers faint. `Theme.dimForeground` therefore has a contrast floor: it is mixed towards
`foreground` until it reads at 3:1 against the window background. A theme already at 3:1
keeps its own colour.

**Amended 2026-10-16** (#89, board [38](38-contrast-floor.html); Diogo took the contrast call
as recommended). The floor is **4.5:1**, WCAG 2.2 AA for normal-size text
(`Theme::kTextContrastFloor`), and it covers every colour omaseed paints text and glyphs with:

- `dimForeground` (3:1 → 4.5:1) and the palette roles `accent`, `red`, `yellow`, `orange`,
  `green`, `cyan`, `blue` and `magenta`. The `state*` roles read those, so they follow.
  `muted`, `selection`, `brown` and the grounds are never text and stay as the theme has them.
- Same mechanism: mixed towards `foreground` in 1/256 steps until it reads; a colour that
  already reads keeps its bytes. Measured against the opaque window background, as before.
- Across the 27 installed themes, 64 of 243 role colours move, only in themes that fall
  short: `dimForeground` in 23 (most sat at exactly 3.0:1), `accent` 4, `red` 7, `yellow` 6,
  `orange` 8, `green` 4, `cyan` 4, `blue` 3, `magenta` 5. The worst before were yellow 2.05:1
  (rose-pine), red 2.30:1 (miasma) and magenta 2.34:1 (catppuccin-latte).
- Not against the row fills. With the floor on the window, captions stay apart from body
  text (`dimForeground` against `foreground`, median 2.43:1); lifting against the selected
  row's fill as well would leave them at a median 1.66:1, nearly body text. Selected rows get
  their own fix (#90).
- Faint text (`Theme.faintAlpha`, 40 %) is for disabled things only, which WCAG exempts. The
  "via" before a path in the command palette, which is not disabled, is `dimForeground`.
- Text on a fill in one of these colours: the rename field's selected text (`background` on
  `accent`) reads at the same ratio as accent on the window, so at least 4.5:1, and the ✓ on
  a ticked box at 4.84:1 or more. Text on a tint of its own colour (a selected danger button,
  red on red at `fillSelected`; the warning and attention bands at 7–8 %) reads at least as
  well as before in every theme but is still under 4.5:1 in some: board 38 §4 lists them, and
  they are not ruled yet.

**Changed by C30** (2026-10-23, #90, board [50](50-frame-and-details-notes.html) F1–F7): the
floor holds against the ground each text is painted on, not only the window. The roles above
stay the window's; `Theme.on` resolves every role again on each fill and tint (the least lift
towards the foreground, only where it sits on that fill), so the "not against the row fills"
bullet and the tints left open above are settled there: a caption on a selected row sits a
median 1.91:1 under the row's main text (board 50 §1). A theme whose text reads on nothing at a
fill's alpha has that fill held lower (everforest 0.215).

## Q23 — A server tested before it is saved keeps its result

Settings → Servers shows each server's version and torrent count from its last test. A test
run in the server sheet before `save` has no server to belong to yet, so on save the sheet's
fresh result is carried onto the new row.

## Q27 — Self-signed certificates: trust on first use

On a server's first TLS error, the server sheet (and first run) shows the certificate's
fingerprint and offers "trust this certificate". The fingerprint is saved with the server in
`servers.json` (it is not a secret) and only that exact certificate is accepted afterwards.
Turning on the Web UI's HTTPS in qBittorrent's settings warns about this first.

*Engines (board 36 §7, C14; 2026-11-06, E5):* The same pin, trusted on first use, for every engine
(`CertificatePin`); the warning before turning on qBittorrent's own HTTPS is qBittorrent's only, as
that switch is.

## C1 — The command palette (board 30, ruled 2026-10-15)

Board [30](30-command-palette.html) (#61), all ten decisions as recommended:

- **D1** `:` opens it, and `ctrl+shift+p` too (it also works from a field). Both are in the
  Keymap's "global" area and share one row of the `?` sheet's "app" section. Inside any
  palette `ctrl+shift+p` is not "up".
- **D2** It lists the global and torrent commands always, plus the focused area's own: the
  Files, Trackers, Peers and HTTP sources tabs and the seed console. Movements, gestures and
  the two menus themselves are left out.
- **D3** Menu-only actions (the actions menu's four option rows, the ⋯ menu's two limit sheets)
  are Keymap entries with no key and a `via` path ("enter s", "ctrl+."). Key routing, the
  footer and the `?` sheet skip entries with no key.
- **D4** A row that can't run is listed dim with the reason on its second line, after the rows
  that can, and the cursor skips it. The rule is the entry's `needs` and `Keymap.whyNot()`:
  act on the selection, or on the cursor row when nothing is selected, as the actions menu
  does; while the server is lost only settings, shortcuts, hide and quit run (Fig. 23).
- **D5** Start and stop are two rows on the whole selection, each dim when it would change
  nothing; `p` shows on the one it would run now.
- **D6** Each command has a `title` ("force start"); the footer keeps its short `label`.
- **D7** The last five commands run from the palette come first with nothing typed and break
  ties in a search. Their action ids are kept in `state.json` (`"commands"."recent"`).
- **D8** No match: a dim line says so, and one row hands the text to the jump palette.
- **D9** The `?` sheet stays, with its filter and `enter`. Both run through one
  `MainView.runAction(id)`.
- **D10** Found through `: commands` beside `? help` in the footer, a "commands…" row at the
  top of the ⋯ menu, and a line in the `?` sheet's subtitle.

The rows come from one pure `Keymap.commandRows(context)` over plain data, so the site's demo
can reuse it.

## C2 — Failures only qBittorrent's log knows (board 32, ruled 2026-10-15)

Board [32](32-log-and-failures.html) (#55), D1–D8 as recommended. qBittorrent answers "OK" to
a move or rename that then fails, and a dead web seed or a .torrent copy it can't write leaves
the torrent looking fine: the reason is in `log/main` only. D9–D15 (the log as a face of its
own) are #56, ruled as C3.

- **D1** A move, rename or part file that failed gets #54's block at the top of General (the story since C24 H6), in
  yellow (the torrent still works), under the red one when it is also errored. Two failures on
  one torrent show the newest. The block's actions: set location (the sheet holds the
  destination), open folder, rename in Files (the cursor on that file), copy the line, dismiss.
- **D2** After a move, a rename or a delete with files that omaseed asked for, the log is read
  on every poll for 30 s; a failure shows at once in the footer's note line, yellow, one note
  per action ("3 of 12 didn't move"), then stays as the block. *Changed by C18 D1 (v0.4.0):
  a move's failure is said in the outcome strip, not the footer; a rename's or a delete's
  files still get this note.*
- **D3** The block stays until it is fixed (the save path changes; the file is no longer among
  the torrent's files), dismissed with `x`, or qBittorrent restarts (its log is in memory).
- **D4** Dismissals are kept in `state.json` (`"failures"`), per server, as line keys (id,
  time and a hash of the text, since ids start from 0 again at each restart). A read from the
  top of the log forgets those whose line is gone.
- **D5** Web seed failures are a status under each URL on the HTTP sources tab: the error's
  own words and when, or "no errors logged" (never "working"). No block, no notice.
- **D6** An export failure is a note under "Copy .torrent files to" in Settings › qBittorrent ›
  Downloads, while either export folder is the one the copy tried.
- **D7** The table does not change. *Changed by C18 D1 (v0.4.0): a torrent whose move
  failed reads "✕ didn't move" in its status cell while its block stands.*
- **D8** None of them is a desktop notice.

The log is read every 15 s while the window shows (failures nobody watched, such as a category
change's automatic move, show within that). Lines are told apart as #54's are: the quoted
segments and libtorrent's untranslated text; a URL seed message and an export by their shape; a
rename by a file path under the torrent's name; the part file and content lines in English only.
A line older than a torrent's `added_on` is never about it.

*Engines (board 36 §7, C14; 2026-11-06, E5):* qBittorrent only. On Transmission the reason comes
from the torrent's own error text (`error_string`), with no log link (C25 K24 and its note of
2026-11-06).

## C3 — qBittorrent's log as a face (board 32, ruled 2026-10-15)

Board [32](32-log-and-failures.html) (#56), D9–D15 as recommended:

- **D9** The log is the window's third face beside library and seed, opened with `~` from
  anywhere; `~` again, or `esc` with nothing left to clear, goes back to the face it came from.
  It takes the body's whole width: the rail and the details are about torrents. `log/main` is
  read (all four levels, `last_known_id`) after each poll only while the face is on screen and
  the window shows, and its lines are dropped when it closes (`ServerLog`).
- **D10** Four level chips with their counts, `1`–`4`, kept per server in `state.json`
  (`"log"`); a `/` filter where every word must be in the line, case ignored; the bar says
  "N of M lines", M being the lines at the levels that are on.
- **D11** `y` copies the marked lines, or the cursor's, one per line as
  `yyyy-MM-dd HH:mm:ss level message`. No clear: the API has none.
- **D12** Oldest at the top, newest at the bottom. New lines pull the view down while it is at
  the bottom; a scroll or a key that leaves it pauses, and new lines are counted in a pill
  instead. `G` goes to the newest line and follows again; `f` turns following off and on. The
  footer says "● following" or "○ paused". The face opens on its newest line, following.
- **D13** "its lines in the log" on #54's red block and #55's yellow one opens the face narrowed
  to that torrent (a chip, `esc` clears it); `t` does the same for the cursor line's torrent and
  `enter` shows it in the library with General open (its story since C24 H6). A line is about a torrent when a quoted
  part is its name, or starts with libtorrent's hash prefix (or its name, on libtorrent 2.0) and
  a space. In a narrow pane the block's actions that don't fit go to a second line, so the
  keyless link is never dropped.
- **D14** No blocked-peers log (`log/peers`) for now.
- **D15** Over the first line the face says where qBittorrent's memory of its log begins (its
  start, or the oldest of the 20 000 lines it keeps) and where its log file is
  (`file_log_path`), or that it writes none. The file is never read.

The face's keys are the Keymap's "log" area, so the `?` sheet and the command palette list them.
qBittorrent numbers its log from 0 again after a restart: a full update, or ids that go
backwards, start the face over, as `ProblemLog` does.

*Engines (board 36 §7, C14; 2026-11-06, E5):* qBittorrent only. On Transmission the log face and
`~` are gone from the rail and menus, and `~` says so once in the status line (C25 K30).

## C4 — Burst: the alternative limits named from the two sets (board 31, ruled 2026-10-15)

Board [31](31-burst.html) (#62), D1–D14 as recommended:

- **D1** The state is named from the two sets, never from a setting: for each direction the
  alternative limit is compared with the normal one, 0 read as no limit (above any number).
  At least one direction faster and none slower is **burst**; at least one slower and none
  faster is **turtle**; anything else, and the preferences not read yet, keeps today's
  **alt-speed** (**D2**: faster one way and slower the other is no claim either way). The word
  never changes what `A` does or what qBittorrent stores. Someone who uses the set as the slow
  one sees "turtle", in the same yellow, with the same limits, in the same place.
- **D3** Burst is the theme's green; turtle and alt-speed stay yellow. **D4** The same gauge
  glyph, its needle up to the right for burst (`Glyphs.burst`), down to the left otherwise.
- **D5** The hero's chip prints the word, the limits and "· until 07:00" (a little fainter),
  folding to word and end at step 2 and to the glyph at step 3; mixed or the same is today's
  chip. Off, the glyph alone, its needle already pointing the way the set goes.
- **D6** "until" is when the schedule ends the current state, with the day when it is more
  than a day away ("Mon 07:00"); tooltips add "tomorrow". With the schedule off there is none.
  A hand toggle with the schedule on lasts until the schedule next flips **the other way**:
  qBittorrent acts only when its own reading changes, so a change that agrees with the hand is
  silent and the one after it ends it (burst by hand at 15:00 against 23:00–07:00 lasts until
  07:00 tomorrow). A state that differs from the schedule within 30 s of a boundary is still
  the schedule's (qBittorrent looks every 30 s).
- **D7** The chip's tooltip says whether the schedule or a hand set it; after `A` (or the chip,
  or the palette), once the server has flipped and the schedule is on, the footer's note slot
  says how long the hand toggle lasts, until the next key.
- **D8** Settings › qBittorrent › Speed has a "nights" preset (`n`): 23:00 to 07:00 every day,
  all four time keys at once. **D9** A plain summary under Days says what the schedule will
  do by qBittorrent's rule, and warns in yellow when a window past midnight reads the days
  backwards (on a day that is not picked it is on all day). A line
  under the four limits names the set; the schedule's row title follows the word.
- **D10** The guidance line under the alternative upload limit ("85–90 % of your real upload
  speed") is **not shipped**: the measurement it waited for did not support it (2026-10-15, two
  qBittorrent 5.2.3 in network namespaces behind an emulated 20 Mbit/s line with a 200 ms
  buffer). Over TCP peers a burst at 90 % or 85 % left a parallel upload the same share as no
  limit (about 970 against 914 KB/s of 2.5 MB/s) and the ping at about 200 ms; even 70–80 %
  alone kept it near 130 ms. µTP peers did back off (seeding fell to about 235 KB/s), but at
  any limit, adding about 100 ms. A percentage would promise a usable line it doesn't keep.
- **D11** No desktop notice when the schedule switches.
- **D12** The bar widget follows the word (green outline and line for burst, "M: burst"). The
  app writes `alt.kind`, `alt.until` and `alt.byHand` into the status file as additions
  within schema v2: a reader that does not know them reads today's alt-speed.
- **D13** qBittorrent's preferences (the only place the other set and the schedule live) are
  read again whenever the alternative limits flip, and after the limits sheet writes them, as
  well as on connect.
- **D14** The tray's checkbox reads "burst · until 07:00" and its icon's mark is a green disc
  with ⏶; turtle keeps today's yellow ⏷.

The server's clock is read as this computer's: the API gives no time zone, so for a server in
another zone the time printed is right and only the day and the "by hand" guess can be off.
The pure parts are `core/SpeedSets` and `core/AltSchedule`; `core/AltSpeed` puts them together
for the server the app is on.

*Engines (board 36 §7, C14; 2026-11-06, E5):* Any engine with a turtle mode: Transmission's
alternative speeds, its own clock and its forward-running days (`AltSchedule`'s Transmission rule);
off where there is none (Deluge, C25 K20).

## C5 — A magnet's files before the add (board 29, ruled 2026-10-15)

Board [29](29-magnet-files.html) (#44), D1–D11 as recommended:

- **D1** As soon as one magnet (or one link to a `.torrent`) is in the add sheet and isn't a
  duplicate, qBittorrent is asked for its metadata (`torrents/fetchMetadata`), on the current
  server's client: the answer is kept in the Web UI session, so every poll and the add after it
  must share that session's cookie or API key. A magnet is keyed by its
  infohash, so typing `&dn=…` after a whole hash starts nothing new. (#241: a magnet typed a key
  at a time is asked once the field has been still for 1 s, so the ask carries the `&tr=` typed
  after the hash: qBittorrent keeps the trackers of its first ask for a hash, D6. A paste is
  asked at once.)
- **D2** Nothing shows for the first 0.5 s, so a quick answer just shows the tree. **D3**
  "Fetching" until 10 s, "still looking" until 60 s, then "may never come" in yellow. The polls
  go at 0, 0.25, 0.5 and 1 s, then every second, and every 5 s after a minute, one at a time; they
  never stop while the sheet is open.
- **D4** `add` before the list is in adds every file, as before. (#193: on qBittorrent 5.3.0 a
  magnet added while its lookup still runs crashes the server once the metadata comes in, and the
  API can't end a lookup (D6), so the add of a magnet the lookup is still asking about waits for
  the answer, the sheet's line saying so; F4's minute is the way out, as its words already say
  `enter` adds every file. Closing the sheet doesn't drop it, as an add already out goes on, C20.
  Kept for every version until a fixed qBittorrent ships.) **D5** "add stopped" before the
  list is a started add with `stopCondition=MetadataReceived`: it stops as soon as its list
  arrives, with nothing downloaded (a plain stopped magnet never connects).
- **D6** Closing the sheet, another source over it or a batch leaves an unanswered lookup running
  on the server until it restarts or that hash is added: there is no cancel
  in the API, and add-then-delete would flash a row everywhere. The 60 s line says
  so. Any add of the magnet ends it.
- **D7** A magnet whose `tr=` host is one the library's private torrents announce to (maindata's
  `private`, every announce URL in the tracker map) is not looked up: libtorrent never hands a
  private torrent's metadata to a magnet. The line points to the site's `.torrent`. A private
  tracker the library doesn't know goes through the slow states like a dead magnet. A magnet
  handed over before the first sync waits for the library before this check.
- **D8** A link to a `.torrent` takes the same flow (qBittorrent downloads it); its duplicate
  check runs when the answer brings the hash. A dead link never fails: it stays "no answer".
- **D9** Once in, a magnet gets everything a `.torrent` gets: the tree (the paths' `<name>/`
  root stripped), the size, the free line's need of the ticked files, the files-on-disk match
  (#27) and renames with #67's disk check. The choices go with the add itself (`urls` plus
  `filePriorities`, nothing stopped and started); renames are replayed after a stopped add, as
  for a `.torrent`. A 400 to the priorities means the session was replaced: the metadata is asked
  for once more, then the magnet is added to stop at its metadata and the priorities set then.
- **D10** No lookups in a batch: it has no Files row. "one by one" gives each its own.
- **D11** Below Web API 2.11.9, or on a 404, the sheet is today's with nothing more said. A
  source qBittorrent refuses outright (another 4xx) is the same.

The pure parts are `core/MetadataLookup` (the schedule, the phases, the 200's parse) and
`core/PrivateTrackers`; `App.addLookup` is the one lookup the sheet shows, and
`Views/AddFetchLine.qml` draws its waits.

*Engines (board 36 §7, C14; 2026-11-06, E5):* qBittorrent's, and Deluge's when it lands (E6). On
Transmission the add sheet shows a magnet without files, with C25 K26's one dim line; its files are
picked in details after the add.

*Amended by C57 (AX10, 2026-12-03): the magnet's wait keeps these words per phase inside three
groups, known now, coming with the list and meanwhile; D2 and D3 unchanged.*

## C6 — The weekly recap (board 22 T8, ruled with the console)

Board [22](22-seed-console.html) draws T8 as one desktop notice on Sunday evening, off by
default, through the notices omaseed already sends, its button opening the console on 7d.
What the board left open:

- **When.** Sunday from 18:00, local time, checked every ten minutes and after each sync; once
  per Sunday (`state.json` `"notifications"."weeklyRecapSent"`). A Sunday evening omaseed did
  not run is skipped: Monday's notice would be about a week already over. It covers the server
  omaseed is on (the ledger is per server), and a week that gave nothing sends nothing.
- **The week** is the seven days ending that Sunday, Monday to Sunday, as the console's 7d.
- **The numbers**, each as the console already counts it, so the notice and the console it
  opens agree: given is the ledger's days; the ratio is the server's all-time given ÷ taken
  (the totals' ratio; a week's own ratio is ∞ for a library that only seeds); the streak is the
  ledger's; "rare torrents kept alive" are the keeping-alive block's rare ones now (complete,
  seeding, at or under the rare threshold of seeds); "paid back" are the torrents whose ratio
  crossed 1.0 this week, from what the ledger saw each one give; the best day is the weekday
  that gave most. A part with nothing to say (no streak of two days or more, nothing rare,
  nothing paid back) is left out.
- **Words.** Title "Your week", the board's two lines, the button "Open the console" (also the
  click). The ratio prints as the console prints it ("2.40", where the board's mock says
  "2.4"). The button was "open the console" while Omarchy's toasts drew no buttons; Omarchy 4.5
  draws a notice's actions in sentence case, so every omaseed notice button is sentence case
  now (ruled 2026-10-21, #111, 3148dc9).
- **The setting** is a fifth switch under Settings › Notifications, "Weekly recap", off.

The pure part is `core/WeeklyRecap`.

## C7 — Rows that are sending pulse (board 22 T5)

Board [22](22-seed-console.html) draws T5 as a 2 px green tick at a row's left edge,
breathing (opacity .25 → 1) faster the more it uploads; idle rows stay still; off under
reduced motion and only while the window is visible. The decision sheet lists it as "a setting,
off by default". What the board left open:

- **The setting** is the last row of Settings › Appearance, "Pulse sending rows", off.
- **Sending** is what the ↑ column shows as more than 0. The beat comes in four steps, so a
  speed that drifts every poll doesn't keep changing it: 2.6 s under 128 KiB/s (the board's
  96 KB/s row), 2.1 s, 1.6 s from 512 KiB/s, 1.1 s from 1.5 MiB/s (its 2.1 MB/s row).
- **Cost.** Every frame of an animation repaints the whole window (#49: the tide's halo at the
  display's rate cost about a core in a software-rendered box). So the rows share one clock
  that steps every 80 ms, about 12 times a second, instead of one animation each at 60 Hz;
  it runs only while the table is on show, the window is the active one (#49's rule, stricter
  than the board's "visible"), something uploads and the setting is on. A row reads the clock
  only while it is inside the view, so the rows the list keeps built past its edges never
  cause a repaint. When the clock stops, a sending row's tick stays, whole and still.
  Measured on 3,500 torrents with 400 uploading, a Release build in a box with a GPU, % of one
  core over 60 s: 1.6 with the setting off (1.3 before T5), 3.1 with every row on screen
  sending, 2.3 sorted by name, 1.8 with the window not in use; the halo at 60 Hz costs 16.1.
- **Reduced motion** is the settings portal's `org.freedesktop.appearance` `reduced-motion`
  (`MotionPreference`). It also stills the tide's halo, which board 22's own page stills under
  `prefers-reduced-motion`.

## C8 — A qBittorrent's settings, exported and imported (board 24, ruled 2026-10-03)

Board [24](24-backup-restore.html) §4–§6, D1 a, D2 a, D3 a, D5 a (#32). What the board left
open, or what the API decided:

- **Secrets** (D5 a) are kept out by name and by suffix (`core/QbtSettingsExport`):
  `web_ui_password`, `web_ui_api_key`, `proxy_password`, `mail_notification_password`,
  `dyndns_password`, qBittorrent 4.1's `ssl_key`/`ssl_cert`, an RSS rule's
  `torrentParams.ssl_private_key`, and any key ending in `password`, `_api_key`, `_apikey`,
  `_secret`, `_private_key` or `_token`. A file read back drops them again, and the import
  never sends one.
- **Machine-specific** (§6), unticked on import (`core/QbtSettingsImport::machineGroup`): the
  board's keys, plus `random_port`, `ssl_listen_port`, `announce_ip`, `announce_port`,
  `embedded_tracker_port`, `embedded_tracker_port_forwarding` and `current_interface_name`
  (network, for the board's own reason: a port forwarded to one machine), and `use_https`,
  `web_ui_upnp` and `alternative_webui_enabled` (Web UI: each can cut the connection the
  import goes through).
- **Folders of new categories and RSS rules.** §6 calls them machine-specific; the settings
  sheet has no "from → to" rows (those are the torrents sheet's, #33). So one more row under
  "this machine only", "category and RSS rule folders", unticked: then a folder under the
  file's default save path (or incomplete folder) moves to the same place under the target's
  (the file's own, when its save path row is ticked), and any other absolute folder is left
  out, so qBittorrent uses its default (`<save path>/<category>`). Ticked, they are kept as
  exported.
- **Matching.** Categories, tags and rules by name, feeds by URL, never by an id either
  machine gave them. What is already there is kept as it is, including a category's folder.
- **Categories' share limits** are exported, but qBittorrent 5.2.3's
  `torrents/createCategory` and `editCategory` take none (checked on the playground), so they
  are left out and the sheet counts them.
- **Order**: categories, tags, RSS folders, feeds, rules, then the preferences, last (the
  board's §8 puts RSS after them): a ticked Web UI change could move the connection the rest
  goes through. A step that fails is reported and the rest still runs.
- **The preferences** go through `ServerPreferences.apply`, as a change made in the panes, so
  the panes show them at once and App follows a Web UI port or login change.
- **Which server.** The pane acts on the server the app is on. Import needs it connected (the
  preview is read against it), so both rows dim while it is not; the board's "import is always
  on" assumed a choice of target that the app's one connection can't offer.
- **Automatic copies** (D3 a) carry `qbittorrent/<server id>.json` for each server: the
  connected server's is read just before the copy; another server keeps what the newest copy
  had. An import can read one from an omaseed backup; it finds this server's by address, then
  by id, then as the only one, since ids differ between machines (#34).
- **Keys**: `0` picks the qBittorrent group's tenth section, Backup.

*Engines (board 36 §7, C14; 2026-11-06, E5):* qBittorrent only in v1 (C25 K33 a): Settings ›
Transmission has no export or import, and Backup's scope line names the servers that have none.

## C9 — A qBittorrent's torrents, exported and imported (board 24, ruled 2026-10-03)

Board [24](24-backup-restore.html) §2, §4, §5, §7, D2 a, D3 a, D6 a, D7 a, D8 a (#33). What the
board left open, or what the API decided:

- **The file** (`core/TorrentsBackup`) is a plain tar, `.omaseed-torrents`: `manifest.json`,
  then per torrent `torrents/<id>.json` and `torrents/<id>.torrent` side by side, `<id>` being
  qBittorrent's id. It is written once through (`TarWriter`), to a temporary name that takes
  the file's place only when every torrent is in, so a failure or "stop" leaves no half file.
  It is **private (0600)**: a private tracker's announce URL carries the account's passkey, in
  the .torrent files and the records alike. The automatic copies don't carry torrents (D3 a).
- **A record** keeps the board's list. Renamed files are kept against the .torrent's own names
  under the content layout that leaves fewest renames (a torrent moved out of its folder is
  `NoSubfolder`, not a rename per file). `torrents/export` already writes a torrent's current
  trackers into its .torrent; the import still adds any tracker the record has and the .torrent
  lacks. A torrent without metadata (`has_metadata` false, or the export's 409) goes in as its
  magnet link. A torrent deleted while the export runs is left out and counted.
- **Large libraries.** The export reads 20 torrents at a time (.torrent, files, trackers) and
  writes them as soon as their batch is in; the import reads only the headers and records and
  fetches a .torrent when it is sent. Measured on 3,000 torrents (a Debug core, qBittorrent
  5.2.3 on this machine, torrents without data): export 1.0 s, import 10.6 s (adding 6.8 s,
  the check the rest), 54 MB peak for the whole process.
- **Already there** (D8 a) is any of the record's id, v1 or v2 hash on the server.
- **Save paths** (D7 a): the longest `from` a path starts with, at a folder boundary, is
  replaced by its `to`; a path no row covers is kept, and the "!" line counts those. A
  category created first takes its folder through the same rows. The rows start from the path
  maps omaseed has: when the file's server is one of omaseed's (by address) and not the
  target, each of its remote folders goes to where the target sees that same local folder (as
  it is when the target has no map); and the target's own map read backwards, for a file whose
  paths are this machine's. Only rows that change some torrent's path. With none, one row from
  the file's default save path, its "to" left to fill.
- **The add.** Each torrent is added stopped, with its content layout, folders (the incomplete
  folder said either way, so the server's own default can't send a check to a folder the files
  were never in), category, tags, speed limits, sequential and first/last piece; torrents
  whose options agree share one request, up to 20. qBittorrent answers an add before the
  torrent is in its session, so the next steps wait until it is listed. Then renames, file
  priorities, missing trackers and share limits (`torrents/setShareLimits`, as the add takes no
  action). **Automatic management** is turned on only where the category's folder here is the
  folder the files are in and there is no incomplete folder; otherwise it would move them, so
  the torrent stays managed by hand and the result counts it. **The queue**: a multipart add
  keeps no order, so the queued ones go to the bottom once more, one by one, in their exported
  order (409, queueing off, is fine).
- **The check** (D6 a): every added torrent is rechecked; a torrent counts as checked once it
  is no longer checking and was seen checking, or after three polls (a check that ended before
  the first). It starts when it is complete (nothing left of its wanted files) and was started
  or forced at export (forced again). "Complete ones start" is taken as written: a torrent that
  was still downloading stays stopped, whatever it has. Links are not checked: they start as
  exported, unless "leave them stopped", which adds everything stopped and checks nothing.
- **Renames on the target's disk** (#64, #67, upstream#85): where this machine sees the
  server's folders (`FreeSpaceProbe::localPathFor`, as the rename sheets), a rename whose old
  and new names are both on disk would move the one over the other, so it is not sent, and
  that torrent is never started; the result names it, as a warning. A new name alone on disk
  is the expected case (qBittorrent only notes where the file is); an old name alone is a plain
  rename. Where the disk can't be seen the renames are sent (#64's rule).
- **Resumable** (§7): a journal per server, `$XDG_DATA_HOME/omaseed/imports/<server id>.json`
  (0600), keyed by the file's date, server and count, holds each torrent between its add and
  its last step, saved after every batch and every poll and removed when the run ends. A run
  that fails or is stopped keeps it; the same file read again shows those torrents as "added
  last time, not finished" and finishes them instead of skipping them.
- **Which server**, as C8: the one the app is on, connected; one export or import at a time,
  its row saying how far it got, its button "stop". Not in the demo.
- **A .torrent the server can't read** (#71). qBittorrent 5.2.3's `torrents/export` repeats a v2
  or hybrid torrent's piece layer once per file sharing its "pieces root" (files of the same
  content), and libtorrent then refuses that .torrent: `torrents/add` answers 415 for the whole
  request (upstream#97). `TorrentFile::repairPieceLayers` cuts such a layer back to one copy (only
  whole copies of it; the info bytes, so the hashes, untouched), on export and again on import,
  for files exported before. A 415 that is left is about one torrent, not the server: the batch
  goes again one torrent at a time (a 409 then means the batch had added it), the one refused is
  named ("qBittorrent couldn't read the .torrent of …") and the import goes on. Board 24 §7's stop
  is for a server gone or a disk full, so this keeps to it (confirmed 2026-10-22, C20).

*Engines (board 36 §7, C14; 2026-11-06, E5):* The file stays engine-neutral, but only a qBittorrent
exports and imports torrents in v1 (C25 K33 a); an import into another engine is the later "move a
library" step (C14 E10, #88).

*Amended by C62 (XC5, 2026-12-03): with no path map, the one save-path row comes from the folder
most of the file's torrents are in when none is under the default.*

## C10 — A server is tested before it is saved (#68, ruled 2026-10-15)

Settings › Servers' sheet works like first run (docs/14, M2): a server is not saved until a
test has said something about it.

- **A new server:** `save` is dimmed, out of the `tab` cycle, with "test first" at the right
  of the sheet's footer, and `test` is the primary action (`enter` in a field tests). A passing
  test makes `save` the primary. A failing one turns the third button into `save anyway`
  (not the primary: `enter` tests again), so a server that is down right now can still be
  added on purpose.
- **A test answers for the address and login it ran with** (URL, auth mode, username,
  secret). Changing any of them clears the answer and `save` waits again; the name and the
  path map are not part of it. An answer that comes back after the fields changed is dropped.
- **Editing an existing server** — *confirmed 2026-10-22 (C20):* it needs a new test only when its
  URL, auth mode or credentials (username, a newly typed key or password) changed. A rename, or a
  new path map, saves straight away; putting the old address back saves straight away too.
- **Q23 still holds:** the test that let the server be saved, passed or failed, is carried
  onto the new row; one for other fields is not.
- `Kit/Sheet` keeps its buttons when only their labels or states change, so the keyboard
  stays on `test` while `save` changes under it.

## C11 — Whose settings, which backup (board 34, ruled 2026-10-15)

Board [34](34-settings-scope.html), D1–D9, each the recommended option (#70). What the board
left open, or what building it decided:

- **The scope lines** (D1 a, D2 a) are `Views/ScopeLine`: the Kit banner's look (an accent rule
  and the `i` glyph) on the idle fill, wrapped, the link in accent with its key dim before it.
  `Kit/Banner` is one line high and could not hold them. qBittorrent's line names the other
  server when there is one ("private has its own: s switch server"), says "the other servers"
  when there are more, and has no link with one server.
- **`t`** (D1 a) works in omaseed's Backup only, from the nav or the pane, and lands on
  qBittorrent › Backup with the keyboard on Export torrents. The help sheet has no Settings
  section, so the footer is where `t` is listed — *confirmed 2026-10-22 (C20).*
- **omaseed's Backup** names whose qBittorrent settings a backup holds ("with public's and
  private's qBittorrent settings") and reads the connected server's settings when it opens, so
  a backup made by hand carries them as they are (before, only after an export or a weekly
  copy). The automatic copies' row no longer repeats that, since the scope line says it.
- **The rows and results** (D2 a) name the server; the export rows' captions end with the file
  they propose ("Saved as qbittorrent-public-2026-10-16.json"). The settings import sheet's
  columns are "public now" and "from private" (the file's server; "from the file" when it has
  none), its button "export public first"; the torrents sheet's "from" line names its file's
  server the same way. A file read from an omaseed backup says "From private's settings in
  omaseed-….omaseed, read …".
- **The select** (D3 a) is `Views/ServerSelect`, taking the server list as its model and
  knowing nothing of App, so board 33's palette, if ruled, can share the model. Its list is the
  Kit menu, which gained a footer, a per-row note (not a key) and coloured glyphs for it. The
  dots are the Servers pane's: the server omaseed is on is green when it answers, red when not;
  another is green with its torrents counted when its last test answered, dim and "offline"
  when it failed, dim with no note when nothing is known. Opening the list probes the other
  servers quietly (App::probeOtherServers: the list updates, no server sheet hears it). An
  offline server can still be picked. The list opens with its cursor on the next server, where
  `s` would go.
- **The keys** (D4 a): the select is a nav stop between About and Speed; on it the pane on show
  stays as it was, and `enter`, `space` or `l` open the list. `s` works from every qBittorrent
  pane and from the select; every one of their footers, Backup's too, says "s next server".
  Below 700 px the nav folds into tabs and there is no select; `s` still switches —
  *confirmed 2026-10-22 (C20).* Since v0.5.0 (C24 H10, #170) no footer says it: the `?`
  sheet's block "in a sheet" (also Settings › Keybindings) has `s` next server.
- **After a switch** (D5 a) from the select or `s`, the footer's right end says "omaseed is on
  private now · the library too" for 8 s; Settings › Servers' `d` doesn't add it.
- **Copy from another server** (D6 a) is a row of its own between Import settings and the
  torrents, with a select of the other servers (`space` on the row opens it) and `copy…`. The
  other server is read by `QbtSettingsFetch`: a client of its own with the stored login, no
  retries, 8 s per request, a probe, the export's five reads, a sign-out after a password
  login. What it read is kept as that server's newest settings for omaseed's next backup.
  **The fallback** is the newest of what this run read of that server and what the newest
  automatic copy holding it has, by the settings' own date, so a server read earlier in the
  session needn't wait for a weekly copy — *confirmed 2026-10-22 (C20)* (the board says "the newest
  omaseed copy"). The sheet's line says why it couldn't read ("no answer in time",
  "connection refused", "wrong username or password") and the date of what it shows. With no
  other server the row is dimmed and says to add one. A demo's "other server" is the demo
  server's own settings with one queue limit moved.
- **The MIME types** (D7 a) are `data/io.github.diogochaves.omaseed.xml`, installed to
  `share/mime/packages` in the `mime` component. A `cmake --install` outside `DESTDIR` runs
  `update-mime-database` on its prefix; a package (the PKGBUILD's `DESTDIR` install) leaves it
  to shared-mime-info's pacman hook, so the PKGBUILD needed no change. The settings export
  stays `application/json`, with no magic rule (the board's reason: key order).
- **The pickers** (D8 a): Import settings opens on "qBittorrent settings or omaseed backup
  (*.json *.omaseed)", then each alone, then All files. `BackupFormat` reads a tar's manifest or
  a JSON file's "format": a torrents export chosen there is sent to its own row, anything else
  is "neither a qBittorrent settings export nor an omaseed backup". Restore's picker keeps its
  name filters; the MIME type adds nothing a name filter doesn't there.
- **D9 a:** the .desktop entry's MimeType is unchanged, and `tst_mimetypes` checks it.

*Engines (board 36 §7, C14; 2026-11-06, E5):* Each engine with a saved server has its own group,
its select listing only that engine's servers (C25 K32). omaseed's own backup and its copies carry
qBittorrent's settings only; a Transmission's stay on it, and the scope lines say so (K33).

## C12 — Servers in any state, and the error notice (boards 33 and 35, ruled 2026-10-16)

Board [33](33-servers-any-state.html) (#69, #72), D1–D9 and D11–D23 as recommended, built; D10,
D24 and D25 (the tray and the widget's shared menu, docs/20's changes, "In the bar") are C13.
Board 33's notice look (D21, D22) was ruled on its own board,
[35](35-error-notice.html), N1–N8 as recommended, and is built with it. With two servers or
more a way to the others is always on screen; with one, nothing offers to switch (D19).

- **Last seen (D5 a)** is `ServerListModel`'s: per server the torrent count and when, or why the
  last try failed ("sign-in refused", "didn't answer") and when, in state.json's `servers`
  section (`<id>.lastSeen = {torrents, at, error, detail}`). It is written as the app syncs, at
  most once a minute while the count does not move, on a failure, and on a switch away. No
  request goes to a server the app is not on. The list's `serverState` and `countLabel` roles
  give the current server's live state (live, syncing, down, refused, certificate) and the
  others' remembered one. Board 34's `ServerSelect` (C11) still probes the other servers when
  its list opens; the palette and the rail don't (D5 a's "no requests").
- **The rail (D1 a, D7 a, D12 a, D16 a–D18 a):** the servers are a block pinned under the
  scroll, the idle fill under a hairline, "servers · N" with a fold chevron, each row a dot and
  its count ("down", "!" after a failed try). Folded (`z`, the heading, `enter` on the line) it
  is "● NAME ▴ · N servers", app-wide in state.json's `general.serversFolded`, open the first
  time. The short-window rule leaves the filters at least 5 rows (and their heading); below
  that the block shows folded without saving it, and a hand unfold opens it over the filters,
  opaque with an accent edge, until `esc` or a pick. 5 rows at most, then "… N more · ctrl+s".
  With two servers the rail shows in every state but the log face; while there is no list
  (empty, first sync, lost or refused before a list) it is the block alone, `serversOnly`.
- **The colours follow docs/35 N3, not board 33's mocks:** a server omaseed retries on its own
  (didn't answer, can't be found, too slow) is yellow everywhere: the notice, the hero's dot,
  the rail's "down", the add sheet's chip. Red is for a server that needs you (sign-in refused,
  403, certificate, an unreadable answer) and for a failed action.
- **The switch (D2 a–D4 a, D14 a)** is one `App.switchServer`, which makes the server the
  default as `setDefaultServer` did. `ctrl+s` (app-level) opens `Views/ServerPalette`; the
  current server first ("on it now", live figures), the cursor on the next, `,` to Settings ›
  Servers on the cursor's row. The hero's server line takes a ▾, a hover fill and a click (the
  lone dot at step 4); its tooltip adds "switch server · ctrl+s". `:` lists "switch server…" and
  one "switch to NAME" per other server (`switchTo:<id>`), and both run while the server is lost
  (`Keymap.isOffline`). The read-only guard lets `ctrl+s` through.
  *Changed by C24 H15 (v0.5.0): the server line, its ▾, hover and click are the status line's
  server lane (`MainView.serverLaneText()`), the same words; the footer's "last sync HH:MM" is
  "list from HH:MM", as the notice says it, and a live server's line ends in "synced now".*
- **One server (D19 a):** no block, no ▾, no `:` rows, no hint; `ctrl+s` answers in the footer
  "one server · add another in Settings › Servers"; the `?` sheet lists it dim as "Switch
  server, with two servers or more".
- **Words (D6 a, D9 a, D11 a, D23 a):** `core/ErrorWords` is the one table (a QtTest row per
  line of board 33's): the window's notice, the add sheet, the footer's failed actions and the
  desktop notice all read it. The desktop notice's summary is the window's headline and its body
  the window's line, with the retry figure the engine counts down (Q16): "private didn't answer"
  / "Nothing is listening at 127.0.0.1:8091. omaseed tries again in 10 s." The hero says "NAME ·
  sign-in refused"; a refused sign-in is not retried until `R`, a new login or a switch; the
  footer says "not synced yet" where it said "last sync" and nothing. A key the guard stops
  says "private is unreachable: p waits until it answers". Settings › Servers says "in use" and
  "switch to it" (the server sheet's button too), its footer names `d` (with two servers) and
  `a`, and its other rows keep what was seen last ("4 torrents last time", "sign-in refused
  today 23:28"). A 403 to a cookie login reads as a ban ("NAME refused omaseed"); to a key or
  to no login, as a refused sign-in.
- **The notice (docs/35 N1–N8)** is `Kit/Notice`: under the hero, the window's width, the body
  starting under its line; in a sheet (`Kit/Sheet.headBand`) under the head, edge to edge;
  from the footer, docked above it, opaque, over the table. It grows in over 120 ms (at once
  with reduced motion) once the server is declared lost. The line keeps the retry countdown in
  a slot of fixed width; under about 600 px the actions go under the line. The lost server's
  line adds "The list below is from HH:MM." before the retry, where board 33 put it after —
  *confirmed 2026-10-22 (C20).* Actions: "retry now", "edit login" (the server sheet, editing, the
  keyboard on the password) or "review certificate", then "switch server" with two servers.
- **The footer's failure (docs/35 N8):** a refused action is one sentence with a red ✕
  ("Field Recordings wasn't moved: qBittorrent can't create or write /proc/omaseed") that stays
  until the next key, with "details" opening the band above the footer. The next key (`esc`
  included) closes it and clears the sentence — *confirmed 2026-10-22 (C20)* (the board names esc, a
  click outside and "details" again).
  *Changed by C18 D2 (v0.4.0): an action on torrents from the table says it in the outcome
  strip, its "details" opening the same band above the strip. Other actions (the details
  tabs, settings, an add) keep this sentence.*
- **The add sheet (#72, D13 a–D15 a, D20 a):** with two servers its title is "Add torrent to" and
  a chip (the server's dot, its name, ▾) that opens the palette, as `ctrl+s` does; the foot never
  says "server: NAME" (one server: "Add torrent", nothing). A switch from the sheet keeps it open
  with what was typed, category and tags kept by name; once the new server's first sync is in, the
  default save path (unless one was typed), free space, the library check and the files match are
  read again and one yellow line says what moved, a category or tag the new server lacks named
  "new there and will be created" — *confirmed 2026-10-22 (C20)* (the board marks the chip "new").
  While the server is down the band is yellow ("NAME isn't answering"), free space says it is
  unknown, and `add when back` holds the add (as stopped or not) and sends it, built from the
  fields as they are then, when the server answers or the app is on another one that does. A
  refused add is the red band in ErrorWords' words.
- **The server sheet's failed test (board 33's N5, #126):** docs/35 N7's band under the sheet's
  head, edge to edge, red, or yellow for a timeout (C17 D11), in `ErrorWords::forTest`'s words
  ("Nothing answered at 127.0.0.1:8095" / "Check the address and port, and that qBittorrent's
  Web UI is on (Tools › Options › Web UI)."), with no actions of its own ("test" and "save
  anyway" stay the sheet's buttons, C10) and the technical text under "details" with copy. The
  line under the fields now says only "testing…" and a pass. First run keeps its own line.

*Engines (board 36 §7, C14; 2026-11-06, E5):* The words name the server's engine (`ErrorWords`, the
rows' sentences, the status line: "seedbox (Transmission) …"); what is qBittorrent's own (its log,
its Web UI, its settings, its backups) still says qBittorrent.

## C13 — The tray and the widget share one menu, and one setting (board 33 §11, ruled 2026-10-16)

Board [33](33-servers-any-state.html) D10, D24 and D25 as recommended (#73). Choosing the widget
loses nothing the tray had: the tray and the widget popup's ⋯ show one menu, built once in the
app, and Settings offers the two as one choice.

**This entry supersedes**, as board 33 §11 lists, the lines of the widget's ruled boards it
contradicts; the boards themselves stay as ruled: [docs/20](20-companion-widget-contract.md)
§1 (Round 4 "No start/stop buttons", Q7), §3 (the head's three buttons, the keys), §5 (read
and act) and §8, and docs/07 §1 ("No quit"). [`plugin/STATUS.md`](../plugin/STATUS.md) is the
status file's contract as built.

- **One menu (D24 a):** `integration/BarMenu` holds the rows and answers `invoke(id)`. App
  feeds it (`AppBarMenu.cpp`): the servers from `ServerListModel` (C12's last-seen figures), the
  alternative limits' check and word (docs/31: burst, turtle) and whether the server answers.
  Rows: with two servers or more a "servers" caption, one radio row per server (the current
  one checked, its figure at the right: "4 torrents", "sign-in refused", "first sync") and a
  separator (D19: none with one); then alternative limits, stop all, start all; a separator;
  add torrent…, settings…; a separator; quit, the last row. Alternative limits, stop all and
  start all are off while the server does not answer (docs/20 §3: disabled, not hidden). A
  server row switches through `App::switchServer`; add brings the window up on the add sheet,
  settings on Settings, quit is a real quit (queued, so a D-Bus caller still gets its answer).
- **The order is one for both**, the order the issue gives and W1 draws (servers, limits, stop
  all, start all, add, settings, quit). Board 33's T0 kept the tray's "add torrent…" second,
  under "show omaseed"; it now sits with settings, after start all — *confirmed 2026-10-22 (C20).*
- **The tray (D10 a):** "show omaseed", the two figure rows (Fig. 18), then the shared rows. A
  server row is a radio (the shell draws ✓); DBusMenu has no column on the right, so its figure
  follows the name: "private · 4 torrents" — *confirmed 2026-10-22 (C20)* (T1 puts the count at
  the right). The row's check follows the app, not the click: a refused switch leaves it where the
  app is. A middle click is the menu's alt-speed.
- **The widget (§11 changes 3 and 4, W1, W2):** a fourth head button, ⋯ (`ctrl+.`), draws the
  status file's `menu` under the head, in the card style (Title Case labels from the app,
  UPPERCASE caption), with the popup's own key at the right of alt-speed (A) and add (m). With
  two servers or more the server line ends in ▾ (▴ while open) and a click on it, or `ctrl+s`,
  opens just the server rows. In the menu `j` `k` move, `↵`/`space` pick, `esc` closes it; the
  sections' cursor is hidden meanwhile. A server pick switches and the popup stays to refill;
  alternative limits, stop all and start all close the menu; add, settings and quit close the
  popup. A server row's right-hand words are "N torrents" in ⋯ as in ▾, where W1 printed the
  bare count — *confirmed 2026-10-22 (C20).* With four buttons the server line elides sooner
  ("PRIVATE · QBITTORRENT 5.…"); it was not shortened.
- **Round 4 and docs/07 §1 (§11 changes 1, 2):** still no start or stop buttons and no
  per-torrent start or stop (`p`/`P` unbound); stop all and start all are menu rows. Quit is
  the menu's last row, after a separator, in both.
- **The status file (§11 change 5):** within v2 (board 31 D12's rule; `v` stays 2), `servers`
  `[{id, name, current, state, count, seen, reason}]` (state ok · down · refused · first-sync ·
  unknown; a certificate refusal is "refused") and `menu` `[{id, label, kind, checked, enabled,
  detail, urgent}]`. `detail` and `urgent` are added to §11's row fields so a row says its figure
  without the widget joining it to `servers` — *confirmed 2026-10-22 (C20).* `label` is the card
  style; the tray keeps its lower-case words. Captions and separators have ids of their own
  (`servers`, `separator:…`) that do nothing. A widget that does not know them, or an app that
  does not write them, shows the popup as before (no ⋯, no ▾).
- **The bus (§11 change 6):** `SwitchServer(s id) → b` and `Invoke(s id) → b` on
  `io.github.diogochaves.omaseed.Status`. Ids: add, alt-speed, stop-all, start-all, settings,
  quit, `server:<id>`. Unknown or disabled: false.
- **"In the bar" (D25 a, §11 change 7):** Settings › Appearance has one row, "In the bar:
  widget · tray icon · both · none", in place of the Tray icon and Bar widget rows, and a
  "Widget" row with customize. The heartbeat and `trayIconMode` are unchanged; the row is read
  from the widget being in the bar and the mode, and writing it sets both: widget = in the bar
  + auto; tray icon = out + auto; both = in + always; none = out + never. Nothing stored is
  migrated: the old settings read as one choice — in the bar with "never" reads as widget (auto
  hides the icon while the widget runs anyway), out of the bar with "always" as tray icon —
  and the first pick writes the mode it stands for. Without the shell or the packaged widget,
  widget and both are off; while the widget goes in or out the row shows the choice asked for.
- **The tray heartbeat note (§11 change 7):** unchanged; `plugin/STATUS.md` says the two are
  one choice in Settings.
- **The manifest version** stays: the contract changes within v2 and the widget ships with the
  app.
- **The window, a third place (C24 H9, v0.5.0, as built):** the rail's mark and `ctrl+.` open
  the omaseed menu (`Views/AppMenu`) under the mark. Its rows are these, in this order, from
  the same `BarMenu` (`App.appMenuRows`, in the tray's words; a pick goes through
  `App.invokeAppMenu`, the tray's and the widget's invoke), with a head (omaseed, its version,
  the status line's server words) and, before quit's rule, a "this window only" block of the
  window's own rows: seed console `` ` ``, log `~`, commands `:`, keys and help `?`, hide window
  `q`. Each row teaches its key (alternative limits `A`, add `a`, settings `,`, quit
  `ctrl+q`); quit reads "quit omaseed" and asks first while a move runs, as `ctrl+q` does, and
  alternative limits leaves `A`'s note. The old ⋯ menu's other rows (speed limits…, alt-speed
  limits…, columns…, select all, fold rail) are `:` rows and keys.

## C14 — Engines beyond qBittorrent (board 36, ruled 2026-10-16)

Board [36](36-engines.html) E1–E11 as recommended (#60). omaseed becomes the torrent frontend
on Omarchy for any engine it can drive well; qBittorrent stays the reference and loses nothing.

- **Shape (E2 a):** one internal model shaped like qBittorrent's, in omaseed's terms
  (`TorrentPatch`, `SyncDelta`); an `EngineClient` per server, which translates its wire format
  at that edge and nowhere else; `EngineFeatures` resolved after the probe from engine and
  version, carrying values (how torrents are grouped, which file priorities, which share-limit
  actions, queue or not). Deltas are the sync contract; engines without them go through a
  shared differ. No bridge.
- **Engines (E3 a):** Transmission 4.1 and later, JSON-RPC 2.0 only (older daemons refused, in
  words that say why); then Deluge through deluge-web's `/json`; rTorrent only when asked.
- **What an engine can't do (E4 a)** is hidden wherever it would be offered: menus, palette,
  keymap, ? sheet, add sheet, limits. A details tab the engine can't fill says so in one line.
- **Words (E5 a):** one-per-torrent groups use the categories section, many-per-torrent ones
  the tags section, each called what the engine calls it (labels).
- **Settings (E6 a):** Settings › qBittorrent stays as it is; each engine gets its own, smaller
  pane after it works; until then the shared part sits on the server's page.
- **qBittorrent-only features (E7 a):** the log face, the log-based problems, settings export
  and import, files before the add stay, behind the feature record; other engines fill "why it
  errored" from their own error text.
- **First run (E8 a):** the detector keeps to port probes and local hints (process, config
  file) and names the likely engine; the unauthenticated HTTP check happens only when the user
  picks or tests that address.
- **Order (E9 a):** E1 (neutral types) and E2 (the interface) first, with no visible change,
  proven by recorded qBittorrent fixtures and the walks; Transmission code only after.
- **Later (E10 a):** moving a library between engines, on top of C9's export and import.
- **Playgrounds (E11 a):** other engines run in podman containers from the `archlinux` image,
  started by `scripts/dev/test-server.sh` (Transmission on :8085, deluge-web on :8086); nothing
  is installed on the host.

The rulings board 36 §7 lists (Q16, Q27, C2–C5, C8, C9, C11, C12, M12, M18, N1) are unchanged
for qBittorrent; each has gained its line about other engines (E5, #86, 2026-11-06).

## C15 — Move a folder (board 42, ruled 2026-10-18)

Board [42](42-move-a-folder.html) M1–M20, all as recommended (#95). A folder of the library,
not a selection, moves to another drive as one job that can run for hours: every torrent keeps
its place below the folder, a preflight checks before anything is sent, the job runs in waves
it can pause, survives a hidden window and a restart, and ends with one summary. (C14 is the
engines ruling, kept on the `engines` branch until that work lands; the board's M numbers are
its own, not the manual pass's M8–M18 below.)

**This entry changes C2 D2 for moves made by a job:** the log is read on every poll for the
job's whole life, not 30 s. Set location keeps D2.

- **Picking (M1, M2, M3):** a folders group in the rail, after categories: each save path is a
  row, a save path under another sits under it, a drive's top with no torrents of its own is a
  dim foldable heading (one that is itself a save path is a row, "4 here"). Picking one filters
  the table to it and everything below, as a category does. The row shows the name and the
  torrent count (the job's % while it moves); bytes on disk (qBittorrent's `completed`), save
  paths and loose files go in the scope line and the row's tooltip. The scope line offers
  "move this folder…"; so do `shift+m`, the row's menu and `:` "move folder…" (`m` stays set
  location). The Save path column cuts from the left.
  *Changed by C24 H5 (v0.5.0): the scope line is the title bar's: the folder's name is the
  title, and its sentence takes the facts in board 46's order, "49 torrents · 1.32 MB on disk ·
  2 loose files · PATH" ("loose files" for "files no torrent owns", the save paths when there
  are several); while that folder moves, "moving to PATH · 17 of 49 landed". "move this
  folder…" is a title-bar tool. A move's "show" (M10) is the title too ("The move of NAME",
  "From the move sheet"), the line's link a tool beside it: "all torrents", or "back to the
  sheet" with esc.*
- **The field (M4):** the folder's new path, prefilled with its current one; browse picks a
  parent and the sheet adds the folder's name. Each torrent's new save path is the new path
  plus its save path below the folder.
- **Room (M5):** bytes on disk plus the loose files when carried, against free space read on
  this machine (or qBittorrent's figure for its default drive) less the low-disk threshold
  (Q16). Short turns the move off with the figures; can't tell is a yellow line and the move is
  allowed; the same drive needs no room. "The same drive" is one device, not one mount point: a
  btrfs subvolume is another drive, since a rename into it copies (#240). Read again before
  every send.
- **Writable (M6):** qBittorrent 5.2.3 answers 200 for a folder it can't write
  (seen on a server). A local check against the owner of the folder's files when
  omaseed sees the disks, and always the smallest torrent alone first: if it fails, the job
  stops with its reason before anything else moves.
- **Automatic management (M7):** a yellow line with the count and the category's folder;
  nothing changed (setLocation turns it off; turning it back on would move the torrent back).
- **A file already at a torrent's target (M8):** qBittorrent keeps it and reports the move done
  (upstream#123). Those torrents are left out and listed in red; the rest go.
- **Loose files, which (M9):** under no torrent's content path and none of a no-subfolder
  torrent's files; never loose: `.parts`, `*.!qB`, `Thumbs.db`, `desktop.ini`, `.DS_Store`
  (the list is shown); changed in the last 15 min stays; unreadable is unknown and stays; the
  preflight's list is the dry run; with no local view nothing is shown or carried, and the sheet
  says so.
- **The running job (M10):** a band under the hero in board 35's box (C12), accent kind, with a
  2 px progress line; pause / show / details. "show" lists the job's torrents in the order sent,
  with a Move column (moved, failed, moving now, queued, waiting, left out).
- **Pause and end (M11):** pause stops sending; the ones already with qBittorrent (3 at most)
  finish. End the move = pause, then the summary; nothing moves back; "move the rest…" reopens
  the sheet and skips what is already there.
- **Order (M12):** smallest first, keeping 3 in qBittorrent's queue (one moving, two behind).
- **Hidden, quit, restart (M13):** hidden to the tray the job goes on, the tray tooltip carrying
  its line (M20). Quit asks (keep running / pause and quit). After a crash, a logout or a reboot
  the job resumes by itself at the next start. It is saved in
  `~/.config/omaseed/moves/<server id>.json`.
- **Stuck (M14):** nothing landed for 4 × the current torrent's expected time and at least
  10 min (a file growing at the destination counts as progress): stop sending, a yellow band
  that says a qBittorrent restart usually frees it, one notice; after the restart the job sends
  again what hadn't landed.
- **Failures (M15):** a failure marks the torrent and gets C2 D1's block; the job goes on. No
  space, the first torrent failing, or stuck pause it. Errors and missing files in the next 24 h
  are tied to the job's record.
- **The end (M16):** a green summary band until closed, its record in details; one desktop
  notice (a job that pauses itself gives one too); recheck the failed ones smallest first and
  start those that come out complete; retry them to the job's target; set location….
- **Carrying loose files (M17):** automatically after the last torrent lands, when the
  preflight's tick is on (on by default when omaseed sees the disks): copy to a temporary name
  hashing as it reads, read back and compare, rename into place, remove the source; the same
  drive is a rename; the same file at the target counts as carried, a different one leaves
  both; folders left empty at the source are removed. Nothing is ever deleted otherwise.
  (#98) The sheet's dry run is what is carried, kept beside the job so a restart carries the
  same list; a file changed since (size or time) or in the last 15 min stays. A full
  destination drops the partial copy and stops the carry; pause does the same and waits.
  (#203, assumed, to confirm) "Folders left empty" covers the torrents' own move too, both
  ways: qBittorrent removes each torrent's own subfolders, never the save path it leaves, so
  after the move omaseed removes the save paths it emptied and the folders above them, up to
  and with the folder (a folder's move), or up to the move's destination below which they sat
  (a move back; the folder at its new place too when the move was a folder's). Empty folders
  only (rmdir: a hidden file keeps one), on disks omaseed sees; never a destination, a folder
  a torrent is saved in, qBittorrent's default save path, or a folder holding one. A
  selection's own move leaves its folders as they are.
- **More than one move (M18):** one job per server at a time; a second is queued after it.
- **Words (M19):** core/ErrorWords, board 42 §8: 409 "qBittorrent can't create FOLDER", 403
  and a 200 followed by "Permission denied" in the log "qBittorrent can't write to FOLDER",
  never a sign-in word. (#98) On 5.2.3 every unwritable destination tried (an existing 0555 or
  0000 folder, a root-owned one) logged "Permission denied", from file_rename, file_open or
  mkdir, naming the source file; "No such file or directory" reads "qBittorrent can't reach
  FOLDER … Check that both drives are mounted."
- **A torrent still downloading into the incomplete folder (#98, checked on the playground):**
  setLocation changes its save path at once and moves nothing; its data stays in the
  incomplete folder and qBittorrent moves it to the new place when the download finishes (the
  move's log lines come then). The job counts it moved at once: none of its data is in the
  folder being moved.
- **Outside the window (M20):** the tray tooltip carries the job's line; the bar widget is
  unchanged (a docs/20 change, later).

*Amended by C61 (FT1, FT2, 2026-12-03): M8 leaves a torrent out unless its whole copy is already at
the target at its sizes; then the torrent is pointed at that copy and rechecked, with no room and
no wave.*

## C16 — A better set location (board 43, ruled 2026-10-18)

Board [43](43-better-set-location.html) L1–L12, all as recommended, and L13 (#101). Every move
is a job: a folder (C15) and a selection are two ways to start one, on the same checks, waves,
saving and summary. (C14 is the engines ruling, kept on the `engines` branch until that work
lands.)

**This entry changes C2 D2 for every move:** the log is read for the move's whole life (M15).
D2's 30 s watch stays for renames and deletes.

- **One move for both (L1):** set location runs on board 42's job. The folder move's sheet, in
  a selection mode, replaces LocationSheet: every move gets the checks, the waves (smallest
  first, the first alone, 3 queued), saving and resuming, and the log for its whole life.
- **The name (L2):** "Move…" in the menus, the palette and the sheet ("Move 4 torrents",
  "Move NAME…"); `m` kept; `:` still finds "set location".
- **Which checks show (L3):** board 42's lines (M5–M8) and the shared-data guard (#28/#35),
  each only when it says something; room only across drives; when all pass, one green line.
- **Places (L4):** a list under the field on ↓ or typing: recent destinations (the last 8 per
  server, in state.json), the library's folders with counts, the categories' folders; then
  browse.
- **Several save paths (L5):** when the selection's save paths differ, a choice: "into one
  folder" (the default, today's behaviour) or "keep their places below ROOT" (board 42's rule;
  ROOT is their deepest common folder).
- **The band (L6):** it appears once a move has run 3 s; a move that lands sooner shows none.
- **A quick move (L7):** the footer's note line (D2's) says it landed, "2 moved to …", for
  6 s; no band, no notice. *Changed by C18 D1 (v0.4.0): the outcome strip says it, and the
  row's status cell.*
- **The notice (L8):** for a selection, one desktop notice only when the band showed and the
  move ran past a minute or the window was hidden at the end. A folder move keeps M16 (always
  one).
- **Failures (L9):** the log is read for every move's whole life (M15); a failure gets C2 D1's
  block and the summary's recheck smallest first / retry. *Changed by C18 D1 (v0.4.0): a
  quick move's failure is the red strip, no longer the footer's note.*
- **Live bytes (L10):** for a torrent moving, MoveJob's growth probe reads the target's file
  sizes every 2 s through the path map and feeds the band's bytes, %, time left and the row;
  without a local view the band says it can't tell.
- **Move back (L11):** on the summary of every job, folder or selection: the sheet with each
  torrent to its own old place, checked as any move; it says automatic management stays off.
- **A move while another runs (L12):** checked now, queued behind it ("move after games"); the
  band names what is next; details lists the queue, each with cancel. M18 for every move.
- **A server whose disks omaseed can't see (L13):** a NAS or a remote server without a path map.
  The sheet says once which checks ran on the server (through qBittorrent's API) and which
  can't run here, so a remote move never reads as checked as a local one. What runs on the
  server: the destination's existing names, through `app/getDirectoryContent` (M8's guard,
  #102), and the probe torrent sent alone (M6). What can't run here: room (unless qBittorrent's
  figure for its default drive applies), the local writability check, the loose files' age,
  size and carry (their names are listed as staying behind), live bytes (L10).

*Amended by C61 (FT1, FT2, FT8, 2026-12-03): every move, folder or selection, uses a complete copy
already at the destination instead of leaving the torrent out; move back stays an ordinary move
back.*

## C17 — Skipped files and the disk (board 44, ruled 2026-10-21)

Board [44](44-skipped-files-and-the-disk.html) D1–D13, all as recommended; D10 ruled "drop"
earlier the same day. A file a torrent starts writing is created at its full length at the tick,
even on a stopped torrent; on `ntfs3`, `exfat` and `vfat` that allocates it in full and skipping
it later keeps it (#116). qBittorrent never deletes a skipped file and its API can't, so omaseed
shows that space and frees it where it can see the disk.

**This entry changes N1:** a big widening of a torrent's selection waits before it is sent (D5).

- **On disk (D1):** a column in the Files tab with each skipped file's allocated size, and a
  footer count; only when some skipped file holds space, only when omaseed can see the folder
  (board 25's FreeSpaceProbe check). #118.
- **The band (D2):** yellow, when skipped files hold more than 1 GiB or 5 % of the torrent. #118.
- **Free the space (D3):** stop, delete the skipped files with no downloaded piece (inside the
  content path, not shared, not open), start, no recheck. Files with pieces: on v1-only
  torrents included with a recheck after the start; on a hybrid left, with "add it
  again" and its cost named, because a recheck there hits libtorrent 2.1.2's
  `torrent_inconsistent_hashes` (#115). Board 28 names that error on a hybrid. #118. A v2-only
  torrent is treated like a hybrid (C29, #182).
  `shift+f` has its keymap row (the `?` sheet's "F free the space") and the Files tab's `:`
  palette offers "free the space…" (#160); both, like the key, whenever a skipped file holds
  space on a disk omaseed sees, the band or not.
- **Disks omaseed can't see (D4):** an "at least" hint from skipped files with progress above 0 %,
  pointing to path maps, no action. A NAS share mounted here and mapped counts as seen. #118.
- **Hold back a big selection (D5–D7):** a widening that adds more than 1 GiB, or the whole
  torrent, waits 3 s (restarting with each change), running or stopped, with Undo and Send now;
  rows change at once, skips go at once, leaving sends, a net-zero change sends nothing. #119.
- **Name the driver (D8):** for `ntfs3`, `exfat` and `vfat` only, Save to, the Move sheet and a
  Files tab tick name the driver and count the full size of every newly ticked file at the
  tick. The newer `ntfs` driver, Linux filesystems and unmeasured types get no line. #120.
  A tick that doesn't fit there always waits in D5's band, whatever its size, so it can be
  undone before anything is written (C28, #159).
- **FAT32 (D9):** files of 4 GiB or more on `vfat`: a red line naming them, with "Skip these";
  the add stays possible. #120.
- **No incomplete-folder hint (D10):** omaseed never suggests one: it doubles the space a
  torrent uses while downloading and adds a move step (#117).
- **Stuck move (D13):** a finished torrent whose `content_path` is still under its
  `download_path` gets a red problem with the log's reason, Show both folders and Set
  location…. #121. Built: `ProblemMatch::isStuckMove` (progress 1, not moving, a download path
  other than the save path, the content under it and not under the save path) and
  `describeStuckMove`; `ProblemLog` publishes it as the torrent's `problem` (an error, when
  there is one, wins), reads the log once when one turns up, and drops that move's yellow
  failure. The row's status cell reads "move failed" with ✕ in the error colour
  (`TorrentModel::StuckMoveRole`). The partial copies are named (`PartialCopies`, "N files,
  SIZE") where `FreeSpaceProbe::localPathFor` sees the destination, "No partial copies are
  left" when there are none, otherwise "may be left". *Not as the board drew it:* "Set
  location…" opens board 43's sheet as for any move, not aimed at the destination it never
  reached: qBittorrent ignores a move to the save path it already has, and a recheck is what
  moves it once room is made (`scripts/dev/research/121-stuck-move`). The block offers that
  recheck, `c recheck`, between the two, and says "Once there is room, a recheck moves it
  there." (C28, #158).
- **Words (D11):** a timeout reads "home isn't answering" (yellow, waiting); refused or no route
  "home is unreachable" (red). #122. Built: `ErrorWords` gives a timeout the kind `waiting`
  (W1's line, the seconds since the server last replied, `GlobalState::silentSeconds`, and
  "waiting · N s" where the countdown would be) and every other connection failure
  `unreachable`, red, still retried. This replaces C12's yellow for "didn't answer" and "can't
  be found": a name that doesn't resolve is red too (*assumed*: nothing is there, as for a
  refusal). The hero, the rail (a current server that times out reads "waiting"), the server
  palette, the add sheet, the read-only guard and the desktop notices follow ("home answered
  again" after a timeout); the bar widget's status and menu keep their contract ("down"), with
  "not answering" or "unreachable" as the menu's reason.
- **Busy disk (D12):** later, its own issue: say "busy writing to its disk" only when the local
  disk's activity shows it. #123.

*Settled by C60 (BZ7, 2026-12-03): D12's words come only when the default save drive is measured
saturated.*

## C18 — After a move (board 45, ruled 2026-10-21)

Board [45](45-after-a-move.html) D1–D9, all as recommended, with D7 made precise in the ruling
(below). From Diogo's manual pass of the moves: their outcome showed far from the torrent, the
places list had no way in for the mouse, selecting several rows with the mouse was invisible, and
closing a move's summary lost "move back". #130.

**This entry changes C16 L7 and L9 and C2 D1's footer sentence (D1), C12 D22 and board 35 N8
(D2), and adds to C16 L11 and C15 M16 (D7–D8):** a finished move's record outlives its summary.

- **Where a quick action's outcome shows (D1):** a strip in the selection bar's place (bottom
  middle of the table), plus the row's own mark in its status cell while the row is on screen.
  The details' error block stays. v0.4.0.
- **Which actions (D2):** every action on torrents from the table (move, start/stop, delete,
  rename, category, tags…). v0.4.0.
- **How long (D3):** done for 6 s, its line running down; a failure until × / esc or the next
  action; several at once as counts, yellow when some failed. v0.4.0.
- **A long move (D4):** its band and summary stay where they are, under the top bar.
- **The places list's opener (D5):** "places ▾" in the Move sheet's field, before browse; a
  combobox for screen readers. v0.3.0.
- **Mouse selection (D6):** a □ at a row's start on hover (click adds, shift+click ranges), ■ on
  selected rows, a mouse block in the `?` sheet, a faint hint on the selection bar the first 3
  times. v0.4.0.
- **Move back after the summary closes (D7):** in the torrent's details (its last move), the log
  (one line per move) and the palette. Ruled with these rules for moves that overlap:
  - Each torrent goes back only if it is still where that move put it. A later move of other
    torrents never blocks it; only an overlap matters.
  - The sheet names what is in the way: "3 were moved again since, by *move to PATH (14:02)*",
    with "move that one back first". Undoing the later move puts them where this one left them,
    and this one is whole again: undo in reverse order, only where moves overlap.
  - Never a silent partial: the button says what will happen ("move 46 back · 3 stay") and
    nothing is sent until it is pressed.
  - The palette's "undo last move" offers only the newest move. Older moves come from details
    or the log, through the sheet above.
  - A torrent moved outside omaseed (qBittorrent's Web UI, another tool) counts the same: not
    where the move put it, so it stays and is listed. v0.3.0.
- **How long (D8):** the last 20 moves or 30 days, whichever ends first. v0.3.0.
- **When (D9):** D5, D7 and D8 with v0.3.0; D1–D4 and D6 in v0.4.0.

**Built for v0.4.0 (D1–D4 and D6, #130).** `core/ActionOutcome` words the strip and holds the
rows' marks; `App.outcomes` is it, and every table action reports there once its answer is in
(one strip for an action of several requests, such as limits). What the board left open,
taken as its mocks show:

- **The words.** "NAME stopped", "3 stopped", "NAME didn't move", "2 moved to PATH, 1 didn't";
  the line is ErrorWords' headline for a refusal, the log's reason for a move; "details" (when
  there is technical text) opens docs/35's band above the strip. A done strip offers "show"
  (the cursor on the one torrent, or the several selected; a move that took them out of the
  rail's folder switches the folder to their new place); a failed move offers "move…" again.
- **The row's mark** is "✓ moved · FOLDER" (the folder's last part), "✓ stopped" and so on in
  green for 6 s, "✕ didn't …" in red while the strip lasts; a move the log says failed keeps
  "✕ didn't move" while its error block stands (board 45 O2; this amends C2 D7).
- **Its time.** The pointer resting on a done strip holds its 6 s, as the seed toast's; esc
  closes the strip before it clears a selection. The seed toast waits while the strip shows.
- **Which actions:** start, stop, retry, force start, recheck, reannounce, category, tags,
  limits, rename, queue, delete, the four options (sequential, first and last, super seeding,
  automatic management) and quick moves. The details tabs' own actions (trackers, peers, HTTP
  sources, files) keep the footer, as does a failure the log tells only after the answer (a
  delete's files, C2 D2).
- **D4:** the band and summary of a move that ran past 3 s were already under the top bar
  (C15 M10); nothing moved.
- **D6, the row's start.** The board's mocks drew a first column the table didn't have: the
  rows now start with a 16 u space before the first column, empty but for □ on the row under
  the pointer and ■ on selected rows. A click on □ adds or removes that row; shift+click on it
  adds the range from the anchor and keeps the rest, since the □ never takes a row away from
  others; two quick clicks on it are two ticks. The cursor's ▸ of the mocks is not drawn (the
  cursor has its band). The `?` sheet's block, "select with the mouse", follows the select
  keys. The hint, "ctrl+click add · shift+click range", is dim at caption size rather than
  faint (Q19 keeps faint for what is disabled); it shows when a plain click opens the bar,
  the first 3 times (state.json's `hints.selectionMouse`), goes with the bar, and is the
  first thing the bar drops when narrow.

## C19 — From the second manual pass of the moves (ruled 2026-10-21)

Three calls from Diogo's pass of `docs/manual-tests/moves.md`. All v0.3.0.

**This entry changes docs/27 D3's head tick (T1), spec v2's rail `.row.cur` (T2) and reads
C15 M1's "the row's menu" as the rail's folder row (T3).**

- **A half tick (T1):** a click on a half-ticked folder, or the half-ticked head, unticks it;
  the next click brings back what was wanted before (#129). A click never widens a half
  selection to every file: the folder row's priority menu does that. #134.
- **The rail's cursor (T2):** its fill shows only while the rail has the keys. A click still
  moves the cursor, so `j`/`k` start from the row clicked. #135.
- **Move a folder (T3):** from the folder: the rail's folder rows get a menu with "move this
  folder…"; the scope line, `shift+m` and `:` keep it. A torrent's menu no longer offers it.
  #136.

## C20 — What v0.3.0 needed from Diogo (ruled 2026-10-22)

- **The assumed calls:** every "assumed, confirm" in C9–C13 (marked confirmed where it stands),
  in #100 (board 42's build) and #106 (board 43's), and the extras the board 45 builds named,
  are confirmed as built, with one change: a move job's recheck starts only the torrents that
  were running when the job sent them (#138).
- **An errored torrent (#107; amends docs/28):** `p`, the actions menu and the selection bar
  all stop it, so the keyboard and the bar agree. "retry" stays first on the error block and is
  its own row in the actions menu. Once omaseed has stopped it, the row reads "error · stopped"
  (qBittorrent reports only `error`). Ruled after the build: the row reads "stopped" in the
  error colour with the ! glyph, since "error · stopped" doesn't fit the column; General (facts since C24
  H6) keeps "error · stopped · CAUSE". Whether it is stopped comes from qBittorrent (its `stopped`
  filter lists an errored torrent only while it is stopped), so it survives a restart and
  counts a stop sent from elsewhere (#142).
- **The widget's server line (#127):** at the popup's width, the engine's version gives way
  first, then the word "qBittorrent"; the server's name, the state dot and ▾ always stay.
- **Adding in a row (#124):** the add sheet closes as soon as qBittorrent accepts the add; the
  row appears in its sorted place on the next sync, never at the end first; a refusal shows in
  the footer as other actions' do.

## C21 — No recheck for a hybrid after a failed move (ruled 2026-10-22)

A move that fails partway can leave a torrent's files split between the old place and the new.
On a hybrid (v1+v2) torrent that it downloaded, libtorrent 2.1.2 answers a recheck with
`torrent_inconsistent_hashes` when a file with downloaded pieces is missing, and only removing
and adding the torrent again clears it (#115). C17 D3 keeps hybrids out of a recheck when freeing
space; this does the same for moves.

**This entry changes C15 M16's recheck:** the summary's "recheck the N…" sheet leaves every
hybrid out. Each is listed as "not rechecked" with one line saying why, and offered "move
again" (to the move's target) and "move back", which bring its files together; the others are
rechecked as before. A torrent is hybrid when qBittorrent gives it both a v1 and a v2 hash.
v0.3.1. #144.

## C22 — Search matches words, not one string (#125, ruled 2026-10-22)

Release names put dots, underscores or dashes between their words; people type spaces. The
library's search, and the details pane's Files filter, fold both sides the same way before
they meet: case aside, every run of `.`, `_`, `-` and spaces is one space.

- **Every word, any order.** A torrent matches when each word of the query appears in its name,
  category or tags (`bunny 1080p` finds `Big.Buck.Bunny.2008.1080p`). A word is a substring, so
  `1080` still finds `1080p`.
- **Ranked while typed.** The matches list the whole query as one phrase in the name first, then
  its words in the query's order, then any order; rows of one rank keep the table's sort among
  them. Clearing the field brings the table's own sort back. A row found only through its
  category or a tag ranks last.
- **A hash prefix stays exact:** the query as typed, no fold, ranked with the phrases.
- **Files filter:** a plain word folds the same way and its parts must all appear in the path;
  `|` alternatives and `*` words stay as N1 has them, a `*` word matched on the path as it is.
  The Files tab keeps its own order: no ranking there.

The add sheet's library match (docs/25) compares files, not typed words, so it has no fold.
`core/SearchWords` is the one implementation.

## C23 — The move fixes before the post (v0.3.3, ruled 2026-10-22)

From Diogo's own moves on qBittorrent 5.3, each issue's recommended option. They ship in a
patch, v0.3.3, cut from v0.3.2 on `release/0.3`, so the version people install for the post
about moves has none of these bugs; main keeps them for v0.4.0.

- **One torrent's progress (#162 a):** qBittorrent makes a torrent's file at its new place at
  full length before it copies (`scripts/dev/research/162-preallocated-move`), so a first
  reading of the destination already at the torrent's size measures nothing: the band says
  board 43 B2's "moving for … · qBittorrent doesn't report a single move's progress" until it
  lands. *Amends C16 L10.*
- **Added during the move (#164 a):** the summary counts only torrents qBittorrent added after
  the job started (`added_on`), for every kind of move. A torrent's or a selection's root is a
  save path other torrents share.
- **What is in the way (#161 a):** the Move sheet's "left out" line says what is at the
  destination and whose it is: "(an empty file no torrent owns)", "(a file of SIZE that NAME
  owns)"; on a server omaseed can't see, only whose. *Adds to C15 M8.* Offering to replace an
  empty file no torrent owns (#161 b) waits for its own ruling. *C28 rules it for v0.4.0
  (#176):* the line's "replace it" (only for an empty regular file no torrent owns, seen
  here) deletes it as the move starts, checked again then, and the move's line in the log
  ends "after deleting the empty file no torrent owned at PATH".

Two more from the same day's big folder move, added to the patch:

- **Long details (#173):** a notice's unfolded details (docs/35 N4) stop at a third of the
  window, never under a few lines, and scroll inside their block, clipped; the band stays a
  band and what is below it moves down. The keys scroll the block while it has them (Tab
  reaches it when there is something to scroll); esc folds it. Every notice, not only moves.
- **The record's words (#174):** the move record's "later" line uses the status cell's word
  and what fixes it ("later: missing files · set location… or recheck it"), never
  qBittorrent's state name; the record starts at "started …", since the band above already
  says its headline and line.

## C24 — The whole app on v0.3 (board 46, ruled 2026-10-22)

Board [46](46-the-whole-app-on-v03.html) H1–H18, all as recommended. Board 41's thesis (the
window answers the five questions people bring to a torrent client, in words before numbers,
inside one fixed frame) and its five laws, law 2 as tightened in 46 §2 for v0.3's bands, drawn
over what v0.3 shipped. Triage the same day (#152) ruled one style, several displays for the
list (rows, table, overview), two skins (Omarchy and the console) and building board by board.
Boards 39 (D1–D8) and 40 (F1–F10) close as stashed ideas: 46 §9 lists what survives. v0.5.0.

**This entry supersedes** v2's status group and hero buttons, S1's keys 0–8 (H2), C15 M1's scope
line (H5), docs/12's tab names and docs/28's and C18 D7's "in General" (H6), docs/17's floating
selection bar and C18 D1's place (H8), v2's footer hints and C11 D4's footer line (H10), Q1 and
ARCHITECTURE rule 4's default (H13), docs/35 N1, C12's "the window's width", C15 M10's and C18
D4's "under the top bar" (H14), and C12 D2–D4's hero ▾ (H15). Their looks and words stay where
the call says so.

- **The rail (H2):** the five questions (needs you, arriving, landed today, giving back,
  resting) under the views (library, seed, log, search); keys 1–5. Every state stays in the
  filter (`is:stalled`) and the palette.
- **The library (H3–H4):** grouped under the questions in the rows display; the table stays one
  sorted list. Rows is the default for new installs; an existing install keeps the table until
  it picks another. The display is remembered per scope, folders included.
  Built in v0.5.0's library step (#168), with its assumed answers: inside a question the
  library's sort; a scope without a display of its own shows the library's; an install is
  existing when its state.json holds anything besides `version` as the build first finds it; a
  scope's key is its folder, else its category, tag or tracker, else its question; a move's
  torrents on show stay the table; the overview is board 46's shelves (one per category, "no
  category" last), covers and rows drawing progress, not pieces; no display key (the title
  bar's tool, its menu, three palette rows). Rows and shelves are faces of the table, which
  keeps the cursor, the selection and the keys (core/RowWords has a row's words).
- **A folder picked (H5):** the title becomes the folder, its sentence takes the scope line's
  facts, "move this folder…" is a title-bar button; shift+m, the row's menu and `:` keep it.
- **Details (H6):** 41's story: one fact, a sentence, then story · files · swarm · trackers ·
  facts. The error block and the last move open the story; C17's on-disk column and band sit in
  files. N1 unchanged.
  Built in v0.5.0's details step (#169), with its assumed answers: inside the details `1`–`5`
  pick the tabs (elsewhere the questions), web seeds stay a tab of their own on `6` while a
  torrent has any; the pane opens on the story wherever it opened on General; the head keeps
  the name and its meta line, then the rows display's fact (in the state's colour) and its
  caption, then its sentence (core/RowWords, the library's words), in place of the four-up
  strip, beside the name under the table; swarm is the Peers list, trackers the Trackers list,
  unchanged; facts is General's three groups led by the strip's size, done, ratio and ETA,
  with category, tags and added in Information; the story is the error block, the failure
  block, the last move, the pieces bar, then what happened (core/TorrentStory: added, each
  move the history keeps, finished downloading, the error and the failure at their logged
  times; no record of alternative limits is kept, so board 46's "slowed by" line is not
  drawn) and "its lines in the log". The palette's and `?` sheet's groups read "swarm" and
  "web seeds".
- **The add sheet (H7):** today's sheet in the new skins. 39's additions (type bar, guessed
  category, ready time, program check) wait for the add sheet's own board.
  Built in v0.5.0's sheets step (#170) for every sheet at once, in Kit/Sheet: board 46's
  `.sheet`, the head on a hairline (the title, the dim subtitle beside it while the whole of
  it fits there and under it otherwise, `esc` at the right), the rows, and a foot on a
  hairline with a dim note at its left (words only) and the buttons at its right, each as wide
  as its words, the primary filled with the accent (background on accent, the key badge's
  pair, already held at 4.5:1); a red action stays an outline. No glyph square in the head
  (board 46 draws none). On a window too narrow for its buttons the foot wraps them onto a
  second line inside the panel; the mixed free sheet (C30 F15) is 680 wide, not 880. The
  form is `Theme.sheet*` tokens, the filled primary `Theme.sheetPrimaryFilled`. The confirm
  card (delete, add it again) keeps its own shape.
- **Acting on a selection (H8):** the status line becomes the action bar; C18's outcome strip
  floats bottom middle of the rows, just above the bar while a selection is on. C18 D2–D3
  unchanged; D6's first-times hint moves to the bar.
  Its contents built in the sheets step (#170) as board 46 draws them: "N selected" and the
  ledger (#24 T1: size, given, ratio, a click to the seed console), then words: stop or start
  as the selection needs (`p`'s word; both when it holds running and stopped torrents),
  recheck, move…, category, tags, limits, delete in red; D6's hint after them; "all actions"
  (the actions menu, as `enter`) and "esc" (clear the selection, #51 D2) at the right end. Each
  word's key is in its tooltip and, while alt is held, its badge; "all actions" and "esc" have
  none. Reannounce and open folder are in all actions only. Narrow, the hint goes first, then
  the ledger, then limits, tags, category and recheck fold into all actions (listed first
  there), so stop, move… and delete stay, as board 46's narrow bar; the count drops its word
  last.
- **Menus (H9):** right-click and enter: verbs grouped, keys right, delete last. The omaseed mark
  (ctrl+.) opens C13's rows in the same order, plus a block for the window (seed console, log,
  commands, help, hide). C13 gains the window as a third place.
  The torrent menu built in the sheets step (#170) with the same rows and words, in board
  46's groups: stop/start, retry, force start, recheck, reannounce · move…, category, tags,
  rename · limits, the four options, queue up, queue down · open folder, copy magnet, hash and
  name · delete. Board 46's "transfer ›", "queue ›" and "copy ›" are drawn as their groups'
  rows (the kit's menu has no submenus), and "move back…" stays in details, the log and the
  palette (C18 D7). Its head is the torrent's name over "state · NN % · category" for one
  torrent, Q24's "N selected" for several. Every menu's head is board 46's `.mh`: a bright
  title over its dim words (the mark's "omaseed" over its version line).
- **Keys (H10):** taught on demand (menus, tooltips, the palette, `?`), badges while alt is held.
  Sheets built so in the sheets step (#170): no sheet's foot prints keys (v2's hints and C11
  D4's "s next server" went with Kit/Sheet's hint line, as did the `ctrl+o` cap after the add
  and Move sheets' "browse", kept for a screen reader). Board 46's mocks still draw a few key
  lines in sheets' feet; law 4 is read as ruling over them. What those lines taught is a block of
  the `?` sheet after view, "in a sheet", also in Settings › Keybindings; the window's alt badges
  stay off while a sheet is up (frame S6). Kit/KeyHints stays for the palettes' and the places
  list's own lines, the error and move blocks' actions and first run. The empty library
  follows (#191): v2 Fig. 22's key column and its "Press a" go; its ways in are word buttons,
  each key in the button's tooltip and its alt badge.
- **Skins (H11–H12):** Settings › Appearance › skin: Omarchy (the default), Console, Follow the
  desktop (the console when omarchy-console's skin is on). Clean glow only. How the console skin
  is built is decided at its build step: C31.
- **The ground (H13, #113):** opaque by default in both skins; super+backspace works as for any
  app; Appearance keeps "translucent" (the launcher's alpha).
- **Bands (H14):** a server's notice, a job, a creation: under the title, across the content
  only, the rail beside them usable, stacked when there are two.
- **Servers (H15):** the rail's foot (C12's block) and the status line, whose server name opens
  the palette (ctrl+s); one server is named, with no ▾.
- **Search (H16, #145):** a rail view after log (ctrl+f), results in the rows display, add… into
  today's add sheet; plugins in Settings › qBittorrent; also `:` and the add sheet's empty
  state. Board 48.
- **Create a torrent (H17, #146):** "+ add ▾" gets "create a torrent from a folder…" (ctrl+n),
  also `:` and a folder row's menu; while it hashes, the move's band. Board 49.
- **Build order (H18):** frame (rail, title, status line, bands, ground) → library (questions,
  displays) → details → sheets and menus (move, add, the app menu, the action bar) → the console
  skin. Boards 47, 48 and 49 are drawn in this frame meanwhile.

*Amended by C57 (2026-12-03): H7's four additions are settled by board 68.*

*Amended by C59 (2026-12-03): H2's rail on the left and H15's status line at the foot are the
defaults, one of two sides each.*

## C25 — Engines in the window, v2 (board 47, ruled 2026-10-22)

Board [47](47-engines-in-the-window-v2.html) K1–K34, all as recommended. It replaces board 37
(#83) inside board 46's frame (C24), with what each engine can do per feature from the engines
matrix (#153). It builds on C14 (board 36), which lives on the `engines` branch until that work
lands; this entry reaches `engines` with the next merge of main. K1–K13 and K29–K32 replace 37's
W1–W16. Built in E3–E6 (#84–#87).

**This entry changes** Q26 (K2), docs/14's welcome and step 1 (K3), C10's "save anyway" for
refused versions (K8), C12's server line (K11), N1's priorities (K17), C4 on Deluge (K20), C16
L10 for Deluge (K21), C12's "didn't answer" on Transmission during a move if verified (K22),
C16 L13 in part and C21's reach (K23), docs/28's and C2 D1's log line, C20's retry first and
C17 D13 on Transmission and Deluge (K24), C5 D11 for Transmission (K26), and M16's note (K30).

- **Finding a server (K1–K3):** first run probes ports 8080, 9091 and 8112 and the engines'
  processes and config files, no HTTP until a row is picked; one row per engine found
  (qBittorrent, Transmission, Deluge), Q26 within one engine; the welcome names the engines this
  build drives, step 1 asks "Which server should omaseed talk to?", install stays
  qbittorrent-nox.
- **Adding a server (K4–K10):** the engine is recognised on test (chips: recognise ·
  qBittorrent · Transmission · Deluge); the address picks which engine is tried first (9091 or
  `/transmission` → Transmission, 8112 or `/json` → Deluge, else qBittorrent); one URL field takes
  Transmission's web UI or RPC address, a proxy's path included; sign-in chips follow the engine
  (Deluge one password); a refused version says why, in red, with no "save anyway", an
  unrecognised answer keeps it; an engine not driven yet is named and refused, keeping what was
  typed; Deluge gets a daemon step when deluge-web knows several or none, stored with the server.
- **Naming the engine (K11–K12):** "NAME · ENGINE VERSION" in the status line's server lane, C12's
  state words in its place while the server is down; also the rail tooltip, ctrl+s, Settings ›
  Servers, the server sheet and the app menu's head; the rail block, tray and widget keep names.
- **Groups (K13–K16):** each section keeps its place, glyphs and keys under the engine's word
  (Transmission's labels where tags are, Deluge's where categories are); Transmission: "new
  label…" only while applying, commas refused; Deluge: lower case shown before apply, Label
  plugin off removes the section with one line in Settings; Transmission's bandwidth groups left
  out. In the Console skin each section and its scope's title carry the board's kana:
  qBittorrent's tags タグ, the engines' labels ラベル (*ruled, Diogo, 2026-11-06: follow the
  board*; the build had left qBittorrent's tags bare, #234).
- **Priorities and limits (K17–K20):** each engine's own priority words; the limits sheet shows
  only what the engine keeps (Transmission ratio and idle; Deluge ratio, then stop or remove);
  qBittorrent 5.3's share-limits mode hidden, sent as Default; no turtle on Deluge.
- **Moves (K21–K23):** Deluge's own %; Transmission counts landed torrents, uses the growth probe
  where it sees the disks, otherwise says it doesn't report how far; if verified, "busy moving,
  answers when done" on Transmission; the Move sheet runs each engine's checks (room on the
  server for all three, Transmission can't list the destination, said once); C21's hybrid line
  only on libtorrent engines.
- **Errors (K24):** docs/28's block in the engine's own words, copyable, no log link;
  Transmission's errored torrent reads stopped and offers "start it here"; Deluge's failed move
  offers recheck first; #121's case is this block on both.
- **Adding torrents (K25–K28):** a v2-only hash refused on Transmission and Deluge; a magnet's
  files before the add as C5 on Deluge, a dim line on Transmission; add options per engine,
  absent when not possible; renaming on Transmission says it renames the folder on disk.
- **Details and what goes (K29–K30):** tabs keep their places; a part filled in part says the
  rest in one dim line; unreported facts are left out, impossible actions absent; what an engine
  lacks is gone from rail, menus, palette and `?`, and its key says so once in the status line.
- **Settings (K31–K33):** a group per engine (TRANSMISSION, DELUGE) with C11's server select and a
  Basics page (port and test, global limits, turtle where there is one, default save path, DHT;
  Deluge adds Plugins), present while a server of that engine is saved; backups and settings
  export stay qBittorrent's, its Backup scope line naming servers that have none (#88 later).
- **Seed console on Deluge (K34):** all time counts from when omaseed began watching, said once.

*Engines note (2026-10-22, on `engines`):* board 47 §3's checks ran on the E11 test servers
(Transmission 4.1.3, Deluge 2.2.0; `scripts/dev/research/153-engines-board47/`). **K22 holds**:
Transmission answers nothing, set_location included, until a move's copy ends, so the "busy
moving" band and its timeouts-as-moving apply. K23: Transmission's move replaces a file already
at the destination, on one filesystem and across, so its M8 line is the "would replace" one.
K26: Deluge's prefetch works through deluge-web by repeated calls, and a long call holds no
other session's answers. K10: deluge-web keeps one daemon for all its sessions, so connecting
it switches everyone, and the daemon step says so before it connects.

*Finding a container under podman (2026-11-06, #233, assumed, to confirm):* K1's container probe
asks `podman ps` beside `docker ps` (rootless podman has no `docker` without podman-docker); the
same row, its detail "127.0.0.1:PORT · Podman container NAME" (docker's row says Docker, and wins
when both find one engine).

*Moves on Transmission (2026-11-06, #85, assumed; ruled, Diogo, 2026-11-06: keep, #234):* built from
K21–K23 and §4 with these calls the board left open. A Transmission move goes one torrent at a time
(a second `torrent_set_location` would wait behind the first and keep the poll waiting until both
ended); the move's own call waits up to 24 h, and no poll is sent while it is out. "Busy moving"
shows only once a poll's turn found the move still out (1.5 s), so a quick move shows nothing (L6's
spirit); the busy band keeps the job's % in its bar, and leads its line with the growth probe's "N
of M there" where omaseed sees the disks. M14's stuck pause hands the server back to C12 (the next
silence is "didn't answer"). The failed move is the torrent in error after its send answered, with
its folder unchanged; the cause is read from the text after the last quoted path ("Permission denied
(13)" → noAccess). Room on the server is `free_space` on the destination, or its nearest parent that
exists; the job reads it again between moves. The sheet's L13 line lists what ran on the server per
engine; without a listing it says once "Names at the destination can't be checked on Transmission"
with "may be replaced", and loose files "stay behind" unnamed.

*Errors on Transmission (2026-11-06, #85, assumed, to confirm):* built from K24 and §F with these
calls the board left open. With no log, an errored torrent's problem is read from its `error_string`
at the sync that shows it (no wait), and its notice (N1) goes then, in the engine's words; the
block's time is when omaseed first saw the error. A move is known by the text's shape, two quoted
absolute paths, so it reads in any daemon language; the cause is describe()'s key on the words after
the last quoted path, and a text it can't read keeps the headline "Transmission stopped it with an
error" with the words quoted under it. A failed move whose old folder is the incomplete one is
"Didn't move when it finished" and gets "show both folders"; its start is "start it here" too (the
board drew "start it"; *ruled, Diogo, 2026-11-06: keep*, #234). An error in place leads with
"retry", then move… and "open folder" for no access, read-only or a full disk; files gone put the
start last (a recheck or a new place first); Transmission's own "No data found!" (English only)
reads as missing files, "Its files aren't where Transmission left them". The row's caption is
"stopped" in the error colour, as board 47 draws it, through the row's `rowCaptionAlert` role;
Deluge's "paused" too (*ruled, Diogo, 2026-11-06: follow the board*; the build had kept the usual
caption colour, #234). Errors 1 and 2 are the trackers': `hasTrackerError` and the trackers tab,
never the needs-you block. The outcome strip's "start it here" takes "details"' place wherever the
engine stops a torrent whose move failed (`moveStopsOnFailure`, so Deluge's recheck-first strip is
still to do). The move summary band (#238) says it in the strip's words, "N failed · Transmission
stopped the torrents" ("the torrent" for one), and leads its actions with the strip's start, "start
it here" ("start the N here" for more), then "retry the N" and "recheck the N…". A retried move
leaves them stopped, as Transmission does (it isn't started for them), and the start stays offered
while the summary shows, even once they run.

*Adding, details, what goes and Settings on Transmission (2026-11-06, #85, assumed, to confirm):*
built from K25–K33 and §G–§J with these calls the board left open. K25 covers a v2-only .torrent and
a btmh-only magnet link as well as a bare hash (each worded as what it is; in a batch the line
counts the rows and asks to take them out), with a new feature flag `v2Only`; the sheet's other
fields stay drawn under the red line (the board hides them), only the two add buttons are off
(*ruled, Diogo, 2026-11-06: keep*, #234). K26's dim line also covers a link to a .torrent ("reads a
link's .torrent only once it is added"). The ntfs3/exfat/vfat and FAT32 lines stay on every engine
and name it: the drivers make Transmission's files whole too. K28: the line is the same for a
one-file torrent ("its folder"); `r` opens the rename sheet instead of the inline editor wherever a
rename renames on disk; qBittorrent's sheet gets no "only the name changes" line (unchanged). K29:
the web seeds' head reads "URL" without a log. K30: the note leads with the key when the action has
one ("C · …"), its words are "SERVER (ENGINE) has no X" with X from a fixed list per feature
("categories", "log", "torrent creator", "adding or banning peers"…); the ? sheet's foot line is the
Kit's scope line (accent rule, not the board's yellow), in the board's order and words, and is left
out until the server's version is known (*ruled, Diogo, 2026-11-06: keep*, #234). K31: TRANSMISSION
› Basics also carries the incomplete folder and the seeding defaults (ratio, idle), which the limits
sheet's "global" means, and the burst presets with turtle's (so "edit the presets…" lands there);
speeds there are in Transmission's kB/s (1000 bytes); queue sizes are left for Settings ›
Transmission (E5); "test port" is Transmission's port_test, its answer a chip by the port and a line
in the head; ctrl+shift+, opens the engine's group. A new flag, `sessionBasics`, says an engine has
that page. K32 is built for the current server only: the group follows the server omaseed is on, its
select lists every server (one group per saved engine, each listing its own, is left to E5, #86).
K33: copy settings reads only qBittorrent servers, and omaseed's own Backup links to qBittorrent's
only while on one. Also: a speed limit's upper bound is per engine (`maxSpeedLimit`; Transmission an
int of kB/s), and C28's stuck-move block is only where the engine has the log (Transmission's
content reads from the incomplete folder until it moves).

*Settings › Transmission, backups and words (2026-11-06, E5 #86, assumed, to confirm):* built from
C14 E6, board 36 §6 E5 and board 47 §6's E5 row with these calls the boards left open. Settings ›
Transmission takes qBittorrent's sections, order and ids (Speed, Discovery and privacy, Connection,
Seeding, Queue, Downloads and files; no Proxy, Web UI or Advanced), so a switch between the groups
lands on its like. Beyond K31's Basics it carries PEX, LPD, encryption (prefer · require · allow,
Transmission 4.1's words), the blocklist and its URL, default trackers (one per line in the list
sheet, which drops blank lines: tiers aren't kept, as for qBittorrent's add_trackers), a random port
on start, UPnP / NAT-PMP, µTP, peers in total and per torrent, the download and seed queues and
stalled minutes, .part, start on add, in order, trashing a .torrent, the disk cache and the three
scripts; not the RPC's own settings, the blocklist's update, or anything session_get doesn't show
(preallocation) (*ruled, Diogo, 2026-11-06: keep*, #234). Those rows go by Transmission's own field
names; a count out of range or an unknown encryption word is refused before it is sent (4.1.3 keeps
a download queue of -3). K32: the other engines' groups come after the one omaseed is on (the board
draws one fixed order), each on its first saved server, as nothing remembers the last used of an
engine; their sections are a pane that says whose settings they are and switches there (one
connection reads them), landing on the same section (*ruled, Diogo, 2026-11-06: keep*, #234). A
group's select lists only its engine's servers, so one server per engine has no select stop; `s`
still steps through every server. Backups (board 36's "per engine", read through K33 a): no
Transmission export (K33 b not taken); omaseed's backup and its copies keep qBittorrent's settings
only, read nothing on another engine, and the scope line says whose settings stay on their servers.
The welcome reads "Torrents for Omarchy, powered by qBittorrent or Transmission." The palette's and
?'s "qBittorrent settings" stay qBittorrent's (hidden on Transmission, where ctrl+shift+, still
opens its group, unnamed there).

*Deluge driven, and its daemon step (2026-11-06, E6 #87, assumed, to confirm):* built from K7,
K9 and K10 and board 47 §2 A with these calls the board left open. K10's step shows when a test
finds deluge-web connected to no daemon, or knowing several and none picked (or the picked one
isn't the one connected); one daemon connected is kept with the server without a step. Its rows
read "HOST:PORT · Deluge VERSION", with "connected now", "running" or "not running"; the cursor
starts on the one picked before, else the one connected, else the first running. Because §3's
check found that connecting switches deluge-web for everyone, K10's "connects deluge-web to it at
each sign-in" is narrowed: omaseed connects the stored daemon only when deluge-web has none, never
away from another one, and the step's line says so ("Connecting switches deluge-web to this daemon
for everyone who uses it…") while the pick isn't the one connected; "use this daemon" on the
connected one connects nothing, and the pick is saved with the server (servers.json `daemon`,
deluge-web's host id). A deluge-web that knows no daemon fails the test in its own words ("Add one
in deluge-web's Connection Manager"), "save anyway" kept. First run has no step: it keeps the
daemon its passing test found. While polling, deluge-web without a daemon is C12's down server
(red, retried, the lost notice): "NAME's deluge-web has no daemon" / "deluge-web answers, but no
Deluge daemon is connected to it. Is deluged running?", short reason "no daemon". Pause Torrents'
settle window (C36 M10) is Transmission's 5 s on Deluge too. The welcome (K3) and `--help` now
read "…powered by qBittorrent, Transmission or Deluge."

*Groups, limits, adding and details on Deluge (2026-11-06, E6 #87, assumed, to confirm):* built
from K13, K15, K18, K20 and K25–K30 with these calls the board left open. The Label plugin's
labels take every categories surface under "label", "labels" and "no label" (the rail's row for
torrents with none too, and the filter hint's `label:films`); C's act row reads "label · location
· limits · rename" (no t). The palette shows a typed name lower case as `new label "night-sky"`,
its footer "Deluge's labels are lower case: this one becomes night-sky", offers no row for a name
Deluge can't keep and says "a label takes letters, digits, - _ and . only"; each label's detail
and its scope line read "a label · moves to FOLDER when done" or "no folder of its own". Picking a
label in the add sheet leaves Save to as it was (a label's folder is a move-when-done one, K27).
With the Label plugin off, the act row is led by m, and C says "NAME (Deluge) has no labels: its
Label plugin is off, see Settings › Deluge › Plugins" in the status line, and the ? sheet's foot
line "labels (its Label plugin is off: Settings › Deluge › Plugins)"; that section says it in
full. The limits sheet keeps the row "When the limit is reached" with the
chips "stop" and "remove (keeps the files)", and its line reads "Deluge has no time limits" /
"the ratio is the only one; global copies the server's onto the torrent". `r` opens the rename
sheet on Deluge, so its line "Only the name changes; the folder on disk keeps its name" is read;
qBittorrent's `r` stays the inline editor. The trackers tab keeps each row's words and adds the
board's line "Deluge says how the tracker in use is doing, and nothing about the others."; the
swarm's hints and menu drop ban (and, on Transmission, add) where the engine can't, and `b` says
"has no banning peers". The ? sheet's foot line says "banning peers" and "web seeds" where the
engine adds peers or has no web seeds at all. A magnet is looked up on Deluge once its version is
known (it has no API version of its own), and an engine that reports no web seeds is never asked
for them.

*Moves and errors on Deluge (2026-11-06, E6 #87, assumed, to confirm):* built from K21–K24, §E and
§F with these calls the board left open. The band reads Deluge's own % of the torrent it moves (its
`progress` while Moving, times the bytes done), whether or not omaseed sees its disks, and never
says "doesn't report a single move's progress". Deluge counts the files at the target, which
libtorrent makes full length before it copies each, so its % rises file by file and a one-file
torrent reads 100 % from the start: #162's rule holds (the band says how long it has been moving
instead; *ruled, Diogo, 2026-11-06: keep*, #234). A move into a folder Deluge can't make is taken
and dropped without a word (deluged's log only): a torrent whose send Deluge took that, two polls
and 3 s after the answer, has never read Moving and is still in its folder failed, with cause
"silent", in the strip as "Deluge didn't move it and doesn't say why", in the move's record as
"Deluge took the move to DEST, but the torrent never started moving and is still in FROM. Deluge
says why only in its own log; most often it couldn't make the folder.", and in the first-failure
band as "The first torrent, NAME, didn't move, and Deluge doesn't say why"; nothing is paused,
nothing added, and it isn't sent again. A failed move in words (Deluge's "Failed to move download
folder: …") reads "Didn't move" with Deluge's words whole and "Deluge paused it · only a recheck
clears this error"; Deluge's text names no folder, so the row says "Deluge couldn't move its files ·
it paused the torrent" (the board's "couldn't move it to DEST" isn't known from the torrent), and
"Didn't move when it finished" isn't told apart on Deluge. An error in place reads "Deluge paused it
· retry resumes it", retry first. The Status column and the row's caption say "paused" where
Transmission's say "stopped"; the story "Deluge paused it". The strip after a failed move reads
"Deluge can't write to DEST · it paused the torrent; a recheck clears it" with "recheck" in details'
place, which opens C21's recheck sheet (libtorrent); the summary band reads "N failed · Deluge
paused the torrent(s); a recheck clears it (them)" and "N failed · Deluge didn't move it (them) and
doesn't say why", with "recheck the N…" first, then "retry the N". The Move sheet warns "Moves when
done. N torrent(s) go to another folder when they finish. Deluge turns that off for any move it
makes" for unfinished torrents with a move-when-done folder. With deluge-web up and no daemon, the
status line's server lane reads "NAME · no daemon", as the band and the server's row do.

*Settings › Deluge, its Plugins, the seed console and the settings command (2026-11-06, E6 #87 and
#237, assumed, to confirm):* built from K15, K29, K31, K32 and K34 with these calls the board left
open. Settings › Deluge goes past K31's Basics, as E5 did for Transmission: qBittorrent's sections,
order and ids (speed, discovery, connection, seeding, queue, downloads), filled from the whole of
core.conf (core.get_config), then Plugins. Rows: the two global limits and each new torrent's own
(KiB/s, empty for none), no limits on the local network, the protocol's overhead, and a note that
Deluge has no turtle (its Scheduler plugin); DHT, PEX, LSD and one encryption choice "on · required
· off" written to both ways (enc_in_policy, enc_out_policy; read from the outgoing one); the port
with its test, a random port, UPnP, NAT-PMP, connections and upload slots in total and per torrent;
the share ratio with "stop · remove (keeps the files)" and a note that each torrent keeps its own
ratio; the queue's active, downloading and seeding counts, slow torrents, seeds first, new at the
top, and the three limits past which a seed gives way (share ratio, seed time ratio, seed time); the
default save path, move finished torrents, keep a copy of each .torrent (and delete it with its
torrent), add paused, download in order, first and last pieces first, allocate the whole size. Left
out: the proxy, interfaces, the cache (libtorrent 2 maps files), the daemon's own keys (its port,
remote access), encryption level. Counts and limits Deluge keeps -1 for are empty for none; values
out of range are refused before sending. Plugins follows the board: read only ("Turning one on or
off is done in Deluge's own preferences"; enter on a row says so; *ruled, Diogo, 2026-11-06: keep*,
#234), Label "on · its labels are the rail's labels, one per torrent" or, when off, the board's
yellow line in its place; Scheduler on or off with its line; "Others" lists the rest Deluge has on
with "N on", "none on" when none. Its head reads "NAME · Deluge VERSION", not "saved as you change
it". A Deluge server's group shows beside other engines' as Transmission's does (K32). The seed
console (K34): an engine without all-time totals feeds omaseed's ledger its session's totals (a
daemon restart is a step back, a new baseline); the whole library's given, taken and ratio are what
the ledger booked since it began, their notes "since 14 Oct", and under the totals the board's line
"Deluge keeps no all-time totals. These count from 14 Oct, when omaseed began watching nas; what nas
gave before then isn't known."; a scope still sums its torrents. #237: ctrl+shift+, is offered in
the palette and the ? sheet wherever the engine has a group in Settings, titled "qBittorrent
settings", "Transmission settings" or "Deluge settings"; on an engine with none its key says "has no
settings omaseed can change". The trackers tab drops its Seeds and Peers columns where only the
tracker in use has a status (K29: unreported facts left out), and a torrent new to the engine has
its trackers asked on the next poll, so one added paused isn't counted trackerless before it
announces.

*Deluge settled (2026-11-06, E6 #87 and #244, assumed, to confirm):* the move Deluge takes and
drops without a word gets a line in the details' story, as a failed move has on qBittorrent:
board 46's words, "The move to FOLDER/SUB didn't happen" (the warning marker), over the strip's
"Deluge didn't move it and doesn't say why". No log knows it and the move history keeps only
moves made, so omaseed keeps the last such move of each torrent on the server for the session;
after a restart the story no longer has it. A resume (`p`, retry) of a torrent Deluge paused in
error leaves it in Error with `paused` false: omaseed now reads it as not paused (C20's errored
and stopped read asks Deluge's `paused`, while Pause Torrents' running list still leaves it
alone), so the row and the details' head no longer say "paused": "didn't move", "needs you",
"Deluge couldn't move its files · still in error until a recheck", recheck still its fix; `p`
then pauses it again (*ruled, Diogo, 2026-11-06: keep*, #234: a resume leaves it running in
error). Another engine's problem read the same way ("… · still in error") where the engine says
it runs in error.

*Ruled on #234 (Diogo, 2026-11-06, "yes" to the calls above):* besides the marks in place, keep
the words "no label" and Transmission's "a label can't hold a comma: add them one at a time"
(K13), and the server sheet 520 wide in every mode (the engine row didn't fit 460; the board
draws 620). Transmission's turtle by the clock, read from libtransmission 4.1, was checked on
Transmission 4.1.3, 2026-11-06 (#234, `scripts/dev/research/234-turtle-window/`): a window past
midnight runs forwards into the next day, counted to the day it began (the mask picks that day);
begin == end is a whole day from begin (every day picked: never off); no day, never on; a new
window takes at once and a minute's edge within a second; a hand toggle inside the window lasts
(the daemon acts only when its own reading changes). omaseed's reading agreed in every case;
`tst_transmissiontranslate` holds it to the daemon's answers.

*#244 (Diogo, 2026-11-06):* a finished move's summary band closes when every torrent it names is
deleted, on every engine, held under a later move or not (so the failed move's band of one
torrent closes with it). One that names several and keeps any of them stays, the deleted ones
counted as removed and no longer offered to retry (assumed). The add sheet's label follows
qBittorrent's category: each opening of the sheet starts without one, and only the torrents
queued in one batch share it (VIEW-11), on every engine. The dim lines the walks read (the
limits sheet's engine line, Settings' notes such as "Deluge has no turtle…") carry an
accessible name.

## C26 — Search through qBittorrent's search plugins (board 48, ruled 2026-10-22)

Board [48](48-search.html) SR1–SR14, all as recommended, in board 46's frame (C24 H16: a rail view
after log, ctrl+f). The rule from #145 holds throughout: omaseed never names, ships or scrapes a
site; search goes through qBittorrent's own search API and the plugins the user installs. On
Transmission and Deluge the view isn't offered (C25 K30). #145, v0.5.0.

**This entry adds** a Search plugins section to C11's qBittorrent sections (SR10) and a second
no-match row to C1 D8's palette (SR14).

- **Asking (SR1–SR2):** one job per plugin that is on, at most four at once (one of qBittorrent's
  five left for others), the rest queued; done when every plugin has answered or 30 s have
  passed. "1 of 3 plugins didn't answer ›" opens each one: failed (its reason from qBittorrent's
  log, search it again, turn it off) or slow (still heard until qBittorrent's 3 min, stop
  asking). Nothing found is "0 results", not a failure.
- **Rows (SR3–SR5):** one per info hash; the copy with the most seeds names it and the others'
  trackers fold into its magnet, said on line 2. A copy on a tracker the library knows as private
  is never folded, nor given another's trackers (C5 D7, board 25). Seeds a plugin doesn't report
  (−1) read "?", sorted below every known count and above 0; hide dead hides only a reported 0.
  Rows sort live as plugins answer; the cursor's row never moves, with a line when rows land
  above it.
- **The bar (SR6):** the field, plugins ▾, type ▾, hide dead (off), sort ▾ (most seeds, newest,
  size, name); plugins and type ask again; a plugin without the chosen type is named as skipped;
  at 720 px the filters fold into "filters ▾".
- **Seed first (SR7–SR8):** "in your library" by hash (add… becomes trackers…), "likely on disk"
  by name and size (the add sheet checks the files), "added" after the hand-off; seeds as words
  and one colour (five or more green, one to four "few seeds" yellow, "?" and 0 dim) until the
  seeding coach (#25) has its words.
- **The hand-off (SR9):** add… (enter) opens today's add sheet with the folded magnet, or the
  .torrent fetched through its plugin (`downloader`); its line names the plugins and trackers; esc
  returns to the results.
- **Plugins (SR10–SR11):** Settings › qBittorrent › Search plugins: install from a URL, or from a
  file only when the server is this computer; omaseed watches the list for 30 s and says
  installed or didn't install (qBittorrent answers 200 either way); a switch per plugin,
  uninstall, check for updates (outcome from its log). No catalogue, no suggested plugin, no link
  to any list; a result's page opens only on `o`; a site's host never in a row.
- **Servers and jobs (SR12–SR13):** the current server only, said in the title's sentence; each
  server's last results kept for the session; omaseed deletes the jobs it started when replaced
  and on quit, never others'. With no plugins, all off, or no Python on the server, the view stays
  in the rail with one sentence each (naming no plugin) and a link to the pane.
- **Keys (SR14):** ctrl+f from anywhere; enter asks; ↓ into rows; enter add…, space the result,
  `c` copy magnet, `o` open its page, `/` filter the rows; esc back out step by step; `:` "search…"
  and "search plugins for '…'".

Built in v0.5.0 (#145) as core/SearchSession (one job per plugin), core/SearchResults (the
fold), core/SearchModel (the rows) and core/SearchPlugins (the pane), drawn by Views/SearchView
and Views/SearchPluginsPane in `Theme.search*` tokens, with these assumed answers (recorded in
#145):

- **Switching servers mid-search:** the jobs left on the old server are deleted the next time
  omaseed is on it (before its next search, or at a quit there); each server's last rows come
  back with it. A quit deletes the current server's jobs, waiting at most a second.
- **Failed or "0 results":** a job that stopped with nothing is failed only when log/main has a
  warning naming its plugin since the search began (read when it stops, and once more as the
  search ends); its reason is the traceback's last line. "search it again" asks that plugin
  alone and replaces its rows; "turn it off…" turns it off with no confirm, and its row in the
  pane says why ("turned off · it failed in the last search, HH:MM").
- **The bar:** type ▾ lists the types of the plugins that are on, in qBittorrent's words; a
  plugin without the chosen type is "skipped" in its pill. Hide dead and the order last for
  the session. The field prints no key words (H10, as for the sheets in #170): the bar's
  tooltips name them, and the `?` sheet has an "in search" block.
- **Marks:** "likely on disk" is a library torrent with the same name (C22's fold) and size
  in bytes and another hash; a link to a .torrent has no hash, so it can be "likely on disk"
  but never "in your library". "added" stays for the session; "new" and "+1 copy" for 4 s.
- **The result** opens in the search face's own right-hand pane (the details' place and
  width), not the torrent details. `o` and its button open the page with the desktop's
  browser, nothing else does.
- **The hand-off:** the add sheet's subtitle is the name, the size and "from search · PLUGINS ·
  a magnet with N trackers" (or "a link to a .torrent"); a link carries its plugin as
  `downloader` into the lookup and the add. The add sheet's empty state offers "search your
  plugins…", and words it can't add "search plugins for ‘…’".
- **Plugins pane:** Search plugins sits between Advanced and Backup; `0` stays Backup's and
  the pane has no digit. The server is "this computer" when its address is a loopback or this
  machine's name. An install counts when the plugin its file names (NAME.py → NAME) shows up
  new or with a new version; a URL with no .py name takes the first new one. ⋯ on a plugin
  has uninstall only: qBittorrent's `url` is the plugin's site, not where it came from (SR11).
  Each search reads the plugin list again first.
- **The face:** like the log's, it hides the rail's filter groups; while the server isn't
  answering its rows dim as a stale list's and the sentence says it waits.

## C27 — Create a torrent from a folder (board 49, ruled 2026-10-22)

Board [49](49-create-a-torrent.html) CR1–CR19, all as recommended, in board 46's frame (C24 H17,
H14). qBittorrent 5.x hashes on the server (`torrentcreator/addTask`, `status`, `torrentFile`,
`deleteTask`); left to its defaults it makes a hybrid and seeds it at once, and if that start
fails the `.torrent` is lost (409), so omaseed sends every field itself. #146, v0.5.0, in H18's
sheets step (#170).

**This entry adds** a dropped folder to the window's drop handling (CR1), the made-here record as
a candidate for board 25's files match (CR8, superseding §3's "library torrents only"), one
exception to board 25's "no merging for private torrents" that you ask for (CR9), a creation to
C15 M10's band and C16 L6–L8 (CR13), and §7's rows to C12's ErrorWords (CR17). It supersedes
#146's "short default list" of trackers (CR4).

- **Starting (CR1–CR3):** + add ▾ "create a torrent from a folder…" (ctrl+n), `:` "create
  torrent…" (offering the folder picked in the rail), a folder row's menu, a folder dropped on the
  window. One sheet; "for": anyone / a private tracker, remembered per server. The folder through
  the Move sheet's field, places and browse (the server's own folder list when omaseed can't see
  its disks); a single file allowed.
- **Public (CR4):** no tracker list shipped; the library's most used public trackers (top 2–3) and
  last time's, editable; none is fine (DHT and peer exchange).
- **Private (CR5–CR7):** the library's private trackers by host; the announce URL from the newest
  torrent from that tracker (`torrents/trackers`). **The passkey is never stored by omaseed,
  never shown (the host, then dots, no reveal), never logged:** creator `status` replies, which
  echo it, are not logged at all, and one masking function cleans any text that could hold an
  announce URL. A pasted URL for another tracker is used for that creation only. Two passkeys for
  one host (a reset, or two accounts): the newest torrent's wins, the line names which torrent and
  when. Private flag on (locked), v1, the source tag of the newest torrent from that tracker (or
  the last typed for it) as facts with a change link. The private torrent is **not added**: the
  `.torrent` is saved and the folder remembered in a made-here record (both hashes, the files, the
  host, no passkey) until the site's copy is added, 30 days, or you forget it.
- **The round trip (CR8–CR9):** in the add sheet, the site's copy with the same hash is added at
  the folder in seed mode; another hash is matched file by file and added there with a check.
  Something made here already in the library: another hash, offer to replace it (files kept);
  same hash, offer to put the site's announce on it; the made `.torrent` itself added by mistake,
  a warning.
- **Format and pieces (CR10–CR12):** v1 by default on both paths (C21 is one reason), hybrid and
  v2 offered with a line each; piece size automatic and shown before creating, overridable 16 KiB
  to 64 MiB; web seeds, comment and hidden files (left out) under more ▾. Always `startSeeding`
  off and no `torrentFilePath`: omaseed fetches the file, then adds a public one itself with
  `seedMode` at the folder's parent.
- **While and after (CR13–CR15):** a job in the move's band (none under 3 s), followed by task id
  while hidden, one notice when long or hidden, one creation per server at a time. Public
  summary: seeding, magnet copied. Private summary: the `.torrent` saved as "NAME [HOST].torrent"
  in this machine's Downloads (XDG), a file chip to drag into the site's upload form.
- **The rest (CR16–CR19):** the seeding coach (#25) stays parked; the sheet's own lines explain
  the private flag and the source tag. Errors checked through the server first, in §7's words,
  qBittorrent's text under details. Transmission: no create entry; Deluge: no source row and no
  %, said once (C25). Built in 46's frame, in the sheets step.

Built in v0.5.0 (#146) as core/CreateJob (one task, addTask to the `.torrent` in hand and a
public one's add), core/CreatePlan (the piece size, the folder's check, the saved name),
core/CreateTrackers (the library's public and private trackers), core/MadeHere (the record),
core/AnnounceMask (the one masking function), App's create block (AppCreate.cpp), and
Views/CreateSheet, AddMenu, AddMadeLine and CreateFileChip in `Theme.create*` tokens, with these
assumed answers (recorded in #146):

- **The automatic piece size**, measured on 5.3.0 at 17 sizes from 100 KB to 32 GiB, is the
  smallest power of two from 16 KiB whose square over 100 is at least the content's size (about
  ten times its square root, rounded up), at most 16 MiB; the sheet shows it exactly.
- **Where it starts:** a folder row's menu says "create a torrent from a folder in it…" and opens
  the sheet with that folder in the field (browse starts there); `:` has "create torrent…" and,
  while a folder is picked in the rail, "create torrent from NAME…". ctrl+n works wherever `a`
  does. A server below Web API 2.10.4 has no create entry anywhere, as C25's servers that can't.
- **The sheet:** captions over the controls, as the app's other sheets; format and pieces side by
  side while their words fit, one over the other when narrow. The tracker, format and pieces
  lists take ↑↓, enter and esc. Where this machine sees the server's disks, browse is the
  portal's folder picker; elsewhere a list of the server's own folders under the field (names
  only): enter goes into a folder, ctrl+backspace up.
- **Trackers:** last time's are the public trackers of the last public creation on that server;
  while there are none, the library's three most used. **The source tag** comes from the newest
  torrent of that host (its `.torrent` read through `torrents/export`); one typed for a host is
  remembered per server and wins next time. The announce shows as the host and dots; "paste an
  announce URL…" is the tracker list's last row, and a pasted URL shows in full only while typed.
- **The folder's check** reads this machine's disk where it sees the server's, else the server's
  list: qBittorrent answers 404 for a missing folder and for a file alike (the parent's list
  tells a file) and [] for an empty folder and one closed to it alike ("lists nothing: empty, or
  closed to SERVER's qBittorrent"). Hidden files are left out by default, the tick under more.
- **When done:** public: a category picker (tags are the details' afterwards); "save .torrent"
  writes NAME.torrent into Downloads straight away, then offers "show the file". Under 3 s a
  public one is the outcome strip; a private one is always summed up in a band, which carries
  its file chip; a cancel is a dim strip with "create again…". One creation per server at a time:
  meanwhile the sheet's button reads "wait for NAME".
- **The task's id** and the choices that end it (never a tracker URL) wait in state.json's
  "create" while it runs; the next run (or the way back to that server) takes it up. A task the
  server forgot (404) is "SERVER restarted while hashing".
- **The private file** is "NAME [HOST].torrent" in the Downloads folder (Settings' downloads
  folder when set), "NAME [HOST] (2).torrent" when taken. **The made-here record** keeps a
  SHA-256 of the saved bytes (to know the made file itself) and the source tag it was made with
  (to say what the site changed), never a passkey or an announce URL.
- **The round trip** applies itself: Save to, the layout and the hash check are set as the line
  says (seed mode for the same hash, a check for another), with no "use it" link. A made one in
  the library under another hash is replaced by default (deleted, files kept, then the site's
  copy added), or kept beside it; the same hash goes to the duplicate sheet, which may put the
  site's announce on it although it is private (CR9's exception).

## C28 — What the v0.4.0 builds asked (ruled 2026-10-22)

Diogo's answers, all as recommended, to the questions the v0.4.0 builders recorded as assumed.

- **The row's □ (#157, C18 D6):** the 16 u space at every row's start stays as built; shift+click
  on the □ adds the range and keeps the rest; the selection bar's hint is dim, not faint (Q19).
- **A stuck move's retry (#158, C17 D13):** qBittorrent ignores a move to the save path a torrent
  already has, so the stuck-move block offers `c recheck`, which moves it once there is room;
  "set location…" opens the Move sheet with no preset.
- **A small tick that doesn't fit (#159, C17 D8):** on `ntfs3`, `exfat` and `vfat`, a tick that
  doesn't fit always waits in D5's band, whatever its size, so it can be undone before anything
  is written.
- **Extras in the add sheet (#63):** the issue's wording as written: a dim line under the file
  tree ("2 extras: an NFO and a sample (12 MB). Ticked, so the torrent seeds whole.") and a dim
  "extra" meta on each; nothing is unticked.
- **An empty file in a move's way (#161 b):** when the file at the destination is empty and no
  torrent owns it, the Move sheet offers "replace it": delete it, then move, said in the log.
  v0.4.0 (v0.3.3 ships #161 a only).
- **Fills and contrast (#90):** ruled in v0.5.0's frame step (#167), on every fill at once
  (selected, cursor, hover, pressed, idle controls, tinted bands).
- **Theme bindings (#156):** a QML Theme wrapper so spacing follows the shell's base size live;
  built first, before v0.5.0's frame.
- **The view behind a sheet (#155):** left as it is: Qt can't hide a subtree from screen readers;
  revisit when Qt can.
- **servers.json from an engines build (#178, #84):** servers.json written by an engines build
  (v2) is read and kept by v0.4.0; a non-qBittorrent server is listed but not used. A file v0.4
  starts is version 1; one it read is written back at its version, with the keys it doesn't
  know as they were (`Server::extra`); 3 and up are still moved aside. A server whose `engine` is
  anything but absent or `"qbittorrent"` is never asked anything (no sync, test, probe or copy)
  and shows in the refused state's places in ErrorWords' words: "seedbox is a Transmission
  server" / "This omaseed only talks to qBittorrent. A newer omaseed can.", with only "switch
  server" to offer.
  *On `engines` (C25 K9, #179):* an engine this build knows but doesn't drive reads "omaseed
  can't drive NAME yet. This build drives qBittorrent, Transmission or Deluge." (K9 naming the
  engines it drives); an engine this build doesn't know keeps servers.json's spelling through
  every save, reads "This omaseed doesn't know that engine. A newer omaseed may.", and is never
  asked, its sheet's test included (the words: *ruled, Diogo, 2026-11-06: keep*, #234).

*Amended by C57 (AX3, 2026-12-03): `.exe` and `.lnk` leave the extras' adverts (programs are a kind
of their own); nothing unticked still holds.*

## C29 — v2-only in the free plan (#182, ruled 2026-10-23)

Diogo's answer, as recommended. On a v2-only torrent, deleting a skipped file that holds
downloaded pieces and rechecking leaves the torrent short of 100 % for good: libtorrent 2.1.2
then counts each wanted piece at its full size, the last piece of a file included, but counts
only the file's real bytes as done, and since it reads the torrent as finished it never
downloads anything to close the gap (98.6 % in the manual box). A recheck with the file still
there reads 100 %, and so does a v1-only torrent, whose missing pieces it downloads again
(`scripts/dev/research/182-v2-free`).

**This entry changes C17 D3:** a v2-only torrent is a hybrid in the free plan.

- **What stays:** on a v2-only torrent (qBittorrent gives a v2 hash and no v1), a skipped file
  with downloaded pieces stays ("has downloaded pieces · stays"), and nothing is rechecked. A
  skipped file with no downloaded piece still goes, as on v1.
- **Its words:** the sheet says why in words of its own: "1 file stays (SIZE) because this
  torrent is v2 and pieces of it were downloaded: deleting it leaves the torrent short of
  100 % for good, a libtorrent bug." ("N files stay … pieces of them … deleting them …").
- **Add it again:** offered as on a hybrid ("Free it too by adding the torrent again…"), with
  the same confirm and cost. It is sound on v2: added again from its own .torrent, with its
  files checked from scratch and that file gone, libtorrent counts what is wanted from the
  real bytes, and the torrent reads 100 % (the research's `readd-after` and `readd-at`, and
  the actions walk's disk stage, `b44-v2`).

## C30 — Fills, show and free (board 50, ruled 2026-10-23)

Board [50](50-frame-and-details-notes.html) F1–F19, all as recommended. #90's call, which C28
left for the frame step, and the drawings of the v0.4.0 manual pass's notes on #167 (the
outcome strip's "show") and #169 (nothing to free; the size of a skipped file still on disk).

**This entry amends** Q19 (the floor holds on every ground, not only the window), C18 O3's
"show" (offered only when it brings something back) and C17's band and free sheet (the words
when only adding the torrent again frees the space).

- **The floor (F1–F7, #90):** 4.5:1 against the ground each text is painted on: the window and
  every fill (idle, hover, cursor, selected, selected + cursor, pressed, tints). Every role, dim
  text and state colours included, gets the least lift against that fill, only where it sits on
  it, so captions stay distinct (1.91:1 under the main text on a selected row, median over 28
  themes; #90's full strength would have made them 1.00:1). Hover and pressed follow the same
  rule, the lift following the fill's 120 ms change. On a tinted band the tint's colour and its
  dim words are lifted against the tint. A theme whose palette reads on nothing at a fill's
  alpha gets that fill capped (everforest 0.215). Theme resolves each role on each fill once
  per theme change and the Kit asks for the ground it paints on; `tst_themecontrast` and
  `contrast-board.py` cover every pair, so a theme that fails is a failing test.
  Built in v0.5.0's frame (S7) as `Theme.on.<ground>` and `Kit/Ink` (ARCHITECTURE's theme rule
  3). Read as the board reads it: the lift ends at the better of the foreground and the bright
  foreground, never past the palette (F6 a); a tint is capped the same way against its own
  colour; a fill inside a 4 % block (a picker's hovered row, a notice's details, the selected
  text of a rename) is a ground of its own, over the block's. Over the 28 installed themes,
  board 50's measure finds 1722 of 4648 pairs (15 grounds, 11 roles, and the key badge's
  background on its accent) under 4.5:1 before and none after; the ctest `contrast_board_check`
  and `tst_themecontrast` hold Omarchy's 23 at none, under three shell fill sets.
  **Nested fills (#188):** the stronger fills inside a 4 % block (`blockSelected`,
  `blockSelectedCursor`, `blockPressed`: the add sheet's ticked rows, the rail's selected
  server, QbtListSheet's text selection, a button pressed in a notice) and every fill over the hover fill (`hoverIdle`,
  `hoverHover`, `hoverSelected`, `hoverPressed`: a button on the action bar, the controls on a
  hovered settings row) are grounds of their own as well, each over the ground it lies in:
  taken over the window, their text read as low as 3.5:1. Console paints the selected and
  hovered ones board 46's panel2 (`.srv .ri.on`, `.status.sel .ab:hover`, `.chip.on`), the
  rest by Omarchy's recipe over its own grounds. The Files tab's rename field paints the idle
  ground itself, as the table's plate does; a Toggle's knob, on, keeps the ticked tint's
  colours (no text, at 3:1 over the hover fill). Chip's key (0.8) and suffix (0.72) and the schedule
  line (0.6) lost their opacities, which read under the floor: the floor wins over docs/31
  D5's "a little fainter", and the schedule line, while the schedule is off, reads dim instead.
  **Marks (#200):** a mark, anything that carries meaning without words (a progress line, the
  pulse, the ratio track, a selection's edge or brackets, the focus ring), reads at 3:1 against
  what it sits on (WCAG 2.2 1.4.11): its ground, or its track over the ground for a line on one.
  A mark keeps the window's colour wherever that already reads, byte for byte, and is lifted by
  this floor's recipe at 3:1 where it doesn't: the least lift towards the foreground, then
  towards the better of the two foregrounds (`Theme.markOn(colour, under)`, Theme::liftMark,
  `kMarkContrastFloor`), never a hex, never past 3:1. So a mark stays its hue and stays apart
  from the words beside it, which take the ground's 4.5:1 ink. Kit/Meter lifts its fill against
  its track over its `ground`, SelectionMark against its `ground`, FocusRing against the block
  its control lies in; the table's pulse and ratio track past 1.0 against the row's ground (and
  that track). A mark that already takes its ground's ink (the files tab's line) is unchanged.
  A mark drawn faint, at an opacity ("only you"'s box, yellow at 0.4; the ratio track to 1.0,
  the foreground at 0.45; a toggle's outline, the border alphas; the status line's connecting
  dot, `faintAlpha`; the console tracker's given bar, its ink at 0.6), is composited over what
  it lies on and measured there: it keeps its alpha where that reads at 3:1, else takes the
  least higher opacity that does (in 1/256 steps, so it keeps its own colour and stays fainter
  than the marks drawn full), and only where even full strength falls short is it lifted as
  above (`Theme.markAt(colour, alpha, over, against)`, Theme::liftMarkAt; the colour carries
  the alpha, so the mark has no `opacity` of its own). An edge between two grounds is measured
  against both: a toggle's outline lies on its block and meets the idle track, and is raised
  against the track. The border alphas (0.40 idle, 0.25 hot) are no hairline, and stay the
  shell's for every other border; only the toggle's outline is raised. The web seed's lamp,
  `muted` at full strength (1.0:1 on a picked row in some themes), is `markOn` its row's ground.
  `contrast-board.py --check` measures every mark on every ground it can sit on, in both
  skins, and fails under 3:1 (`--strict-marks`, ctest's check).
- **"show" (F8–F11, #167):** offered only when one of the strip's torrents is out of view, out
  of the scope (folder, question, category, tag, filter) or not selected, and live while the
  strip is up. It selects them, puts the cursor on the first and scrolls to it; when one left
  the scope, the rail goes where they all are (their folder, their question), else library, and
  the filter clears. Never a filter of its own (42 J1). A dim line under the strip's words says
  why it is there ("they are out of view, under giving back").
  Built with the action bar (C24 H8, #167), as the board reads it: "in view" is the row wholly
  inside the list's visible part, the strip over it aside; one torrent acted on alone counts as
  selected while it is the cursor's row and nothing is selected. The line names the first reason
  that holds, in the order scope, view, selection: "they are resting now, out of giving back"
  (a question picked, all in one question now), "it is in keep now, out of films" (a folder),
  "they are out of the filter" (the words alone hide them), "they are out of keep" (a category,
  tag or tracker), "they are out of view" (", under giving back" while no question is picked
  and they share one), "it is not selected"; "1 of them is …" when only some are.
  The rail goes to a question only when a question was picked, to a folder only when a folder
  was; else the library. The table keeps room for the strip with its line, so the line coming
  and going never scrolls the rows it is read from.
- **Nothing to free (F12–F16, #169):** on a hybrid (or v2-only, C29) torrent whose space-holding
  skipped files all have downloaded pieces, the band keeps its title, says "They were written
  while wanted, and pieces of them were downloaded. qBittorrent keeps them; on this torrent only
  adding it again frees them.", and offers Add it again… (F) · Why? ›. shift+f goes to the
  add-again confirm, which says why in one line; the palette row reads "add it again to free
  SIZE…", the ? sheet's F "free the space, or add it again". The free sheet, when its plan finds
  nothing after all, is titled "Only adding it again frees this" with "Re-add to delete them…"
  ("…it…" for one) as its main button; when some can be freed, the main button frees them and
  "re-add to free all SIZE…" sits beside it. The Files tab's reading decides (hashes, each
  file's progress, pieceStates as it reads now); shift+f from the table reads the files first,
  and the plan at delete time checks again and falls back to the "only adding it again" sheet.
- **The size (F17–F19, #169):** the size fact and the files head say "· 2 skipped, 16.0 MB still
  on disk"; on a disk omaseed can't see, "2.43 GB · 1.03 GB of it in skipped files", from
  torrents/files' progress. Ships with the details step (#169), in the new details only.
- **Built (F12–F18, #169),** as the board reads it: core/SkippedOutlook decides from the Files
  tab's reading (free, mixed, readd); the band's action reads "Add it again…  F", its Why?
  board 50's hybrid or v2 words; shift+f and the band go straight to the confirm while the
  reading says readd, and to the sheet otherwise, also before the reading is this torrent's
  (the sheet's plan reads first); the confirm's line is "Nothing else frees them: this
  torrent is hybrid, and pieces of them were downloaded." (v2's words on a v2-only torrent),
  its "why?" opening the band's longer words in place, its sentence naming the size; "add it
  again" with no plan in hand reads the plan first, so the leftovers still go. The `?` sheet's
  F row reads "In the files tab: free the space, or add it again. …". F17's count is every
  skipped file, its bytes what they hold on disk (shown while files or facts reads them); F18
  is the size fact only, the files head keeping "N skipped" where D4's hint speaks.

## C31 — How a skin is built (#171, boards 46 and 49, ruled 2026-10-24)

The three questions of the console skin's design note, all as recommended, and the mechanism
as built in #171's six steps. C24 H11–H12 said there would be two skins and left how to the
build; this is how. **This entry amends** ARCHITECTURE's theme rules 6 and 7: rounding and the
font are the skin's, and Omarchy's skin keeps today's answers.

- **A skin is data:** a versioned `skin.json` of form tokens (`roles`, `grounds`, `line`, `cut`,
  `radius`, `font`, `label`, `numerals`, `density`, `glyphs`, `labels`, `tint`, `plates`,
  `select`, `meter`, `glow`, `faces`), names borrowed from omarchy-console's
  `console-skin.json` so a later mapping is cheap. `integration/SkinReader` (pure Qt, beside
  ThemeReader) reads and checks it, all or nothing at the file: one that doesn't parse, has no
  integer `version`, is newer than omaseed or names an unknown skin is drawn whole as Omarchy,
  with the reason logged. Inside a file that reads, each malformed token is Omarchy's (named in
  `dropped`) and the rest stand. Colours stay theme roles: a skin picks which role and alpha
  over which ground (C30's recipe), never a hex, and C30's floor covers every ground it sets.
- **Omarchy is the skin with no overrides** (`{"skin": "omarchy", "version": 1}`): every
  default stays in `Kit/Theme.qml` and `Kit/Glyphs.qml` beside its board citation, so under
  Omarchy nothing moved in any of the six steps. **Console** is the same kind of file with
  values, and its values come from board [46](46-the-whole-app-on-v03.html)'s `.sk-con` pass
  (and board [49](49-create-a-torrent.html)'s plate facts for create). Two instances, one
  mechanism.
- **Four seams with faces:** `Plate` (a panel's ground and edge), `SelectionMark` (the cursor's
  mark), `Meter` (a progress line or a grid of cells) and `Lamp` (a server's or a tracker's
  dot). Each is a Kit component with a fixed API that loads its body, a whole QML file, from the
  skin's `faces/` (else Omarchy's, today's drawing moved verbatim). More seams only when a skin
  needs one.
- **No file selectors and no Style singleton.** A `+console/` selector is fixed per engine, so
  switching would rebuild the window (sheets, scroll and drags lost) and a skin outside the
  module could never use it; a second singleton beside Theme would have to branch on the skin
  or be swapped by a selector, the two things ruled out.
- **No branching on a skin's name:** a component may read a token's value
  (`Theme.token(group, key, fallback)`), never ask which skin is drawn. The ctest `skin_lint`
  fails on `skin ===` in `src/ui/qml` (Settings' chooser, which compares the saved choice,
  aside) and on a literal `border.width` in the Kit and the Views.
- **The switch (H11):** Settings › Appearance › Skin: Omarchy, Console, follow the desktop,
  saved as `appearance.skin` in state.json; `OMASEED_SKIN` pins it for a run. Everything is a
  binding, so a switch repaints live, as a theme change does. **Follow the desktop** draws
  Console while omarchy-console's skin is on: the theme's `console-skin.json`
  (`~/.local/state/omarchy/current/theme/`), else `~/.config/omarchy/console-skin.json`, the
  first that exists parsing with a positive integer `version`, and `~/.config/omarchy/
  console.json`'s `fx.skin` not `off`. `fx.fonts = system` sends every family back to the
  system's (icons too) while following, and only then. In v0.5.0 it switches to omaseed's
  built-in Console only; the desktop file's own values (cuts, tracking, roles) are not read.
- **Fonts are not bundled:** Chakra Petch, Share Tech Mono, Noto Sans CJK JP and Material
  Symbols Sharp are the PKGBUILD's `optdepends`. A missing family falls back on its own
  (fontconfig's monospace; Omarchy's glyph for a missing icon font), and Appearance's Skin row
  names what is missing.
- **User skins later:** from `~/.config/omaseed/skins/<name>/skin.json`, listed in Appearance,
  under the same version rule. The first user-skin version is data only; faces from a user
  folder are code (QML runs JavaScript) and need their own ruling. Nothing in v0.5.0 depends on
  it.
- **Not in the skin:** board 46's Console overview, numbered plates and a specials column, is
  another arrangement of the view, not its form; a skin must not fork View layout, so it waits
  for a board of its own (#199).

**Assumed, to confirm in the manual pass** (each recorded on #171 as its step was built; the
manual page `docs/manual-tests/skins.md` has a box for each):

- Grounds: only the tiers board 46 states are Console's (panel `lighterBackground` 45 %, the
  cursor and selected `lighterBackground`, picked the accent at 20 %, the warning band the warn
  role at 9 %); two new grounds, `panel` and `picked`; no `band` ground.
- Lines: Console's menu edge is the hair; line widths and a numeric radius are px as written,
  densities and cuts are spec px through `space()`; a skin's `density` reaches every Theme.qml
  token of the form `space(N)`.
- Voices: one heading track (.22 em) for the title bar, sheet heads, panes and menu heads;
  buttons at the caption size; names tracked .05 at 600, the rows' names upper case, captions
  .18 at 600; the views' and menu rows in the control voice.
- Kana: "Noto Sans CJK JP"; on the title bar for questions, places' kinds, search and the
  library; sheets add, move, create (作成); panes 外観, 検索, else 設定; none on menu heads; the
  servers head in two parts.
- Tags: a notice's word by kind (error, warning, note, done; "no signal", "refused"; moving or
  moved, creating or made); the outcome strip's done, failed, "N of M", cancelled; the fix a
  filled accent tag.
- The cursor is marked with Console's brackets in every list, the table and the details' lists
  included (board 46 draws none on the table); a pick is the `picked` ground with no rule.
- Plates: the details' hero, create's round-trip note, the outcome strip, the confirm, the
  palette and the error and move blocks on cut plates; the tooltip and inline renames on the
  small cut. The error and move blocks' ground is their colour at 8 % over the panel.
- Meters: the line meter in 3 spec px cells; the pieces in 34 columns of square cells, as many
  rows as the pieces fill (at most 10 spec px a cell), in the app's own colours.
- The Status column 120 u under Console (Q17's 116 stays Omarchy's); its word in the caption
  voice. The current tab on the lit line (2 px accent); Omarchy keeps its 1 px bright line.
- Follow the desktop: any positive integer `version` turns it on; the watcher runs only while
  following; `OMASEED_SKIN` may also be `desktop`; anything else in state.json reads as Omarchy.
- optdepends: `ttf-chakra-petch` and `ttf-share-gf` (AUR), `noto-fonts-cjk`,
  `ttf-material-symbols-variable`.

## M8 — A click leaves the keyboard focus where it was

Buttons and toggles do not take the focus when clicked. Otherwise an overlay gives the focus
back to the button that opened it, and the button keeps its focus ring and tooltip with the
pointer far away. `tab` still focuses them.

## M11 — Clicked rows lose their hover fill

Rail rows that were clicked kept the hover fill after the pointer left: the scroll hint lay
over the list with its own hover handler, which took the hover events of the rows under it.
Overlays on a list take no buttons and no hover; whatever must follow the pointer listens on
the list itself, alongside its rows.

## M12 — An option shows its new state at once

Ticking an option (sequential download, first and last pieces, super seeding, automatic
management) shows the requested state immediately, from `SyncEngine`'s pending values, instead
of waiting for the next poll. If the server refuses, it goes back.

*Engines (board 36 §7, C14; 2026-11-06, E5):* Pending values are neutral fields (`TorrentPatch`),
confirmed by the polls on any engine.

## M16 — The footer's note stays in the footer

A short note such as "details: bottom · I to change" sits in the footer's own line, after the
facts. It never draws over the details panel.

## M18 — Renaming files in the add sheet

qBittorrent's `torrents/add` takes no per-file names, so renames made in the add sheet are
applied right after the add with `torrents/renameFile` and `torrents/renameFolder`, the same
way the file priorities are.

*Engines (board 36 §7, C14; 2026-11-06, E5):* The replay is per engine. Transmission takes no
rename at add, so its add sheet offers none (C25 K27); a torrent is renamed after it is added,
which renames its folder on disk (K28).

## N1 — The Files tab matches qBittorrent's

The details pane's Files tab does what qBittorrent's Web UI allows on a torrent's content:
filter by name, sort by any column the API gives (name, size, progress, priority, remaining,
availability, pieces), progress on every row, priority changes, copy path, rename files and
folders.

Changed by C17 D5: a priority change that adds more than 1 GiB (or the whole torrent) still
changes the rows at once, but waits 3 s before it is sent, with Undo.

Named "files" since C24 H6 (v0.5.0): the second of story · files · swarm · trackers · facts,
on `2` as before; what it does is unchanged.

*Engines (board 36 §7, C14; 2026-11-06, E5):* The priorities offered come from the feature record
(`filePriorities`): on Transmission, low · normal · high and skip, in its own words (C25 K17).

## S1 — The status keys are `0`–`8`

The rail has nine status rows, `0` (all) to `8` (errored), so the help sheet and the rail's
footer print `0–8`. The approved design's figure prints `0–9`; `9` does nothing.

Changed by C24 H2 (v0.5.0): the rail's five questions take `1`–`5`, `0` is the library and
`6`–`9` do nothing; the states are `is:` words in the filter. Inside the details `1`–`5` pick
its tabs and `6` web seeds (C24 H6).

## The click rules every list follows

From a pass over the whole app with the mouse:

- A plain click puts the cursor and the range anchor on that row. The table selects only that
  row; the Files tab clears its selection, since there the cursor is the target when nothing is
  marked.
- Ctrl+click toggles a row. Shift+click makes the selection anchor..row; ctrl+shift+click adds
  anchor..row.
- A right-click outside the selection retargets to that row; inside it, the selection stays.
- A click on empty list space clears the selection. A click away from an inline rename commits
  it (`esc` still cancels).
- Anchors are kept by hash or path, so a live re-sort or a fold does not move them.
- Text that names a safe key ("esc", "enter apply", "?") is clickable, with a pointing hand.

## The table's column widths

From the mouse pass (#51 D6, #52). What the issue left open:

- Name stays the flexible column. Its grip sets the least it gets (never under its 160 u
  minimum); with room to spare it still takes the rest, so dragging it narrower than the room
  changes nothing, and widening it past the room makes the rows scroll sideways (docs/10 §4).
- Every other column stops at 32 u and at 1200 u. A cell too narrow for its text elides it,
  and the hover label offers the whole of it; the header's caption elides too.
- A double-click fits the column to its caption (with room for the sort chevron) and the
  cells of the rows on screen. Progress has no natural width: it fits to 40 u of line and its
  percent. A complete row's Ratio keeps its tracks and the gap before the number.
- `tables.<server>.columnWidths` holds only the columns that differ from the default, in
  base-12 units like the defaults, so a base size change scales them and a later default
  reaches the rest. A drag writes `state.json` once, on release.
- The grip is 6 u across the boundary and shows nothing until the pointer is on it; then an
  accent mark, as the split's grip has. While a column is being moved, the grips are away.
- The columns palette's "default order" row (and `ctrl+r`) puts back the widths too, and shows
  whenever the order or a width differs.

## C32 — What the v0.5.0 pass asked (board 51, ruled 2026-10-25)

Board [51](51-the-v050-pass.html) D1–D19 (#201's ids), all as recommended except D9, which
takes c moved to the top. From Diogo's manual pass of v0.5.0 (#201); built into v0.5.0 with
#201's fixes before the release. D11 (#172, the add sheet's own board) was not drawn.

**This entry supersedes** C24 H8 (the status line turning into the action bar: D17), C24 H3–H4's
shelves (D12), #167's assumed 4 (ctrl+b the only fold: D9) and 6 (the surface tint gone: D16),
docs/32 L1 (the log's rail: D5) and Fig. 16's tab keys (D10). It **amends** C24 H2 (the rail
gets a foot: D1), H6 (the story's order: D15), H9 (the mark's menu head: D14), H15 (the speeds'
place: D2), docs/31 D5 (D6), C4 D1–D2 and C13's alternative-limits row (D8) and C16 L11 (D19).

- **The mark and its menu.** D1 a: a settings row at the rail's foot, the gear alone when
  folded. D14 b: the menu grows from the lit mark inside one accent outline (292 px), no head
  of its own, the version line first, then servers and the rest.
  Built as the board reads it, assumed where it is silent: under Console the menu keeps its
  cut-plate outline all round (the open top is Omarchy's).
- **Menus (F15, ruled in the pass).** The torrent menu as board 46's `menuHtml()` draws it, an
  icon on every row, transfer ›, queue › and copy › as submenus. Built, assumed: "category…"
  and "tags…" take an ellipsis, since a › now means a submenu; force start sits in transfer ›;
  the rows carry no counts for a selection ("stop", not "stop 3"); under Console every menu's
  icons are Material Symbols ligatures.
- **The rail.** D3 a: its edge drags between 160 and 360 px; let go under 120 and it folds;
  double-click goes back to 214; the width is the window's, not a server's. D9 c, **moved**:
  the fold toggle is board 51's tab on the rail's edge (‹, shown on hover, tooltip "fold the
  rail · ctrl+b"), placed at the top, within the title bar's height and centred on it, not
  halfway down the rail. The rail folds by itself when the list would get narrower than
  520 px (the open details pane counted) and unfolds when there is room, unless folded or
  unfolded by hand, which holds until the next hand one (answers F13); assumed: a hand fold
  holds for the session (it isn't saved), and a double-click on the folded edge unfolds it at
  the default width. D4 a: right-click on a
  server: on the current one, its alternative speeds, stop all, start all; on another,
  "switch to it" first; both then edit…, test the connection, open its web UI, copy its
  address, remove… (asks first). D5 a: on the log the rail holds the four levels (normal,
  info, warning, critical) ticked with counts, the torrents the lines are about and since
  when; the title bar's / filter as for torrents; "export log…" in + add's place. Search's
  rail waits for the pass's section 5. D16 a: a surface tint on the rail only, off · 4 % · 8 %,
  its rows on C30's nested grounds.
- **Title bar and status line.** D2 a: the speeds' place is a setting, the title bar by default
  (a line each); the status line keeps count, free and sync. D6 a: alternative speeds on show
  as a chip tinted 18 % in the state's colour, each speed against its cap. D8 a: two presets,
  turtle and burst; turtle stays qBittorrent's alternative set at rest (the schedule keeps
  meaning turtle), burst is written over it while on and turtle written back after (also when
  omaseed quits mid-burst); the chip opens a picker. D18 a: the filter field takes the title
  bar's free room, the title kept, tokens as chips, the count and "× esc".
  Built as the board reads it, assumed where it is silent: the speeds give way from the
  title bar's step 2 and the status line takes them back; ↑ opens the seed console in the
  title bar too (#24); a cap shows whenever the set in force has one (burst's ↑ 2 MB/s as
  well). `A` flips the last pick (it is shift+a, so burst has no key of its own; the choice
  says so at its foot); the choice's burst length is three radio rows, Kit/Menu having no
  chip row. A burst ends with the turtle written back and the limits as the schedule has
  them (off with the schedule off); one found at start with no end ("until I stop it") is
  ended then. A switch to another server leaves its burst to end when omaseed is next on
  that server (the switch cancels the shared client's requests). The tray's and the bar
  widget's row stays the flip (A); the window's menus open the choice. Settings › Speed
  drops the set line (the presets name the set now). The filter's field is open while the
  caret is in it or a filter is set.
- **Acting on a selection (D17).** 1 a: a floating action bar over the list, bottom middle, from
  the torrent menu's groups (F15), icons and words, category › and more › opening upward; the
  outcome strip floats above it. 2 a: at narrow widths the words go before the icons. 3 a: the
  status line stays on the server's status while a selection is on.
  Built as the board reads it, assumed where it is silent: the bar's buttons are the menu's
  rows by name (`ActionsMenu.groups`), so a word or icon changed in the menu changes on the
  bar; more › lists the menu's rows the bar doesn't show (rename and retry too), those it
  folded first, with no head. Category › is a list of the categories (a ✓ where all of the
  selection has it, "2 of 3" where some do), then new category… (the palette) and no
  category; tags › ticks a tag all of them have and a row turns it for all of them, new tag…
  opens the palette. The ledger reads size · ratio as the board draws it ("given" is in its
  description and in the seed console it opens). Narrow, the ledger goes first, then the
  words, the count's "selected", then the folds; it folds only when the icons no longer fit,
  so a 480 px list keeps every icon. C18 D6's hint (the first three times) sits before esc
  and stays while it fits, the ledger and then the words giving way to it. No shadow (the
  kit has none); the bar's edge and ground are the outcome strip's.
- **The library.** D12 a: the third display is "space", a size map by folder then torrent,
  in place of shelves. D13 a: a sort block in the display tool's menu; its word reads
  "rows · added". Assumed: the word names the sort after rows and table; a sort newly picked
  starts in the direction a header click would.
  Space built as the board reads it, assumed where it is silent: the folders are save paths,
  the largest first, and inside each the torrents the largest first, whatever the sort (size
  lays the map out, so j/k follow the map); the menu has no sort block in space, its footer
  says "size orders the map, the largest first", and the tool reads "space" alone. A folder
  under 1 % of the scope's size, or a torrent under 1 % of its folder's, goes to the "under
  1 %" line (a lone torrent's folder as that torrent); a folder's chip takes the cursor to its
  first torrent. With more than one folder drawn, each is outlined under its path and size;
  the line over the map names the cursor's folder with "move this folder…". A block's ground
  is its state colour at 18 % under a 2 px line of it, the whole block whatever its progress
  (the fact says it); the cursor's block has the accent's edge, a selected one the
  selection's fill. The map never scrolls and keeps the action bar's room free at its foot.
  `state.json`'s and `OMASEED_DISPLAY`'s "overview" (and "shelves") read as space.
- **Questions (F17, ruled in the pass).** A question picked from the rail or by 1–5
  replaces the place, as the library does: it leaves any folder, category, tag or tracker and
  asks across the whole library, under its own remembered display. Narrowing a place by state
  stays with the filter (`is:<state>`). This replaces #168's assumed "a question inside a
  place shares the place's display" (C24 H4). Built with the reverse, assumed: a place picked
  from the rail leaves the question.
- **Details.** D15 a: the story's "what happened" newest first.
- **Settings.** D7 a: a › at each server row's end, the row lit under the pointer. D10 a: tab
  walks the modal as any form; j/k and enter stay for rows. With #201 F2, assumed: only the
  sign-in choice's chips take the accent edge that marks the picked one; other choice chips
  are unchanged.
- **Moves.** D19 a: move back carries back the loose files the move carried (the list it kept,
  #98), under the same tick; a file changed at the target since stays, and is named.
  Built as the board reads it, assumed where it is silent: the move's record keeps each file
  as it lies at the new place after the carry, so move back's size-or-time check is against
  that; the list goes in the move back's spec (saved with the job), so a restart or a queued
  move back carries the same files and never walks a folder. The sheet heads the block "files
  no torrent owns · the move carried", its note drops board 51's "(M17)" (the app's words cite
  no rulings), lists 6 files the move carried and 2 put there since at most, then "and N
  more", and its button reads "move 46 back · 1 file · 3 stay" when both apply. A move back
  that carries files shows its band as a folder's move does (not quiet, C16 L6), so the
  summary can name what stayed ("notes/readme.txt (changed after the move)", up to 3 names).
  Room on the old drive doesn't count the loose files (they are small; a full drive stops the
  carry as M17 says). A record from before v0.5.0 has no list: its sheet still says the files
  stay, as does one whose disks omaseed can't see.

*Amended by C59 (PL1, PL4, 2026-12-03): D3, D9 and D14 hold on the rail's inner edge, whichever
side it sits on.*

## C33 — Releases ship what is ready (ruled 2026-11-04)

v0.5.0 sat unreleased for two weeks: the plan was to finish the whole manual pass, build every
finding and every board's ruled change, then release, and each review turned up more design to
draw, rule, build and review again. Diogo, 2026-11-04: release what is on `main`, and release
more often. From now on:

- The gate is automated: CI green, the test pass, the walks the release touches and the visual
  check ([RELEASING.md](RELEASING.md), "When to release").
- The maintainer's review never blocks a release. What he finds, in use or in a pass, is an
  issue that lands in the next release that is ready.
- A board never blocks a release. Its feature waits for the ruling on its own.
- A minor version is one feature or one board; fixes ship as patch versions once merged.
- What needs a person's eyes gets an optional list of at most five minutes.

This **supersedes** #201's plan (the pass's findings and board 51's changes all in v0.5.0 before
the release): v0.5.0 ships with #201's fixes built so far; the rest goes to v0.5.1 (fixes) and
v0.6.0 (board 52 and later D items).

## C34 — Search's rail and clearing (board 52, ruled 2026-11-04)

Board [52](52-search-rail-and-clear.html), #201's D5s, D20 and D21 (#205), all as recommended.
It **amends** C26 SR6 (plugins ▾ and type ▾ leave the bar while the rail is open), SR2 (the
plugins' line loses its pills to the rail), SR10/SR13 (a way to the plugins' pane from search
with plugins installed) and SR14 (esc's order), and settles C32 D5's search half.

- **D5s a, the rail on search.** Three groups. *plugins*: every installed plugin with a tick
  (asked or not), its dot and how it answered (a count, … asking, slow, failed, skipped); a click
  ticks or unticks it and asks again. *type*: any, or one of the plugins' types; one pick, asks
  again. *recent*: this server's searches this session, in memory only, never saved (search
  words can be private); a click asks again. While the rail is open, plugins ▾, type ▾ and the
  line's pills leave the bar (the line keeps "N of M plugins didn't answer ›"); folded (ctrl+b or
  a narrow window), they come back.
- **D20 a, a way to the plugins.** "install a plugin…" at the foot of the rail's plugins group
  opens Settings › qBittorrent › Search plugins with its install field focused; esc goes back to
  the search. With the rail folded, plugins ▾ ends with "manage plugins…", opening the same pane.
- **D21 a, clearing.** While the field has words or there are results, it ends in "× esc", as the
  title bar's filter (C32 D18). A click, or esc in the field, clears the words and the results
  together, stops any plugin still asking and shows the face before search. esc's order: the pane
  → the rows → the words and results → leave search.

The builder's own calls, accepted with the board: a plugin turned off in Settings shows dimmed in
the rail with no tick ("off"), and a click on it opens the pane on it. Assumed (the board left it
open): the group heading says **type**, the bar's word, not "kind", in both places.

## C35 — Adds from outside open where you are (board 54, ruled 2026-11-05)

Board [54](54-add-where-you-are.html), from #211's follow-up, W1–W9 all as recommended. It
**amends** C13 (the shared menu's add: it opens the add window where you are, so the tray, the
widget's ⋯, the window's mark and board 53's Add Torrent follow), C20 (#124: in the add window,
the window closes with the sheet on qBittorrent's OK) and Q16/C6 (a sixth notification switch),
and changes the hand-off of charter T1.4 (the second instance no longer raises the main window
for an add; a plain activation with no URI still does).

Why: in an omabox, every add from outside (a `.torrent`, a magnet, `Invoke add`) took the user
to omaseed's workspace, because Omarchy sets `misc:focus_on_activate = true`; hidden in the
tray, the window came back on the current workspace but tiled, squeezing the user's window.

- **W1 a.** An add from outside the window opens the add sheet in its own small window,
  floating and centred on the workspace you are on, with focus. The main window is left where
  it is, or stays hidden.
- **W2 a.** When the main window had focus just before, the add opens in it, as today.
- **W3 a.** The add window fixes its size to the sheet's (minimum = maximum, up to 80 % of the
  screen's height, set again when the sheet grows), so Hyprland floats it with no rule; the
  shipped snippet adds a rule on its first title, `omaseed · add` (Qt gives every window of an
  app one app id, so a rule can't tell the windows apart by class).
- **W4 a.** Already in your library: board 25's Fig. 10 in the add window; "show it" closes it
  and raises the main window on the torrent; a merge sends W5's notice.
- **W5 a.** After an add from the add window, one "Torrent added" notice (NAME · SIZE ·
  CATEGORY, as Download complete's); a click shows the torrent. Its own switch in
  Settings › Notifications, on by default.
- **W6 a.** First run (no server yet) keeps the main window on the first-run page, holding the
  adds, as today.
- **W7 a.** Hand-offs while the add window is open join its list, and the window maps again
  where you are.
- **W8 a.** esc, cancel and closing as today: esc moves to cancel, cancel drops the add and all
  waiting and closes; closing the window is a cancel; an add already sent goes on.
- **W9 a.** No setting to bring back the jump.

Settled 2026-11-05, at #217's first step (the board was silent): in the add window, the
server palette's "manage…" opens Settings in the main window, raising it on purpose as "show
it" does; the sheet's one-server note stays at its foot; an add started from search is made
inside the window, so it stays there (W2). Settled at #218 (the board was silent): the URIs
omaseed is launched with open in the main window, which maps fresh where the user is anyway,
and it comes up for them even when launched `--hidden`. W2's "just before", for the shared
menu's add and the bus (a bar popup or Omarchy's menu holds the keyboard while open, measured in
a box): the main window had focus at most 5 s ago, and the main window is raised for it, as the
menu's add always did, so a workspace switch inside those 5 s doesn't leave the sheet out of sight.

## C36 — Torrents in the Omarchy menu (board 53, ruled 2026-11-05)

Board [53](53-the-omarchy-menu-row.html), from #211, M1–M15 all as recommended, plus one call
made at the ruling: Speeds › and Pause / Resume hide while the server doesn't answer. It
**amends** C13 D24 a and C20 (the shared menu's stop all and start all become pause torrents and
resume torrents, M10), retires charter T1.8's first-page menu row, and uses C32 D8 a's two
presets (turtle, burst) as they are.

Why: the shipped row (`"torrents"`, copied by hand into the menu's file) only opened omaseed,
which Apps and the launcher already do, and sat last on a first page that holds Omarchy's
sections, never apps; the menu has no position field. Omarchy puts an app's actions inside the
section for what you do (Share › Receive starts LocalSend), names on and off as a pair of rows
with `when`, and uses ✓ for one pick among several.

- **M1 a.** **Trigger › Torrents**, a submenu with the alias `torrents`
  (`omarchy menu summon torrents`), in place of the first-page row.
- **M2 a.** Its rows: Open omaseed · Add Torrent · Search Torrents · Speeds › · Pause Torrents /
  Resume Torrents · Servers › · Settings. No Quit (Omarchy's menu offers none for any app), no
  Add from Clipboard (the blank add sheet already takes a magnet, link or path from the
  clipboard).
- **M3 a, M4 a.** The rule: a row that opens the window runs a launch option and always shows,
  starting omaseed when it isn't running (Open, Add, Search, Settings); a row that changes
  state calls the Status bus with `busctl --user` and shows while omaseed runs. `when` and ✓
  read `busctl --user status` and the status file with `jq` (Omarchy ships it). Ruled at the
  ruling: Speeds › and Pause / Resume also hide while the server doesn't answer
  (`server.reachable`); Servers › stays, to move off such a server.
- **M5 a.** One launch option, `omaseed --open add|search|settings`, forwarded to a running
  omaseed through `ActivateAction` (which already takes `settings`). Add opens the add sheet
  where C35 rules it opens.
- **M6 a, M7 a.** **Speeds ›**: three rows, Normal · Turtle · Burst, Omarchy's ✓ on the one in
  force.
- **M8 a.** A new `PickAltSpeed(s off|turtle|burst)` on the Status bus, through AltPresets, and
  a status field `alt.pick` (AltPresets' current pick) for the ✓.
- **M9 a.** A notice for every speed pick made outside the window: what was picked, its limits,
  how long a burst lasts; for turtle at qBittorrent's untouched defaults (10 KiB/s each way),
  a line saying so and pointing at Settings › qBittorrent › Speed.
- **M10 a.** **Pause Torrents / Resume Torrents** everywhere (Omarchy's menu, the tray, the
  widget's ⋯, the window's mark): pause stops what is running and remembers those torrents, per
  server, across restarts; resume restarts exactly those and shows only while a pause is held
  (a status field for the `when`). Today's start all started torrents kept stopped on purpose.
- **M11 a.** **Servers ›**: a row per server, ✓ on the current one, with two servers or more,
  while omaseed runs, calling `SwitchServer`; omaseed writes the block again when the server
  list changes.
- **M12 a.** One switch, Settings › Appearance › **In the Omarchy menu**, after Widget; off until
  asked: neither the package nor the first run writes the menu's file.
- **M13 a.** omaseed changes only its own block between two marker comments, never parsing the
  file and writing it back; it adds the block before the file's last `}` (or creates the file
  holding only it), removes it marker to marker, writes atomically, watches the file; the first
  on replaces today's one-line first-page row. A file whose last row ends in a comment is left
  alone, and the row says so.
- **M14 a.** A `trigger.torrents` row outside the block is the user's: the switch shows dimmed and
  says where, and touches nothing.
- **M15 a.** Without Omarchy's menu the row stays, dimmed: "needs Omarchy's menu".

Settled 2026-11-05, at #213's first step (the board was silent): the rail's server menu
(right-click on a server) takes Pause / Resume too, in place of its stop all and start all.
Settled at #214 (the board was silent): the speed pick's notice (M9) has no switch of its
own in Settings › Notifications and is always sent, as the move and creation notices are; a
click raises the window. Picks from the window (A, the speed chip, the status line's menu, the
window's mark menu) send none.

## C37 — Made by your agent: user skins (board 55, ruled 2026-11-05)

Board [55](55-made-by-your-agent.html), #221, U1–U10 all as recommended. A person asks their own
coding agent for a look ("make it warmer, and rounder") and gets one, without a display and
without the agent seeing their library. For skins only. It **amends** C31: "user skins later"
is now, data only, and the question it left open (faces from a user folder) is answered by U2.
#163's commands join U10's family, and its skill becomes U4's guide. ARCHITECTURE's theme rules
stand, for user skins too; under Omarchy's and Console's skins nothing is drawn differently.

Why: herdr's desktop app is reshaped by agents because its interface is files, a guide for
agents is written beside them on every start, and the agent checks its own work with no
display. omaseed already had skins as data (C31); this is the rest, without letting code from
the person's folder run.

- **U1 a.** omaseed reads `skins/<name>/skin.json` under `$XDG_CONFIG_HOME/omaseed/` with the
  built-ins' reader and version rule. The name is the folder; a folder named like a built-in is
  ignored, with the reason logged. The Skin row lists them after the built-ins (a second line;
  past three, one **yours ▾** chip opening Settings' list palette), with **open folder**; a
  yellow line names what the drawn skin dropped, or why it isn't drawn. The folder is watched:
  saving the drawn skin repaints, as a theme change does.
- **U2 a.** Data only. In a user skin, `faces` names a built-in skin per seam
  (`{"Plate": "console"}`); a path or a `faces/` folder is dropped and named.
- **U3 a.** `omaseed skin clone <from> <name>` writes every token out, with
  `"cloned_from": {"skin", "version"}`; an existing name is refused; the copy never follows
  omaseed's changes. A new optional `description` is the Skin row's caption.
- **U4 a.** On every start omaseed writes, when they differ, `AGENTS.md` (headed "Written by
  omaseed on every start. Edits here are overwritten."), a one-line `CLAUDE.md` (`@AGENTS.md`)
  and `skin.schema.json` (generated from the reader's table) into `~/.config/omaseed/`; a file
  of that name without omaseed's header is left alone. `omaseed --skill` prints the guide.
- **U5 a.** `omaseed check <skin> [--json] [--theme NAME]`: no window, D-Bus or server. The
  reader's verdict, `dropped`, `missingFonts`, `lifted` (what C30's floor had to lift) and a
  picture of one fixed sheet on the demo library, in the person's theme, base size and fonts,
  under `~/.cache/omaseed/check/`. Exit 0 drawn, 1 drawn whole as Omarchy's, 2 usage.
  Amended 2026-11-20 (#283): `check` draws a light and a dark picture by default, one per
  lightness; `--theme NAME` still draws one. Built for v0.15.1 (#285), its calls assumed
  until confirmed there: the person's theme stands for its own lightness and a stock Omarchy
  theme for the other (light: `catppuccin-latte`, else `flexoki-light`; dark: `tokyo-night`,
  else omaseed's bundled copy, so a dark picture is always drawn); with no light theme
  installed the dark one alone is drawn and `unchecked` says so. The JSON's `theme`, `mode`,
  `lifted` and `picture` became `pictures [{mode, theme, picture, lifted}]`, light first; the
  files are `<skin>.light.png` and `<skin>.dark.png` (`<skin>@<theme>.png` with `--theme`);
  the lines name each picture and the theme of each lift; `dropped` stays one list (the reader
  drops a token from the file alone, before any theme); exits unchanged.
- **U6 a.** `omaseed skin use <name>` (the running instance over its D-Bus name, else the
  saved choice) and `omaseed skin list [--json]`. No capture of the open window: it shows the
  person's library, and a picture sent to an agent goes to its model's provider.
- **U7 a.** omabox in the PKGBUILD's `optdepends`; `/usr/share/omaseed/agents/skin-check.sh`
  for `omabox check run` (`omaseed --demo` with the skin, each Omarchy theme, a baseline);
  without omabox, `check` ends with one line naming it. No qBittorrent in that box.
- **U8 a.** No new key: `omaseed skin use omarchy`, the Skin row, `OMASEED_SKIN` for a run.
- **U9 a.** A shared skin is a folder with `skin.json`, `RECIPE.md` and `preview.png`, topic
  `omaseed-skin`; the guide says how to share one and how to add one (read it, copy, never
  overwrite, check). No gallery yet.
- **U10 a.** Words after `omaseed` (`check`, `skin clone|list|use`); a first argument that is
  one of them is a command, and a file of that name is opened as `./check`.

Not ruled here, each for a board of its own: panels that add features, faces as code, other
arrangements of a view (#199).

**Built for v0.15.0 (#221: #222–#227).** U1–U10 as ruled. What the code rests on, and what the
board left to the build:

- **Drops say what and why (U5).** Every token the reader can't use is a drop
  `{token, value, why}`, in the order met, and the skin is drawn without it. One `why` per kind,
  short English ("not between 0 and 1", "not a theme role, a skin role, hair or faint", "not a
  token omaseed knows", "a ground painted over itself"); a ground's recipe is dropped whole, its
  why naming the part ("its alpha is not between 0 and 1, nor shell"). `glow` other than clean
  is held at clean (C24 H12). `description` (1–120 characters) and `cloned_from` are read,
  `$schema` ignored; in a user skin the file's `"skin"` key is ignored, the name is the folder.
- **Faces name a built-in skin, in every skin (U2).** `faces` takes only `omarchy` or
  `console` per seam; a path is dropped, and a user skin's `faces/` folder is a drop of its own
  and never read. Console's own file names its faces the same way, so the same files load.
- **Omarchy's table (U3).** Omarchy's values are written out once in C++
  (`SkinReader::omarchyTokens()`), held equal to the QML's fallbacks by a test that reads the
  QML. The six tokens whose Omarchy value depends on where they are drawn (`line.card`,
  `line.hairAlpha`, `line.faintAlpha`, `label.track`, `label.captionTrack`,
  `label.captionWeight`) are left out of a clone (ruled 2026-11-20, #283): written out, they would freeze
  one place's value, and the clone of Omarchy would not draw as Omarchy.
- **The name rule (U1).** `^[A-Za-z0-9][A-Za-z0-9._-]{0,62}$`, not ending in `.`; a name equal,
  in any case, to `omarchy`, `console` or `desktop` is refused (`desktop` is Follow the
  desktop). A folder that fails is left out of the list, its reason logged; clone refuses a
  name taken in another case.
- **A broken save (U1).** A drawn skin whose file stops reading is drawn as Omarchy's, with the
  reason in the Skin row's yellow line, and the choice is kept: the next good save draws it
  again (not "the last good one"). A chosen folder that is gone does the same and never stops a
  start. The watch is debounced 250 ms and compares content.
- **Codes and exits (U3, U6, C45 V13).** `unreadable` exits 1; `unknown-skin`, `bad-name`,
  `skin-exists`, `no-theme` exit 2; `not-written` exits 5 (a file omaseed would write can't be,
  or would land on a file that doesn't parse). check's own exit: 0 drawn, 1 drawn whole as
  Omarchy's, 2 usage.
- **clone's file (U3).** Written atomically, in this order: `$schema`
  (`"../../skin.schema.json"`), `version`, `cloned_from`, the source's `description`, then every
  token: the source's as read, Omarchy's for the rest, every ground's recipe, a face for every
  seam (`omarchy` where the source has none), glyphs and labels only as the source has them.
  Nothing in omaseed writes into a user skin after that.
- **skin use (U6, U8).** With omaseed running, over the Agent interface (`UseSkin`): checked,
  read (`unreadable`: nothing changes), saved and drawn, `live: true`. With none running, or no
  session bus (ruled 2026-11-20, #283), the CLI saves `appearance.skin` itself, every other key kept,
  `live: false`; a state.json that exists and doesn't parse is never written (`not-written`).
  A running omaseed too old to know the word (`too-old`), or one that doesn't answer, gets
  nothing written: it would write over it. `desktop` is not a `skin use` name.
- **check (U5, U7).** It pins the skin, runs offscreen on the software scene graph, and points
  both bus addresses at nothing, so nothing in the run can reach a session bus. It reads the
  person's theme (or `--theme NAME`, an installed theme's folder) and, read-only, state.json's
  base size and window ground (ruled 2026-11-20, #283; `skin list` reads `appearance.skin` the same way).
  The picture is the only file it writes. `lifted` lists, per ground, what C30's floor lifted
  for this skin that Omarchy's skin in the same theme doesn't also lift (ruled 2026-11-20, #283), so it
  speaks of the skin, not the theme. The JSON carries `mode` (light or dark) and `omabox`
  (whether it is installed); the lines end naming omabox only when it isn't.
- **The guide and the schema (U4, U9).** Two parts in one `AGENTS.md`, the library's and the
  skins'. Without a keyring, passwords are in `~/.config/omaseed/secrets/`, so the guide says
  that, and that state.json, servers.json, moves/ and secrets/ are omaseed's, never to be opened
  or edited (ruled 2026-11-20, #283, against the board's "no credential is ever in this folder").
  `skin.schema.json` is generated from the reader's table; it is omaseed's while its first key
  is the `$comment` header, and only then rewritten.
- **skin-check.sh (U7).** Checkpoints are `SKIN.THEME`; only each skin's `skin.json` goes into
  the box; a skin that `check` says doesn't draw stops the scenario before a baseline of
  Omarchy's is kept. `omabox check run` needs `--approve` to keep the first baseline.
- **yours ▾** (ruled 2026-11-20, #283) opens a menu under the chip, as the copy row's "private ▾" does.

## C38 — The story tells renames (board 56, ruled 2026-11-06)

Board [56](56-the-story-tells-renames.html), #236, R1–R10 all as recommended. A rename is a line
of the details pane's what happened story, told like a move. It **amends** C24 H6 (the story's
events gain each rename the record keeps; newest first per C32 D15, and a rename at the same
second as another line goes above it, as the later act) and #201 F19 (a fifth mark, `rename`,
painted as `move`). K28 a, C18 D8 and C18's outcome strip are unchanged.

- **R1 a.** The torrent's name: **Renamed**, dim line **was OLD**. Its time is the server's OK,
  in the story's time words; the screen reader hears "TIME, Renamed, was OLD" (#79).
- **R2 a.** The accent, as a move's: the accent marks what was done to the torrent, the neutral
  square what it did by itself.
- **R3 a.** One line per run of file renames: **Renamed a file** (`OLD → NEW`, then `in FOLDER/`
  when not at the top), **Renamed a folder** (`OLD → NEW`), **Renamed N files** (`in FOLDER/ ·
  the first OLD → NEW, and N−1 more`, `in K folders` when they span several). Only omaseed's
  own file renames: the sync has no file names. A file rename that qBittorrent answers OK and
  then logs as failed (C2 D2) takes its line back; the failure line tells it.
- **R4 a.** A torrent's name that changes between two polls, not sent by omaseed, is a line
  with **renamed outside omaseed** after `was OLD` (C18 D7's words), timed at the poll that saw
  it. A name change while the torrent has no metadata is never a line. omaseed's own rename seen
  in the next poll (pending, or answered within the last minute) is that rename, not a second
  line.
- **R5 a.** Renames made while omaseed wasn't running are left out.
- **R6 a.** Renames of the same name (the torrent's, or the same file or folder) within 10
  minutes, with no other line between them, fold into one at write time: the last one's time,
  the first one's old name. A run that ends on the name it started with leaves no line.
  Renames seen in a poll fold with each other, never with omaseed's own.
- **R7 a.** Only Transmission's torrent rename adds **· its folder on disk too** (it renames
  the root on disk, K28); qBittorrent's and Deluge's read `was OLD`. Also for a rename seen in a
  poll on Transmission. File and folder lines read the same on every engine.
- **R8 a.** Names given in the add sheet (the torrent's, M18's files) are no line.
- **R9 a.** omaseed's own record (`core/RenameHistory`), per server, saved beside the move
  history (C18): the last 10 rename lines per torrent, for as long as the torrent is in the
  library, dropped when it leaves the server.
- **R10 a.** Other quiet edits (category or label, tags, a location set elsewhere, limits,
  priorities) get a board of their own (#248). The record is built to take them; none is drawn.

## C39 — A retry that fails again stays quiet (ruled 2026-11-08)

#255. **Amends docs/28 N1** (one notice per entry into error). After omaseed starts a torrent
(`p`, retry, the actions menu, the selection bar, the bar widget, the tray: any start sent by
omaseed), a return to error sends **no notice** when both hold:

- the torrent has not reached a working state since that start (downloading, seeding, or
  stalled either way; starting, checking and queued don't count), and
- the error is the same one it had before the start (same headline and detail).

The row, the error block and the story still show it; only the desktop notice is skipped. A
different error, or an error after the torrent has worked again, is news and notifies as N1
says. A start from outside omaseed changes nothing. The memory of the start is per torrent and
in memory only: a restart forgets it. Why: the person who pressed `p` is looking at the torrent,
and the notice would only repeat what the row already says.

## C40 — A library moves between engines (board 57, ruled 2026-11-11)

Board [57](57-a-library-moves-between-engines.html), #88, X1–X10 all as recommended. This is
C14 E10, and it ends C25 K33 a for torrents (settings stay qBittorrent's only).

- **X1, X2, X10.** The file is the bridge: Transmission's and Deluge's settings groups get a last
  section, **Backup**, with "Export NAME's torrents" and "Import torrents into NAME" only. Its
  scope line ends "To move them to another server, export here and import there.", on all three
  engines. C9's file, journal, save-path rows and result are unchanged; the manifest names the
  engine that wrote the file (a file without it is qBittorrent's).
- **X3.** Transmission and Deluge keep their .torrent files on the daemon's disk (`torrents/` in
  Transmission's config folder, `state/` in Deluge's), not in the API. The export reads them
  where the daemon says they are; when this machine can't, the row offers "their folder…" (that
  folder as this machine sees it, remembered per server), and with none each torrent goes in as
  its magnet link with its whole record, the row saying the cost. A record's trackers always
  come from the API.
- **X4.** The category is the first label, both ways: qBittorrent → Transmission, labels are the
  category then the tags; Transmission → qBittorrent, the first label is the category and the
  rest are tags. Deluge keeps one label (the category, or the first label) in its spelling
  (`a-z 0-9 _ -`, anything else a `-`); its label becomes a category or the one label. The
  sheet lists the names as they will be; they are not editable.
- **X5.** What the target can't keep is said before the import in a "can't be kept" block, one
  counted line per thing, and again in the result; it never blocks. No counterpart: a
  seeding-time limit (neither), an idle limit and all but one label (Deluge), the limit's action
  (Transmission only stops; Deluge stops or removes), automatic management and a per-torrent
  incomplete folder (both).
- **X6.** C9's promise on every engine: added stopped, renames and priorities before any check,
  always checked (Transmission's own check on add counts, one more is asked after a rename;
  Deluge is asked every time, and its `seed_mode` is never used), complete ones start if they
  were started. C9's rule for a rename whose old and new names both exist holds on all three.
  On Deluge, priorities go in the add (changing them after the check can leave a torrent that
  can't be removed) and torrents are added one per call.
- **X7.** Torrents that come as links are added stopped and counted apart; when their details
  arrive, the journal sets their renames and priorities and asks for their check, now or at the
  next start.
- **X8.** An import never changes the source. When the file came from another server omaseed
  knows, the result's last line says they are still on it and that unfinished ones stay stopped
  here until they are stopped or removed there.
- **X9.** Order, each step a release: Transmission exports and a qBittorrent reads a file from
  another engine; then Transmission imports; then Deluge exports and imports.

The measurements behind it (Transmission 4.1.3, Deluge 2.2.0) are board 57 §2; their repros are
`scripts/dev/research/88-engines-backup/`.

*Amended by C62 (XC1–XC4, 2026-12-03): X5 gains three can't-be-kept kinds into Transmission and
orders the block by weight; an import into Transmission may write the zero-filled padding files a
hybrid names.*

*Amended by C64 (2026-12-07): an import into Transmission may turn the daemon's "Add .part to
unfinished files" off for its length (X6's checks then name nothing .part), and puts it back.*

*Amended by C65 (2026-12-07): X6's "Transmission's own check on add counts" no longer holds:
every torrent an import adds to Transmission with its .torrent is asked a check of its own.*

## C41 — Plurals through Qt Linguist (ruled 2026-11-12)

#197. A `qsTr("%n servers", "", n)` read "1 servers": `%n` only picks a form when a translation
gives one, and omaseed shipped none. **Ruled: the Qt way**, not a per-string helper.

- **The catalogue.** `translations/omaseed_en.ts` is Qt's plurals-only file for the source
  language: every `%n` string of the app's C++ and QML targets, with its English singular and
  plural, and nothing else (every other string falls back to its source text). lupdate writes
  it only on demand (`cmake --build build --target update_translations`, `-no-obsolete
  -locations relative`, then `lconvert -pluralonly`); the build never does. A new `%n` string's
  forms are filled by hand or in Qt Linguist.
- **In the binary.** lrelease compiles it at build time into `:/i18n/omaseed_en.qm`; nothing is
  installed. `main()` installs it on the application before any string is made, for every
  locale; the QML test runner installs it too, so tests read what people read.
- **The base for translations.** A language later is another `.ts` beside it, loaded for the
  system locale first, with English kept installed after it for the forms it lacks.
- **Checked.** `tst_translations` fails when a `%n` string has no two forms, when the `.qm`
  doesn't give them under lupdate's context, or when the file and the sources disagree on the
  set of `%n` strings.
- Guards such as `n > 1 ? qsTr("remove %n trackers", "", n) : qsTr("remove")` stay: each one's
  other branch says something else (no count, a name). The older `n === 1 ? qsTr("1 torrent") :
  qsTr("%1 torrents").arg(n)` pairs were left at first and became `%n` strings in #263; the
  C++ `counted(n, one, many)` helpers (MoveWords, ScopeSentence, RowWords, TorrentStory) still
  pick by hand. New code writes `%n`.

## C42 — The everything palette (board 63, ruled 2026-11-13)

Board [63](63-the-everything-palette.html) (#264), all twelve decisions as recommended, Z4 as
its option c (added in review). The command, jump and server palettes become one palette over
four kinds of row: a command, a setting, a server, a torrent. Amends C1 D8; spec v2 Fig. 12
and board 33's server palette are drawn as before, now with a filter chip.

- **Z1** When several kinds match, each kind is a section: a heading with its count. A kind
  with no match has no section.
- **Z2** The sections' order is fixed: commands, settings, servers, torrents.
- **Z3** A section shows up to four rows, then an "N more" row that narrows the palette to
  that kind. When only one kind matches there is no heading and no cap.
- **Z4** The filter is a chip in the query row. `/` typed first lists the kinds, more letters
  narrow them, and `enter` or `space` sets the chip and clears the typed text (`/t deb` ends
  as "torrents" with `deb` typed). It replaces a chip that is on; with one on, `/all` clears
  it. `backspace` in an empty query removes the chip and `shift+tab` steps through the kinds.
  A query that starts with `/` is always read as a kind.
- **Z5** Every key keeps its habit: `:` and `ctrl+shift+p` open every kind, `ctrl+k` opens on
  torrents, `ctrl+s` on servers. `,` still opens the settings modal.
- **Z6** With nothing typed and no filter the list is C1's: the commands for what is selected,
  recent first (C1 D7).
- **Z7** A setting's control lives in its row: a switch flips on `enter` and the palette stays
  open, a choice opens its options in the palette, and a value the pane confirms (or a number,
  a path) opens Settings on that row. Rows are omaseed's own settings and those of the server
  on show, as its engine offers them (C14 E4); Backup's actions are commands.
- **Z8** `tab` is the row's second action: a torrent's actions menu, a server's menu, a setting
  shown in Settings. Nothing on a command.
- **Z9** Category, tags, sort and columns stay pickers of their own.
- **Z10** The first build has the four kinds. The rail's places and the move history may come
  later as kinds, each once it is asked for.
- **Z11** Nothing found: a dim line and, on a server with search, the "search the plugins for"
  row (C26 SR14). C1 D8's row to the jump palette goes: torrents are in the list.
- **Z12** Menus are not drawn from the same table for now: only if duplicated rows keep
  causing bugs.

Torrents are those of the server on show, as `App.jumpMatches()` gives them. Built in two
steps: the merge of the three palettes (#265), then settings as rows (#266).

*The build calls in #267 (v0.11, v0.12) were ruled as built 2026-12-04, but for the torrents footer: its right side is shortened so the esc hint fits.*

## C43 — The story's quiet edits (board 58, ruled 2026-11-13)

Board [58](58-the-storys-quiet-edits.html), #248, Y1–Y10 all as recommended. Filing edits and
places the server changes become lines of the details pane's what happened story, as C38 made
renames. **Amends** C38 R9 (`core/RenameHistory` becomes `core/StoryRecord`) and C24 H6
(Added's category, Y5). C18 D7's words and the outcome strip are unchanged.

- **Y1 a.** Story lines: a category (qBittorrent) or a label (Deluge); tags (qBittorrent) or
  labels (Transmission); a location set outside omaseed; a move the server makes by itself.
  Not lines (they stay in facts, files and trackers): speed and share limits, queue position,
  file priorities, options (sequential, first and last, super seeding, automatic management),
  trackers and web seeds.
- **Y2 a.** The outcome strip's words, capitalised: **Put in NEW** · `was in OLD` or `had no
  category`; **Taken out of its category** · `was in OLD`. Deluge: **Labelled NEW** · `was OLD`
  or `had no label`; **Taken out of its label** · `was OLD`. An edit to a selection gives each
  torrent its own line, with no count.
- **Y3 a.** One line per edit: **Tagged A, B**, **Untagged C**, both at once **Tags changed** ·
  `tagged … · untagged …` (Transmission: **Labelled**, **Unlabelled**, **Labels changed**).
  Names in the tag list's order, the first three, then `and N more`.
- **Y4 a.** The accent, as renames and moves (C38 R2). In code a new kind, `edit`, painted as
  `move`; a move seen in a poll is a `move`.
- **Y5 a.** Added's dim line names the category (or label) it came with: the oldest category
  line's `was`. With no such line, the category now, as today. Tags stay out of Added; a
  category or tag given in the add sheet is no line (C38 R8).
- **Y6 a.** A new `save_path` no omaseed move made: **Moved to PATH** · `moved outside omaseed`
  (C18 D7), at the poll that saw it; **Will land in PATH** while the torrent still waits in its
  incomplete folder. The last-move block then reads "moved since outside omaseed: nothing to
  move back". Not a move: omaseed's own move seen in a poll (a running job, or a record landed
  in the last minute), a finish out of the incomplete folder, a magnet's first path.
- **Y7 a.** A move the server makes by itself is the same line with its cause when omaseed can
  tell it: `by its category NAME · automatic management` (qBittorrent), `by its label NAME`
  (Deluge, as Will land in; Deluge moves it when it finishes). Transmission moves nothing by
  itself. A category line and the move it causes in the same poll read the move above it.
- **Y8 a.** Filing edits made outside omaseed get the same lines, the dim line ending in
  `changed outside omaseed`. A category, label or tag that leaves the server's list in the
  same poll reads `the category was removed` (`the label…`, `the tag…`) on every torrent that
  had it. omaseed's own edit seen in the next poll (pending, or answered in the last minute) is
  no second line. Edits while omaseed wasn't running, the first sync after start and a
  torrent's first appearance are no line.
- **Y9 a.** C38 R6's fold, per kind: category (or label) edits of one torrent within 10 minutes
  with no line between are one line, the last one's time, the first one's `was`; a run back to
  the start leaves none. Tag edits fold to their net change. Seen edits fold with each other,
  never with omaseed's. Places never fold.
- **Y10 a.** One record grows: `core/RenameHistory` becomes `core/StoryRecord`, its kinds gain
  `category`, `tags` and `place` (`by` gains `server`, with a `cause`; `removed` for Y8;
  `landed` false for Will land in). Saved where it is now, beside the move history per server;
  C38's records read as before. Kept while the torrent is in the library; the last 10 per
  torrent per kind (names, filing, places).

Still to check in the build (the board's open points): the folder Deluge's Label plugin moves a
torrent to (Y7, on the Deluge playground), and when qBittorrent changes `save_path` during a move.

**Built for v0.13.0 (#248).** The record is `core/StoryRecord` (`StoryEntry`; C38 R9's
`core/RenameHistory` under its new name), still a flat array at `moves.<server id>.renames` in
`state.json`: every entry `id, at, hash, what, by`; names keep C38's fields; `category` has
`was, now`; `tags` has `tagged, untagged`; `place` has `was, now`, with `landed: false` only for
Will land in and `cause, causeName` when `by` is `server`; `removed: true` only when set. An
older omaseed skips the new kinds. A new entry folds only into the torrent's newest entry, of
the same kind and `by`, within 600 s, neither removed nor a place nor the server's. What a poll
sees comes from `SyncEngine::torrentsEdited`, diffed before the merge for torrents already held
after the first full update: no edit in a torrent's first 60 s (Deluge sets the add's label just
after the add), none in the two polls after Deluge's Label plugin flips (`SyncDelta.filingReset`:
the flip rewrites every label), and a finish out of Deluge's waiting folder is no place. App
sorts each edit: omaseed's own category or tags seen within a minute of their answer are taken
as echoes; a place is omaseed's while its move job runs or for 60 s after it ended (so an
outside move of the same torrent in that minute reads as the move's); on qBittorrent a place
under automatic management is the server's by its category (a WebUI set location turns it off
at once); on Deluge a place to the torrent's label's folder is the server's by its label, and a
place of an unfinished torrent whose label just went is no line (nothing moved on disk); on
Transmission a label leaving the list is no "removed" (it leaves whenever its last torrent
drops it), and nothing is the server's. The last-move block reads Y6's sentence when a place
entry is newer than the last move's landing (`App::placeMovedSinceLastMove`). The two open
points, measured in `scripts/dev/research/248-story-edits/`: Deluge's label copies its exact
folder into the torrent's `move_completed_path` at once, finished or not, and only a finishing
download moves (no reading shows a finished torrent still in the old folder); qBittorrent keeps
the old `save_path` through a WebUI set location and changes it when the move lands, while
automatic management's move changes it at the start.

## C44 — A quiet drive for a move: measure first (board 61, ruled 2026-11-13)

Board [61](61-a-quiet-drive-for-a-move.html), #175, P1–P12 all as recommended. A move off a
hard disk may stop that drive's running torrents and start exactly those again. **Nothing is
built until P1's runs say so**: the first piece is the measurement (stage A's stop-and-start
plumbing in a box, stage B's timed runs on a real hard disk Diogo mounts; a loop image on NVMe
can't stand in), in `scripts/dev/research/175-stop-during-move/`.

- **P1 a.** Build only if stage B's stopped runs are at least 10 % shorter at the light load and
  by more than the spread between runs of the same kind. Under 5 % at both loads closes #175
  with the numbers in the research folder; in between, the numbers come back to Diogo.
- **P2 a.** Offered for a move across drives (never a rename on one device, C15 M5), off a drive
  omaseed sees and reads as a hard disk (`queue/rotational`, followed through partitions,
  dm-crypt, LVM and md; any hard disk below makes the whole one), with other running torrents
  on it, long enough to take at least 10 minutes at stage B's rate (a size floor). Folder and
  selection moves alike (C16 L1). Never on a server whose disks omaseed can't see (C16 L13).
- **P3 a.** Offered in the Move sheet, off by default, remembered per server (`state.json`, as
  C16 L4's recent destinations).
- **P4 a.** It stops every torrent running (queued included) when the move starts with data on
  the source drive (save path, or incomplete folder while downloading, through the path map),
  the move's own included: each of those starts again as it lands, the rest when the job ends.
  Stopped, errored, missing-files and checking torrents are left as they are and counted. The
  set is fixed at the start.
- **P5 a.** A block in the sheet with one tick: **stop the N torrents on MOUNT while it moves**;
  `MOUNT is a hard disk · B % busy now · uploading R from these torrents` (busy from
  `/proc/diskstats` over 5 s); the split (in this move / start when it ends) and the cost; what
  stays as it is. The gain line appears only once P1's runs give a number that clears the bar.
  The verb is **stop**, never pause.
- **P6 a.** The band's second line ends **N stopped for the move**, counting down. Rows keep
  `stopped`; tooltip and facts say why and when it starts again. The move's record lists the
  set with **show them** and **start them now**; the palette has **start what the move
  stopped**. No new status word.
- **P7 a.** Whatever the person does wins: a torrent started anywhere is let go and not stopped
  again; one stopped by hand is let go and stays stopped; deleted, it leaves the set; moved off
  the drive, it still starts at the end.
- **P8 a.** The set is held only while the job sends. Every pause (by hand, pause and quit,
  stuck M14, no space, the first failure, a refusal) and every end starts it; resume stops again
  those still held. The paused band and J5's quit line say so. Keep running in the tray changes
  nothing.
- **P9 a.** The set goes into the job file before the stop is sent, each torrent with how it ran
  (forced, queued). After a crash the job resumes (M13) still holding it. A torrent leaves the
  set only once a poll shows it running. A job that can't go on starts the set before it is
  dropped; removing a server that holds a set asks first. The README says what the file is.
- **P10 a.** The summary's line ends **N started again**, or with the rest (`· you'd started
  yourself · removed · didn't start`, the reason in details). Each starts as it ran. A failed
  torrent of the move is not started; C20's recheck starts it if complete. A move back gets
  the tick again.
- **P11 a.** All three engines on the same rules, through `EngineClient`. On Transmission the
  stop goes before the first `set_location`, and the offer shows only if stage B shows its
  torrents uploading during a copy.
- **P12 a.** The source drive only; stage B's optional pair decides whether an amendment adds
  the destination's torrents.

## C45 — An agent's way in (board 62, ruled 2026-11-13)

Board [62](62-an-agents-way-in.html), #163, V1–V20 all as recommended. The running omaseed
answers an agent's questions about the library as words after `omaseed`, and later takes a few
gated actions. The words join C37 U10's family (`check`, `skin`): one dispatcher, one help
page, one guide, so board 55's build (#221–#227) **changes shape**: #223 and #224 plug into the
shared dispatcher and #224's JSON takes the envelope (V4); #225's `--skill` and file writer
print this board's library part too (V19); #227's trial gains a library question. A gate in
omaseed binds only omaseed's own way in: anything running as the user can already call the bar
widget's D-Bus methods.

- **V1 a.** The reads are `omaseed status`, `errors`, `log`, `moves`, straight after `omaseed`
  (C37 U10).
- **V2 a.** One word table before Qt's parser (a piece of its own, which #223 builds on); a file
  named like a word opens as `./word`. One help page lists the words above the options;
  `omaseed help <word>` and `<word> --help`; its last line points at `--skill`.
- **V3 a.** A new D-Bus interface, `io.github.diogochaves.omaseed.Agent`, on the same name and
  object; JSON strings in and out. The bar widget's `Status` is untouched.
- **V4 a.** One `v: 1` for the whole family (`check` and `skin list` too), a shared envelope,
  additive within a `v`, ISO UTC times, ids beside the window's words, JSON on stdout even for a
  failure.
- **V5 a.** omaseed not running: say so, exit 3; never start it, never read its files. An
  instance too old for the word says so, exit 3.
- **V6 a.** The server on show unless `--server`. `status` lists all (the others as last seen);
  `errors` and `log` only the current one (another exits 4); `moves` any server's. No word
  switches servers.
- **V7 a.** Reads are open while omaseed runs, with no setting. Names, folders and log lines go
  out; a credential never. The guide says answers go to the model's provider.
- **V8 a.** `status`: the window's head (server and engine, reachable in C12's words, speeds,
  the alt pick, the five questions, moves running, a pause held, the other servers as last seen).
- **V9 a.** `errors`: the rail's needs-you, in `RowWords`' words, with its fix and `fix.do`, up
  to 3 log lines on qBittorrent, the server's own problem first; one log read before answering;
  dismissed ones counted.
- **V10 a.** `log`: qBittorrent only, warnings and worse, the last 50; `--level`, `--lines`,
  `--since`, `--torrent`; the next id. No log on the other engines (exit 4).
- **V11 a.** `moves`: the running move in the band's words, the last 5 landed (`--landed N`)
  with what a move back would do.
- **V12 a.** Without `--json`: short lines in the window's words; ANSI colour only on a terminal,
  honouring `NO_COLOR`; failures to stderr.
- **V13 a.** Exit codes for the family: 0 answered · 1 a skin doesn't read (C37) · 2 usage · 3
  not running, unreachable or too old · 4 that server can't answer · 5 not done (not allowed,
  refused, no answer) · 6 the server refused.
- **V14 a.** Actions are fixes only: retry, start-here, recheck, reannounce, pause, resume,
  dismiss; and moves (`move --to`, `move-back`), which always ask. Never delete, rename,
  categories, tags, adds, settings, servers or quit.
- **V15 a.** `omaseed do <action> <hash…> [--to FOLDER]`: a hash or a unique prefix of 8 or
  more, never a name; `do --list`. It waits for the outcome; a move answers at its start.
- **V16 a.** **Settings › General › Agents**: read only (the default) · ask me · let them fix
  (moves still ask). Held in the app, with a last line saying what an agent last did.
- **V17 a.** An ask is a small window where you are (C35's rules), titled `omaseed · agent`:
  what, where, who started it (the caller's parent from `/proc`). No key allows; esc, close or
  2 minutes refuse.
- **V18 a.** Agent actions read **· by an agent** in the outcome strip, the story's move line
  and the journal, and on the Agents row's last line.
- **V19 a.** C37 U4's guide in two parts, your library and skins; `AGENTS.md` and `--skill`
  print both, and the help's last line sends agents to it.
- **V20 a.** Reads first, released alone (a minor release, C33); the gate and `do` after, as
  patch releases. The shared words come first, whichever board builds first.

**Built for v0.14.0 (#163, the reads).** V1–V13 and V19's library part; the gate, `do` and the
ask follow as v0.14.x. What the code rests on, and what the board left to the build:

- **Reserved words (V2).** Only the first argument is a word, and only `help`, `status`,
  `errors`, `log`, `moves`; `./status`, a path, a magnet or `--hidden status` reach Qt's parser
  as before. `do`, `check` and `skin` are reserved: usage (exit 2), "isn't in this omaseed yet",
  until #223, #224 and the actions patch give each a handler in `AgentWords`.
- **Who made a failure (V4).** One made by the app (not-current, unknown-server, no-log,
  unreachable, unknown-torrent, ambiguous, first-sync) carries `omaseed`, its version; one made
  by the CLI (usage, not-running, too-old, no-bus, no-reply) has no `omaseed` key: no omaseed
  answered it. `no-reply` (exit 3) is the 30 s timeout. Piped, a failure on stderr is one line.
- **Reaching the app (V5).** `DBUS_SESSION_BUS_ADDRESS`, else `$XDG_RUNTIME_DIR/bus` when that
  socket exists, else `no-bus`; a private name `omaseed-word-<pid>`. An unknown interface,
  method or object is `too-old`, whose sentence names the running version from the status
  file's `app.version` alone (the widget's published contract, `plugin/STATUS.md`); nothing
  else of omaseed's files is read.
- **status (V8).** `server.connection` ("connected", "firewalled", "disconnected") is added
  within v1. `moves.running` counts only an active job (MoveController keeps an idle one between
  moves), and `queued` only while one runs. Speeds read as the window's (`4.21 MB/s`).
- **log (V10).** One read of the whole log, problems-only for `--level warning|critical` (the
  default): then `fromStart` is `null`, as whether qBittorrent still has its first line is
  unknown, and the text says only when the oldest kept line is from. `fromStart` is true or
  false for `--level info|normal`. `--since` returns lines from that id on; `next` is the newest
  id + 1 (or `since` on an empty log); `restarted` is true when `since` is past the newest + 1,
  and the lines then come from the first. Checks run in order: usage, `--server`, no-log,
  first-sync or unreachable, `--torrent`, the read. A `--torrent` prefix under 8 characters, or
  matching 2 or more, is ambiguous; none matching is unknown-torrent.
- **moves (V11).** A running move's id is `j-` and its start's unix seconds in base 36 (a
  journal has no id); it carries the band's `headline` and `line`. A landed move's `back` gives
  `goBack`, `movedAgain`, `movedOutside`, `gone` and `movedAgainBy` (the later moves' ids and
  finish times); `kept` is how many records the history holds. Another server's moves come from
  what omaseed keeps for it, `back: null`, its running move without band words, nothing saved.
- **Privacy (V7).** Every free text (sentences, headlines, problem lines, log messages, band
  lines) goes through `AnnounceMask::maskText`; addresses are host:port; nothing reads a
  username, a URL's credentials, the secret store or cookies.
- **The guide (V19).** The library part (the board's mock without Acting), then each exit code,
  the failure object, what each word's answer holds (`fromStart`'s three values, `restarted`,
  which words reach another server) and "this omaseed runs no fix for you: tell the person
  fix.words". `AGENTS.md` is written on a primary start only (not a demo, not a launch that
  hands over), when it differs; one without omaseed's first line is left alone and logged.
  `CLAUDE.md` (`@AGENTS.md`) is written only when missing.

## C46 — No station display (board 60, ruled 2026-11-13)

Board [60](60-the-station-or-not.html), #199, G1 a: **out**. Board 46's station (a numbered plate
per category, its torrents as cards, a specials column) is not built, neither as Console's
overview (a skin paints and never picks a layout, C31) nor as a fourth display for every skin.
Console keeps painting rows, table and space. What the station showed is already in the window:
the specials are the rows display's questions (C24 H3), a category's torrents are the rail's
filter, and its bands by category are board 46's shelves, which C32 D12 dropped. G2–G8 (a
cards display) are not ruled; a later board may pick them up if the question comes back.

## C47 — The add window: the files, and the room (board 64, ruled 2026-11-19)

Board [64](64-the-files-and-the-room.html), #172, I1–I15 all as recommended. The add window
opens in two columns and its file list becomes the details tab's; the free line follows a
torrent through the server's temp folder. **Amends** C24 H7 (the sheet's body splits; head and
foot unchanged) and board 25's free line (D7, D8: two stages). D10 (board 44) holds: omaseed
never suggests a temp folder, it shows one the server has.

Board 59 is **not** ruled by this. I5's chips take only 59 A1's kind table (video, audio,
subtitles, images, books, archives, disc images, extras, other) with programs left among the
extras as `TorrentExtras` counts them today; 59's program check, guessed category and magnet
checklist wait for 59's own ruling, and until then the magnet's right side holds today's fetch
line (C5).

- **I1 a.** Two columns for every add when the screen holds them: the form on the left (today's
  rows and order, about 440 px at base 14), the torrent on the right (its files at full height,
  then About, I15); the window about 1120 px. A single file gets a one-row Files list (its own
  name, kind and size, and a rename; no tick, no toolbar). A magnet on its way fills the right
  side with its wait.
- **I2 a.** Where the monitor's work area can't hold two columns, one column: the file pane
  under the form, with its toolbar.
- **I3 a.** One file pane and one model for the add sheet and details › Files: the add sheet's
  tick, priority, rename and skip-at-least join `TorrentFilesModel`'s sort, filter, fold and
  hide skipped.
- **I4 a.** The toolbar: filter (`/`), sort ▾ (name, size, kind; folders first, on by default in
  the tree), tree · flat, fold all / unfold all, hide skipped. Column headers sort as in details.
- **I5 a.** The kinds line is chips: a kind's word shows only that kind (again: all), its box
  ticks or skips every file of that kind. A box never moves on its own (C28).
- **I6 a.** Tree · flat: flat lists every file once, its folder dim after the name, sorted
  across the torrent. The view is kept per window (add, details).
- **I7 a.** The pane's head: chips left, count right; while filtered `showing N of M` with
  `× show all`. C28's extras line under the list.
- **I8 a.** With a temp folder, two lines under Save to, each its own meter and colour:
  `downloads first to FOLDER · needs X · Y free on DRIVE` and `then moves to PATH · needs X ·
  Z free on DRIVE`. On one drive the second is dim: `then moved to PATH on the same drive: a
  rename, no second room`. With none, today's line.
- **I9 a.** The first line's switch, on by default from the server's setting; off, this torrent
  downloads straight to Save to (qBittorrent `useDownloadPath`/`downloadPath`, Deluge
  `download_location`/`move_completed`). A red temp drive offers it as a link. Transmission's
  folder is session-wide: its line has no switch and says so. The server's setting never
  changes.
- **I10 a.** Room promised to downloads in progress on the same drive (downloading and queued,
  their `amount_left`): said (`N of it still coming for K downloads`) and taken from free for
  the colour. Nothing when the server pre-allocates, or where omaseed can't tell the drive.
- **I11 a.** The save path's drive too small for the move: the second line red, with #117's
  fact in one dim line. The add still works (board 25 D7).
- **I12 a.** A qBittorrent category with its own incomplete folder moves the first line to it
  when picked, as Save to follows a pick; a typed path keeps today's rule.
- **I13 b.** Set location keeps one stage; a later issue.
- **I14 a.** **Appearance › Add window: two columns · one column**, two by default; I2's
  fallback still applies. No control in the window.
- **I15 a.** **About this torrent**, read-only, under the files: trackers (count, hosts),
  private (no DHT, no peer exchange), created (date, program), comment, pieces (count × size),
  hash (v1, v2 or hybrid). A magnet: its link's trackers and hash until the list arrives.

Still to check in the build (the board's step 1, on the playground): `torrents/add`'s
`useDownloadPath`/`downloadPath`, a category's `download_path` in `torrents/categories`, which
path `free_space_on_disk` reports with a temp folder on, and Deluge's per-torrent
`download_location` with `move_completed`.

**Checked (#271, 2026-11-19):** on qBittorrent 5.3.0 (API 2.16.2), Deluge 2.2.0 and
Transmission 4.1.3, `scripts/dev/research/271-temp-folder/`. qBittorrent's `torrents/add` takes
the switch per torrent: `useDownloadPath=false` gives `download_path` `""` (straight to Save to)
with the session's temp folder on, `useDownloadPath=true&downloadPath=X` gives X even with it off,
`downloadPath=X` alone also gives X, and no field gives the session's `temp_path` (I9 holds).
`torrents/categories` says a category's `download_path` three ways: a path (its own), `false`
(none) or `null` (the session's rule, which an add makes `temp_path/<category>`). A category's
folders reach a torrent only with `autoTMM=true`; a manual add (`autoTMM=false`) keeps
`temp_path` and its own save path whatever the category says, so I12's first line follows a
pick only when Save to does, and an add that sends its paths sends `downloadPath` too.
`server_state.free_space_on_disk` is always the session's default save path's filesystem, never
the temp folder's (checked both ways round across two filesystems): the first line's `Y free`
can't come from it, only from omaseed's own look at the drive where it sees it (I8, I10).
Deluge's `core.add_torrent_file` honours `download_location`, `move_completed` and
`move_completed_path` per torrent, `move_completed: false` against the session's on; there the
download goes to `download_location` and ends in `move_completed_path`, so I9's off is
`download_location` = Save to with `move_completed` false; `core.get_config_values` returns all
three. Transmission's `session_get` has `incomplete_dir` and `incomplete_dir_enabled`;
`torrent_add` ignores an `incomplete_dir` without an error and `torrent_get` has no such field
(I9: session-wide). qBittorrent's pre-allocation is `preallocate_all` in `app/preferences`
(Deluge's `pre_allocate_storage`) (I10).

**Built (#172).** Steps #272–#276; what the code rests on, and what the board left to the
build:

- **One model, two owners (I3).** `AddFilesModel` stays the proxy that owns what an add
  decides (ticks, priorities, renames, skip-at-least, extras) and exposes its
  `TorrentFilesModel` as `tree`; details keeps its server-backed `TorrentFilesModel`. Sort,
  filter, fold, hide skipped, flat, kinds, the kind filter and folders first live in
  `TorrentFilesModel` alone, so both panes get them. A kind's box goes to the owner: the add's
  `toggleKindWanted` (skip all, or give back the priorities from before the skip), details'
  `App.toggleFilesWanted(hash, kindFileIndexes(kind))` by C19 T1's rule; `kindFileIndexes`
  ignores the filter (the box acts on the whole kind), while the head's tick follows a kind
  filter as it follows a typed one. The view is kept per window (`FilesViewState`,
  `files.views` in `state.json`).
- **Kinds (I5).** `core/FileKinds` holds 59 A1's table and nothing else of board 59, which is
  not ruled. Whatever `TorrentExtras` counts is an extra, programs included; programs have no
  kind of their own, so one deeper in the torrent is other. A split archive set (`.rNN`,
  `.partN.rar`, `.NNN` with one stem) counts as one archive. Details' root folder is stripped
  before classifying, so an advert is top level in both panes. The words are English in core;
  the chips' `%n` words are QML's.
- **Folders first (I4)** applies to every named key in the tree, details' size and progress
  sorts included (they mixed before); torrent order stays as it comes. Off, folders and files
  mix for every key, name included. Flat lists every matching file once, sorted across the
  torrent, and keeps the tree's folds for the way back.
- **Two columns (I1, I2, I14)** when the setting says two, the room is at least 1200 logical
  px and the sheet holds one torrent (not a batch; one there or on its way). The add window's
  room is its screen's available width; the main window's sheet takes its own width, so a
  wide main window has two columns too. The empty sheet and a batch are lists of torrents and
  keep one column. The window is 1120 px wide, the form column 440, the files section moved
  between the columns by a `parent:` binding. The tree takes its rows up to the room and no
  more, so a short torrent's right column ends early. In two columns the right side shows
  before a magnet's wait starts: About already has the link's hash.
- **The room (I8–I12).** Deluge's temp folder is its `download_location` while `move_completed`
  is on, and its Save to then ends in `move_completed_path` (the room's `savePath`). The add
  carries `useTemp: false` only while the switch is shown off on qBittorrent or Deluge; on
  sends nothing new. `App::applyTempFolder`, at the end of `addOptionsFrom`, turns it into
  `useDownloadPath=false` on qBittorrent (under automatic management also `autoTMM=false` and
  the folder automatic management would pick as `savepath`: qBittorrent 5.3 ignores
  `useDownloadPath` for an `autoTMM=true` add and takes the temp folder anyway, found by the
  stuck walk's temp stage, 2026-11-20) and, on Deluge, `download_location` = Save to with
  `move_completed` false (off) or `download_location` = the temp folder, `move_completed` true,
  `move_completed_path` = Save to (on; #277, batches too). The first line's free space comes
  only from omaseed's own look at the drive (`FreeSpaceProbe::answerLocal`), never the
  server's figure; promised room is summed per drive and left out when the server
  pre-allocates. `freeSpaceRevision` also moves on promised room (in 64 MiB steps) and on a
  category's change, so the lines follow both. The switch resets for each new torrent (a
  magnet's list arriving is the same one).

The builders' calls, for Diogo to see in the Gate's look:

- **About gives way in one column.** Under the form (the setting's one column or I2's
  fallback), About shows only while the tree keeps five rows; in two columns it always shows.
- **The docked details' toolbar fits by priority.** At details' docked width the row needs
  more than it has, so fold all goes first, then hide skipped: the docked pane keeps filter,
  sort and tree · flat. Their keys and the files menu keep both. The sort button reads `sort`
  in torrent order, `sort: size` and so on otherwise.
- **The chips sit on the Files line** (Files · chips · count), not a row of their own: a row
  more cost the tree its room in a short window. The kind column says "extra" where the old
  dim word on the row did.
- **The meter is drawn by hand**, as today's free line's (Kit `Meter` takes one value): the
  drive's used part at 22 %, promised room in yellow at 18 %, this torrent's need solid in the
  accent or the line's colour. A stage's words wrap, two lines at most in the 440 px column,
  rather than elide.

*Amended by C57 (2026-12-03): board 59 is superseded by board 68 and never ruled; programs are a
kind of their own (AX3), and the magnet's wait gains three groups (AX10).*

## C48 — The guide as a skill (board 65, ruled 2026-11-20)

Board [65](65-the-guide-as-a-skill.html), #286, AS1–AS11 all as recommended. omaseed ships one
agent skill, `omaseed`: a short `SKILL.md` (the never list, errors first, the skin loop, a map
from a wish to its tokens, "grep skin.schema.json, never read it whole") and `ref/` pages
(library, skins, files), its `allowed-tools` the six read-only words, `do` never among them.
One source, `data/agents/skill/`: `AGENTS.md` is generated from it. `omaseed skill [PAGE] |
link | unlink | status` prints a page or links the skill where Omarchy's own skills are linked;
the person links it (the word, or a line on the Agents row), never omaseed at start; `unlink`
removes only links to omaseed's skill folder; `--skill` prints the map. **Amends** C37 U4 (the
guide's home and its printing) and C45 V19 (what `--skill` prints). Found by the agent trial
of #227 (`.local` report, not public): the schema, not the guide, was the cost.

**Built for v0.16.0 (#286).** AS1–AS11 as ruled. What the code rests on, and what the board left
open:
- **AGENTS.md is the printed map** (`AgentGuide::printedMap()`: each `ref: X.md` as `omaseed skill
  X`, SKILL.md's sentence about `ref/` swapped for board §4's), under omaseed's header, rewritten
  only when different (C37 U4 as amended): every older AGENTS.md is rewritten once. The line "Coding
  agents load this by themselves once it is linked: omaseed skill link." is **printed only**, by
  `omaseed skill` and `--skill` while no folder is linked, never written into AGENTS.md (it would
  rewrite it on every link and unlink). The pages are the `*.md` in the skill's `ref/`, so a new
  page (C49's layouts) is a file and nothing else.
- **`skill` takes one positional**: none (the map), a page, or `link`, `unlink`, `status`; anything
  else is usage (exit 2). Every form is local: no display, bus or server. **`--json` on a print**
  (assumed, since the help page says every word takes it): `{v, command, at, page, text}`, `page`
  `"map"` or the page's name; no `omaseed` key (no running omaseed answered, C45 V4).
- **The links** (`SkillLinker`): Omarchy's folder list (`~/.agents/skills`, `~/.claude/skills`
  always, made when missing; Codex, pi, Gemini, Hermes and each Hermes profile only when installed).
  **Ours** is judged by the link's text: it ends in `/omaseed/agents/skill` or a build's
  `/data/agents/skill`, or names the skill folder omaseed is using (`$OMASEED_SKILL_DIR` wherever it
  is), so a dead link after a removal is still ours (`dead` in status; `unlink` takes it, a
  reinstall revives it, AS10) and `link` moves a build's link to the installed one and back. A
  folder, a file or another link named `omaseed` is the person's, left and said (`yours`, and "your
  own copy" when it holds a SKILL.md named omaseed). `link` exits 5 `not-written` when no skill is
  found or no folder could take it, and writes the guide files (AS6) only once something is linked.
- **The row of its own** (assumed; C45 V16's gate is unbuilt): Settings › General › **Agents**
  (`general.agents`, an action row), the board's first sentence and the Skill line under it, with
  **link the skill** or ⋯ › unlink. #163's gate chips join this same row later.
- **The package only speaks** (`packaging/arch/omaseed.install`): on install and on the upgrade that
  crosses 0.16.0, how to link; before removal, that the links now point nowhere and how to take them
  out. It writes nothing; nothing links at start or from the package (AS8). The file travels beside
  the PKGBUILD (omarchy-pkgs keeps `.install` files in a package's folder; the release build copies
  it too).

## C49 — Layouts (board 66, ruled 2026-11-20)

Board [66](66-layouts.html), #288, LY1–LY12 as recommended, with one change: the built-in
layout is named **`omarchy`**, not `default` (LY2), like the built-in skin. Option c of #288 was
ruled before the board: a layout is its own file beside the skin, and the Settings rows that are
layout choices edit that same file. `~/.config/omaseed/layouts/<name>/layout.json`, a skin's
folder, name and version rules; every block list is `order` + `hidden`. A Settings row edits the
layout in force; the first edit on `omarchy` clones it to `mine`; a file that doesn't read is
never written. Only arrangements omaseed already draws (LY4 a): the rail on the right, a status
line on top and other new placements are a board and a build of their own first, then a key.
Needs you, attention and Name stay shown. One table arrangement for every server (LY7 a): at
migration the server in use gives it, the others' column setups are dropped; sort and folds stay
per server in state.json. Skins and layouts stay apart; a layout's `rail.width` wins over the
skin's only when set (LY8). `omaseed check --layout NAME [SKIN]`, `layout list|clone|use`,
`OMASEED_LAYOUT`; the skill (C48) gains a layouts page. Migration writes `mine` only when
state.json differs from `omarchy`.

*Amended by C59 (PL8, 2026-12-03): LY4's rail on the right and status line on top become the keys
`rail.side` and `statusLine`; other new placements stay out.*

**Built for v0.27.0 (#288).** LY1–LY12 as ruled. Thirteen calls the board left open were ruled
as recommended by the maintainer on 2026-12-07:

1. Details tab keys: `story`, `files`, `swarm`, `trackers`, `facts`, `webSeeds` (the board's
   list left out facts). Hiding every tab drops the last hide: one tab always shows.
2. Rows keys use the board's names (`landed`); the model keeps `LandedToday`.
3. The rail: `servers` stays pinned above the foot (an `order` that moves it is a drop with
   why); `now` can be moved but not hidden, as it holds needs you's row. Extends LY4's guard.
4. `I` writes the layout: its first press on omarchy makes `mine`, as a row does.
5. Space's grouping and paint (C58) stay in state.json, as clicks.
6. The old keys (the Arrangement rows, the per-server table) are written from the layout in
   force during v0.27.x, so going back a version loses nothing; they go in v0.28.0 with
   `speedsAlignment` and the two trend switches.
7. Backup: `layouts/` is not in "Back up omaseed" (skins aren't either); backing it up is
   a follow-up of its own (#362). A restore of a pre-0.27 backup runs the migration on its `tables`.
   *Built (#362):* a backup holds `skins/<name>/skin.json` and `layouts/<name>/layout.json`, each
   folder's one file those features read (a skin's `faces/` and anything else stay out), from
   the folders the app reads (`App::skinsDir()`, `UserLayouts::dir()`). They come back with the
   Settings part, which holds the choice of both: no new tick box. A file already here is kept
   byte for byte and named in the result ("Already here, so kept as they were: skin warm."); a
   new one is written as `skin clone` writes one (umask, not 0600). An entry with a hidden,
   deeper or shallower name, or another file name, is never read (TarArchive already refuses
   `..` and `\`). The safety copy and the automatic copies carry them, as the same writer
   makes them; a backup without them restores as before, and the format stays version 1 (an
   older omaseed keeps them as extras and writes nothing of them).
8. Names: the skins' rule and reserved words (`omarchy`, `console`, `desktop`), so `console`
   stays free for LY2 b.
9. The skill: SKILL.md stays within AS11's 1,000 tokens by trimming the map; `layout list`
   joins `allowed-tools`.
10. `layout use` stays outside C50's gate, like `skin use`.
11. Settings ids are kept; `general.serversGroup` becomes `appearance.serversGroup`, and a
    recent palette entry that no longer exists is skipped.
12. Releases: v0.27.0 (#288) and v0.28.0 (#289), both minor.
13. `check --layout`'s picture is the real Main window on demo data at 1440×960 spec px, the
    size of the CheckSheet picture.

What the build settled:

- **The lists** are `core/LayoutBlocks`: the table's 30 columns with 10 shown by default, the
  console's eleven blocks in three columns. `tst_layoutblocks` reads every QML copy.
- **`console.hidden`** hides a block in the seed console only. The console is drawn as **one
  flow ordered by `console.columns`**, read column by column, not as three columns: the console
  has never drawn three, and LY4 a keys only what omaseed draws. Wide, two half blocks that
  follow each other share a band with their old shares; narrow, one column. omarchy's order
  draws today's console exactly; a three-column console is a board of its own.
- **The migration** is drawn at the first start that finds no `appearance.layout` and written
  (`layouts/mine`, or `mine-2`) with the run's first state.json write, not before: a run that
  writes nothing leaves the disk as it was.
- **Edits stay in memory** under `OMASEED_LAYOUT` and in a demo (APP-16): the window follows
  them, nothing is written. ctest, the QML harness, `app-box.sh` and every walk pin `omarchy`;
  the layouts walk sets it empty.
- **`layout use` while the run is pinned** saves the choice and answers `live: false`: the
  window keeps the pinned layout.
- **Exit codes** are on the skill's layouts page: `unknown-layout`, `bad-name`,
  `layout-exists` 2; `unreadable` 1; `not-written` 5; `check --layout` 0 drawn, 1 drawn as
  omarchy, 2 usage.
- **A log line per redraw,** `layout: NAME` with ` (pinned)`, ` · dropped N` or ` · not drawn:
  WHY`, as the skin's: what the layouts walk reads of an agent's save and a `layout use`.

## C50 — What an agent may do (board 67, ruled 2026-11-21)

Board [67](67-what-an-agent-may-do.html), #163's acting part, GT1–GT8 all as recommended. It
amends C45 where a library fix (torrents in missing files: recheck, re-point, remove) couldn't
finish, and leaves the rest of C45 standing. The gate binds only omaseed's own way in, and
omaseed says so where the gate is set.

- **GT1 a.** `do remove <hash…>`: the torrent only, never its files (`--delete-files` is usage,
  exit 2). Always asks, whatever the setting. Refused (`not-removable`, exit 5) unless its
  problem is missing files (kind `missing-files`, or the engine's own missing state) and, where
  omaseed sees the disk (a local server or a path map, C14 E11), none of its files is at its save
  path when asked; where it can't see the disk, the engine's state alone, and the ask says so.
- **GT2 a.** `do locate <hash…> --to FOLDER`: omaseed checks each file's relative path and size
  in FOLDER, re-points without moving (Transmission `move: false`; qBittorrent and Deluge their
  set-location over files already there, proved on each playground), then rechecks. A fix.
  Refused (`not-found`, exit 5) unless every file is there, when omaseed can't see that disk, or
  when the torrent's files aren't missing. *C88 PE1: it runs again only once the recheck reads 100 %.*
- **GT3 a.** C48's Agents row gains lines per kind: fixes (retry, start-here, recheck,
  reannounce, pause, resume, dismiss, locate) off · ask · allow; moves (`move --to`, `move-back`)
  off · ask; remove off · ask. All acting off by default; the package and the first run never
  change it. Held in the app (`Do` on the bus); `do --list` prints the lines as they stand.
- **GT4 a.** `do --plan FILE|-`: a JSON list of lines (action, torrents, a folder for locate and
  move). Every line is checked first; one off or refused line runs none and says which. If any
  line asks, one window lists the plan grouped by action and folder: lines already allowed dim,
  marked allowed in Settings; lines that ask with a ticked box each. "allow these" runs what is
  ticked; refuse, esc, close or 2 minutes run none. The answer lists done, failed and unticked per
  line. Each line is checked again just before it runs.
- **GT5 a.** `--dry-run` on every `do` and `--plan`: every check, no ask, no act; line by line
  what would happen; exits as the real run would without the ask (0 would run or ask, 5 one off or
  refused).
- **GT6 a.** Before a remove, the `.torrent` (Backup's export) and its record (name, save path,
  category or labels, tags, server) go to `~/.local/share/omaseed/removed/`, kept 30 days, pruned
  at start. The outcome strip's `add back`, and the Agents row's last line `add back…` while any
  are kept: a sheet, each added back paused at its old place. Adding back is the person's; `do`
  never adds.
- **GT7 a.** The Agents row and the guide say the gate binds only omaseed. `omaseed help agents`
  prints deny rules for the agents C48 links its skill for (`--for codex|pi|gemini`), with the
  server on show's address: no calls to the torrent server's port, no `busctl`/`gdbus` on
  omaseed's bus name, no edits to omaseed's files except `skins/` and `layouts/`; and says they
  match command text, and that an agent's sandbox with a network allow list is the wall. omaseed
  prints them, never writes them. Each agent's syntax is checked against its documentation at
  build; a rule that can't be written well for an agent isn't printed for it.
- **GT8 a.** A first line, Reads: on (default) · off. Off, `status`, `errors`, `log`, `moves`
  and `do` answer `not-allowed`, exit 5, and the acting lines grey out; `check`, `skin`, `help`
  stay. The line says it is a courtesy, not a wall.

**What changes in C45.** V7: reads open by default, behind GT8's line. V13: `not-removable` and
`not-found` join "not done" (exit 5); no number changes. V14: fixes gain `locate`; a third kind,
`remove`, always asking; never still holds for deleting files, rename, categories, tags, adds,
settings, servers and quit. V15: `do` gains `locate --to`, `remove`, `--plan`, `--dry-run`;
torrents stay hashes or 8-character prefixes. V16: the three chips become GT3 and GT8's lines on
C48's Agents row, with GT6's `add back…`. V17: one ask may hold a plan, a box per line that asks.
V18 stands, a plan's outcome included. C48: `do` stays out of the skill's `allowed-tools`; its
library page gains the missing-files path (errors, find, plan, dry run, one ask). V20's order
holds: the gate and `do` as patch or minor releases after the reads, whatever is green (C33).

**Built for v0.17.0 (#291–#297).** GT1–GT8 as ruled. What the code rests on, and what the board
left to the build:
- **The gate** (`core::AgentGate`, state.json's `agents` section `{reads, fixes, moves, remove,
  last}`, merged into what is on disk). Reads off makes every act `Off` and keeps the acting
  lines' levels for when reads come back; an action of no kind is `never` whatever the row says,
  and the reads guard comes before option parsing. A hand-edited `allow` on moves or remove reads
  as ask. In a demo every `do` is `not-allowed`, "A demo acts on nothing." `do --list` answers with
  Reads off too: it reads no library, and it is how an agent learns why it gets nothing.
- **The row's four lines** are cursor stops of their own (`general.agents.reads|fixes|moves|
  remove`), enter moving a line on; a greyed line takes the cursor but no enter. The palette says
  "Agents · Reads" and the like. Moves' and remove's `allow` is drawn struck (`Chip.struck`),
  never offered. The last line ("last: recheck · NAME · today 15:20", gate refusals too: "… · not
  allowed: Fixes is off") sits under the Skill line, with `add back… (N kept)` beside it.
- **`Do(s options) → s`** on the bus, JSON in and out like every method (not V3's sketch); a plan
  and `--dry-run` need no second method. The app reads the sender's pid from the bus and its
  parent's name from `/proc` (`origin.caller`, falling back to the bus's pid). The never words the
  CLI passes on: delete, rename, category/categories, tag/tags, label/labels, add, settings,
  server/servers, credentials, quit; any other unknown action is usage. pause and resume take no
  hashes and act on the server on show (C36 M10's hold); a pause with nothing running is done.
- **Checks before anything runs.** A per-torrent check (start-here offered only where the
  torrent's problem offers it; on Deluge, which pauses on error, "recheck first"; dismiss; resume)
  refuses the whole call. `failed[]` holds only what the server refused, and any entry exits 6. A
  server down is `unreachable` (exit 4). A single `--dry-run` answers `{dryRun, would: run|ask}`
  or the real run's failure object; `would: off|refused` is a plan line's.
- **By an agent.** An `AgentOrigin {caller, pid, asked}` rides into the outcome (the strip's dim
  "· by an agent", never elided, the headline giving way first; the agent's own `outcome` has no
  suffix), the move record and job spec (`by: "agent"`, the story's "… · by an agent"), the
  journal (`journalctl --user`: "agent: recheck on NAME, allowed in the window (claude, pid N)")
  and the last line. An agent's dismiss, pause and resume put up strips of their own. Usage,
  unknown torrents, per-torrent refusals and dry runs are not noted; gate refusals and the
  window's refusals are.
- **The ask** (`AgentAsk`, `AgentAskWindow.qml`, a window of its own as C35's add window). One at
  a time: a second answers `no-answer` at once, "Another ask is open in omaseed's window…"; no
  queue. ↵ alone does nothing (no button has focus at open); tab, then ↵ on a button; esc refuses.
  Allowed, every check runs again (a line turned off answers not-allowed). The window hides before
  the answer runs. The CLI prints "Asking in omaseed's window…" on stderr when the app broadcasts
  `Asking(u pid, s words)` for its pid ("… moves always ask.", "… removes always ask."); it waits
  asleep in an event loop. `OMASEED_ASK_TIMEOUT_MS` shortens the 2 minutes for tests and walks.
  A plan's window (#305): past a screenful the list scrolls with the kit's bar beside it, the
  group at the top keeps its heading pinned while its rows pass under it (the next group's
  pushes it away), and the foot's note says what is ticked by action before the keys, live:
  "27 ticked: 18 locates, 9 removes" (one action: "9 removes ticked"; "none ticked"), the lines
  Settings allows counted apart ("· 4 allowed in Settings"). Each group carries its `count` and
  its action's `unit`/`units` for it.
- **Moves through `do`** wait for the move sheet's whole plan (up to 20 s); a plan that can't move
  is refused "Not moved: …" before any ask; one that leaves some out asks with the sheet's lines
  that bear on the answer. Behind a running move it is queued (`queued: N`, `job: null`, C44 L12).
  `move-back` takes a landed record's id (whole or 8+ characters; `omaseed moves` prints "id
  XXXXXXXX ·" on each move-back line); an unknown or unmovable one is `refused` with the sheet's
  words. A job keeps its record's id in its file, the only key (two moves of one title in the same
  second kept one record before).
- **Locate.** Every engine passed the re-point proof (`scripts/dev/research/294-locate/`), so the
  refusal for an engine that can't ("locate it from the window") is unused; `EngineClient::pointAt`
  stays refused by default. "Found" is every wanted file (priority above 0) there, a complete one at
  its size, an incomplete one at most its size; skipped files aren't required. Files missing = the
  engine says so (qBittorrent's missing files, Transmission's "No data found" or its verify's "no
  data was found", a failed move) or the find in the torrent's own save path comes up short.
  `not-found` is only a short find (with `found`, `files` and the first missing file; found 0 adds
  "Point at the folder that holds “TOP/”."); an unseen disk, files not missing (that is a move),
  qBittorrent's incomplete folder, a torrent listing no file and a Deluge torrent in an error other
  than a failed move (its recheck hangs) are `refused`. qBittorrent's set location turns automatic
  management off: the ask and the answer say so (`managementOff`). The story says "Located in
  FOLDER · nothing moved · by an agent", and the polls that see the new path add no outside line.
- **Remove and the keep** (`RemovedKeep`, `~/.local/share/omaseed/removed/yyyymmdd-hash8/`). "Files
  gone" is the engine's missing state (a failed move is not: its files are somewhere) and, where
  omaseed sees the disk, no file at any size at the save path or, while incomplete, qBittorrent's
  incomplete folder. Gone is not unplugged: a missing folder whose drive isn't mounted (at or
  under an `/etc/fstab` target not mounted now, or under `/run/media`, `/media` or `/mnt` with its
  nearest existing folder on no filesystem mounted under that root: the drive's folder gone or
  left empty) refuses `not-removable`, "its folder is on a drive that isn't mounted (…): plug it
  in and recheck" (`LocateCheck::unmountedDrive`). The keep runs after the ask, one torrent at a time; one that can't keep (its
  `.torrent` unreadable from here, the daemon's folder out of reach) refuses the whole remove
  `not-removable`, "omaseed keeps a way back before every remove"; a bare magnet keeps its link.
  Add back (`App.addBack`) is the person's; with two or more kept for the server on show the
  sheet has `add back all`, those one after another as the strip's add back, the sheet left open: another server's kept torrent is listed, its button off
  until that server is on show ("switch to it first"); adding back never switches servers. A
  damaged keep folder is skipped and pruned by the day in its name; a folder not so named is never
  touched. An agent's remove strip is a done strip, so its `add back` goes after 6 s (C18 D3); the
  row's `add back…` stays.
- **Plans** (`core::AgentPlan`, `AgentDoPlan`). The CLI reads the file or stdin (1 MB at most) and
  sends the text; the app never opens a path an agent names. `{v?, server?, lines: [{action,
  torrents?, to?, move?}]}`; torrents are 8–64 hex characters, never names; a bad line is usage
  naming it. Each line is checked as its own dry run and run as its own `do`; one off or refused
  line refuses the plan with that line's code and every line's `would`. Ticks are per torrent
  (`LINE:HASH`), a line with no torrents one box. "Done: X of Y · by an agent" counts done only;
  unticked lines exit 0. #304: the plan says itself once. One strip, "Plan: 18 located in 5
  folders · 9 removed" (by action in the order run, one folder named, more counted; ", N didn't"
  when some failed), its line "Done: 27 of 27 · 18 rechecking" (then the first failure's "NAME:
  why"), the removes' `add back`, every row its own line's mark. One journal line "agent: plan on
  27 torrents (18 locate, 9 remove), allowed in the window (…)" and then one per torrent, "agent:
  locate on NAME in FOLDER, in the plan" (", didn't: why" for a failure); the last line "plan · 27
  torrents". A line whose Settings line turned to allow between the plan's check and its window
  runs nothing then (#305: it ran at once before, ahead of the person's answer): it shows dim and
  runs with the plan after the allow. The rechecks a plan's locates and rechecks started are said in its outcome
  ("Done: 27 of 27 · 18 rechecking · by an agent", `rechecking: N`), and the footer counts a
  torrent checking its files as "N checking", never as downloading (the rail's row keeps
  qBittorrent's filter). A plan waits 5 minutes in all. A
  refused line lists every torrent it refuses in its `torrents` (`{hash, name, code, message}`,
  `of` the line's count; v0.17.1, #303): a line of more than one is checked again a torrent at a
  time once the plan is refused; an off line lists none (the gate refuses them all). The text
  says each under its line ("2 of 3 refused", hash and why) and the plan's last line once, on
  stderr; a locate line counts files apart from torrents ("11 files found").
- **errors for missing files** (v0.17.1, #299, #300). `kind` is `missing-files` on every engine:
  the missing phase, qBittorrent's flag, or an engine error matched to the `missingFiles` or
  `missing` cause (Transmission's "No data found"). Its `fix.do` is `locate` (needs `--to`) where
  the window offers set location (`fix.words` stays the window's "move…"; the text answer says
  "fix: locate --to FOLDER"). Where omaseed sees the disk and the save path's drive isn't mounted
  (`LocateCheck::unmountedDrive`, read only for torrents in missing files, the mount table once
  per answer), the sentence is "Its folder is on a drive that isn't mounted (…): plug it in, then
  recheck." and the fix `{words: "recheck", do: "recheck"}`. The window's row is unchanged.
- **`help agents`** is the CLI's own: it asks the running omaseed's `Status` for the address (5 s)
  and prints `<host>:<port>` with a line saying so when none answers; exit 0 always. A loopback
  server is named both as 127.0.0.1 and localhost. Claude Code: `Bash(*ADDR*)`, the bus tools on
  omaseed's name, `Edit(…)` on the config's own files; no WebFetch rule (a domain rule takes no
  port and would shut every local service) and no Write rule (Edit covers it). Codex: prefix rules
  for busctl and gdbus only. Gemini CLI: a policy file (`commandRegex`, `argsPattern` on its file
  tools). pi has no permission system: the wall paragraph alone. Each with its docs URL and the
  day checked beside it in `AgentDeny.cpp`.
- **The skill** keeps `do` out of `allowed-tools`, so every act passes the agent's own prompt too.
  Its never list says exit 5 is the person's no, with no way round it, and `do` only when asked to
  act; `ref/library.md` holds the kinds, the guards, the answer, the plan and the missing-files
  path, and its "this omaseed runs no fix for you" (C45's guide) gives way to `fix.do`. `omaseed help do` names every action and points at `help agents`.
- **A restarted server** (v0.17.1, #306): an agent that restarts qBittorrent and asks at once
  got `unreachable` for up to 10 s, the engine's steady retry. The retry after a loss now starts
  at 1 s and doubles to 10 s, and holds at 2 s for a refused connection on this computer (Q16's
  note on the sync engine); `retryIn` follows it.

*Amended by C61 (2026-12-03): GT2's "that's a move" refusal adds what a move would find at the
destination; locate itself is unchanged.*

## C51 — A skin's accent is the accent (#287, ruled 2026-11-26)

A user skin that cast another theme role as `roles.accent` repainted plates, edges and the
delete button, but the selection mark, the menu's highlight, the meter, links and the fix chip
kept the theme's accent: they read `Theme.accent` and each ground's accent ink, which were the
theme's. The trial agents took it for a limit of skins.

- **W1.** `Theme.accent`, and the accent ink on every ground (`Theme.on.*.accent`), are the
  skin's accent: the theme role its `roles.accent` names (the theme's own accent under Omarchy's
  and Console's skins, so neither changes). `Theme.themeAccent` keeps the theme's own, which is
  what a skin means by the theme role `accent` (`"signal": "accent"`), as `skinColor()` and
  `roleColor()` resolve it.
- **W2.** A torrent's state keeps its colour (downloading blue, seeding green, `Ink.state*`):
  it says what the torrent is doing, not what is selected, so the accent never reaches it. The
  guide (`ref/skins.md`) and `skin.schema.json`'s `roles.accent` say both.

## C52 — Where the space is: `omaseed space` (#315, ruled 2026-12-01)

The person asked their agent how much of a 16 TB NTFS drive each tracker holds, and how much of
it is well seeded, to plan a reformat: park what can't be fetched again, delete the rest and
download it again during a freeleech. No read answered it (status counts, errors, moves and log
carry no sizes), and Space groups by folder only. Diogo asked for the agent's part first; the
window's Space by tracker waits for a board (#315's part 2).

- **S1.** `omaseed space` is a read like errors (C45 V6, V9): the server omaseed is on, once it
  has synced, from the library it holds; `--server` another one is not-current. Reads off in
  the Agents row (C50 GT8) answers not-allowed, as every read does.
- **S2.** `drives[]`: each drive this machine sees under a torrent's save path (after the
  server's path map), read only when the folder itself exists here, so a container's
  `/downloads` with no map is the drive `elsewhere` and never the root drive. Each says its
  size, free and used bytes, and `notTorrents`: used less the torrents' completed bytes on it,
  each content path once (a cross-seed shares its files), never below 0. That is about what no
  torrent can download again.
- **S3.** `groups[]` by `--by` (drive, folder or tracker; drive), then `--then` (tracker; drive
  under `--by tracker`; `none` or the same as `--by` gives none). The biggest first. A torrent
  goes under its current tracker's host, else the first real host it announces to in the rail's
  order (not DHT, PeX or LSD), else trackerless.
- **S4.** Every group splits its bytes and counts by swarm health against `--seeders` (10):
  incomplete until whole, then unknown (no count), alone (1 or none: only them), thin (under
  N), wellSeeded. num_complete is the count: seeders in the swarm, the person included.
- **S5.** Sums carry no torrent's name or hash. `--group KEY` (a first-level key) adds that
  group's torrents, the biggest first, up to `--top` (50, at most 5000), each with its seeders,
  seeding time, ratio (null when infinite) and private flag; an unknown key answers
  `found: false`, not a failure.
- **S6.** The guide names it in the map's "Their space" block and its own page,
  `ref/space.md` (the library page was at its budget, C48 AS11): the fields, and what to check
  before suggesting a delete (tracker rules on seeding time, alone and thin may not come back,
  `notTorrents` is theirs). `omaseed space *` joins the skill's allowed tools: it only reads.
- **S7.** (#317, assumed 2026-12-02, amends S4.) A whole torrent's tracker counts the person,
  so 0 seeders is not "only them": it is its own health, `notCounted` (the tracker isn't
  counting them), and `alone` is exactly 1. A `--group` row says a guess in `hint`: private
  `replaced?` (the tracker most likely dropped it), public `no count` (no scrape; the swarm is
  likely alive); null on every other health. space.md says what each calls for. The tracker's
  own message (unregistered) is not read yet; it would beat the guess.
- **S8.** (#356, assumed 2026-12-05.) Open folder on a torrent whose folder this machine can't
  see (its content path, after the path map, is not here, nor its save path) hands nothing to
  the file manager: the daemon's path means nothing on this machine. The footer says so, as any
  action that can't be done here does: "omaseed can't see this server's disks: the folder is
  FOLDER on the server", with the way out when no path map covers it ("a path map in Settings ›
  Servers makes it openable"). The action stays listed, not hidden as E4 would: hidden, it
  would leave people wondering where the files are, and the note tells them. A save folder that
  is here while its content isn't yet (a magnet still fetching) opens the save folder.

*Built (#315) step 3 (2026-12-04), amends S2's reading:* `drives[]` no longer stats every save
folder on the window's thread while the agent waits (a sleeping drive or a mount gone away held
the window). `omaseed space` takes the window's own reading of the drives (`app/SpaceDrives`,
C58 SB8): at once when it is under a minute old and has read every save folder there is now;
else it reads them on a worker, whether or not Space shows by drive, and answers when that
reading lands (the bus reply is delayed, not refused). A reading dropped while an agent waits
(Space left, another server) is made again for it. The answer's JSON is unchanged; the reading
is S2's (after the path map, only a folder that is itself here, else `elsewhere`), so the
window's drive lines and the agent's drives are the same numbers.

## C53 — An agent may delete, if you let it (ruled 2026-12-01)

Amends C50 GT1 and C45 V14 for deleting files. The person had 99 torrents to delete with their
files (dropped by private trackers, before a reformat) and asked their agent to do it; `do` could
only remove a torrent whose files were already gone. Diogo ruled the design in conversation, in
place of a board: the agent acts through `do`, never the window, and the window's own guards
answer it.

- **DF1.** `do delete <hash…>`, also `do remove --delete-files <hash…>` and a plan's `delete`
  line: the torrents and their files, as the window's delete with the files toggle on
  (`torrents/delete` with `deleteFiles=true`). `--delete-files` on any other action is usage.
  `delete` leaves the never list; rename, categories and tags, adds, settings, servers and quit
  stay on it.
- **DF2.** Its own line in Settings › General › Agents, Delete: off (default) · ask. Never
  allow: a hand-edited allow reads as ask, as moves and remove (GT3). Reads off turns it off.
- **DF3.** Board 26's guard, the window's own (`App::sharedData`): when a torrent outside the
  delete uses the same files (the same content path, one under the other, or a no-root torrent's
  files overlapping), the whole call is refused before anything is asked, `shares-files` (exit
  5), with `refused[]`: each torrent, and `with[]` the ones sharing its files (hash, name,
  tracker). Sharers in the same call are fine, and their bytes count once. In a plan the check is
  per line: sharers go in one line. While the file lists that guard needs are coming, it waits
  (up to about 20 s), else `failed`.
- **DF4.** It always asks: the window says "An agent asks to delete N torrents and their files",
  the bytes deleted for good, and that nothing is kept to add back (unlike a remove, GT6). A plan
  groups them under "Delete N and their files from SERVER, for good", each torrent a box.
- **DF5.** `--dry-run` makes every check, asks nothing and answers `would: ask`, `bytes` (shared
  files once) and `torrents[]` {hash, name, folder, size}. The answer after it ran: done[],
  failed[], and the outcome "Deleted N torrents from SERVER · with their files, SIZE". The strip,
  the journal and the row's last line say "by an agent", as every act through `do`.
- **DF6.** The guide: library.md's `do` lines and a delete bullet (the page trimmed to stay in
  its budget, C48 AS11), the map's acting line, and space.md's last check points at it.

## C54 — Stop, start, the queue's order and queueing, for agents (#326, #329, #331; assumed 2026-12-02, ruled as built 2026-12-04)

Assumed from the three issues; ruled as built 2026-12-04. After a reformat, 600+ torrents had to download again
onto one hard drive while others rechecked. The right steps were to stop only the downloads, turn
qBittorrent's queueing on at about 15 active downloads, put a chosen set at the top in a chosen
order, and start them. None of that went through omaseed, so the person was sent to qBittorrent's
WebUI. Amends C45 V14 and C50 GT3.

- **QD1.** `do stop <hash…>` and `do start <hash…>` are fixes (C50 GT3's fixes line: off · ask ·
  allow), the window's own stop and start. Start goes through the queue, not past it (not a
  force start). Stop leaves alone a torrent that is checking or that omaseed is moving, and lists
  it in `skipped[]` with why (`checking`, `moving`), so a recheck is never cut short. A torrent
  already stopped, or already running, is `skipped[]` too (`already`), not an error.
  `do pause` and `do resume` stay the whole server's (C36 M10). Plans take stop and start lines.
- **QD2.** `do top|bottom|up|down <hash…>` are fixes. `top` puts the torrents at the head of the
  queue in the order given, the first hash first, and `bottom` puts them at the end in the order
  given. `up` and `down` move each one place. While the server's queueing is off the call is
  refused, `queueing-off` (exit 5), and the dry run says so. A torrent with no place in the
  queue (finished, or started past it) is `skipped[]` (`not-queued`). A plan's top line keeps
  its own order, so "these first, in this order" is one line.
- **QD3.** `do queueing on|off [--downloads N] [--uploads N] [--torrents N]
  [--ignore-slow|--count-slow]` is one named setting, not a way into settings: settings in general
  stay never (C45 V14). It has its own line in Settings › General › Agents, Queueing: off
  (default) · ask. It is never allowed outright, so it always asks, and a hand-edited allow reads
  as ask, as moves do. The ask shows each value now and after. `N` is 0 or more, or `none` for no
  limit, and a value not given stays as it is. qBittorrent: `app/setPreferences`
  (`queueing_enabled`, `max_active_downloads|uploads|torrents`, `dont_count_slow_torrents`).
  Transmission and Deluge answer `not-offered` (exit 5) for now, and their words say what that
  engine has instead (Transmission: a download queue and a seed queue, each with a size, no total
  and no slow rule; Deluge: always queued, active downloading, seeding and total limits). A plan
  takes a queueing line.
- **QD4.** `status --json` gains `queueing` {on, downloads, uploads, torrents, ignoreSlow} for
  the server omaseed is on. Plain status gives it one line when it is on.
- **QD5.** The window's Settings › qBittorrent › Queue says what queueing does to a drive ("15 at
  a time keeps a hard drive writing in long runs").
- **QD6.** The guide: library.md's `do` lines, and how to give a set of torrents priority:
  queueing on, `top` in order, then `start`.

## C55 — Shared files in an agent's move (#320; assumed 2026-12-02, ruled as built 2026-12-04)

**amends** C45 V15 and C53 DF3 (an agent's move had no shared-data guard; board 26's window asks
"move both?", `SharedMoveConfirm`).

- **SF1.** `do move` refuses, before anything is asked, a move whose torrent shares its files
  (board 26: the same content path, one under the other, or a no-root torrent's files
  overlapping) with a torrent left outside it: `splits-shared` (exit 5), `refused[]` and
  `failed[]` each with `with[]` {hash, name, tracker, folder}, the message saying where each
  would end up. Sharers go in one move, so to one folder; in a plan the check is per line, as a
  delete's, and a sharer another move line takes is named with that line and its folder (`line`,
  `to`). A move back splits nothing. The file lists the check needs are waited for as a delete's.
- **SF2.** A move job doesn't send a torrent that has none of its files left where it is (read on
  this machine when it sees the server's disks; a torrent with nothing downloaded, or with no
  folder or file of its own, isn't judged): it fails, `its files had already left FOLDER`, naming
  the torrent of the same content and size that has them elsewhere, and leaves the torrent where
  it was. Sending it would only change its save path, and the move would read as landed.

*Amended by C61 (FT6, 2026-12-03): SF1's `splits-shared` doesn't apply to a torrent using a copy
already at the destination; its sharers that stay keep the source copy.*

*Amended by #402 (assumed 2026-12-29): SF2 doesn't fail a torrent whose files went to its own target
with another torrent of the same move ("move both": the first takes the shared files). It is stopped,
pointed at them and rechecked there (C61 FT2), and at 100 % counts as moved, started again if it ran
(C88 SW3). Nothing is deleted: it has no source copy. Below 100 % it fails, says what the check
read, and stays at the target, stopped: pointed back, qBittorrent would take the files from the
torrent that has them. Files anywhere else, or at the target through a torrent outside the move, still
fail as SF2 says. It is always stopped first: qBittorrent 5.3.1 never ends the check of one pointed
while in error and not stopped (research/402-shared-pair).*

## C56 — The reformat's fixes: files that aren't the torrent's, placeholders, sharers (#341–#346, #325, #327; assumed 2026-12-03, ruled as built 2026-12-04)

**amends** C50 GT1 (remove only when the files are gone), C53 (delete), C55 SF1 (sharing checked
at the source only) and C15 M17 (empty folders after a folder's move only).

- **RF1 (#327).** A new read word, `omaseed files <hash...> [--json]`: each torrent's
  `contentPath`, its `files[]` (path, size, done bytes), `sharesWith[]` (torrents whose files
  overlap, board 26's rule) and `notOwned[]`: files under the torrent's root folder that no
  torrent in the library owns (path, size), read on this machine when it sees the server's disks
  (C14 E11), else `seen: false`. `omaseed files --under FOLDER` lists what no torrent owns under
  a folder. "Not owned" is not #63's "extras" (a torrent's own NFO and samples). `space --group`
  rows gain `contentPath`.
- **RF2 (#346).** A delete (agent or window) whose torrent's root folder holds files no torrent
  owns doesn't hand the files to the engine: omaseed removes the torrent without its files, then
  deletes the torrent's own files itself and removes the folders that leaves empty (`rmdir` only,
  C15 M17). The ask names those files, "kept". Where omaseed can't see the disk it can't check,
  and the ask says so (`foldersUnchecked`); the engine deletes as before.
- **RF3 (#344).** A file counts as present for remove when its allocated bytes are at least half
  its length: a pre-allocated placeholder doesn't. When that path is another torrent's live
  download, the refusal or the ask names it. A delete reports the bytes it frees (allocated),
  with the files' size beside them when they differ.
- **RF4 (#345).** `remove` also takes a torrent whose present files are all used by another
  torrent that stays: the torrent goes, the files stay, the other named ("its files stay: NAME
  seeds them"). Always asks, kept 30 days, in a plan too; the window's remove the same. A sole
  owner of its files is refused as before.
- **RF5 (#341).** A plan (and a single `do move`) computes every moved torrent's destination
  file paths across all its lines, before the ask: two torrents landing on one path are refused
  together, `lands-on-same-file` (exit 5), both named with their lines and the path. A plan's
  result never says `Done: N of N` when a torrent was left out at its turn.
- **RF6 (#343).** A selection move (an agent's `do move`, a plan's line, the window's move of
  picked rows) and a move back remove the folders they leave empty at the source, M17's rule:
  each torrent's root folder, then its save folder and the parents above while empty, up to and
  never including the drive's mount point or the home folder. The summary counts them.
- **RF7 (#325).** `--dry-run` and the ask sum each destination drive's incoming bytes across
  the plan against its free room less what the person keeps free; an incomplete torrent counts
  its full size when the engine pre-allocates (and says so). A line that won't fit is refused,
  `no-room`, naming the drive, need and room. A move paused for room can be ended through `do`,
  with the window's own choices on that band, always asked.
- **RF8 (#342).** A queue-order word refused for queueing off names the way: `omaseed do
  queueing on` when the Agents row allows Queueing, else that the person can allow it.

*Amended by C61 (FT3, FT7, 2026-12-03): a copy already at the destination has its source copy
deleted by RF2's and RF6's rules once its recheck passes; RF7 counts it as needing no room.*

## C57 — The add window's four (board 68, ruled 2026-12-03)

Board [68](68-the-add-windows-four.html), #172, AX1–AX12 all as recommended. It draws board 39's
four additions on C47's two-column window: what's inside, a program check, a guessed category
and the magnet's wait; no ready time. **Board 59 is superseded by it and is never ruled:** its
calls A1–A12 are settled by C47 or carried here, and none of its ids is ruled on its own; the
board stays as drawn. **Amends** C24 H7 (39's four additions are settled here; #172 closes with
this build), C47 I5's note (programs get a kind of their own), C28's extras (`.exe` and `.lnk`
leave the adverts; nothing unticked still holds) and C5 (board 29's wait words F1–F8 stand,
inside AX10's groups; D2's half second and D3's times unchanged). C25 K13, K14, K26 and K27 are
followed as they are.

- **AX1 a.** The kind chips (C47 I5) are the type bar; nothing more is drawn (no byte bar, no
  colour per kind). The board only adds the programs chip (AX3).
- **AX2 a.** The program check speaks when the torrent's biggest kind is video or audio and any
  file, at any depth, is a program (`exe msi com scr pif bat cmd vbs vbe js jse wsf ps1 lnk jar
  apk appimage run sh`, 59 A1's row). A game, an app or a disc image never sets it off; a
  one-file torrent that is itself a program has no video, so no line.
- **AX3 a.** Programs are a kind of their own in `core/FileKinds`, no longer extras:
  `TorrentExtras`' adverts keep `.url`, `.website` and `.html` and drop `.exe` and `.lnk`. In a
  software torrent the chip is plain ("2 programs"). When AX2 speaks the chip turns yellow, the
  Kind column says program in yellow, and one yellow line sits between the toolbar and the tree:
  "A video with a program inside: PATH, SIZE. skip it" over the dim "A video plays without one. A
  program in a video's torrent is how most torrent malware arrives." (music and several programs
  in their own words, "skip them"). Skip it is the chip's box; skipped, the line reads "Skipped
  NAME. undo" over "It won't download, so this torrent won't seed whole." Nothing is said about a
  size; a pure `core/ProgramCheck` holds the rule and the words.
- **AX4 a.** The program stays ticked until the person presses skip it, and add stays add (C28's
  rule: nothing unticked behind their back; a chip's box never moves on its own).
- **AX5 a.** Details › Files shows the same chip and line (one pane, one rule, C47 I3); its skip
  it goes through `App.toggleFilesWanted` as a kind's box does. It covers every list that comes
  after the add: a magnet on Transmission, one added stopped before its list, one added outside
  omaseed.
- **AX6 a.** A category is guessed from trackers only: the library's torrents on this server that
  announce to any of the source's tracker hosts; when at least 3 of them, and at least 3 in 4,
  share one category, that is the guess, else none. A magnet's `tr=` hosts are known at once; a
  bare hash has none and gets no guess. Made once when the source loads and again after a server
  switch (C12). A pure `core/CategoryGuess` (hosts in, the library's hash, hosts and category
  rows, out a category and its counts, or none).
- **AX7 a.** The guess is picked as a pick would be: Save to follows the category's folder, and
  on a server with a temp folder C47 I12's first line follows its incomplete folder. One dim line
  under Category | Tags says why, with a way back: "guessed: 7 of your 8 torrents from HOST are in
  films · clear" (wrapped to two lines in the 440 px column, never elided). A pick of the
  person's own, or clear, takes the line away; clear leaves no category. A typed save path is
  never replaced.
- **AX8 a.** Guessed: qBittorrent's category and Deluge's label ("… are labelled films · clear";
  Save to stays the default, K27). Nothing on Transmission: its labels are tags in kind (K14),
  and tags are never guessed.
- **AX9 a.** No ready time in the add window: nothing knows the swarm before the add. The rows
  display says "ready in …" once it is in (C24 H3).
- **AX10 a.** The magnet's wait keeps today's card and headline (C5's words per phase, the
  seconds at the head's right turning yellow at a minute) with three short groups under it.
  **Known now:** the link's name (or none in the link), its tracker count with "not in your
  library" (C5's duplicate check), and the guess when AX6 has one, pointing left. **Coming with
  the list:** one dim line: its size (then the free line checks the room), its files and kinds,
  the program check. **Meanwhile:** the phase's advice, led by "Fill in the left: what you pick
  there stays when the list comes." No ghost tree, no peer count. When the list comes, the tree
  takes the card's place. Built in `Views/AddFetchLine.qml`.
- **AX11 a.** A batch keeps one column with no chips and no guess; a torrent AX2 would speak for
  gets a yellow "a program inside" on its row. One by one opens it in its own window with AX3's
  line; it is still added if the person doesn't.
- **AX12 a.** A magnet on Transmission: nothing more in the add window (K26's line stays). Once
  its list lands after the add, details › Files says it (AX5). No new notice.

*The build calls in #349 for this board were ruled as built 2026-12-04.*

**Built (#172 step 2).** What the ruling left to the build:

- **Three or more programs** are named two and counted after: "Music with 3 programs inside:
  setup.exe, player.lnk and 1 more, 3.1 MB." (`core/ProgramCheck`).
- **A tie is silent.** When two kinds share the most bytes the torrent's biggest kind is
  neither, so AX2 never speaks.
- **Programs sit after disc images** in the kinds' table order (the Kind column's sort; the
  chips still go biggest first, extras and other last).
- **Skipped reads green** on the same 8 % tint the yellow line has, as the board draws it; the
  link ("skip it", "undo") is its own button at the end of the words, so a screen reader and a
  walk find it by name.
- **A batch row's mark** sits before the row's own flag ("a program inside · 2 files"), so the
  file count stays; the add window's `.torrent` map carries it as `programInside`.

**Built (#172 step 3).** What the ruling left to the build of AX6–AX8:

- **The counts are torrents, once each.** A torrent announcing to two of the source's hosts
  is one of M; one with no category counts in M and in no category. M is never shown under 3.
- **HOST is the source's host with the most of the guessed category's torrents;** a tie goes
  to the first in the source's own tracker order (a magnet's first `tr=`).
- **The source's own hash is left out** (a duplicate goes to Fig. 10 first anyway), and so are
  qBittorrent's pseudo-trackers and the trackerless row.
- **A category the server no longer has is no guess,** even when the library's rows still
  carry it between two syncs.
- **Untouched means no pick of the person's own since the source loaded:** a chip, the palette
  and clear all count, and once touched nothing is guessed for that add (not after a server
  switch either). A guess taken back (another source, a switch whose library guesses
  otherwise or nothing, the sheet turning into a batch) unpicks the chip only while it is
  still the guessed one; a chip the switch kept only for that guess goes with it.
- **The words are App's** (`App::guessCategory`'s `text`), so the line only adds "· clear";
  "torrents" is always plural, since M is at least 3.

**Built (#172).** Step 4 closes the board with AX10; AX9 has nothing to build. What the ruling
left to the build of the wait:

- **The groups show in every wait the list may still end** (waiting, fetching, slow, never),
  as the board draws them. A private magnet (F5) gets known now and meanwhile, no "coming":
  its list never comes before the add.
- **"Fill in the left" leads meanwhile only while what is picked there can still meet the
  list:** waiting, fetching and slow. Not at F4 (the board's own drawing leaves it out there:
  the list may never come), not at F5, and not once an add waits for the list (#193: the add
  is already out).
- **A link to a `.torrent` (F8) has no "known now":** nothing of it is known until qBittorrent
  has downloaded it (D8), so it keeps coming and meanwhile.
- **The link's name is its `dn=`;** the parse names a nameless magnet by its hash, and that
  reads "no name in the link". No `tr=` reads "no trackers in the link". The library side says
  "not in your library" (C5's check sends a duplicate to Fig. 10 first, so "already in your
  library" shows only while that check waits for the first sync).
- **The guess reads "category guessed: films"** ("label guessed" on Deluge) with the dim
  "from its tracker, on the left"; a pick of the person's own takes it off the card as it
  takes the line under Category | Tags.
- **The seconds turn yellow at 60 in any phase that counts them,** not only at F4 (which
  starts at that minute).

Left open: whether the card's groups should fold away under a narrow window (they wrap today),
and what "known now" could say about a magnet's `xl=` size (the free line already uses it).

## C58 — Space by drive and by tracker (board 69, ruled 2026-12-03)

Board [69](69-space-by-drive-and-tracker.html), #315's part 2, SB1–SB11 all as recommended. Space
groups by folder, drive or tracker, each group showing its swarm health: the window's side of
C52's `omaseed space`, from the same sums. It builds on C32 D12 (the space display) and C52.

- **SB1 a.** The grouping is picked in the map's own line, "by folder · drive · tracker", by a
  click or `b` (cycles); also a block in the display tool's menu. One choice for the whole
  window, kept in state.json.
- **SB2 a.** Inside every group, the torrents, the largest first, for all three groupings, as by
  folder today; under 1 % of the group goes to the chips. Same keys (`j`/`k` block by block).
- **SB3 a.** A 6 px health strip under every group's name, its pieces as wide as their bytes, in
  any paint. A paint switch for the blocks, "paint state · health" in the map's line (`B`
  flips): state (today's, the default) or health; in health paint the line over the map gives
  the scope's split in words.
- **SB4 a.** Thin ends at 10 seeders, fixed, as `omaseed space`'s default; the legend says
  "thin: under 10". No setting.
- **SB5 a.** Six healths (C52 S4, S7): well seeded (whole, 10 or more) green at 18 % under a 2 px
  green line; thin (2 to 9) yellow the same way; alone (exactly 1, the person) red; no count
  (0) red and striped, its fact line carrying S7's hint (private "replaced?", public "no count");
  unknown (no count yet) the plain 8 % ground, no line; incomplete the downloading blue. Fact
  lines: "4.2 GB · 38 seeders", "8.0 GB · only you", "· not asked yet", "· 62 %".
- **SB6 a.** A click on a group's name goes to that place in the rail (the folder, the drive's
  heading, the tracker); Space stays the display. It is the way into a drive's folders.
- **SB7 a.** A click on a piece of a strip sets a filter word, `seeds:` + `well · thin · alone ·
  nocount · unknown · incomplete`, inside the group's place. The word works in rows and table
  too, and the palette offers it; `ctrl+a` then selects, with the action bar's guards. `esc` or
  the token's × clears it. Nothing is selected by the click.
- **SB8 a.** Under a drive's name, a second line: a bar of these torrents · not torrents · free,
  and "5.6 TB torrents · 0.9 TB not torrents · 1.4 TB free of 8 TB" (C52 S2's drive, after the
  path map), read off the UI thread at most once a minute. A drive omaseed can't see is the
  group `elsewhere`, its line "omaseed can't see this drive".
- **SB9 a.** "private" after a private tracker's name (a tracker is private when its torrents
  are), and the private hint on no-count blocks. The order stays by size.
- **SB10 a.** A torrent with several trackers sits under one, by C52 S3's rule (current tracker,
  else the first real host in the rail's order, else trackerless); the groups add up to the
  library and match `omaseed space` byte for byte.
- **SB11 a.** The sums are made in C++, one list per poll, by the code behind `omaseed space`:
  each group's key, title, bytes, count, health split (bytes and counts) and, for drives, size,
  free and not-torrents. QML lays out only the blocks it draws (#314's once-a-poll redraw kept);
  drives are read on a worker at most once a minute. Nothing per torrent in QML.

*The build calls in #349 for this board were ruled as built 2026-12-04.*

*Built (#315), step 2 (2026-12-04): the grouping, the switch and the strip.* Calls made in the
build, from the plan's settled open points:

- `spaceBy` is kept in state.json's `displays` beside the displays (`"spaceBy": "folder"`), one
  for the window; a state.json without it, or with a word this build doesn't know, reads folder.
- A tracker is **private** when every torrent grouped under it is (its private flag); the
  trackerless group never is. The word sits after the name, in magenta, as on the board.
- Before the first reading of the drives lands, Space by drive groups **by folder** and its
  line says "reading drives…". A folder new since the last reading (a torrent added to it) is
  read alone at the next poll; the whole reading stays at most once a minute, and only while
  Space shows by drive. A demo's drives are made up from the folder's first part, never read.
- A folder the path map leaves out, or that isn't itself here (only a parent is), is
  **elsewhere** (C52 S2), never the drive of its parent.
- **One group** has no frame (C32 D12): its strip sits under the cursor's line instead.
- `b` cycles folder → drive → tracker in space only; elsewhere the table leaves it unbound (the
  rail's fold stays `ctrl+b`). "move this folder…" shows only by folder.
- The legend's line names the six healths with a swatch each, then "thin: under 10", in every
  paint (the health paint itself is step 4).
- **SB2 b (assumed 2026-12-04, #352).** A group always draws its 8 largest torrents as blocks;
  the 1 % rule (C32 D12) decides only beyond them. Why: by drive or by tracker a group can be
  large and made of like-sized torrents, each under 1 % of it (a 38.9 GB drive whose largest was
  256 MB), and SB2 a then sent every one to the chips: a map with no blocks. One of those 8
  under 1 % of the group's own largest torrent stays a chip, so a speck beside a big one is a
  chip as before and a small group draws as it did. Diogo may change it (another count, or 1 %
  of the whole map instead of the group).

*Built (#315), step 3 (2026-12-04): the drive's second line (SB8).* Under a framed drive's
strip, a 14 px line (`Views/SpaceDriveLine`): a bar 38 % of the group's width (`Kit/DriveBar`:
torrents in the bright foreground, then not torrents in the dim one, the free rest the 8 % fill)
and the words; with one group, under the cursor's line beneath its strip. The head grows by the
line only by drive, so folder and tracker draw as before. A group no reading names (`elsewhere`)
says "omaseed can't see this drive", with no bar. `omaseed space` reads the same reading (C52's
step 3 note).

*Built (#315), step 4 (2026-12-04): the health paint (SB3, SB5).* Calls made in the build:

- `spacePaint` is kept in state.json's `displays` beside `spaceBy` (`"spacePaint": "state"`),
  one for the window; missing or unknown reads state. `OMASEED_DISPLAY` keeps it, as it keeps
  `spaceBy`.
- "· paint state · health" sits in the map's line after the grouping, a click each; `B` flips it
  in space only (its own row in the `?` sheet, after `b`). Not in the display menu.
- A block's health and its fact are the proxy's roles (`SpaceHealthRole`, `SpaceFactRole`), from
  SpaceSums::healthOf at 10 seeders, the health its group's split counts it under; the words are
  RowWords::spaceFact ("%n seeders" through C41). Incomplete says the percent done floored, so
  never "100 %". The private hint reads the torrent's own private flag, as `--group`'s does.
- In the health paint the legend's line becomes the scope's split: each health that holds bytes
  with its share rounded, "under 1 %" for a sliver, then "thin: under 10"; summed over the
  groups' splits (C++), so the line never moves the map. The strips are unchanged.
- No count's stripes are the board's: red at 22 %, 2 px, 7 px apart, over the red ground.

*Built (#315), step 5 (2026-12-04): the clicks into places and `seeds:` (SB6, SB7).* Calls made
in the build:

- `seeds:` takes the six words `well · thin · alone · nocount · unknown · incomplete`, each
  SpaceSums::healthOf() at 10 seeders (the blocks' SpaceHealthRole). Several make a set a
  torrent is in one of (it has one health); the set **ANDs** with `is:` and the other words.
  Only a whole word narrows: a part of one (`seeds:al`), even one only one word has, narrows
  nothing yet (unlike `is:`'s unique prefix: the words are short and the click types them
  whole); a word none starts with stays a query word. The palette offers one row per word
  after the `is:` rows, "show alone swarms…" (the legend's name; its detail `seeds:alone`),
  which types the word: a title with the token in it ("show seeds:unknown…") read, with the
  group's word, as a scattered match for other queries ("weekly").
- SB6: a place **replaces** the place and the question, as the rail does (folder, category,
  tag, tracker cleared, then the one set); Space is kept by setting it for the new place when
  that place would show another display. A folder goes to its save path; a tracker to its host
  (trackerless included); a drive to the **deepest rail row** (heading or folder) at or above
  all of the drive's save paths, under `/`; when the rail has none, the window stays and the
  status line says "no place in the rail for this drive". `elsewhere`'s name does nothing, nor
  does its strip.
- SB7: a strip's piece goes to that place, then puts `seeds:WORD` in the filter, replacing any
  `seeds:` word there and keeping the rest; the keys stay with the map, nothing is selected.
  The one-group strip under the cursor's line takes clicks too. `esc` (or the field's
  "× esc") clears the filter; the place stays.

## C59 — New placements: the rail on the right, the status line on top (board 70, ruled 2026-12-03)

Board [70](70-new-placements.html), #289, PL1–PL10 all as recommended. Two placements become
keys of C49's layout file. **Amends** C49 LY4 a (these two placements become keys; other new
placements stay out), C24 H2 and H15 (the rail on the left and the status line at the foot are
now the defaults, one of two sides each) and C32 D3, D9 and D14 (the rail's edge, tab, fold and
the mark's menu, the same on the inner edge whichever side it is). Built after #288's build, as
#289's own (PL10). Under the `omarchy` layout nothing is drawn differently.

- **PL1 a.** `rail.side: "right"` moves the rail to the window's right edge, still full height,
  the mark on top meeting the title bar's rule, settings at its foot. Its inner edge flips: the
  hairline, the fold tab (› folds, ‹ unfolds, the tooltip unchanged), the drag and its bounds
  (dragging left widens), the tooltips' side, the mark's menu (grows down and left), the
  servers' overlay. Its rows read as today (glyph, name, count, left to right; folder indents
  unchanged). Every face that has a rail draws it on that side; a skin never says a side.
- **PL2 a.** Details right with the rail right is list · details · rail: the rail keeps the
  window's edge, "right" still means right of the list, the folded "show details" column sits
  between list and rail. The split's grip and `<` `>` work as today.
- **PL3 a.** `h` and `l` follow the screen: with the rail right, `l` walks table → details → rail
  and `h` back; with no details column, `l` from the table goes to the rail. The seed console's
  `h` to the rail becomes `l`; in the rail `h` hands focus back. The `?` sheet's line reads in
  the order drawn, from the layout. KEYS.md: "left · right across the rail, table and details,
  in the order drawn". Every other key unchanged.
- **PL4 a.** The rail's side changes no number: the 520 px auto-fold (the pane counted), the hand
  fold that holds (C32 D9), and the details' auto dock (1100 px and 16:10, measured on the
  window).
- **PL5 a.** `statusLine: "top"` puts the status line as a second line under the title bar,
  beside the rail; the title bar still meets the mark. Same height, contents, order and four
  narrow steps; its hairline goes under it; it reads as a quiet band (the idle fill).
- **PL6 a.** Only the line moves: what it opens (the server palette, the alt-speed picker, a
  note's details) opens downward from it. The action bar and the docked notices stay at the
  list's foot (C32 D17).
- **PL7 a.** `speeds` keeps its two places and its give-way (C32 D2) with the line in either
  position; the keys are independent and every pair is valid.
- **PL8 a.** The file says `rail.side` (`"left"` default or `"right"`, inside the rail object)
  and a top-level `statusLine` (`"bottom"` default or `"top"`). Missing means the default; any
  other value is dropped with why (LY9). An older omaseed drops both as unknown and draws today's
  window; `version` stays 1. The schema and the skill's layouts page gain both.
- **PL9 a.** Two rows in Settings › Appearance › Arrangement that edit the layout file: Rail
  (left · right, "Which side of the window the rail sits on.") above Details panel, and Status
  line (bottom · top, "The server, the room and the sync: at the foot, or under the title bar.")
  above Speeds. The first edit on `omarchy` clones it to `mine` (LY3); the change draws at once.
  No shortcut.
- **PL10 a.** Built after #288 lands, as #289's own build: the frame drawing a side and the line
  on top, the keys, the two keys in the reader, schema, skill page, Settings rows and `check
  --layout`. Proved by a stage of the layouts walk (a layout with both keys in a box: library,
  seed, log, a narrow window, the alt-speed picker from the top, `h`/`l` walked) and visual
  baselines for both placements.

**Built for v0.28.0 (#289).** PL1–PL10 as ruled, with C49's build call 6. What the build settled:

- **`rail.side` is written after the rail's other keys**, not first as board 70's file shows;
  a reader takes the keys in any order.
- **An older omaseed** (v0.27) drops `statusLine` and `rail.side` as unknown keys, each with
  its why, and draws its own window, as PL8 a says; `version` stays 1.
- **The rail, its hairline and edge grip, the console's hairline and the status line are placed
  by `x` or `y`**, not by a left/right (top/bottom) anchor pair whose sides flip: a live `layout
  use` anchored both edges for a moment, and the size that set stayed once one let go, so the
  rail drew no rows. The layouts walk found it; `tst_MainWindow`'s live flips test it.
- **The MainView tests wait one turn (`wait(0)`)** after a layout edit before reading the
  focus: the view's startup state is a `Qt.callLater` that takes the keys home first.
- **`check --layout`'s picture is the same on every run:** the offscreen platform's pointer
  rests at (10, 10), and the window shown over it was entered there, the rail's mark hovered
  and its tooltip up 400 ms later, so a grab caught it or not by the machine's load. The check
  parks the pointer off every screen before a window shows.
- **Build call 6:** the keys layouts replaced (`general.showServersGroup`, `appearance`'s
  `speedsPlace`, `railWidth`, `detailsPlacement` and `addWindow`, `displays.library`, and a
  server table's `columns`, `columnOrder`, `columnWidths`, `detailsWidth`, `detailsHeight`)
  are no longer written; only the migration reads them. `speedsAlignment`, `uploadTrend` and
  `downloadTrend` are gone with their properties. A save rewrites its section without them,
  and a `displays` that still says the library's is rewritten with the run's first write.
- **The proof** is the layouts walk's stage 7 (`OMASEED_LAYOUTS_WALK_FROM=placements` alone).
  PL10 a's visual baselines for both placements wait for the repo's baselines to be remade
  (`.local/visual*`); the release's visual check compares against main's screens.

## C60 — When the drive is the bottleneck (board 71, ruled 2026-12-03)

Board [71](71-when-the-drive-is-the-bottleneck.html), #328 with #123 folded in, BZ1–BZ8 all as
recommended. omaseed measures the hard disks under active torrents and says on the status line
when one is saturated, why, and the ways out; the window changes nothing on its own. It settles
C17 D12 (BZ7; #123 closes with #328) and builds C44's drive reader, `DriveKind`, first (C44's P1
measurement unchanged). C54 is untouched.

- **BZ1 a.** Every drive under an active torrent's folder that omaseed sees is measured. Active:
  downloading (queued too), checking, moving or uploading; the folder is the save path, or the
  incomplete folder while downloading, through the path map. It is followed to its block device
  through partitions, dm-crypt, LVM and md (C44 P2's rule); if any disk below has
  `queue/rotational` 1, it is a hard disk. Busy is `io_ticks` from `/proc/diskstats`, read every
  5 s by the running app, with writes per second and MB/s from the same line. Only hard disks can
  be called saturated. Never a network share, never a server whose disks omaseed can't see.
  `OMASEED_TEST_ROTATIONAL` reads a loop image as a hard disk for walks.
- **BZ2 a.** Saturated from 90 % busy averaged over the last 30 s while at least one torrent
  downloads or checks there; cleared after 60 s under 70 %, or when nothing downloads or checks
  there. A drive busy only with seeding stays quiet.
- **BZ3 a.** A yellow word on the status line after the network's warning, with the drive's
  glyph: "FOLDER 98 % busy" (narrow: "disk 98 %" at step 2, the glyph alone at step 4). A click
  or hover opens a small card above it with the reason and the ways out. The ↓ speed takes a
  small yellow mark, its tooltip "slowed by FOLDER, 98 % busy". It goes when BZ2 clears it.
- **BZ4 a.** No desktop notice; the bar widget is unchanged.
- **BZ5 a.** The card says the drive by its folder (the save path's mount point as this machine
  sees it, never the model), how busy, what competes counted (downloading, checking with the size
  read, omaseed's moves to or from it, uploading), the queue's state in the engine's words, then
  the way out in one line. When omaseed's torrents are few and the drive is still busy: "omaseed's
  torrents use little of it; something else on this machine is busy there." Writes per second and
  MB/s go in a dim line and `--json`, not the sentence.
- **BZ6 a.** Two actions: "queue settings" opens Settings › ENGINE › Queue with the row lit
  (qBittorrent's Queue torrents and active, Transmission's download queue, Deluge's active
  downloading), and "show the N" filters the list to that drive's downloading torrents, all
  selected, so the existing `s` stops them. Nothing new changes the server.
- **BZ7 a.** While the server isn't answering (C17 D11's waiting) and its default save folder's
  drive is saturated by BZ2, the line adds "busy writing to FOLDER" (the hero, the rail's
  tooltip, the notice's body); the dim line keeps D11's seconds and adds "FOLDER 99 % busy".
  Otherwise D11's words exactly; never on unreachable.
- **BZ8 a.** `status --json` gains `drives[]` (each drive under an active torrent omaseed sees:
  folder, kind `hdd|ssd|unknown`, busy over 30 s, writesPerSecond, mbPerSecond, saturated per
  BZ2, and the counts downloading, checking, moving, uploading) and `whySlow`: null, or the
  saturated drive with the window's sentence, the counts, C54 QD4's queueing and `ways[]`
  (`queueing` with a suggested count, `stop-downloads` with the count). Plain status gives it
  one yellow "Slow: …" line and a "Way out: …" naming `do queueing` and `do stop`. A read
  (Reads in the Agents row); no new `do`.
- **BZ7 b.** (amended 2026-12-04, the maintainer's three follow-ups) No repeat. Where the
  headline "NAME isn't answering · busy writing to FOLDER" shows (the banner, the rail's
  tooltip, the notice's summary), the body under it does not say the drive again: it is D11's
  line minus its guess, "qBittorrent is running but hasn't replied for 16 s. omaseed keeps
  asking." ("It may be busy writing to its disk." stays replaced, not restored). The dim line
  keeps "waiting · N s · FOLDER 99 % busy". The notice's body follows the same rule, its title
  being the headline. `status`'s problem text for agents is read without a headline, so its
  line keeps "It is busy writing to FOLDER.".
- **BZ8 b.** (amended 2026-12-04) `whySlow.somethingElse` is ruled as built: when something else
  on this machine is the load, plain status's way out names no `do`; the way out is the card's
  words (wait, or find what is writing there). The `stop-downloads` way gains `hashes`: the
  torrents the window's "show the N" lists for that drive (the same source, `slowDrive`, from
  DriveWatch's last read), so an agent can pass them to `do stop`. At most 50; `torrents` stays
  the full count, and `"more": true` says the list was cut.

*Built (BZ7, BZ8, 2026-12-04):* BZ7's drive is the one DriveRead finds under the default save
folder (through the path map), named only while it is one of the drives watched and BZ2 calls
it saturated; the reads go on while the server is silent, on the torrents as the last poll left
them. `ErrorWords` takes it as `Subject::busyFolder`: a timeout's headline adds " · busy writing
to FOLDER", and its line drops D11's guess "It may be busy writing to its disk."; read without
the headline (`Subject::lineAlone`, status's problem) it says "It is busy writing to FOLDER."
instead (BZ7 b.); `waitingLine` adds " · FOLDER 99 % busy"; the rail's server
tooltip adds "busy writing to FOLDER". BZ8's entries follow the board's JSON: each drive's
counts are `torrents {downloading, checking, moving, uploading}`, `busy` is null before a
second reading, and the ways are `{way: "queueing", downloads}` and `{way: "stop-downloads",
torrents, hashes[, more]}` (BZ8 b.). `whySlow` also carries `busy` and `somethingElse` (BZ5's
"omaseed's torrents use little of it", where plain status's way out names no `do`; ruled by
BZ8 b.).

*The build calls in #349 for this board (FUSE and dm-crypt reading, a magnet's metadata, the count of 15, BZ5's quarter, BZ3's mark) were ruled as built 2026-12-04.*

## C61 — A copy already there (board 72, ruled 2026-12-03)

Board [72](72-a-copy-already-there.html), #330, FT1–FT8 all as recommended. A move that finds a
torrent's files already at the destination points the torrent at that copy, lets a recheck prove
it, and only then deletes the source copy, file by file. **Amends** C15 M8 and C16 (a file at the
target leaves a torrent out unless FT1 finds the whole torrent there; then it is this case, every
move, folder or selection, window or agent), C50 GT2's words (locate's "that's a move" refusal
adds what the move would find), C55 SF1 (splits-shared doesn't apply here, FT6) and C56 RF2,
RF6, RF7 (the source copy is deleted by RF2's rule; RF7's room counts these torrents as needing
none).

- **FT1 a.** A copy counts as already there when every wanted file is at its path below the
  destination at exactly its size, read on this machine, and the torrent is complete with every
  file at full size at the source (skipped files not required, GT2's find). Anything less leaves
  the torrent out, as today, naming the difference: `differs-at-destination` ("11 of 12 at their
  sizes; "NAME" is 212 MB there, 240 MB here"), `partly-at-destination` ("3 of its 9 files are
  there"), and `cannot-compare` where omaseed can't see that disk. `exists-at-destination` stays
  for a file there that is no candidate at all. An incomplete torrent keeps today's line.
- **FT2 a.** omaseed stops the torrent, re-points it at the destination without moving (locate's
  way on every engine), rechecks while stopped, and starts it again at 100 % if it was running.
  Nothing is copied: these torrents need no room and take no place in the waves (M12); their
  rechecks run smallest first as the engine's check queue allows.
- **FT3 a.** Each torrent alone, right after its own recheck: the gate is omaseed's own reading
  of the torrent at the destination, 100 %, not checking, no error. Then it deletes, at this
  machine's paths, only the torrent's listed files at the source, each only if still at its size
  noted in the plan and no torrent in the library owns that path (`FileOwnership`, read again
  then). Files no torrent owns under its folder stay and are named (RF2's kept); the folders left
  empty are removed, `rmdir` only, never the mount point or home (RF6, C15 M17). A file that
  changed size stays, and the summary says so. Assumed 2026-12-22 (#373): a source file goes only
  while its copy at the destination stays without it (`SecondCopy`). FROM and TO can be one
  folder under two names (a symlink, a bind mount, another case on exFAT, a pool and its drive);
  the files are then left, and the summary says "nothing deleted from FROM: it is the same folder
  under another name". The loose files' carry (C15 M17) holds to the same (#374).
- **FT4 a.** Deleted for good after the passing recheck, no trash, no 30-day keep. The sheet's
  line carries a tick "then delete their copies in FROM", on by default; unticked, the torrents
  are pointed and checked and the source copies left and listed. An agent says it with
  `--keep-source` (a plan line's `"keepSource": true`).
- **FT5 a.** Below 100 %, omaseed points the torrent back at the source and rechecks it there,
  starts it again if it ran, and leaves the destination's copy as found; the torrent gets C2
  D1's red block with the percentage and "download the rest there" (point it there again and let
  it fill; the source stays) and "show both folders". After a quit, a lost session or server, the
  job resumes as any move (C15 M13) and deletes only once omaseed reads the gate again (a cut
  recheck is started again). A torrent found pointed elsewhere, or removed, gets no delete; the
  summary says why. Assumed 2026-12-22 (#379): engines say 100 % after a cut check as after a
  passed one, so the check's pace tells them apart: it ended when what it still had to read fits
  in the time since the last poll. A small one never seen running (256 MB at most, or a bigger
  one twice in a row) ended between two polls. Nor does one reading tell a pace: a small one seen
  once, early, and over by the next poll is asked again, and ended if it does the same, unless one
  before it was read twice and cut with far to go: that pace is its own. After such a one, one never
  seen running counts only if that pace reads the whole of it between two polls. One that
  left early is asked again three times;
  with no telling after that it goes back as "couldn't be checked" and the source stays.
  Assumed 2026-12-22 (#378): the move isn't over, and the next one waits, until a short copy is
  home, rechecked and started; "end the move" waits for it too.
- **FT6 a.** The source copy stays while any torrent outside the move uses it (board 26's rule):
  the line says "its copy in FROM stays: NAME seeds it" (C56 RF4's words). Sharers in the same
  move each find the copy by FT1, and the source goes only when all have passed. No
  `splits-shared` here. A copy at the destination another torrent already owns is shared from
  then on, said in the line, never deleted by this.
- **FT7 a.** One ask, the move's own (the sheet's move button; for an agent the Moves line, off ·
  ask). The sheet gets one accent line for the case with FT4's tick, and the left-out line names
  each difference. An agent's ask says it in one sentence with the bytes. A plan's window adds a
  group "Use the copies in TO · N", a box per torrent, summed once ("points 100 torrents at the
  copies there, rechecks each, then deletes their 1,240 files (812 GB) from FROM, each once it
  checks. Files no torrent owns stay."). `--dry-run` lists them as `copies[]` (hash, name, from,
  files, bytes, `deletes`, `keeps[]`, `sharedWith[]`), with `keepSource`; the left-out ones go in
  `failed[]` with their codes. The call returns at the re-point; `omaseed moves` tells the end.
- **FT8 a.** Said as a move, its own kind of landing. The band counts copies beside the moved
  ("copies: 2 of 4 checked, 1 checking") and the summary the bytes deleted; the row reads checking
  while it checks. The story: "Moved to TO", detail "used the copy already there, checked 100 % ·
  its 12 files (3.4 GB) deleted from FROM" (and "· by an agent"); a "Checking in TO" line before
  it. The journal one line per torrent in the same words; `omaseed moves` marks the record `used:
  copy`. Move back (C16 L11) is an ordinary move back; a kept source copy makes it this case.

*The build calls in #349 for this board (automatic management left off after a copy, a move back restoring it; the saved job's file lists) were ruled as built 2026-12-04.*

## C62 — What a crossing can't carry (board 73, ruled 2026-12-03)

Board [73](73-what-a-crossing-cant-carry.html), #257 and #259, XC1–XC5 all as recommended (XC2
is b). Into Transmission, v2-only torrents and hybrids whose padding repeats a name are refused,
and other hybrids of several files check short with no peers (board 73 §1, measured on
Transmission 4.1.4 and Deluge 2.2.0); Deluge takes them all, so it gets no new line. **Amends**
C40 X5 (three new can't-be-kept kinds, Transmission only, and the block's order; it still never
blocks an import), C40's "nothing on disk moves" (XC2: an import into Transmission may add
zero-filled padding files a torrent names; X8 stands, the source is never changed) and C9 D7
(XC5). The rest of #259 is work, listed in board 73 §5.

- **XC1 a.** Two new can't-be-kept lines on the import sheet, counted from each `.torrent`: "N
  can't be added: Transmission reads no v2-only torrent, nor a hybrid whose padding repeats a
  name" (red mark: they stay on the source only, and the "to import" count drops them), and "N
  are hybrids of several files…" (yellow, its words per XC2). The refused ones are left out of
  the add. The result repeats both, by name, never as Not done errors. `LibraryCrossing::losses`
  gains the two kinds; the `.torrent` parse gains the padding names.
- **XC2 b.** omaseed writes the padding files, then the check passes. Only where it sees the
  torrent's folder (local, or a path map, C14 E11); only the files the `.torrent` names under its
  own top folder's `.pad/`, each the size its name says, all zeros, sparse where the file system
  allows. Never overwrites: a `.pad/` file already there of another size or with data leaves
  that torrent stopped and short, as below. Written before its check, said on the sheet first
  with their total size. Where omaseed can't see the folder, the torrent is left stopped short of
  100 %, the sheet and result saying why and that starting it fetches the pieces from peers. On a
  later crossing back to a qBittorrent the `.pad/` files are files no torrent owns (C56 RF1 lists
  them; RF2's delete keeps them).
- **XC3 a.** The can't-be-kept lines go by weight: torrents that can't be added, then torrents
  that stay stopped or get padding, then names left behind, then the settings with no counterpart
  in today's order (seeding-time limit, idle limit, the limit's action, automatic management,
  incomplete folder).
- **XC4 a.** A torrent saved without its top folder stays as now on Transmission: added, left
  stopped, named in the result. New: a can't-be-kept line first, "N are saved without their top
  folder: Transmission keeps one, so they stay stopped" (counted from the record's layout and
  the `.torrent`). The way out stays the person's: put the files in a folder named as the
  torrent, then locate it there (C50). No add-into-the-parent rename.
- **XC5 a.** With no path map to start from, the one save-path row comes from the folder most of
  the file's torrents are in when no torrent is under the file's default save path; from the
  default when some are. Every engine.

*The build calls in #349 for this board were ruled as built 2026-12-04.*

**Built (#257).** XC1–XC4: `TorrentShapes` reads every `.torrent`'s shape in one pass, on the
thread pool beside the server's read, only into a Transmission from another engine's file;
`LibraryCrossing::losses` counts the four kinds from it, and `PaddingFiles` writes the pads
(checked all before any is written, created new and sized without data, so sparse). What the
build settled:

- The sheet's lines are `{text, mark}`: red only for "can't be added", yellow for the rest. The
  plan gains a dim "left out, see below" row for them, and the "to import" count drops them.
- The padded and short lines are counted with the run's own view of the folder (the rows' save
  path through the path map, `FreeSpace::localPathFor`), and `torrentsImportLosses(rows)`
  recounts them as a row changes (#349). The sheet reads no pad file: a conflict shows only in
  the result.
- The result says, by name: "N weren't sent…", "N hybrids got their padding written (zeros,
  SIZE, sparse)…", "N hybrids stay stopped short of 100 %…" (a conflicting pad file, or a folder
  out of sight), and "N are saved without their top folder…" in place of "not where the file
  says" for those. The X5 lines the run counts follow, as before. None of them is a Not done.
- A run cut off between a short hybrid's add and its follow-ups resumes it without its hold, but
  a short torrent is never started anyway (a start needs a complete check), so nothing changes;
  only the resumed result no longer names it as short.

**Built (#259) XC5.** `TorrentsImportPlan::firstRowFrom` gives the row's `from` when `prefill`
makes no row: the file's default when any record's save path is under it (at a folder boundary:
`/data/films` is under `/data`, `/data-old` is not); otherwise the save path most records have,
read exactly (trailing `/` aside), not a parent several share; a tie goes to the first in file
order. A file with no record keeps the default.

*Amended by C64 (2026-12-07): XC3's order gains the ".part" line after the stay-stopped and
padding lines, before names left behind.*

## C63 — Tests never wear a drive for nothing (ruled 2026-12-04)

The maintainer's ruling, from #328's B1: a builder made a drive look saturated by running synced
writers on this machine's NVMe for minutes, and board 71's walk would have done it on every run.

- **W1.** A test, walk or script writes to a real drive only what its check is about (a file
  moved, a `.torrent` exported, a setting saved). Never load for its own sake.
- **W2.** Load is faked. A busy or saturated disk is played from RAM: `OMASEED_TEST_DISKSTATS`
  names a file read instead of `/proc/diskstats` (`DriveKind::Sources`), written by
  `scripts/dev/fake-diskstats.py`, which refuses any folder that is not a tmpfs;
  `OMASEED_TEST_ROTATIONAL` names its device as a hard disk. `app-box.sh` passes both through.
- **W3.** Filler that only takes room goes on a tmpfs or is sparse.
- **W4.** The app itself writes only when something changed (the move file on a change of
  state, the week every 5 min at most, the bar's status file in `$XDG_RUNTIME_DIR`); a new
  periodic write needs the same care.

## C64 — A crossing keeps the library's file names (#354, ruled 2026-12-07)

The maintainer's ruling on #354: option (b) with (a)'s line as its reason, and the build's six
questions as recommended. **Amends** C62 (a new line in XC3's order) and C40 X6 (an import into
Transmission may turn one session setting off for its length). Measured on Transmission 4.1.4:
`rename-partial-files` renames a file `NAME.part` at a check, by the setting at that moment (the
check a paused add gets by itself included); a switch, a start, a restart or a move renames
nothing; a check with the setting off names them back; the setting is the daemon's only (no
per-torrent key) and persists.

- **PN1.** Into a Transmission from another engine's file, when its `rename-partial-files` is
  on and N of the torrents will stay short of 100 %, the sheet says, yellow, after the
  stay-stopped lines: "N will stay short of 100 %: Transmission names their unfinished files
  .part, and SOURCE would then no longer find them", with a switch **keep their names**, **on**
  by default. Counted: torrents unfinished at export, and hybrids whose padding can't be written
  (folder out of sight). Not counted: a torrent saved without its top folder (Transmission finds
  none of its files, so renames none), links, padded hybrids (complete once padded) and skipped
  files; the switch, once on, covers the whole run, so a padding conflict or a partly-present
  skipped file keeps its name too.
- **PN2.** On, the run turns the setting off before its first add, records that in the import
  journal, and turns it back on once none of its torrents is checking, only if it is still
  off. Cut off before that, it stays off, the journal says so, and omaseed turns it back on at
  its next look once nothing on the daemon is checking. Never left changed without a line.
  Off, the line stays as a warning and the run doesn't touch the setting.
- **PN3.** The result says which happened: back on (and that a recheck while it is on names
  them .part again, Settings › Transmission › Downloads and files), still off and why, turned
  on by someone else meanwhile, or couldn't be turned off. None is a Not done. The Settings row
  shows the daemon's value as it is, with nothing extra while an import holds it off.
- **PN4.** Not covered: links (checked later, with the setting on), another client's
  downloads during the import (written without .part), and a later recheck of a short torrent
  with the setting on. A library already renamed by an earlier crossing (off + a recheck names
  the files back) is #361, not this build.

**Built (#354).** `LibraryCrossing::LossKind::PartialNames` counts PN1's torrents after
`NoTopFolder`, only into a Transmission from another engine and only when the caller reads the
setting on. What the build settled:

- The sheet's read of the server gains a fourth read on a Transmission,
  `rename_partial_files`; a journal of ours holding it off counts as on, and so does an unread
  setting (the run reads it again before it turns anything off). The line's map carries
  `toggle: "keepNames"`; the sheet draws the switch (`keepNamesSwitch`) at its end, in its tab
  cycle, and the choice sends `keepNames` only when the line is shown.
- `TransmissionTorrentsImport` asks `rename_partial_files` with step 0's `session_get`, turns
  it off and saves the journal's `partialNames {was, at}` before the first add; a resumed run
  keeps the journal's `was`. With "leave them stopped" it still waits out the checks
  Transmission runs by itself before putting the setting back. A refused `session_set` goes on
  (NotTurnedOff); someone turning it on meanwhile is left alone (ChangedMeanwhile). A cut-off
  run asks once whether any of its torrents still checks; none, it puts the setting back.
- A journal holding only `partialNames` is kept; `putBackPartialNames()` runs at the next look
  at the journal once nothing on the daemon checks, and one outcome strip says "Transmission's
  Add .part to unfinished files is on again (it was off for an import)".
- The result's N is the torrents the run added that end short (`Outcome::shortNamed`), a
  padding conflict included, so it can be more than the sheet's count (the walk: 1 on the sheet,
  2 in the result, Hybrid Held's conflict the second).
- Checked live on the Transmission playground (`tst_transmissiontorrentsimport_live`, KiB data in
  `/dev/shm`) and in `backup-walk.sh` FROM=hybrids, whose sixth torrent is exported at 50 %.
  The walk found that Transmission 4.1's own check on a paused add takes files last written
  more than a few seconds before as whole, so an unfinished torrent reads 100 % there until
  omaseed asks a check of its own (#363); the walk's short torrent that keeps its names is
  Hybrid Held.

## C65 — Every torrent a crossing adds to Transmission is checked (#363, ruled 2026-12-07)

The maintainer left the call to the agent. **Amends** C40 X6 ("Transmission's own check on add
counts, one more is asked after a rename"). Measured on Transmission 4.1.4 (#363): its own check
on a paused add hashes nothing when the files on disk were last written more than a few seconds
before the add and takes every piece as present; added within a second of the write, a torrent
with half its bytes wrong read 50 %, added 6 s or 15 s after, 100 %, and `torrent_verify` then
gave 50 %. A library's files are always older than that, so every unfinished torrent crossing
into Transmission read complete, and "start the complete ones" could start it seeding bytes that
aren't the torrent's.

- **VC1.** Every torrent an import adds to Transmission with its .torrent gets an explicit
  `torrent_verify`, once its renames are in, complete in the file or not, whatever the sheet's
  Then choice ("check files, start the complete ones" or "leave them stopped"). One per torrent:
  a renamed torrent's check is the same one. Links are excluded: they have nothing to check
  until their details come, and are then checked as C40 X7 says.
- **VC2.** "Start the complete ones" reads that check: only a torrent it finds complete starts,
  and the result's counts read its percent.
- **VC3.** C64's hold covers these checks: the setting goes back on only once none of the run's
  torrents is checking or waiting to check, "leave them stopped" included. A run cut off between
  a torrent's add and its check asks that check when it is resumed.
- **Why the cost is fine.** A check only reads: the library is read once more on import, nothing
  is written.

**Built (#363).** `TransmissionTorrentsImport::followUps` asks `torrent_verify` for every
torrent after its names, links only in `finishLinks` with "check files"; a journal stage `added`
(added, not yet checked) gets its check on resume. Checked by the unit tests (the fake daemon's
add-time check reads every piece present, as 4.1's does), live on the playground with an
unfinished torrent whose files are aged with `os.utime`, and in `backup-walk.sh` FROM=hybrids,
where Half Done (exported at 50 %) now reads 50 % on Transmission, stopped, its names kept.

## C66 — A library leaving Transmission gets its .part names back (#361, ruled 2026-12-08)

The maintainer's ruling on #361: option (b), as recommended; no board. **Extends** C64 to the
way out of Transmission. With `rename-partial-files` on (Transmission's default), every check
names a torrent's unfinished files `NAME.part`, and qBittorrent and Deluge look only for `NAME`:
a torrent that leaves Transmission short of 100 % downloads again from nothing in its new
client, and its `.part` files stay behind. Not only libraries an older omaseed crossed into
Transmission: any Transmission used as it comes, with unfinished downloads.

- **PB1.** Exporting a Transmission's torrents with N of them short of 100 %, the export says
  so, with a switch **name unfinished files back**, **on** by default. N counts the short
  torrents; where omaseed sees the disks it counts those with a `NAME.part` file instead. With
  the setting off the switch is still offered (files keep a `.part` name from an earlier check
  until the next one).
- **PB2.** On, the run does what C64 PN2 does on the way in: turns the setting off before its
  first check and records that in the job's journal, asks a `torrent_verify` for those N only
  (Transmission names their files back), then turns the setting back on once none of them is
  checking, only if it is still off. Cut off before that, the next look puts it back, as PN2
  says. Never left changed without a line. Off, the line stays as a warning and the run touches
  nothing.
- **PB3.** omaseed writes no file itself: Transmission renames them. A check only reads, and
  Transmission finds a file under either name, so it goes on working with the library. The
  cost: those N pause while they are checked.
- **PB4.** The result says which happened, as C64 PN3 does.
- **Not now (c).** Renaming `NAME.part` to `NAME` on disk at import into qBittorrent or Deluge,
  for a library whose Transmission is gone: only if someone meets it. It needs the disks in
  sight and writes in the person's folders outside any client.

**Built (#361).** `TransmissionTorrentsExport` holds the core (`partialFiles` for the count,
`setNameBack` for the run), the App's `refreshTorrentsPartial` and `exportTorrents(path,
nameBack)` the rest, and the Backup pane draws the line (`engineNameBackLine`) with its switch
(`engineNameBackSwitch`) at its end, in the modal's cursor rows between export and import. What
the build settled:

- **What counts as seen.** A torrent is seen when its own download folder maps to this machine
  (the server's path map, and omaseed seeing the daemon's disks, C14 E11); a `NAME.part` under
  the daemon's incomplete folder counts either way. A short torrent not seen is counted and
  checked all the same, so N is the torrents with a `.part` file plus the unseen short ones,
  and the line then says "are short of 100 %: Transmission may have named…" instead of "have
  unfinished files named .part".
- An export of some torrents only (C50 GT6) checks only those.
- **The hold is the import's.** The setting held off is said in the same journal as C64's,
  `partialNames {was, at}`, and the shared helper `TransmissionPartialNames` (`putBack`,
  `isChecking`) serves import and export alike. An old hold in the journal with the daemon
  reading off: nothing is turned off, the checks run, and the setting is put back once every
  torrent is done (`all`); a stale hold with the daemon reading on: turned off and held the
  normal way. The put-back strip's words became "Transmission's Add .part to unfinished files
  is on again (it was off while omaseed checked files)".
- Any `session_set` error is NotTurnedOff, and the checks still run.
- A stop or a failure while the setting is held asks once whether anything still checks: none,
  it goes back on and the journal is cleared; else StillOff, the journal keeps it and the next
  look (`putBackPartialNames`) puts it back.
- A torrent never seen checking counts as done after 3 quiet polls, as the import's.
- The pane's count is asked with the files' reach (each time the pane shows), after a name-back
  export, and again when omaseed comes to see the daemon's disks or stops seeing them (the walk
  found a pane opened right after a start counting every torrent as unseen); never per poll.
- With the switch off the result repeats the warning sentence ("N may have unfinished files
  named .part: qBittorrent or Deluge would not find them.").
- Checked by the unit, App and QML tests, live on the playground
  (`tst_transmissiontorrentsexport_live`, KiB data in RAM), and in `backup-walk.sh`
  FROM=partback: two short torrents of its own in RAM, named `.part` by a verify; the pane's
  line counting 2 and the switch on; the export's result naming them back with the setting off
  while checked and on again; on disk no `.part` left, the daemon's setting on, both still 50 %,
  the journal holding no hold; then the switch off: the warning repeated and nothing renamed.

## C67 — The widget: omaseed's menu under the mouse (#367, ruled 2026-12-08)

Board [74](74-the-widget-under-the-mouse.html), WT1–WT11 all as recommended. Settled before the
board, in the conversation that drew it: the widget's focus is the speed mode; its popup is
Omarchy's Trigger › Torrents (C36) under the mouse; needs you is the exception; it is drawn in
omaseed's skin; one torrent's fixes and an agent's ask stay in the window. **Amends** docs/20
C3, N2, I1–I7, Round 4 and §2's error square; C32 D8's "the bar widget's row stays the flip";
C4 D12 is kept (the square's outline still names the mode).

- **WT1 a.** The popup's first block: ↓ ↑, then Normal · Turtle · Burst as three segments with
  each preset's limits, the one in force lit (turtle yellow, burst green), and one line saying
  when it ends and who chose it (the schedule or by hand, and what a burst hands back to). A
  click goes through `PickAltSpeed` and sends C36 M9's notice. Dimmed and inert while the
  server doesn't answer.
- **WT2 a.** A click on Burst starts it at once for the server's burst length; while it runs,
  chips 30 min · 1 h · until I stop it move its end, counted from now, without saving a new
  default (`PickAltSpeedFor`).
- **WT3 a.** `1` `2` `3` pick in the popup; `A` and the middle click flip the last pick, as
  before; scrolling over the mark still does nothing.
- **WT4 a.** Under the speed block, the launcher's rows in its order and words: Pause Torrents /
  Resume Torrents · N held (C36 M10), Add Torrent (its detail what is ready: today's .torrent
  files, a magnet on the clipboard; it opens the add window through `OpenAddSheet`, as `ctrl+v`
  does with what is pasted), Search Torrents, Settings. Open omaseed and the server line's ▾ in
  the head; ⋯ goes; widget settings and quit omaseed at the foot.
- **WT5 a.** Below: needs you only while anything does (up to 3, then "and N more in omaseed ›"),
  arriving (up to 3 downloads fastest first, plus moves and rechecks as rows), landed today (up
  to 3); each hidden while empty, one line when all are. Your share, Keeping alive, the hour of
  upload and today's top seeders leave the popup.
- **WT6 a.** A needs-you row shows its cause in the rows display's words; ↵ or a click raises
  omaseed on it (`ShowTorrent`).
- **WT7 a.** An open agent's ask is a band at the popup's top, in the ask window's words with its
  wait; ↵ brings that window forward (`ActivateAction("ask")`). Never allow or refuse there.
- **WT8 a.** A small count at the mark's corner while anything needs you ("?" in the accent while
  an ask waits); the square keeps the mode's outline and turns urgent only for needs you. No
  blinking, no reflow. Option `showBadge`, default on.
- **WT9 a.** The status file names the skin in force and its `skin.json`; the widget reads that
  file with the app's rules (unknown keys ignored, a broken file drawn as Omarchy) for the
  tokens a popup needs. Colours stay the theme's (C4).
- **WT10 a.** Status file **v3**: `alt.limits` (off, turtle, burst), `alt.burstMinutes`,
  `alt.then`, `sentence`, `needsYou`, `arriving`, `landed`, `ask`, `skin` added; `share`,
  `uploadHour`, `week`, `alive`, `topSeeders`, `active`, `recent` removed, in one commit with the
  widget. New on the bus: `PickAltSpeedFor(s kind, i minutes)` and the action `ask`. Omarchy's
  menu row's fields (`server.reachable`, `alt.pick`, `paused.count`) stay.
- **WT11 a.** `wakeOnError` becomes `wakeOnNeedsYou`, default on; an ask wakes the rail too; a
  saved `wakeOnError` is read as the new key. `rareSeeds` goes; `recentCount` becomes
  `landedCount`.
- Keys: `1` `2` `3`, `A`, `p` (pause or resume, global), `a` / `ctrl+v`, `/`, `,` (omaseed's
  settings; `shift ,` the widget's), `j` `k` `↵` `s`, `n`, `o` `r` `ctrl+s` `tab` `esc`.
  Gone: `ctrl+.`, `b`, `x`, `m`, `shift ↵`, `space`, `z`.
- Built in the board's §9 order; the speed block (steps 1–2) ships on its own first.
- WT9 as built: a built-in skin has no file on disk, so omaseed writes the skin it draws,
  resolved (built-in, user, or Omarchy's for a broken one), to `$XDG_RUNTIME_DIR/omaseed/skin.json`
  (0600, atomic, at start and on a change, removed on a clean quit), and `skin.path` names it.
- Amended 2026-12-08 by the maintainer after trying it: equal-height segments, ↓ over ↑ always;
  the widget's settings as a gear beside open omaseed (the foot keeps quit); every block folds
  from its head, remembered, with a one-line summary. (`space` and `z` come back for the folds;
  the folds are `folds.json` again, beside the widget's state.) Then the key lines under the
  foot are hidden by default behind a "keys" button and `?` (remembered in `folds.json` as
  `keys`), ↵ has one word ("press") so they never re-wrap with the cursor, and quit omaseed is a
  button, the last `j` `k` stop, beside "keys" in a one-row foot.

## C68 — Whose file it is, by where it really is (#397, #376; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29. **Amends** board 26's "paths are compared as the
server writes them" and C56 RF2.

- **FP1.** Where this machine sees the server's disks (C14 E11), ownership compares paths as text
  **and** by where the folders really are (`core::FilePlaces`): symlinks followed, a bind mount or a
  btrfs subvolume by its filesystem and folder there. Either match counts, so the disk only ever
  adds a sharer. Where the disks can't be seen, text alone, as before.
- **FP2.** A pool (mergerfs, overlay) or a network mount shows another drive's files under a device
  of its own: only the files at stake are looked for on its other side, by name, and only when a
  save folder is on such a mount. Two hard links in different folders stay two files.
- **FP3.** Folders are read, never every torrent's files: a link in place of a single file, or deeper
  in a torrent's folder than its top, isn't followed (cross-seed's symlink mode).
- **FP4.** A check that isn't in holds the delete's confirm, and it goes on by itself when nothing is
  shared; a list the server didn't give blocks a delete with files, a selection's move, a category
  change and automatic management, and says so. An agent gets `failed` (C53 DF3).
- **FP5.** At the delete itself, a torrent whose own file another one uses is deleted by omaseed file
  by file (RF2), those files kept; where omaseed can't see the disks, or a torrent without a
  folder of its own beside it has no readable list, it is left alone and said.
  A torrent left alone counts as outside the delete for the others in it (assumed 2026-12-22, #376).
- **FP6.** While a list that could name them can't be read, no file in a moved folder counts as
  loose.
- **FP7** (#377). The carry trusts no list read before it was wanted, nor the sheet's dry run alone:
  it reads the lists that could name a file there and walks again, and what a torrent uses by then
  stays ("a torrent uses it"). A list that fails is asked three times, on the server's next answers;
  then nothing is carried. After a restart it waits for the server's first answer. The sheet reads
  a list again once it is a minute old, as it does the folder.
- **FP8** (#388). A carry to another drive removes a file only once its new name is on disk there. A
  temporary copy found without its source is put in place only with the size and the time the dry
  run noted: the copy is given that time last, once it is on disk and read back. Any other is
  left there and named, never deleted.
- **FP9** (#398). "Free the space…" (C17 D3) and adding again go by FP1 and FP2 too, with the skipped
  files that hold space at stake; the free reads the files' priorities again after it. So does
  `omaseed files`.
- **FP10** (#389). In an agent's plan, who uses which files is also asked of the library as the other
  lines leave it: a `delete` or `move` line that would take the files a `locate` (anywhere in the
  plan) or an earlier `move` points a torrent at is refused at the check (`shares-files`,
  `splits-shared`). At its turn such a line waits until the server says every torrent the plan
  located is where it was pointed, or fails after 15 s.
- **FP11** (#389, C50 GT1, GT2). `do remove` counts NAME.!qB and NAME.part as NAME on every engine.
  `do locate` finds an unfinished file by such a name only where a recheck would: `.part` on
  Transmission, `.!qB` on qBittorrent while its setting is on, neither on Deluge.

## C69 — Adding again: nothing goes before it can come back (#389; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29, but
AA1's export (C85 RC6: it leaves that torrent out). **Amends** C17 D3 and C29.

- **AA1.** An exported `.torrent` counts only when it parses and its hash is the torrent's.
  "Add it again" stops before it removes anything ("its .torrent came damaged"); a torrents export
  fails whole ("NAME's .torrent came damaged"), as for any other answer it can't get, rather than
  write a file that couldn't bring that torrent back.
- **AA2.** Before the remove, the torrent goes into the removed folder (C50 GT6's, 30 days), and
  leaves it once it is back. If it doesn't come back, the outcome strip says so with GT6's `add
  back`; after a crash it is in the same `add back…` of the Agents row. No other notice at start.
  Without that copy on disk nothing is removed.
- **AA3.** An answer lost on the way to a remove or an add doesn't end it: the torrents list says
  whether it went through. A switch to another server does, and nothing is sent to the other one.
- **AA4.** What goes while the torrent is away is planned when it is confirmed, never taken from an
  earlier sheet, and a file wanted again by the remove stays (C30 F16).

## C70 — An action belongs to the server it began on (#385; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29, but
SS2's name (C85 RC5).

- **SS1.** An action never carries on against another server. What works in steps (an agent's ask or
  plan, a check then a delete, a job that polls) holds the server session it began in
  (`core/ServerSession.hpp`) and looks at it before each step; once it is over nothing more is sent
  and nothing more is deleted, and it says so. What the server had already done stays done, and a
  delete it has answered OK still finishes that torrent's own files.
- **SS2.** A session ends at a switch, when the server is removed, and at any edit of the current
  server but a new name alone (C85 RC5), its login alone included: an edit cancels what is in flight
  and reads the list again, and the address may now be another machine. Going back to the first
  server begins a new session, so an action isn't taken up again. What omaseed keeps for a server
  across restarts goes by the server, not by the session. A torrent "Free the space…" stopped is kept so
  too, and starts again there (C96 PT5).
- **SS3.** An agent's ask closes when its server is left, and the call, or a plan that is running,
  answers `not-current` ("The server was switched or edited before this ran on NAME: not done."): an
  allow given then would have nothing to run on.
- **SS4.** What the window has open about the server's torrents, folders or limits (a confirm, a
  sheet, a palette, a menu) closes when the server is left, one list in `MainView.qml`; nothing is
  carried to the other server's torrents of the same hash. The add and create sheets follow the
  switch as before (docs/33 D14). A delete with files is refused while the server's list isn't in.
  Settings stays open and follows; an import sheet in it, or a change of the server's settings
  waiting for its confirm, closes.
- **SS5** (C50 GT6). An answer that never came, lost on the way or dropped by a switch, says nothing of
  what the server did. An agent's remove that ends so is said to have failed, and what was kept of the
  torrent stays its 30 days in the Agents row's `add back…`; only a refusal drops it. It may then
  list a torrent that is still on the server.
- **SS6.** An export or an import, of torrents or of settings, ends with its server, as "stop" ends
  it: it doesn't hold the switch back, nor carry on out of sight. An export writes no file. A
  torrents import's journal stays (C9), under its server, so the same file finishes it there; a
  Transmission's `Add .part to unfinished files` held off (C64, C66) goes back on at the next look
  once that server is on show again.
- **SS7.** A move accepted but still waiting for its torrents' file lists is not kept for later: it
  ends with its server, and the strip on the next one says so ("Big Film didn't move", "the server
  was switched"). One already started stays in its own server's journal, as before. A failed move's
  rechecks one by one end the same way, said beside it: "Rechecking after the move ended with 2 left".
- **SS8.** SS4's add sheet follows the switch only until its add is pressed. An add waiting for its
  file list (#193) ends with its server and is said as failed; the sheet, if still open, keeps what
  was typed, now for the server on show. The steps after an add (names, file choices, start) end
  the same way, and the torrent stays stopped where it was added.
- **SS9.** A file selection held for its 3 s (C17 D5) is dropped when its server is left, not sent on
  the way out: the switch would cut that request anyway. The footer says it wasn't sent.

## C71 — Several added at once and some of them refused (#380, #387; assumed 2026-12-22, ruled 2026-12-29)

The add counts as failed in the sheet, not as done: it stays open in red with every row, and the
ones that went in turn into "in the library · left out" with the next poll, so pressing add again
sends the rest alone. The notice says the one left out by name ("NAME wasn't added"), or how many
("Not added: 2 of 5 torrents"), then why, or that the engine doesn't say, and "The rest are on
SERVER." A link has no hash before its metadata, so one that went in is not left out of the list.
On Transmission and Deluge, one already on the server isn't counted as refused; when nothing new went
in, the refusal is the answer, as it was.

## C72 — A magnet's add on Deluge (#382, #392; assumed 2026-12-22, ruled 2026-12-29)

- **ST1** (C5 D5). Deluge can't stop a torrent when its metadata comes, and a paused magnet never gets
  it. "Add stopped" before the list is in adds it paused, so nothing downloads unasked; its list
  comes once it is started, and the sheet's line says so on Deluge. omaseed doesn't watch for the
  metadata to stop it then: part of it would download first, and all of it if omaseed quit.
- **ST2** (K26). File choices on a magnet go with its list: Deluge keeps `file_priorities` on
  `core.add_torrent_magnet` and shows them, but never applies them. The magnet is added as the
  `.torrent` its looked-up info makes, its trackers in it, rather than added and corrected once
  the metadata is in: nothing unticked starts in between, and nothing depends on omaseed being
  there. With the list gone it is looked up again (#44's way); if that fails, the magnet is added
  stopped (ST1), stays so, and the footer says the choices weren't set.
- **ST3.** Any magnet whose list omaseed has looked up is added that way, choices or not: added
  stopped it has its files at once, so new names go on (#392) and the Files tab can choose.
  The list is its hash's, whichever text of the magnet asked for it (#408; assumed 2026-12-29).

## C73 — One number per file, whatever the engine counts (#383, #386; assumed 2026-12-22, ruled 2026-12-29)

Settled on Transmission 4.1, Deluge 2.2 and qBittorrent 5.3 (`scripts/dev/research/383-padding-indexes`):
qBittorrent leaves BEP-47 padding out of its lists and numbers; Transmission and Deluge count it,
in the info's order; Deluge also pads a v2-only torrent, whose info names none, after each file that
doesn't end on a piece. Transmission takes file choices by number; Deluge takes a list of its own
length and drops any other without a word.

- **FN1.** omaseed's number for a file is qBittorrent's, everywhere: the add sheet, an export's
  records. `FileNumbers` (in `TorrentFile::numbers`) is the one map to an engine's own list.
- **FN2.** An export pairs the engine's names with the `.torrent`'s only when there is one for each
  file. Otherwise it writes no rename: a guessed one moves the person's file on import. A link's
  padding has no `.torrent` to tell it by, so it goes by its name (`.pad/<size>`).
- **FN3.** A file from an older omaseed is read as it was meant where that can be told: priorities as
  long as the engine's list lose the padding's. Once one of a torrent's renames is to a padding's
  name, all of them are dropped, as each is some other entry's name; the result says so only when a
  file had really been renamed. Priorities that fit neither count are dropped and said.
- **FN4** (completes C62 XC2). On an import, a torrent's padding follows its renamed top folder;
  left behind, Transmission had one folder to turn into two, and the torrent stayed under its old
  name.
- **FN5** (#386). Padding takes the choice of the file before it, in an add, an import and the Files
  tab. It fills that file's last piece: left wanted beside a skipped file, it has Transmission
  download the piece and count it missing. On Deluge it changes nothing.
- **FN6** (#386). Padding in a `.torrent` is what libtorrent takes for it, as qBittorrent then hides
  it: `attr` with `p`, or `_____padding_file_` anywhere in the path (BitComet's, with no `attr`).
  A `.pad/` folder without `attr` is files. BitComet's is written for a Transmission as a hybrid's
  is (C62 XC2): qBittorrent never had it on disk.

## C74 — What an import may take for its own (#384, #387; assumed 2026-12-22, ruled 2026-12-29)

- **IM1** (completes C9, #384). Settled on qBittorrent 5.3: automatic management turned on for a
  complete torrent not checked yet moves its files into the incomplete folder its category has or
  inherits, and the check then brings them back. Where there is one here, it is turned on after the
  check, for the torrents found complete, before they start. One that checks short, or any torrent
  with "leave them stopped", stays managed by hand and is counted in the result as before. With no
  incomplete folder it is turned on before the check, as it was.
- **IM2** (completes C9 §7, C70 SS6; #387). An add is written in the journal before it is sent, apart
  from the torrents known to be in (`"sending"`: id and time), and its answer takes it out: added, it
  goes on as before; refused or a duplicate, nothing is kept. One left there (the import stopped, its
  server left, the answer lost, omaseed killed) is only a question: the next run of the file asks the
  server and takes the torrent for its own when it was added at that time (2 s before to 2 minutes
  after), is in the folder it was sent to, and is still stopped as it was sent. Otherwise it is the
  person's: skipped, never renamed, checked or started. A server whose clock is further off than
  that reads as the person's too, which is what happened to all of them before. On
  Deluge the torrent is asked for by every hash its record has, as libtorrent 2's Deluge keys one
  with a v2 hash by that, cut short; the hash it answers by is the one the run then uses. On
  qBittorrent a 409 is a duplicate for every torrent of its request; a link may have been sent
  started, so its state isn't asked. Measured on the three playgrounds: the server's time is the
  add's own second. An earlier run's time outlives a second send that adds nothing (a duplicate, or the
  run stopped before it): the late torrent may be that first add's, and the run asks the same way.
  The answer of an add that doesn't say which torrents went in is asked the same way: "Ok." to several
  at once (a qBittorrent that sends no ids), and a 409 for one sent again alone after its batch was
  refused. "Ok." says that at least one went in, so when none fits that time the server's clock is
  off, and the last one added there gives it.
- **IM3** (#387, #393). A torrent whose check is over stays in the journal until automatic management
  and its start are answered. A server lost there ends the run, as anywhere else; refused, the
  torrent is counted as left stopped, and stays in the journal for the next import to ask again.
- **IM4** (completes C9 §7, C65 VC3; C61 FT5's idea; #393). A check an earlier run asked is asked again
  unless it is running: Transmission forgets it at a restart and then reads the unread 100 % of its add
  (research/379-cut-verify), and nothing it says tells that from a check that passed. The cost is one more
  read of a torrent whose check had ended. The same within a run when the daemon's session id changes.
  Deluge goes on with a cut check by itself, says the truth, and then lets the torrent run
  (research/393-cut-import-check): only one paused short of 100 % is asked again. One this run finds
  checking, that the import leaves stopped, is paused once its check is over. One already running as the
  run begins is left running, as IM2 reads it: taken in hand. Nothing tells it from one whose check a
  restart let run on, so that one runs on too; it isn't counted as left stopped. qBittorrent was always asked again. The check's pace (FT5) isn't
  read here: a check stopped by hand in Transmission during a run still counts as passed, as an
  import deletes nothing.
- **IM5** (completes C40 X4, C66; #393). A Transmission says its incomplete folder once, for the session. An export
  gives it to each torrent with its details that is short of 100 % while it is on, unless this machine
  sees the torrent's own folder and a file of it is there (one added before the folder was on). Unseen
  it is given: a qBittorrent finds the files in either (research/393-incomplete-folder). A
  Transmission or a Deluge has no such folder per torrent, and its sheet now says so (C40 X5's line).
- **IM6** (C40 X7 on qBittorrent; amends C9's "links start as they were"; #393). A link that came with file
  choices or renames is added so that it stops once its details are in (`stopCondition`), and waits in the
  journal like a Transmission's or a Deluge's: they are then set, it is checked, and starts if it is
  complete and was started. One exported stopped, or an import that leaves all stopped, is added
  stopped: it asks no peer for its details until the person starts it, and its choices are set within a
  minute of their coming (research/393-link-choices). A link with neither starts as it was exported.
  One the person started doesn't stop at its details: by then it runs or has downloaded, and a rename would
  put its file over one of that name. Where this machine doesn't see the server's disks its renames
  aren't sent, and the strip says so; where it does, C9's guard reads them.
- **IM7** (C64 PN2, C66 PB2; #393). The setting held off is said in the journal before it is sent, by an
  import and an export alike, and taken out only when Transmission refuses it. One lost on its way is
  put back by the end of the run or a later look, which leaves it when it reads on. A run stopped
  while it is on its way waits for its answer first. A hold in the journal with the setting on (the send
  never got there) no longer has the next import go on without turning it off.
- **IM8** (completes C9's path rows; #393). With folders mapped, an incomplete folder no row covers is the
  other machine's, and isn't sent: the torrent downloads in its save path, and the sheet's note counts
  it. One both machines have takes a row to itself. With no row in use it is kept, as the save paths are.
## C75 — What a move still owes when it ends (#388; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29. **Completes** C61 FT3 and C16 L12.

- **ME1.** A job is over for the next one only once each source copy it was to delete has its answer.
  Until then its summary stays, saying "deleting their copies in FROM", and a move queued behind it,
  or started then, waits: it may be about the same files, and is checked again after them. Closing
  the summary hides it at once and the deletes go on, also after a restart. Each delete reads who
  owns the files again when its turn comes, and is given up when the torrent is no longer at its
  copy, complete and without an error. Lists lost with the server are read again on its next answer.
- **ME2** (completes C15 M13, C68 FP8). What a carry takes is written down before its first file,
  whatever started it, so a start after a kill goes on from that list and names a temporary copy left
  alone. Whether omaseed sees the server's disks is not known with the server's first answer: a
  carry with no list yet, and ME1's deletes, wait for its save path and free space. After 30
  answers without them the carry is paused, with its resume, rather than ended.
- **ME3** (C61 FT2, FT5). "End the move" also waits for a copy that is being pointed at or checked, as
  for what the server is moving; the band counts it in "N still with qBittorrent, which finishes
  them". One whose re-point was lost isn't sent again: it starts where it was.
- **ME4** (C15 M5, M11). The room read before each send is the plan's: a rename needs none, only what is
  on its way to the same drive is taken from it, less what the moving one has written. Where this
  machine can't read the drives, everything with the server is taken, as before.
- **ME5** (C15 M5). The server's default folder is on a drive like any other: read here on both ends where
  omaseed sees the disks, else named by its path with the server's own figure. On a server whose
  disks aren't seen, a selection moved within that folder is most likely renamed: its room is
  "can't tell", never a block.
- **ME6** (completes C16 L12). A queued move whose check needs something not read yet (the server's first
  answer, file lists, its folder listings) keeps its place and no other passes it; it starts, or is
  dropped, once that is in. Until then nothing shows but the last summary. Whether omaseed sees the
  disks counts too, as in ME2; after 30 answers without it, the move goes on as one on a server whose
  disks aren't seen, but on an engine that replaces a file at the target (Transmission) it is
  dropped, and said: "names at the destination can't be checked on Transmission". A new move of a
  selection, a move back and a retry, asked for before the disks are known, wait and end the same way;
  an agent's gets no ask before it. A folder's start doesn't wait: its sheet says the names can't be
  checked and that a file there may be replaced. Nor does one of these where the server has said that
  its default folder isn't there (Transmission and Deluge then have no figure, for as long as it is
  missing): nothing more would come, and it goes as one whose disks aren't seen. On Transmission a
  queued move doesn't wait for that either, and both are checked at the destination where it can be
  (C85 RC3, amended 2026-12-29). A full default folder
  is an answer like any other (#407, amended 2026-12-29): 0 is a figure, compared with what this machine
  reads there, so whether the disks are seen is known, for these, a queued move, a carry and the deletes.
## C76 — A burst lives until its end has landed (#395; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29. **Completes** C32 D8 a.

- **BU1.** An end the server didn't take is owed: it is sent again as soon as the server answers again,
  and every 30 s while it answers, until the turtle is back. The chip keeps saying burst meanwhile,
  as that is what the server has. More minutes picked then start the burst again, its limits written:
  part of the end may have landed. A turtle typed while the end is on its way is the one written back.
- **BU2.** The turtle a burst keeps is read from the server at the pick. A change of omaseed's own still
  on its way counts as made. When it can't be read the burst doesn't start: there would be nothing sure
  to put back. Another pick, a quit or a switch before the answer wins over it.
- **BU3** (completes C36 M9). A pick the server didn't take is said in the window's footer, in the words
  of any failed action, and never announced. The mode is flipped only on a server that has no
  `setSpeedLimitsMode` (404): one that didn't answer in time still does it later (measured on a
  stopped and resumed qBittorrent 5.3.1, where the set and the flip after it ended on off). A pick cut
  off by a switch or an edit of the server is not said.
- **BU4.** A burst ends when the wall clock says the time the chip shows, looked at every 30 s: after a
  suspend, or a clock that was set, within that of waking. An hour asleep counts as an hour.
- **BU5** (C70 SS2). An edit of the server during a burst looks at the set again before anything is
  written: still burst's, the burst goes on, "until I stop it" included; anything else is another
  machine's, or someone's own, and the burst is forgotten. Since C85 RC4 that is for both limits: with one
  still burst's it goes on.
## C77 — A file omaseed can't use, and what a restore leaves alone (#394; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29. **Completes** Q9 and C37 U6.

- **KF1.** A state.json that doesn't parse is moved to `state.json.unreadable-<timestamp>` (0600, the
  newest five kept) by the first write that meets it, and the settings start over; the window says
  so in Q9's words. A link is moved itself, never the file it names. servers.json and a server's move
  job (`moves/<id>.json`) are kept the same way.
- **KF2.** One that is there and can't be read (permissions, an I/O error) stays where it is and nothing is
  written to it, so this run's settings aren't saved; the window says that once.
- **KF3.** A backup carries a state.json or servers.json that doesn't parse as it is, named
  `….unreadable`, which no restore reads; one that can't be read makes the backup fail, and so the
  restore whose safety copy it was.
- **RS1.** Restoring settings never changes what agents may do: the sheet names "appearance, keys, columns,
  notifications, tray", so the gate stays this machine's (a new install's: the defaults), and the
  result says so when the backup's was another.
- **RS2.** What is happening here stays too: the torrents Pause Torrents holds, a running burst and the
  turtle it puts back, when each server was last seen.
- **RS3.** What was done here (move history, stories, dismissed failures, a create under way) stays, and
  the backup's fills in only a server that has none. Every section kept per server goes to the id
  its server has here, as the tables do (#34). The rest of the backup's settings are in force at once.
- **SV1.** A change to the servers that servers.json can't take is not made: an add, an edit or a removal
  leaves the list as the file has it, a removed server's login goes only after it does, and the
  footer, the sheet or first run says why. A restore stops there with the same words.
- **SV2.** A switch goes on all the same, as it is where omaseed is and not a thing to keep: it is said, and
  the next save that lands has it. The next start is on the old one until then.
- **SV3.** So does a change the server has made to its own way in, from Settings (its Web UI's address or
  login, a new API key): the old one no longer works. A new password or key alone needs no write of
  servers.json, and is kept whatever becomes of it.

## C78 — Two add sheets at once, and a sheet's own values (#390; assumed 2026-12-22, ruled 2026-12-29)

- **AD1** (completes C20, C35). An add's answer is for the sheet that sent it, and only while that sheet
  still waits for it. A refusal no open sheet waits for is said in the main window's footer, also
  when a sheet there holds another torrent by then.
- **AD2.** The main window's sheet and the add window's each have their own files, with their choices and
  new names. Tree or flat stays one choice for both (C47 I6). (C90 gives each its own lookup, in the
  place of the rest of this item.) The metadata lookup is still one: the
  sheet that asked last has it, and only that sheet ends it when it closes. An
  add of a magnet omaseed let go of waits for its list as #193's does, for qBittorrent may still look it up and 5.3.0 crashes on such an add (#408): the lookup goes back to it, for a
  minute at most, and then to the sheet's own, whose Files row shows that wait meanwhile. A batch's
  magnets don't wait, as before; nor does one looked up by another client.
  Two adds of one magnet that wait for its list go one after the other once it is in, and the server says
  what it makes of the second.
- **AD3.** A `.torrent` an open sheet shows is kept until that sheet lets it go, however many it shows, with
  no bound of its own: they are what was picked. The 64 newest nobody holds stay as before.
- **AD4** (C27 CR8). The folder, the layout and the seed mode the sheet fills in for the site's copy of a
  torrent made here are that torrent's. Another source, the next one queued or a batch gets back what
  was there before; a value changed by hand since stays. In a batch that copy is checked as the rest are.

## C79 — A delete in a plan's window (#390; assumed 2026-12-22, ruled 2026-12-29)

Completes C56 RF2. The files that stay are named on their torrent's row, under its folder and size; the
folders omaseed can't check are counted over all the plan's delete lines and said once, under them.

## C80 — A v2-only .torrent, by engine (#390; assumed 2026-12-22, ruled 2026-12-29)

C25 K25 as C62 measured it: Transmission reads no v2-only torrent, so its file is refused in the add
sheet as its hash is; Deluge with libtorrent 2 takes the file and still refuses a v2 hash or magnet
alone. Hence two feature flags, `v2Only` for a hash or a magnet and `v2OnlyFile` for a `.torrent`.

*Completed (#408; assumed 2026-12-29).* The add sheet refuses beforehand, in the same red line, a
`.torrent` whose padding repeats a name (`repeatedPadding`, Transmission alone: C62 XC1), a hybrid or not.
In a list with one of these the line is the import's, for both kinds. A link's padding isn't known before
the add: Transmission's own refusal says it.

## C81 — What an engine reads back wrong (#392, #391; assumed 2026-12-22, ruled 2026-12-29)

- **RW1.** A list an engine can only write whole (Transmission's labels, Deluge's file priorities) is
  edited one change at a time, each read after the one before it was written. A change that fails doesn't
  stop the next; one still waiting when the server is switched is given up, as those on the wire are.
- **QB1.** qBittorrent percent-decodes each URL of some lists once more after the form: web seeds (5.1.0 on,
  every version that has them), removed trackers (5.0.4 on). Read in its source for the versions not run
  here (5.3.1 is). 5.0.4 has 5.0.3's Web API version, so the trackers go by the app's version, and a
  server not probed yet is taken for a current one. Added trackers are decoded once, and go as they are.
- **QB2.** An infinite ratio passes no milestone and is not kept as the ratio before: qBittorrent has one only
  while none of a torrent's data is there or downloaded, so mid-recheck, and it then comes back as it was.
- **QB3.** A lookup's source is escaped once more for 5.2.0 to 5.3.0 only, whose Web API decodes it twice
  (5.3.1 fixed that). Read in its source: neither runs here.
- **QB4.** The URLs a torrent is made with are escaped once more from 5.2.0 on, whose creator decodes them
  again (measured on 5.3.1; 5.0 and 5.1, by their source, don't).
- **TR1.** The gap between two polls of a Transmission counts the time asleep (`CLOCK_BOOTTIME`), as a burst's
  end does (C76 BU4). A clock that is set doesn't move it.
- **TR2.** A new session id of Transmission's makes the next poll list everything: it is the one sign of a
  daemon started again that a proxy in front of it lets through. It also changes with no restart, now
  and then, which costs one full list.

## C82 — A history kept from a server's totals (#396; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29. **Completes** C25 K34.

- **LG1.** Deluge's totals are its session's and begin again at each start of its daemon; each torrent's own
  stay (research/396-session-totals). On the first poll of a session that began since the last one, the
  ledger books all of that session's totals, or what the torrents gained since their baselines when that
  is more, over the span and marked a gap as any span not seen. More, because what was given before the
  restart is only in those; the session's, because a torrent removed meanwhile is only there. A total
  that went back says so. One that has passed the old total says so too, over more than 90 s without a
  poll, when the torrents gained at least the old total more than the difference. The baselines move with
  every poll as before, so nothing is booked twice, and a ledger written before needs no change; what
  it missed is not known any more. A qBittorrent that goes back (its statistics lost) still books nothing.
- **LG2.** A ledger tells another server under its entry by the library, not by the address: a server that got
  a new address keeps its history, what it gave meanwhile included. It is another one when none of the
  torrents of the last poll is there (the same hash, added at the same time) and one is that was added
  well before that poll. Nothing is then booked for the span, a gap, and what was kept stays.

## C83 — The last smaller faults of the core review (#396; assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29.

- **LF1** (completes C38 R3). qBittorrent answers a file rename before it does it, and refuses a name it still
  lists (research/396-chained-renames). In a run of the rename sheet, a name an earlier rename of the same
  run gives up is asked for again until it is free, for 30 s at most, as long as a rename's log is read;
  a failure of the run read there ends the wait. Any other refusal ends the run at once, as before.
  The names given in the add sheet, sent after the add, wait the same way, also for a name an earlier one
  gives (a file named twice there); their log isn't read, so a failed one ends the wait at the 30 s.
- **LF2** (C38 R3, R6). A failed rename that had folded into an earlier one's line takes back only its own
  part: the earlier one worked, and its line is as it was before the fold, also when the fold had taken
  it away. A failure line is the later run's when both had the file's name, one as new and one as old.
- **LF3** (C58 SB8, C52 S2). A server's drives are read by one reading at a time. Leaving Space lets the one on
  its way go on and land. One of another server is dropped when it ends, and this server's starts beside it,
  so a mount that hangs on one server doesn't hold the next one's; two at most are out at once, dropped ones
  included, and a third waits for one to end. `omaseed space` waits 10 s for a reading (a sleeping disk wakes
  within them), then answers with what was read before and `note`: "reading drives…", the window's words; the
  answer has that field only then, and a folder not read yet is under `elsewhere`.

## C84 — A redirect never carries a login on (assumed 2026-12-22, ruled 2026-12-29)

Assumed while the maintainer was away; confirmed 2026-12-29.

- **RD1.** A request follows a redirect only on the origin it was sent to (scheme, host and port;
  `127.0.0.1` and `localhost` are two hosts) and only while it stays the same request. Qt follows
  with the `Authorization` header, and a 307 or 308 repeats the body, so anything else is refused
  before a byte goes out (`core/Redirects.hpp`). That holds for the three engines and for the
  question that recognises one.
- **RD2.** The same host over https is refused too, not followed, and the error names the address
  to save. Each request would go out over plain http first, login included, before being sent on;
  and on a network that can answer for the server the port in the redirect may be anyone's. Saved
  as https, the certificate is checked, or trusted by hand (Q27), as for any server. It costs a
  server saved as http:// behind such a proxy its list, which used to load, until its address is
  changed; its actions were refused already after a 301 or 302.
- **RD3.** On the server's own origin a POST behind a 301, 302 or 303 is refused as well: Qt would
  send it as a GET with no body, a bare 405.
- **RD4.** A refused redirect is `ApiError::Kind::Redirect`: the server is lost and retried, as with
  a refused certificate; a request that met it was not done.
- **RD5.** Recognising an engine, a question sent elsewhere doesn't end it: a proxy may redirect
  only what it doesn't serve. The others are asked, and the redirect is said when none answers.

## C85 — What the core review left to rule (ruled 2026-12-29)

- **RC1** (#400; completes C68, amends board 33 D5 a's reach). omaseed keeps each saved server's last
  known content paths in a small file, written rarely, and a delete, a folder move's carry and a source
  delete count them as owned. The ticks of C15 M17 and C61 FT4 stay on. Where a saved server has no list
  yet and its folders may be the same ones, the ticks start off, with a line naming that server.
  The store and who owns a file built 2026-12-29 (`OtherLibraries`). Assumed:
  - Kept: the save folders and the names of the torrents' content in them, no torrent's name nor
    tracker. An incomplete one's both places, a move's both ends. For a torrent with no folder of its
    own its file list, by its hash, read once a session; until then it may use all of its folder.
    `~/.config/omaseed/libraries/<server id>.json`, 0600, about 200 KB for 3,500 torrents.
  - Written only when it changed: after the first full list, at most every 5 minutes, on leaving the
    server and on quitting. A server not saved (the environment's) isn't kept.
  - Paths are this machine's, through that server's own path map, once its disks were seen here (C14
    E11); seen once at an address, they stay seen. Only those are owners, compared by place (C68 FP1),
    never by the server's text. Elsewhere nothing is owned: that server is "can't be ruled out"
    when it is on the same machine, or both reach this one, and has content of the same name.
  - A server with no list is "can't be ruled out" by the same rule of machines. Another machine's,
    with no path map, never is.
  - Another address, engine, daemon or path map is another server: its old list isn't used. Two
    entries of one server (the same port, two names of this computer) aren't two users of a file.
  - The same torrent on two servers is two owners. A torrent whose files another server uses is
    removed without them, as one of this server's would keep it (C56 RF2, C68 FP5).
  - Out of date, a list only keeps a file too many until that server is visited again. A torrent added
    there since by another program isn't known.
  - Not covered: moving the torrents themselves, which takes their files from the other server.
  What people and agents are told built 2026-12-29 (`App::sharedElsewhere`). Assumed:
  - The delete's confirm asks nothing about them, as they stay whatever is picked: a yellow line names the
    server and how much stays, out of what the delete says it takes. The strip says they were kept.
  - The line about a server that can't be ruled out is one sentence everywhere: with no list, "open it
    once, and omaseed knows"; else "omaseed can't tell from here". A delete's toggle stays as it was.
  - An agent has no tick to turn: its move keeps the source copies then, as `--keep-source` does, and says
    why. A delete is asked with the line; files known to be used there refuse it (`shares-files`,
    `with[]` of {name, server}), also where a plan's earlier line puts the torrent on them.
  - Moving torrents another server uses is only said, a line on the sheet and in an agent's ask: that
    server no longer finds them. Nothing is blocked or unticked.
  - A move back's tick for the loose files it carried stays on: they go back where that server had them.
- **RC2** (#409; completes C74 IM6). A Deluge import's link is paused once its details arrive, and its
  renames are sent only if nothing was downloaded yet. Where that can't be known, C74 IM6's rule holds:
  the renames aren't sent, and the strip says so.
  Built 2026-12-29 (measured: research/409-link-names). Assumed:
  - "Nothing downloaded" is all three of Deluge's counters at 0 once it reads Paused, as each alone can miss
    some. What was found on disk under the old names counts as downloaded. One being checked as its
    details are read, a counter not told, or a pause not seen within 10 s is "can't be known".
  - One that has downloaded by then isn't paused: its renames are refused as it runs. Where this machine sees
    the disks every running one is paused, and C9's guard decides as before.
  - omaseed looks as soon as the list shows a link's details, not at the minute's end: it runs meanwhile.
  - It starts again after its check, whatever that found: the person had it running. The import's journal
    says so before the pause is sent, over a quit or a switch; the start goes through `CheckedStart` (C88
    RU), so a stop made in omaseed holds and a Pause Torrents is waited for.
  - A file that had the new name before the rename, where this machine sees the disk (after a review, 2026-12-29):
    the check says whether it is the torrent's. Short of 100 %, the torrent stays stopped, "Checked 40 % in
    FOLDER · stays stopped", as running it would download over that file. Where the disk isn't seen it starts
    again as above: the person had it running, and nobody can tell. One of its own files that is about to give
    that name up (names that chase each other, C93) is no other file.
  - Not covered: a file under the old name with nothing of the torrent in it reads as nothing downloaded.
    libtorrent 2.0.12 and later never renames over a file; an older one would.
- **RC3** (#412; amends C75 ME6). On Transmission with its default folder missing, the names are checked at the
  destination itself where this machine sees that folder, for a new move and a queued one alike. Where it
  doesn't, both go, and the sheet and an agent's ask say that a file already there may be replaced.
  Built 2026-12-29. What shows that a folder here is the server's own (assumed): a folder of the same
  path proves nothing (another machine, a container), so it takes the two proofs omaseed already
  uses, together, on the destination itself: complete torrents of the server's saved straight in it
  (the three newest) have their files here at their sizes, and the room read here is the server's
  own figure for that folder, less than a minute old, by C14 E11's measure. The path map names the
  folder; a loopback address proves nothing, as a container has one too. A destination that isn't
  here holds nothing when the folder above it is shown so and no torrent has data in it. Anything
  else is not seen: a proof missing or not answered, an empty folder no torrent is saved in, a drive
  not mounted. A move to several folders is checked where they are seen, and warned of if one isn't.
  A name found there leaves its torrent out; nothing there is replaced or used as a copy. While
  Transmission is busy with a copy a new move isn't checked at once: it waits behind and is at its
  turn. qBittorrent and Deluge keep C75 ME6's rule, the wait of a queued move included.
- **RC4** (#411; amends C76). A burst's end reads the limits first. Still burst's: the turtle goes back.
  Anything else is a person's choice: it stays, and only the alternative mode is turned off.
  Built 2026-12-29. Assumed:
  - The mode goes where that end puts it, as with the turtle: on for a pick of turtle, on inside the
    server's own schedule, else off.
  - Still burst's: its limits, the turtle kept aside, and any this burst sent before, compared as the engines round
    them (C25 K20). Without the last two an end that half landed, or limits the server didn't take,
    would read as a person's.
  - A person's limits are the turtle from then on: an end sent again (BU1) and a pick's notice go by them. One typed in
    omaseed once the end is on its way still wins (BU1); one typed earlier in the burst doesn't.
  - Each of the two limits is judged by itself (after a review, 2026-12-29): one still burst's goes back to the
    turtle's, the other stays and is the turtle's from then on. Taken as a pair, a new download limit
    left burst's upload one as the person's turtle.
  - A set that can't be read keeps the end owed, nothing written. A pick of off or turtle then fails and says so.
  - The start, visit and edit checks (BU5) go by each limit too (after a review, 2026-12-29): with one still
    burst's the burst goes on, to its own end, and the other is the turtle's from then on. With neither, or with
    the turtle's own set there (an end that landed), it is forgotten and the mode isn't touched, as before.
- **RC5** (#414; amends C70 SS2). A new name alone doesn't end a server's session. An address, login, engine or
  certificate does, as before.
  Built 2026-12-29: a path map and another daemon of a Deluge end it too, and so does a save that changes
  nothing, which connects again. What runs goes on, and its result says the new name; so do a creation's
  band and what "add back" lists for that server. The strip and the rows' marks stay; they, and a
  creation's band, now stay too when another server is saved or edited. An agent's question already open
  keeps the name it was asked with.
- **RC6** (#414; amends C69 AA1). A torrents export leaves out a torrent whose `.torrent` came damaged, and
  names it; the rest is written. "Add it again" still stops.
  Built 2026-12-29. Assumed:
  - On Transmission and Deluge it isn't left out: C40 X3's link goes in for it, as before, which can bring it back.
    The result names it apart from those whose file couldn't be read.
  - With nothing else to write the export fails as before and leaves no file: so an agent's remove, which
    keeps one torrent, still stops.
  - The manifest's counts are put right once every torrent is in: what is in the file, and `leftOut`, how many damaged
    ones aren't. Those deleted meanwhile no longer count as in it. An import doesn't say `leftOut`.
- **RC7** (#413, #401). A delete of "those too" takes a third torrent's kept file out of the total, and says
  "NAME keeps its own files" under the choice.
  Built 2026-12-29: both are in the choice's own line, so they show before it is picked; several read "NAME
  and N more keep their own files". The third torrent's bytes are those of the files it has in common
  with the ones deleted, by the file lists where these are needed to tell. An agent's delete says no such
  total: it is refused while a torrent outside it uses any of the files (C53 DF3).
- **RC8** (#413, #404). The Files tab hides padding files on Transmission and Deluge, as qBittorrent does.
  Built 2026-12-29: its counts, sizes and ticks leave them out too, a held change's as well. Each file keeps the
  engine's number and its padding is still sent with it (C73 FN5). A list that is padding alone, by its names,
  is shown whole rather than an empty tab.
- **RC9** (#413; amends C50 GT6's words). The add back sheet says "N torrents taken off a server, kept 30 days".
  Built 2026-12-29, one torrent as "1 torrent taken off a server, kept 30 days".
- **RC10** (#413, #407). A selection's move sheet says that Transmission may replace a file already there when
  its disks aren't seen, in the folder sheet's words. Built 2026-12-29: the sheet said it already, as such
  a server always has another check it can't tell. An agent's ask left it out; it shows no notes, so
  it says the line and its note as one sentence.
- **RC11** (#413). The plan window's line "also in its folder: … kept" stays.

## C86 — A full drive, and a check across a restart (#407; assumed 2026-12-29)

- **FD1** (completes C75 ME2, ME6). A 0 that this machine disputes, reading room in that same folder, counts
  only from the server's third answer: qBittorrent before 5.2 says 0 until it has first measured, and
  taken at its word then, a carry would end with nothing carried and a source copy would stay for good.
  The count starts again after any figure this machine doesn't dispute: qBittorrent may be started again
  in the same session.
- **FD2** (C75 ME5). A full default drive's 0 is shown and checked as room only where omaseed sees the disks.
  Elsewhere it stays "can't tell": nothing there tells a move within that drive, which needs no room.
- **CK1** (completes C61 FT5). A job's file keeps the pace of its copies' checks, written as soon as one is
  known, and how many were cut. A file without them (an omaseed before this) reads as one cut at the
  slowest pace: a check no poll sees running is then never believed, and after three more tries the
  torrent goes back to its old folder, both copies kept. That the last check went unseen, or was cut
  seen once, isn't kept: without it one more check is asked.
- **CK2** (completes CK1). A kept pace may be a cold disk's, and the same files read from memory after the
  restart then go too fast for it: a good check read as cut each time, and the torrent went back to its old
  folder. When no check was cut before the restart and each of the four asked since went that fast, the
  last one is believed, by the rule for a check with no pace known. Nothing is deleted before that. One cut
  before the restart, or a file that doesn't say, is judged as in CK1.

## C87 — What an agent's plan and a delete's size count (#401; assumed 2026-12-29)

- **PB1** (completes C68 FP10). A plan's `move-back` counts as a `move` does: a later `delete` or `move`
  line that would take the files it points a torrent at is refused at the check. Its dry run and its
  answer give each torrent's folder (`to`), as the line has no folder of its own.
- **PB2** (completes C68 FP10). At its turn a `delete` or `move` line also counts the moves and moves
  back that ran before it in the plan, by where they go. It doesn't wait for them to land: one may be
  queued behind another or copy for hours, and that line would only have waited to be refused.
- **SZ1** (completes C56 RF3 with C68 FP11). What `do delete` says it frees counts an unfinished file by
  its NAME.!qB or NAME.part where NAME isn't there, on every engine.

## C88 — A list that comes late, a check that never ends, files two torrents share (#415, #416, #417; assumed 2026-12-29)

- **RU** (the frame of PE1 to PE3 and SW3; completes C20 and C36 M10; assumed 2026-12-29). **omaseed starts a
  torrent it stopped only when it knows all four:**
  1. it was running, or in error with nobody having stopped it;
  2. a check read its files whole, or what they lack is its to fill: the person asked for that, or it was
     downloading before (PE3). One never pointed, or whose folder the server refused, is over the
     files it had: enough if it was running, not if it was in error, since then it wrote nothing, and a
     start would clear the error;
  3. nobody stopped it in omaseed since. A stop from another client is not looked for;
  4. no Pause Torrents holds it.

  Any of them not known, it stays stopped, and the story and the footer say so. Every such start goes through
  `CheckedStart`: a locate's, a recheck's, a move's copies' and pairs', the rechecks after a move.
  - *1.* qBittorrent takes a stopped torrent off its `stopped` filter while it is rechecked, and for good if
    that ends in error (measured: research/415-point-in-error, `asked`, `askederror`). So what a torrent
    read before an error, a check or a move hid it is kept (`TorrentModel::stoppedUnder`; the stopped
    ones in state.json, over a restart), and counts before the server's "not stopped". One first seen
    while it is checked isn't known to run. One first seen in error is taken as the server says it: a
    recheck that another client asked while omaseed was closed is the one case this misses.
    What omaseed stopped itself, Pause Torrents too, says nothing of a person's stop: one that a check left
    in error is still omaseed's to start at the next recheck, after a quit too, until a person stops it
    or its error is gone. One not known to have run is said, "Checked 100 % in FOLDER · stays stopped", in
    a move too.
  - *3* (rewritten after a third review; it was "from anywhere", told by the check's pace). No engine says who
    stopped a check, and its pace is only a guess: files that aren't there are jumped, and an end
    already in memory reads faster. A healthy torrent left stopped after every recheck is worse than a
    stop from another client, in the middle of a check, that is undone. So the pace alone never leaves one
    stopped. Two things don't give way: files that read short aren't run over, unless what they lack is
    the torrent's to fill; and a stop made in omaseed holds. In practice:
    - qBittorrent and Deluge read below 100 % after a cut check (measured: research/415-point-in-error,
      `cut`), so 100 % is whole and one stopped elsewhere stays stopped, "Checked 37 %". One that is to fill
      what it lacks starts.
    - Transmission says after a cut check what it said before it. There the pace tells that it was cut, and
      it is asked again, three times; what then reads whole starts. By then it reads from memory, so a
      last one too fast for the first's pace counts. Still cut, it stays stopped, said.
    - A move's job goes by the pace on every engine, since it deletes the old copy after it; its torrent
      starts once the copy has passed.
    - A person's start during the check holds, a move's too: it runs after it, whatever it reads.
    - A copy that something else pointed elsewhere during its check stays stopped.
  - *4.* A pause holds what waits for its check with the rest, but doesn't stop it (that would cut the check),
    and the resume leaves its start to the check. What isn't to start leaves the hold. One the pause had
    stopped before its check counts as running. A stopped torrent that is only being rechecked isn't held.
    One read whole that waits for the pause's end doesn't hold up the rechecks after a move. What a move
    that ended gave back isn't its to start any more: a pause stops it.
  - A start with no answer is sent again until there is one; refused three times, that is said. A torrent
    removed meanwhile is forgotten. With its server removed, nothing starts it there: the strip says
    "2 torrents stopped for their check stay stopped".
- **LL1** (completes C56 RF2). A torrent the server's list didn't hold when a delete's check began, and holds
  when it ends, wasn't looked at: everything is read again with it, and the delete goes on from that.
- **PE1** (completes C50 GT2; rewritten the same day, after a review). A torrent never runs over files
  that a check hasn't read whole. `do locate` finds files by name and size alone, so they may be changed
  ones, and a torrent that runs downloads over what differs. On every engine: what ran is stopped first,
  pointed, checked while stopped, and started once the check reads 100 % (`CheckedStart`). Below that, in
  error again, or with a check that never ends, it stays stopped: the story and the footer say "Checked 93 %
  in FOLDER · stays stopped", and the answer, given as soon as it is pointed, says "starts if complete" or
  "stays stopped". One a person had stopped (`stoppedAmong`) is checked and stays stopped. "Download the rest
  there" (C61 FT5) alone fills files in: it starts whatever the check read.
  - The start waits for the check's end: qBittorrent loses one sent during it, and never ends the check of a
    torrent in error that isn't stopped (research/415-point-in-error).
  - What waits is kept per server in state.json, written before the stop. After a quit, a switch or a
    server's restart it is checked again from the start, since a cut check reads as a passed one (#379); one
    that was never pointed starts again where it was only if it was running (RU 2). An error doesn't say
    whether the stop landed, so after a quit, or with no answer to it, the stop is sent again before
    the check. A person's start meanwhile holds, as a stop does.
  - Transmission starts a torrent that lost its files ("No data found") by itself after a verify, whatever it
    read, a stop or not. It forgets that only by a start and a stop, so omaseed sends both once it is
    pointed, a fraction of a second apart, after a quit too. There the error is what says that it was to run.
- **PE2** (completes C61 FT2). A copy's torrent in error is stopped before its re-point, on every engine. It
  wasn't running (C20), so it stays stopped after the check. One that had passed and is in error when
  omaseed is back is stopped before it is checked again, a poll earlier; it ran after its first check, so it
  runs again unless a person stopped it (`stoppedAmong`). On Transmission one that says "No data found" is
  started and stopped once it is pointed, before its check, as in PE1. If Transmission won't take that three
  times, it isn't checked: it stays there, stopped, and both copies are kept.
  - The job's file says that a torrent ran before its stop is sent, as PE1's store does, not up to a second
    later: a kill in between left it stopped for good. One that wasn't running has nothing to lose, and
    is written with the next change.
- **PE3** (#418). A recheck of a torrent in error or missing its files that nobody stopped goes the same
  way, from the window or an agent. It starts at 100 %, or whatever it reads when it was downloading before
  (never complete, or partly read now): what it lacks is its to fill. The recheck of a torrent that runs
  without an error stays the engine's own: qBittorrent downloads again what a seeding one no longer has. The
  rechecks after a move, one by one, go this way for such a torrent and for a stopped one that "starts if
  complete", so a quit doesn't lose their start; one whose check reads nothing new for 30 minutes, with no
  other check reading on, is let go and the next one goes. The recheck of "Free the
  space…" (C17 D3) goes this way too: one that was whole before its error and lost a piece with a skipped
  file stays stopped, and says what it read.
- **SW1** (completes C55 SF2 as amended by #402). Two torrents of one move with the same content and size, from
  one folder to one folder, never go in the same wave: the second waits while the first is with the
  server, and others go in its place. Torrents that share only some files still can: SF2's check would
  fail the second, not follow it.
- **SW2** (amends C55 SF2 as amended by #402). The second of such a pair has moved once its check reads
  what it had before the move, not only 100 %. That is its progress while its files were still where it
  was, kept in the job: in error it reads 0 %, whatever it has. One still downloading may read less by its
  half-downloaded pieces, which a check drops (64 MiB, never under 1 % nor over 10 % of it). It then fills
  the rest, as before the move. In error it is no longer taken for one with nothing downloaded, which was
  sent, and landed with no check.
- **SW3** (amends C55 SF2 as amended by #402). Whether the second one runs again is told at its own turn, just
  before the job stops it, not when the move began: a person may have stopped it since. Its state says so,
  or, in error, the server does (`stoppedAmong`), or, while it is checked, what it read before (RU 1): in
  error with nobody having stopped it, it ran. This isn't C20's "in error wasn't running": the move itself may have put it there. Transmission
  stops a torrent in error by itself, so there, and with no answer to three asks, it is as it was when the
  move began. A job saved by v0.30.2 doesn't say that: on Transmission one in error by then stays stopped.
- **SW4** (amends C55 SF2 as amended by #402). On Deluge the second one, in error as the first lands or by its
  own turn, fails as SF2 was ruled, untouched: Deluge never ends the check of a torrent with a file error
  (research/294-locate (5)), which held the job's other checks for half an hour. Not in error, it goes as
  on the other engines.
- **SW5** (completes C15 and C55 SF2 as amended by #402). "End the move" sends nothing new, but the second of a
  pair whose first landed, before the end or after it, still goes to their files, and the move is ended
  then. Ended while stuck, it is ended at once; if the first lands later with the summary still open, the
  second follows it.
- **SW6** (completes C55 SF1, C56 RF2 and C68, with #402). Who uses a file is asked of one library
  (`fileUsers`): every torrent at its save path, and at each place where a move under way has its files or
  is taking them (`MoveJob::filesAlsoAt`): at both ends while it goes, at the target alone for the
  second of a pair, whose files are there before its save path says so. The window's delete confirm, an
  agent's delete and plan, the delete itself, "Free the space…", a move's loose files and its source
  delete all ask there. A torrent that hasn't left yet counts at its target too: one owner too many keeps a
  file for the length of the move, one too few loses it.
- **LM1** (completes C56 RF5). A plan's `move-back` lands its torrents as a `move` does, each in its own folder:
  one of each that meet on a file are refused together, `lands-on-same-file`, in the same words. Two
  moves back that meet aren't: what may refuse a way back is #417's open question.

## C89 — What an add answers (#405, #403; assumed 2026-12-29)

- **AN1.** An add's answer (`AddResult`) is about the torrents in it. What became of each one sent is in
  `each`, in the order sent, where the engine answers one by one (Transmission, Deluge); qBittorrent
  gives ids and counts, and `each` stays empty.
- **AN2.** What an engine sets by a call of its own once the torrents are in (Transmission's speed limits,
  Deluge's label) is not the add: refused, or never answered, the torrents are in, the sheet is done
  with them, and the footer says it as it says a failed name or start (C20): "NAME was added, but its
  label was not set", or "N torrents were added, but their …", then why. The bar widget's add too.
- **AN3** (amends C71). A link the engine said went in, or was there already, is left out of the sheet's
  list by that answer: "in the library · left out". It is never sent again from there, not one by one nor
  as the last row left. A switch to another server forgets it. On qBittorrent the answer can't tell which
  link went in, so C71 holds. The one refused is named, a link too.
- **AN4** (completes C70 SS5, SS8). An add sent and not answered when its server is left "may not have been
  added": it may be there. One not sent yet "wasn't added", as before. An open sheet keeps either line
  through that switch, until the next add; the old server's own refusals go with it, as before.
- **AN5** (#419). The bar widget's add (`AddSources`) reads the same answer: on Transmission and Deluge a torrent
  the server has already is a duplicate and a refused one a failure. qBittorrent's 409 stays a duplicate:
  it says it for both. Every failure is in the sheet's words.

## C90 — Each add sheet its own lookup (#408; assumed 2026-12-29)

- **LK1** (amends C78 AD2). The main window's sheet and the add window's are each on the lookup of the
  magnet or link they show, and an add that waits for its list is on its magnet's. None takes another's
  place. There is one lookup per magnet, as on the server: qBittorrent and Deluge answer a second ask of
  a hash from the first. Two sheets on one magnet share it, its clock too, and each gets the list as its own,
  with its own choices.
- **LK2** (keeps C5 D4, #193). The crash is about the magnet, not about who asked: qBittorrent 5.3.0 takes
  an add of a magnet it is still looking up, and falls when the metadata comes. So an add waits while
  either sheet, or another add, has its magnet looked up, and for a minute after omaseed let go of one
  unanswered. F4's minute stays the way out. Lookups of other magnets hold nothing. As in
  C78 AD2, a batch's magnets don't wait, and two adds of one magnet go one after the other.
- **LK3** (keeps C5 D6). A sheet that closes ends the asking only when neither the other sheet nor a waiting
  add uses that lookup. Nothing is added to the server or removed from it for a lookup.
- **LK4** (completes LK2; #421). A list asked for once more, because qBittorrent refused the file choices
  sent with the add, is a lookup like the others. That add waits for the list or for F4's minute (it was
  about 5 seconds), and so do other adds of the magnet meanwhile, their own list in or not. A link's
  too. Refused, that lookup isn't running and the add goes at once; an answer lost on the way says nothing.
  The add sent then and not answered may be in: it isn't sent a third time, which would be refused as there.
- **LK5** (completes docs/33 D14; #421). An open sheet's lookup starts from the beginning on the next server,
  its clock too: F4's minute is about the server asked. A list already in stays, with its choices.
- **LK6** (completes LK2; #421). A magnet is known by either of its hashes: a hybrid's link and one by its v1
  hash alone wait for each other. A link by the v1 hash and one by the v2 can't be told to be one torrent.
  A hybrid that waited for the v1 link's list still stops once its own is in (C5 D5).
- **LK7** (completes LK2, C89 AN5; assumed 2026-12-29). The bar widget's add (`AddSources`) of a magnet being looked up
  isn't sent, and says so: "its file list is still being fetched · add it again in a minute". Its caller
  waits for the answer, which can't come a minute later.

## C91 — What a switch cut off says (#403; assumed 2026-12-29)

- **CU1** (completes C70 SS2). Removing the server on show with another one saved is one switch to it, not an
  end and then a switch: what ended with the removed server is said on the next one, as after a switch.
- **CU2** (C50 GT6). An "add back" cut off says why, and that the torrent is still kept: never the import's
  advice, whose file the person never saw. One stopped any other way too.
- **CU3** (completes C70 SS1). An import, of torrents or of settings, that ends with its server is said in the
  strip as well as in Settings › Backup, which may be closed. One the person stops there isn't.

## C92 — Padding and hashes as Deluge has them (#404; assumed 2026-12-29)

Settled on Deluge 2.2 with libtorrent 2.0 (`scripts/dev/research/404-deluge-hashes`): it lists padding and never
writes it, and its id for a hybrid or v2-only torrent is the v2 hash cut short, which no status key says.

- **DP1** (completes C73). A torrent's content path on Deluge goes by its files, padding left out: a v2-only
  torrent of one file has that file, and padding left behind by a renamed top folder is no second root.
- **DP2** (completes C50 GT2, C61 FT1). An agent's `locate` on Deluge looks for the real files alone. A move's find
  asks for padding at the destination only when it is on disk at the source, as Transmission's is: its check
  reads it, and it goes from the source with the rest. On Transmission `locate` still asks for it: a check
  without it comes short.
- **DP3.** Its hashes come from the daemon's own magnet link, asked once for a torrent whose details are open; with
  no answer the details say none. The list asks nothing, so it claims no v1 hash, and its Hash column shows
  what `Y` copies (Q14): the v1 hash, else the v2 one, else the engine's id. That is a role of its own
  (`hashText`): `infohashV1` never answers with another hash, and qBittorrent's golden rows stay as they were.
- **DP4** (completes C40 X3, C69 AA1). A torrent exported as a link takes the daemon's link, and its record the hashes
  that link has. omaseed makes none itself: from the id alone it can't tell which hash it would name. A daemon
  that refuses because it no longer has the torrent leaves it out, counted as deleted meanwhile; any other
  failure ends the export, as for every answer it can't get.

## C93 — Names that chase each other, put back (#410; assumed 2026-12-29)

A pack whose files were renamed 01 to 02 and 02 to 03 comes back with them on disk under the new names, so
"02 to 03" would move the file that is 01's (`scripts/dev/research/410-names-already-there`).

- **CN1** (completes C83 LF1). The order and the wait for a name to be let go are one piece of code (`RenameRun`)
  for the rename sheet, the add sheet, an import into qBittorrent and an add again. What waits for the name
  of a rename that was refused isn't waited for.
- **CN2** (completes C9). An import into qBittorrent adds such a torrent in the other layout, with or without its
  own folder, under which none of its names is on disk, and gives every file its name from there. No file is
  moved, names that trade places go too, and a run cut halfway goes on from the names the server has.
- **CN3** (completes C9). Files still under the .torrent's own names are renamed on disk, in order.
- **CN4** (amends C9's "where the disk can't be seen the renames are sent", for these names alone). Where this
  machine doesn't see the folder, or another's file has a name they would start from, and for a link, whose
  layout is set before its names are known, the renames that could move another file aren't sent. The
  torrent stays stopped and is named, in the words for a rename that would replace a file.
  The same for an import into Deluge, which takes no other layout: such names go only where the files are seen
  under their first ones, the last of the chain first, in one call. Never with a new top folder too.
- **CN5** (completes C17 D3, C69). An add again always finds the files under their new names. With names that
  chase each other it adds as CN2 does; where it can't, it stops before the torrent is removed and says so. A
  name refused after the add leaves the torrent stopped, and is said: started, it would download that file
  again under its first name.
- **CN6** (completes CN2; keeps C74 IM8). A qBittorrent looks for a new torrent's files once, as it is added,
  under the .torrent's names, and one it finds none of goes to its incomplete folder. So a torrent
  with renamed files that was whole is added without one, by an import and by an add again, and doesn't get
  it back after: it matters only for a file ticked later, which is then downloaded in the save path. Setting it
  again would move the files of one whose check reads short. One not whole keeps it only if its files are there.
- **CN7** (completes CN5, C88 RU). An add again never starts a torrent itself. Whether it ran is asked before it is
  removed (`askWhichRan`, RU 1), as qBittorrent hides a stop under an error or a check: stopped by a person, it
  stays so; held by Pause Torrents, it ran, and neither that pause's end nor a new one touches it until it is
  back. Not known, it is checked, stays stopped, and that is said. One taken for its check's progress
  never fills in what it lacks. Once the server lists its files
  under their names, `CheckedStart` rechecks it and starts it, renamed or not: whole before, at 100 %, else
  "Checked 93 % in FOLDER · stays stopped"; downloading before, whatever the check reads. So a Pause Torrents
  holds it, and a quit or a switch leaves it to be taken up there. The kept way back goes once that is written
  down. One that was stopped is only rechecked. A name that never shows on the list, its rename failed on
  disk, counts as refused. Where another file is seen under a name it would start from, and its own under the
  new one, nothing is removed (C9).
  - The recheck is safe on a hybrid and a v2-only torrent whose skipped files were freed by the add again: both read
    100 % after it (libtorrent 2.1, research/182-v2-free, `then recheck`). The error and the short count that C17
    D3 and C29 avoid come from a recheck of the torrent as it was downloaded.

## C94 — A list that comes in while a folder is walked (#355; assumed 2026-12-29)

- **LW1** (completes C15 M9, #376). The walk for loose files compares with the file lists omaseed had as it
  began. When a list it lacked comes in before it ends, the folder is walked again with it: "couldn't be read
  whole" is said only of a list the server didn't give. Until then the sheet says it is looking.

## C95 — Whose a file is when that can't be known (#400; assumed 2026-12-29, after a fifth review)

The rule: what can't be known is said and never deleted, and nothing waits without an end.

- **DM1** (completes C68, C85 RC1). A folder that doesn't answer, as on a dead network mount, is left after 30 s
  without a sign of life, and the others on that mount with it. The call can't be ended, so a thread of its own
  waits in it, no pool thread, and nobody asks that folder again until it comes back. A link to a folder, or a
  mount, inside a save folder is asked by itself, so it holds up only what is in it.
  - Who uses a file can't then be told for a torrent saved there, nor for one that such a torrent could
    share by their names (two paths to one file end alike, C85 RC1's test; a torrent with no file list yet could
    share anything). A delete leaves it: "FOLDER doesn't answer, so omaseed can't tell whether a torrent on attic
    uses its files: nothing done". The rest of the delete goes. A move keeps its source copy and says so, a
    loose file is "may be a torrent's", and "Free the space…" keeps it as shared.
  - 30 s, not 10 (sixth review), since a sleeping disk may take longer than 10 to wake. A move's source copy kept for
    this is looked at up to three times, 30 s apart, before "1 copy stays in FROM: a folder here doesn't answer" is
    final. Meanwhile the move's line says "deleting their copies", and the next move waits.
  - All the other servers' folders are still read, not only those with a name in common: a link may lead from
    another name to the same files.
- **DM2** (amends C85 RC1's "two entries of one server"; tightened 2026-12-29 after a sixth review). **In any doubt,
  two saved entries are two servers**: one wrongly taken for two keeps files that could go, two wrongly taken for one
  delete somebody's with no word. A copied configuration folder, started on another port over the same files, is the
  usual second server, and its list agrees with the first's in every line.
  - No engine names itself: a Deluge host id is the web UI's own and a Transmission session id changes with each start,
    and whatever a daemon keeps on disk is copied with its profile. So only addresses and lists can tell.
  - The address first. One host at another port or path is two, whatever the lists say. So are two hosts (two names
    of one machine) at two ports, unless one of them is a proxy's (80 or 443).
  - Then the lists, for a name and an IP, a VPN or a proxy. Kept with each: when its 256 newest torrents were
    added, and the 256 newest it had and has no more. qBittorrent's `added_on`, Transmission's `added_date` and
    Deluge's `time_added` are each the daemon's own, whole seconds, set once and changed only by adding the
    torrent again. One daemon: torrents added in at least 8 different seconds are in both with the same time, and
    none says otherwise. One says otherwise when the newer list has it from before the older was read and the older
    lacks it, or the older has it and the newer lacks it and never had it.
  - The newest, since a copy differs from its source by what came after: among 3,000 torrents, the first 32 by hash
    seldom held one of its 20. 256 so that two lists read some time apart still meet; 14 KB in a file, twice that with those gone.
  - A list is as old as the server's last answer, not as the moment it was left or last changed: one left while lost
    would lack what was added since at the other address, and one unchanged would excuse a copy's own torrents.
  - The cost, files that stay: one server at two addresses with few torrents reads as two. So does one with more than
    248 added since the other entry was open, or one removed that the entry now open never saw, until each is
    opened again. Not covered: a copy at another host on the same port, or behind a proxy, with no torrent of its own yet.
- **DM3** (completes C85 RC1). A torrent with no folder of its own is asked for its files on the poll that shows it,
  and again once a link has its details, not at the next writing of the list, up to 5 minutes later. One left
  without its list "may use these files too: open it once, and omaseed knows"; a delete there still leaves the
  torrent alone, for that reason.
- **DM4** (completes C85 RC1, C14 E11). Disks seen here once at an address are seen for this question, whatever the
  free space says now: qBittorrent measures it every 30 s, so after a large delete, and at a start, the
  two figures part for a while. The others' files are then compared by the folders' names here, and a torrent
  that shares one, or has one in its folder, is left alone: "a torrent on attic uses its files: nothing done".
  - Seen once isn't seen now (sixth review): a server moved into a container at the same address writes another
    machine's paths. While its disks aren't seen, a name in common with another server's content is also said, "attic
    may use these files too: omaseed can't tell from here". A folder it first names while unseen counts both as
    one here (files stay) and as one that can't be placed (said).
  - A delete takes this machine's paths once, as its check begins, for the check and for its own delete. Taken again,
    disks unseen for that moment made the check forget what it had found, or left the files of a torrent already
    removed. A torrent whose folder has no name here by then has its files in "omaseed couldn't delete these files".

## C96 — v0.31.1: what v0.31.0 left (#422, #420, #403, #417, #423, #425, #426, #427; the fixes ruled 2026-12-30, their details assumed)

- **TR1** (completes C93 CN4, for Transmission). Names that chase each other (2 to 1, 3 to 2) are sent to a Transmission
  by an import only where this machine sees the files under their first ones. Files that already have the new
  names, or a folder out of sight: none of that torrent's renames is sent, it stays stopped and is named, in the
  words for a rename that would replace a file. Measured (`scripts/dev/research/410-names-already-there`,
  transmission.py): with the first file skipped, "2 to 1" is answered as done and moves the file that is 3's.
  - Not under a folder that gets a new name in the same import either, as on Deluge.
  - An unfinished file counts under its `.part` name, which a rename moves with it.
  - Assumed: with Transmission's incomplete folder on, both that folder and the save path must pass, and out of sight it
    counts as any other. Measured there too: the rename moves the other file, and the check reads 0 %. The rule
    that no rename replaces a file (C9) looks in both as well.
  - The other direction (1 to 2, 2 to 3) stays as it was: never sent, the torrent stopped and named as misplaced.
- **BP1** (completes C76 BU2, C85 RC4). Burst picked again on a burst omaseed still keeps, as after its mode was turned off
  elsewhere or its end only half landed, reads the server's limits first. Burst's go in force, as picked, and a
  limit someone else chose since is the turtle's from then on: it comes back when the burst ends. Each limit by
  itself. A turtle typed in omaseed while they are read wins. When they can't be read nothing is written, the
  footer says so, and the burst and its end are as they were.
  - More minutes for a burst in force still move only its end (C67 WT2 a) and read nothing.
  - An end still on its way when burst is picked again never takes the new burst's record with it.
- **PT1** (#420; completes C36 M10, C88 RU 3). A torrent a person or an agent stops by name leaves the pause that
  holds it, and one still on its way: the resume doesn't start it. Nor does a resume already on its way, for the
  force-started ones, which it sends after the others' start is answered.
- **PT2** (#420; completes C36 M10). A held torrent that was removed and added again isn't the one that was
  held: the resume leaves it as it is. Told by when the server says it was added, kept with the hold,
  after a restart too. One missing from a list is still held, since a server that starts lists its
  torrents a few at a time. One omaseed itself adds again keeps its hold (C88 RU 4).
- **PT3** (#420; completes C17 D3, C88 RU). "Free the space…" keeps the torrent it stops with those `CheckedStart` is to
  start, written before the stop. A pause pressed meanwhile holds it, and it starts once that is over. When files with
  downloaded pieces went, it is checked before that start. Stopped by a person meanwhile, it stays stopped.
  - Assumed: only a pause that has this torrent holds it. It ran, so one pressed before the free isn't about it. And a
    torrent started by name in omaseed leaves the pause that holds it, once the server took the start. One
    started in another app while it is held still counts as held: freed then, it waits for the resume.
  - Assumed: qBittorrent isn't made to let go of the files of a stopped torrent, by a short start and a stop, while a
    pause holds. Those files stay and are named; freed again after the resume, they go.
- **PT4** (#420; amends C88 PE2 as C88 PE1 has it). On Transmission the short start and stop of a move's copy with "No
  data found" waits for the pause to end, and its check, and the copies after it, with it.
- **PT5** (#403; ruled 2026-12-30; amends C70 SS2). "Free the space…" cut off by a switch starts its torrent again once
  omaseed is back on that server, if it was running and nobody stopped it in omaseed since. The free itself
  isn't taken up again. If files with downloaded pieces had gone, it is checked first, then started whatever that
  reads. After a quit it is the same. The footer says "it starts again when omaseed is back on that server".
  - Assumed: that check is kept until the server answered it. Already started by then, the torrent is stopped, checked and
    started, since the server still believes it has the pieces that went. A check that timed out, or was lost with the
    connection, is asked again the same way, with no switch: the footer adds "omaseed asks again". One
    the server refused isn't.
  - With that server removed nothing starts it: the strip says "1 torrent omaseed had stopped stays stopped", now the
    words for those stopped for a check too (C88 RU).
  - A stopped torrent that was started for a moment so that qBittorrent let go of its files, cut off then, "may have
    been left running there", as before.
- **MB1** (#417; ruled 2026-12-30; amends C55 SF1, answers C88 LM1). An agent's `move-back` is refused as its `move`
  is when a torrent outside it uses the files: `splits-shared`, before anything is asked, naming that torrent.
  "A move back splits nothing" was wrong: another torrent can have been pointed at the files since. The
  person's own move back in the window isn't checked for it.
  - Assumed: the torrents of it are those still where that move put them. One moved elsewhere since is outside it.
  - Assumed: each torrent says where it would go (`to`), as in PB1. A plan's `move-back` is also refused when a `locate`
    of the plan, before or after it, points a torrent at its files.
  - Assumed: one whose whole copy is still in its old folder is pointed there, and the copy the other uses stays (C61 FT6).
  - Still not refused: two moves back of a plan that would land on one file (C88 LM1).
- **LO1** (#422; ruled 2026-12-30; completes C85 RC6). The import sheet says how many damaged torrents the export left out,
  as the file's manifest counts them: a "!" line under the plan, none when there were none.
- **RT1** (#425; assumed; completes docs/32 F2). For up to one refresh after a rename (1.5 s as it comes) qBittorrent still
  has the file's old place, and a change of file priorities then has it rename the file again. That one fails, "File
  exists", and the log names the file by its new name (`scripts/dev/research/425-renamed-twice`). A failed rename
  isn't told when its reason is "File exists", its file has a name omaseed's own rename gave it, and it was logged within
  10 seconds of that one.
  - Those limits matter: later qBittorrent renames files itself to the name it lists (`.!qB` off a whole file, the folder of
    unwanted files), and one of those that fails is logged the same way. It is told.
  - A qBittorrent whose clock is further off, or that writes its reasons in another language, still has the second
    rename told as failed.
  - The names are those qBittorrent took from omaseed in this session. The lines so told apart are kept with the
    dismissed ones, for the next start. A rename made in another app can still be told as failed.
  - Waiting before the priorities was the other way: 1.5 s or more for each such torrent of an import.
- **SC1** (#426; assumed; completes C15 M5, C56 RF7). Files that torrents moving together share count once in the move sheet's size,
  its room and what lands on each drive. Only their file lists tell which, so the plan waits for the lists of
  those that share, up to 200 torrents; past that, or with a list the server didn't give, each counts whole.
  - Never less than is there: a file one of them has in part counts for both, and a skipped file, or a list that says more
    than the torrent has, takes nothing off.
  - The job's own look at the room does the same once those before it went. Its "N of M" still counts each torrent's
    own size, and so do a folder's figures in the rail.
- **WD1** (#427; assumed; amends C62 XC2's words). The padding lines of an import into Transmission say "have padding between their
  files", since a v1 torrent can have it too.
- **WD2** (#427; assumed; amends C42 Z6's words). The commands palette's footer says "type for settings, servers, torrents": with
  "to find" it left no room for `esc close` once kept inside its margin.
- **DM5** (#423; assumed; completes C95 DM1). A folder that doesn't answer is remembered with the mount its thread waits
  in, told by the mount's id. Another mount at the same place is asked again. With nothing mounted there the folder
  stays unanswered, since where its files are is still not known. So does every other folder and link that leads into
  where that share was.
  - Where a path leads is followed a link at a time before the disk there is asked, so every link into a network or FUSE
    mount already waited in is unanswered at once: 30 s and one thread for each such mount, not for each link.
  - The automount of one share (`x-systemd.automount`, a direct autofs map) is such a mount too. With only it left
    where the share was, nothing is mounted there: it stays unanswered until something else opens the folder and the
    share is mounted.
  - An autofs map of many names (an indirect one) isn't: each name in it is a share of its own, so only the folder
    asked is unanswered.
  - No limit on the whole read: several dead mounts still cost 30 s each. A drive of this machine that says nothing is
    still waited for folder by folder, as in DM1.
