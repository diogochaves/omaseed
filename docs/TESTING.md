# Testing omaseed

How omaseed is checked, in the order it is checked, and the rules every session and contributor
follows. The commands themselves are listed in `CLAUDE.md`; `README.md` says how to build.

## The layers

1. **Unit and QML tests** (`ctest --test-dir build -LE live`). QtTest for every `core` class and
   most of `integration` and `App`; `tst_<Name>.qml` (qmltestrunner) for each Kit component.
   Each QML file is its own ctest, once per skin (`tst_qml:<Name>`, label `skin-omarchy`;
   `tst_qml_console:<Name>`, label `skin-console`; all labelled `qml`), each in its own process
   with its own folders under `build/tests/qml-env/<skin>/<Name>`, so `ctest -j` runs them side
   by side and no file leans on another running first (#195). `ctest -R ':Main$'` runs one
   file; `build/tests/tst_qml` started by hand still runs the whole suite in one process.
   They run offscreen and need nothing else. CI runs them on every push, with warnings as errors.
2. **Live tests** (`ctest -L live`). Against two throwaway qBittorrents from
   `scripts/dev/test-server.sh`: the playground on `:8081` (no login from localhost) and the
   strict twin on `:8082` (real logins and an API key, kept in `~/.config/omaseed/dev.env`,
   outside the repo). Without `dev.env` loaded the strict tests skip and say so. The other
   engines have test servers of their own (DECISIONS C14 E11): Transmission 4.1 on `:8085`
   (`test-server.sh start --transmission`) and deluge-web 2.2 on `:8086` (`start --deluge`,
   its password `DELUGE_TEST_PASS` in `dev.env`), user processes with their config under
   `~/.local/share/omaseed-test/`, each with `seed` (three small generic torrents, complete
   and seeding) and `reset`. Transmission also runs as many people run it, in a container:
   `start --transmission-podman` puts LinuxServer's image (pinned to 4.1.3) in rootless
   podman on `:8087`, its `/downloads` and `/far` mounted from its profile, so a server
   saved for it needs a path map. `tst_enginerecognizer_live` recognises both; it skips a server
   that isn't running.
3. **Walks** (`scripts/dev/*-walk.sh`). The app driven through its own UI in an
   [omabox](https://github.com/diogochaves/omabox), an invisible desktop, checking what
   qBittorrent says and what is on disk after each step, with a shot per step and an `index.md`
   in the output folder. When a walk ends, passed or failed, `scripts/dev/look.sh` puts a
   1280 px copy of each shot in the folder's `look/`: an agent reviewing the walk reads those,
   at about half the tokens of a full one, and opens the full size beside them only for a
   detail (#251). `--interactive` shows the box as a window and waits for enter at each
   step. Most use the offline swarm (`scripts/dev/swarm.sh`): real downloads that never leave the
   machine.

   | Walk | What it covers |
   |---|---|
   | `swarm-walk.sh` | every torrent state the swarm can produce, in the table and details, then in the rows display; it ends on space |
   | `strict-walk.sh` | first run against `:8082`: cookie login and an API key |
   | `notify-walk.sh` | downloads finishing: one notice each, a click shows the torrent |
   | `magnet-walk.sh` | a magnet or `.torrent` opened with `xdg-open`: closed, hidden, running; with `gio open` (D-Bus activation) while quit; adds from outside where you are (C35, #220): the add window on the user's workspace, floating, focused, the main window unmoved, a "Torrent added" notice, `show it` to the main window, a hand-off under Omarchy's menu, a second hand-off joining from another workspace; a magnet added before its file list is in (#193); board 64's add window (C47): two columns for a pack (kind chips, toolbar, tree and flat, About this torrent), a one-file torrent's one-row list with its file renamed before the add and read back from qBittorrent, a magnet's wait on the right, one column on an 1100 px screen (`omabox mode`; interactive, left to the person) |
   | `create-walk.sh` | create a torrent from a folder (#146): "+ add ▾", public (the strip, seeding from where it is, the magnet copied, the `.torrent` read back with `scripts/dev/torrent-file.py`), the band while it hashes, private (saved in Downloads, the passkey only as dots, in no text of the window or line of the log), the site's copy back both ways, an unreadable and a missing folder, a cancel |
   | `actions-walk.sh` | renames (and the story telling them: own, outside omaseed, files, folders, a sheet run), categories, tags, automatic management (and the story telling them, C43: own, a tag on and off folding to nothing, automatic management's moves by the category, a category, tags and a location set through the API reading outside omaseed, the last-move block saying so), the Move… sheet, the floating action bar (a category and a new tag from its lists, the status line staying the server's), delete, skipped files that hold space (free the space, add it again), details › Files' pane (board 64, C47: `T` flat and back, a kind chip's word filtering, its box skipping every subtitle and ticking them again, checked with `torrents/files`, `× show all`) |
   | `settings-walk.sh` | the qBittorrent settings pane, against a qBittorrent in the box |
   | `servers-walk.sh` | two qBittorrents: first run, add, switch, an action on each, one folder on both, remove |
   | `backup-walk.sh` | a qBittorrent's torrents exported and imported through the app; `OMASEED_BACKUP_WALK_FROM=crossing`: into a Transmission, from it into a Deluge, and back (#88) |
   | `error-walk.sh` | a torrent going into error, and the app saying why |
   | `agent-walk.sh` | the words an agent asks the running omaseed (board 62, C45): `status`, `errors`, `log` and `moves`, each with `--json` (checked with `jq` and its exit code) and without (plain lines when piped). On the Transmission playground first: `log` is `no-log`, `errors --server playground` `not-current` (both exit 4), `moves --server playground` answers, `--server nobody` is usage (exit 2), `do` is reserved, `--skill` prints the guide and the box's `~/.config/omaseed/AGENTS.md` has its header. The skill (C48): `skill` prints the map (plain and `--json`), `skill library` the exit-code table (do's codes too) and the missing-files path; in the box's home `skill link` links `~/.agents` and `~/.claude` to omaseed's skill folder and leaves a folder of the box's own at `~/.codex/skills/omaseed`, `skill status` says so, a second link changes nothing, `skill unlink` takes out only its links, and AGENTS.md is the printed map. Then switched to `:8081` through the Status interface: a torrent in error (`swarm.sh break error`) in `errors` with its cause, `fix.do` and qBittorrent's warning about it, in `log` naming it, counted by `status`; moved from the window (`m`) to a folder it can write, `moves` has the landed move and its move back, `errors` nothing for it; `log --since` the earlier `next`; with omaseed quit, `status` exits 3. What an agent may do (board 67, C50), on three torrents the walk adds to the Transmission playground (its profile bound into the box, read-only): the gate (`do --list`; Fixes off, `do delete` never, `--delete-files` usage; Reads off set through Settings › General › Agents and read back from `state.json`: `status` exit 5, `skin list` 0), `do recheck` allowed (the strip and the journal say by an agent), `--dry-run`, the ask (↵ alone does nothing, tab to allow and ↵, esc refuses, unanswered under `OMASEED_ASK_TIMEOUT_MS`; the CLI's "Asking in omaseed's window…"), `do locate` (a wrong folder and a half one `not-found`, the right one 100 % on the daemon after the recheck, the story's Located line), `do remove` (refused on a healthy torrent; with its data gone asked, kept, added back from the strip; another from the Agents row's sheet), `--plan` (a dry run with a refused line, then one ask with a torrent unticked), `help agents`; on `:8081`, `do move` asked (a `j-` job, checked on the server and on disk, the id `moves` prints, the story) and `do move-back` by that id |
   | `skins-walk.sh` | a person's own skins (board 55, C37), every word run in a box and checked with `jq` and its exit code: `skin list` (the two built-ins, none yours); `skin clone console warm` (`$schema`, `cloned_from`, a face per seam; `skin.schema.json` beside AGENTS.md is omaseed's) and again (exit 2, bytes unchanged), a name taken in another case and a built-in's name refused; `check warm` (drawn, nothing dropped, the picture), a token out of range (dropped with its why), a broken file (exit 1); with the app open `skin use warm` (live, the log line) and a save while drawn (the line again: a repaint); Settings › Appearance's Skin row (yours · warm · open folder, the description, the yellow line for a drop and for a broken file; shots); `skin use omarchy`; with omaseed quit `skin use warm` (not live, state.json's `appearance.skin`, every other key kept); `warm.v2` cloned, checked, used and drawn at the next start |
   | `layouts-walk.sh` | a person's own layouts (board 66, C49), unpinned (`OMASEED_LAYOUT=""`), checked with `jq`, exit codes and the app's `layout: NAME` lines: a new install draws omarchy and chooses it; Speeds › status line picked through the palette clones omarchy into `mine`, chooses it and says "Saved as your layout mine."; an agent's save (by rename) redraws; `rail.width` 5000 dropped (`dropped 1`, the yellow line, `check --layout` names it); a broken file drawn as omarchy ("Fix the file first"); `layout clone` (exit 0, again `layout-exists`, a built-in's name `bad-name`); `layout use` live, `unknown-layout`, with omaseed quit (state.json, every other key kept, drawn at the next start); `check --layout roomy --display console` (the picture, no QML warning), a broken file exit 1, an unknown one exit 2; a state.json from before layouts migrated into `mine-2` with only its keys (shots) |
   | `menu-walk.sh` | the one menu shown by the tray, the bar widget and the window's mark, and a server's menu from the rail |
   | `stuck-walk.sh` | a finished torrent whose move into a full disk failed (a small tmpfs in a user namespace of its own, no password), and a recheck once room is made; then the add's room with a temp folder (board 64 §5, C47 I8–I12) on a box with its own qBittorrent, its temp folder in the box's `/tmp` (a tmpfs omaseed sees; the full one is out of a box's sight) and a fake one-file torrent 2 GiB bigger than that has free: two lines, the first red with its link, the switch off (`download_path` `""`), on (the temp folder), a category with its own incomplete folder under automatic management; every add stopped, nothing written. `OMASEED_STUCK_WALK_FROM=temp`: that part alone |
   | `move-walk.sh` | moving folders and selections: queue, places, partial packs, move back (with the loose files a folder move carried), recheck |
   | `search-walk.sh` | search through invented plugins (`scripts/dev/search-plugins.py`, whose rows are the offline swarm's): install from Settings, a failed install, a plugin off and on; a search filling in, a failed and a slow plugin and their answers; a folded magnet and a link (through its plugin) added and arriving; hide dead, `/`, uninstall |
   | `transmission-walk.sh` | a Transmission server (`:8085`, the playground; started, seeded and wiped afterwards when it wasn't up): the add sheet's two lines with the daemon's `incomplete_dir` on (board 64, C47 I8, I9: a glyph, no switch; the setting put back); a `.torrent` added through the add sheet with a label and a save path, renamed (its folder on disk follows, K28, and the story says so, C38 R7), moved through the Move… sheet, a label added and one taken off (the story: Labelled, then one folded Labels changed line, no label removed, C43), a label and a location set through the daemon's RPC (changed and moved outside omaseed, the last-move block saying so), deleted with its files; each step checked on the daemon's RPC and on disk. Then where omaseed sees the disks (the box again, the profile bound in with `--ro-bind`): a file by a torrent's name at the destination (left out, its file there differs: board 72, C61 FT1) and a move that copies, frozen halfway (SIGSTOP) so the busy band shows the growth probe's "N of M there" (a sparse 256 MB file copied into a folder in RAM, C63; the podman playground's `far/` is one). `OMASEED_TRANSMISSION_WALK_FROM=podman`: the same on the podman Transmission (`:8087`), saved with its path map: first run's detector finds the container, daemon checks read its paths and disk checks the mapped ones, the Move… sheet reads room and names here, open folder resolves to this machine's path |
   | `deluge-walk.sh` | a Deluge server (`:8086`, the playground: deluged behind deluge-web; started, seeded and wiped afterwards when it wasn't up): first contact with a deluge-web that has no daemon (the band, "no daemon"), then the server sheet's daemon step (K10) connecting it and saving its id; a `.torrent` added with a label and a save path; a magnet's files read through Deluge's prefetch before the add (from `metadata-peer.py`, a peer with only the metadata, named in the magnet's `x.pe`); the add sheet's two lines with the daemon's `move_completed` on (board 64, C47 I8, I9, #277), the switch off (`core.get_torrent_status`: `move_completed` false, `download_location` Save to) and on (`move_completed_path` Save to), the setting put back; renamed (the shown name only: the folder keeps its own, K28); a new label typed in capitals (offered lower case, K15) and the label taken off (the story, C43: no line for the add's own label, the two edits folded into one line); the Label plugin turned off on the daemon (the labels go, C says why) and on (no story line); a ratio limit that removes; a label set through deluge-web (changed outside omaseed); a label with a folder on a paused torrent with no data (Will land in FOLDER, by its label); a move; a 1 GiB move from one tmpfs to another (all in RAM, C63) with deluged slowed, so the band shows Deluge's own % (K21; skipped without two tmpfs); a move into a folder Deluge can't make (it says nothing: read as failed, sent once); a move into a read-only folder (Error, paused, a resume leaves it, the recheck clears it, K24); one Settings › Deluge switch written to core.conf and back; deleted with its files. Each step checked on deluge-web's `/json` and on disk |
   | `engines-walk.sh` | Transmission as people run it away from this machine (#252), on daemons of the walk's own (never the playgrounds), each stage in a box of its own: **auth**, a Transmission with `rpc-authentication-required` (a random login kept in its profile, `~/.local/share/omaseed-test/transmission-auth`): first run with no login asks for one, a wrong one reads "wrong username or password", the right one connects, the password in the box's keyring and not in `servers.json`, and back after a restart; **https-path**, a Transmission with `rpc-url` `/seedbox/` behind `scripts/dev/tls-proxy.py` (HTTPS, a self-signed certificate made in RAM): the web UI's address pasted, "untrusted certificate", trust it, the RPC found beside the web UI, the pin saved and used after a restart, and the RPC's own address too; **old**, Transmission 4.0.6 and 3.00 in rootless podman (LinuxServer's images): C14 E3's refusal, no save anyway; **remote**, a daemon whose folder the box can't see and no path map: open folder, the Move… sheet (Transmission's count, names unchecked) and the move itself, the status line's free space (the daemon's, and when the daemon says it is unknown), Space by drive ("omaseed can't see this drive"). `OMASEED_ENGINES_WALK_FROM` / `_ONLY` pick stages. Deluge's password is `deluge-walk.sh`'s |
   | `big-walk.sh` | a big library (#314, #323): the box qBittorrent with 3,500 generated torrents (`app-box.sh up --qbt --big N`, `scripts/dev/big-library.py`: sparse files in the box's RAM, piece hashes of zeros), omaseed with its stall probe; the first load (reported), Space for the whole library held through several polls and back to the table, then `do --plan` with 1,370 rechecks in three lines and the sync that follows. Each stage prints its longest main-thread stall and how many went over 200 ms, and fails over `OMASEED_BIG_LIMIT_MS` (500 for Debug); `OMASEED_BIG_N` and `OMASEED_BIG_BUILD` (`build-release`) change the size and the build |

   A box is a new install, so omaseed starts on the rows display there (DECISIONS C24 H4). Each
   walk pins the display it reads with `OMASEED_DISPLAY` (`table`, `rows` or `space`, which also reads the shelves' old `overview`: every
   scope starts on it); all but the swarm walk's rows pass read the table. Every walk, ctest and
   `app-box.sh` also pin `OMASEED_LAYOUT=omarchy` (C49: the built-in drawn, edits kept in
   memory); the layouts walk alone sets it empty, so the box's own choice and files are used.

   `OMASEED_ACTIONS_WALK_FROM=disk` runs only the actions walk's board 44 steps. Their ntfs3 side
   (a tick that allocates in full) needs a loop image udisks mounts on this machine, which a box
   can't write to: `ctest -R tst_skipped_ntfs3_live` runs it against the playground, and
   `ctest -R tst_app_tickroom_live` a tick that doesn't fit on a FAT image (it waits, C28).

   `move-walk.sh` takes about 12 minutes; `OMASEED_MOVE_WALK_FROM` set to `selection`, `sheet`,
   `history`, `big`, `music` or `remote` starts it later, and `loose` runs only the loose files
   carried there and back. Its `big` step reads a sheet's line
   with `tesseract` where the accessibility tree cuts it at 80 characters (without it, only the
   line's start is checked).

4. **Visual check** (`omabox check run … -- scripts/dev/visual-check.sh`). The screens the walks
   reach (library, details, menus, palette, help, the add sheet, the rows display and space,
   every Settings page, the bar widget, and last a torrent that needs you, the pieces, the
   trackers, picked rows, a refused action's strip, two servers, and a Transmission's and a
   Deluge's Backup with the import sheet's crossing blocks) compared with a baseline:
   "same", or which region changed and which elements moved. The two engines are the box's own,
   so Arch's `transmission-cli` and `deluge` must be installed.
   The baseline is per machine and GPU, in `.local/visual` (not committed): make it once with
   `--approve` (three runs, 12 to 15 minutes); a check takes about 4 minutes. To see only what a branch
   changed, make one from the installed release into a scratch folder
   (`OMASEED_BUILD=/usr/bin … --approve --base DIR`) and compare the branch's build with it. Each skin has its
   own pass and baseline: `OMASEED_SKIN=console … --keep fonts --base .local/visual-console`
   (DECISIONS C31).
5. **A person's pass** (`docs/manual-tests/*.md`). What tests can't judge: whether it reads well,
   looks right and feels right. Each plan names its setup, its steps and what each should show.
   `scripts/dev/manual-box.sh` makes a throwaway desktop with omaseed built from the checkout and
   two qBittorrents of its own; a plan's own script fills it (`scripts/dev/move-library.sh` for
   [moves](manual-tests/moves.md)). A plan across engines starts its box with `app-box.sh up
   --qbt --and-transmission --and-deluge --interactive` instead
   ([a library crossing engines](manual-tests/library-crossing.md)). Transmission and Deluge as
   people run them (a login, HTTPS on a path of its own, an old daemon, disks omaseed can't see)
   have [their own pass](manual-tests/engines.md), on `scripts/dev/engines-walk.sh --interactive`.
   [The window, judged by eye](manual-tests/the-window.md) is the pass over the frame, library,
   details, sheets and menus: each line asks only what a person judges and names the test that
   covers the rest. Every plan is optional and never holds a release (DECISIONS C33).

## The order

Automated first, then a person. Before asking anyone for a manual pass of a feature, its tests,
its walk and the visual check pass on the same commit. A person's pass is for wording, look and
feel, and for what a walk can't reach; anything it finds that a walk could check becomes a walk
step, so it is checked every time after.

## The rules

- **Never a real library.** Tests, walks and scripts talk to the playground, the strict twin, a
  box's own qBittorrent, or the swarm. A script that takes a Web API URL refuses `:8080`.
- **Take turns on the playground.** Several agents on one machine share `:8081` and the swarm:
  wrap every live ctest and every walk in `flock -o LOCK …`, LOCK being one file they all name
  (`/tmp/claude-$UID/omaseed-playground.lock`). `-o`, so nothing the command starts keeps the
  lock. Start, stop and restart the playground with `test-server.sh` outside the lock. The
  servers the scripts start themselves (`scripts/dev/detach.sh`: qBittorrent, the swarm's
  tracker and leecher) take none of their caller's descriptors, so a walk that restarts the
  playground (`error-walk.sh`) doesn't hand the lock to it either (#141).
- **Ask the window's tree for a node, never grep the whole of it (#406).** The plain `omabox tree`
  stops at 50 rows of a list and at 80 characters of a name, so a grep of it can miss what is
  there. Read with `--find` (its states in any order: `"NAME" [focused checked]`) or `--json`, never
  `--all`, which lists hidden nodes. That something is *not* there goes by `tree_absent`
  (`scripts/dev/tree.sh`): a read that failed or was cut short doesn't pass for an absence.
- **No writes a check doesn't need (DECISIONS C63).** Solid-state drives wear with every
  write, so a test writes only the bytes its check is about. Load is faked, never made: a busy
  or saturated disk is `scripts/dev/fake-diskstats.py` writing counters to a tmpfs, read through
  `OMASEED_TEST_DISKSTATS` (with `OMASEED_TEST_ROTATIONAL` naming the device), never writers on a
  real drive. Filler that only takes room (a full disk, a big file) goes on a tmpfs or is
  sparse. Data a check reads back stays as small as the check allows. A copy that must be
  seen growing goes into a tmpfs, from a tmpfs or a sparse file (`move-walk.sh`'s big folder,
  `deluge-walk.sh`'s big move, `transmission-walk.sh`'s move that copies), never onto a drive.
  Every test binary's scratch files are in RAM too (#365): `tests/OffscreenDefault.cpp` points
  `TMPDIR` at `/dev/shm` when that is a tmpfs with 1 GiB free, so `QDir::tempPath()` and each
  `QTemporaryDir` are there whatever `TMPDIR` the caller had (a container's small `/dev/shm`
  is left alone; `OMASEED_TEST_TMPDIR` names another folder on purpose).
  So is the data home, where an App that starts keeps its seed ledger and backups (#366): each test
  process gets its own `/dev/shm/omaseed-tests-XXXXXX`, whatever `XDG_DATA_HOME` it was given, and
  deletes it as it ends; what a killed run leaves goes with a later one. Without room there it is
  `build/tests/data-home` (a QML file's, its own under `qml-env/`), never the real one. A test whose
  App saves servers, settings or their `libraries/` gives it a config home too, in a `QTemporaryDir`.
- **Stalls are measured, not guessed.** `OMASEED_STALL_LOG=FILE` starts a probe on omaseed's
  main thread: a 20 ms timer whose every late tick past `OMASEED_STALL_MS` (default 200) appends
  `stall N ms at T ms · WHAT` to FILE (the gap, the ms since start, and what ran during it:
  `sync` for a poll applied, `plan` for a `do --plan`, and timed sections that took 20 ms or
  more, `sync.apply`, `sync.models`, `sync.synced`, `rows.changed` (the row changes' signals
  and everything they set off, QML included), `rows.updated`). Unset, no timer is made. `app-box.sh`
  passes both through; `big-walk.sh` reads them per stage.
- **Costly checks once per step (#196, #209).** While working, a plain `omabox check run` (one
  run, about a third of `--approve`'s time) says what changed: read its `report.png`. Approve
  (`--approve`, three runs, the new baseline) once per step, at its last commit. A walk longer
  than a few minutes runs in the background and its end is waited for (the agent's own
  completion notice, `omabox wait`), never polled with `until pgrep …; sleep`; a loop that greps
  its own command line never ends. Builds take `-j4` (`CMAKE_BUILD_PARALLEL_LEVEL=4` in the
  project's agent settings), at most two builds at once; a builder runs only the tests it
  touched, and the full suite, walks and visual check run once at the end of a build. When
  `ccache` is installed, CMake uses it for every build tree (worktrees share objects).
- **Anything with a window runs in a box.** Apps, test binaries outside `ctest`, the tray, the
  bar, notifications, the keyring: an omabox, never the desktop you are using.
- **Test scripts are committed and re-runnable.** A script that builds test state (a library,
  destinations, servers) or drives a test lives in `scripts/dev/`, is shellcheck-clean
  (`scripts/dev/shellcheck.sh`), is listed in `CLAUDE.md`, and can run again on the same box. A
  manual plan lives in `docs/manual-tests/`. Nothing a test needs lives only in someone's
  temporary folder.
- **Research is kept.** A script that answered a question about qBittorrent, libtorrent or a
  filesystem goes in `scripts/dev/research/<issue>-<topic>/` with a README: the question, the
  commands, what they printed. See [the index](../scripts/dev/research/README.md).
- **Public repo.** No real paths, server names or torrent names from anyone's library in tests,
  plans, shots or issues; boxes use `/home/sbx` and `/tmp` paths.

## Adding a walk

Start from the closest existing walk: its helpers (`api`, `keys`, `press`, `expect_text`,
`expect_count`, `shot`, `step`) are copied, not shared. Seed state through the API or files in
the box, drive the app through its own keys and its accessibility tree (`omabox tree`), and
check the server and the disk after each step, not only the screen. Wait on conditions, never on
fixed sleeps alone: a busy machine is slower. Add an `OMASEED_<NAME>_WALK_FROM` start point when
the walk is long. List it in `CLAUDE.md` and in the table above.

## Adding a manual plan

`docs/manual-tests/<feature>.md`: what the walk already covers (so the person doesn't repeat
it), the setup as commands (a script in `scripts/dev/` when it needs data), and numbered steps,
each "do this, then you should see that". Use only box paths. When a step turns out to be
checkable, move it into the walk and keep the plan for what remains.
