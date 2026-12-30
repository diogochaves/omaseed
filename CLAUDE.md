# omaseed — instructions for agents

Native Linux desktop client for qBittorrent, Transmission and Deluge, Omarchy-first. C++20 + Qt 6 Quick, CMake, MIT.
Read in this order before changing anything: this file → `README.md` → `docs/ARCHITECTURE.md`
(the layers and the theme rules) → `docs/DECISIONS.md` (rulings the code cites) →
`docs/05-ui-spec-v2.html` and the numbered boards after it (the design; open them in a browser).
A maintainer's private `CLAUDE.local.md` beside this file, when there is one, adds to it.

## Non-negotiables

- **The approved design is v2** (`docs/05-ui-spec-v2.html`). **Never edit it**, nor a board
  that has been ruled. A design change is a new numbered board (`docs/NN-….html`) and needs
  the maintainer's approval before it is built.
- **MIT only. No code copied from qui, qBittorrent, Taurent or any GPL project.** Read them
  for behaviour, implement against the public qBittorrent WebUI API v2 (2.15).
- **Know which qBittorrent you are talking to.**
  - A real library on this machine (often `http://127.0.0.1:8080`) is off limits to agents.
    The only permitted contact is the first-run detector's TCP port probe, which never
    authenticates.
  - `http://127.0.0.1:8081` is the playground: `scripts/dev/test-server.sh start`. Localhost
    is auth-bypassed, so no credential is needed. Add, delete, `reset` at will.
  - `http://127.0.0.1:8082` is the strict twin: `scripts/dev/test-server.sh start --strict`.
    Real auth: cookie login with `QBT_STRICT_USER`/`QBT_STRICT_PASS`, Bearer with
    `QBT_STRICT_API_KEY` from `dev.env`. Never `reset --strict`: the key lives in that profile.
    The first `start --strict` makes a random login (and a key, if there is none) and saves
    it to `dev.env`; `rotate --strict` changes the login and keeps the key.
  - The other engines (DECISIONS C14 E11), user processes with config dirs under
    `~/.local/share/omaseed-test/`, never the system units: Transmission 4.1 on
    `http://127.0.0.1:8085` (`start --transmission`, no login) and deluge-web 2.2 on
    `http://127.0.0.1:8086` (`start --deluge`, its daemon on :58847; the password is
    `DELUGE_TEST_PASS` in `dev.env`, made with the profile). Transmission as people run it
    in a container: LinuxServer's image in rootless podman on `http://127.0.0.1:8087`
    (`start --transmission-podman`, no login; never sudo or the system Docker), reached
    through a path map (`/downloads`, `/far` to its profile's folders).
- Credentials live in `~/.config/omaseed/dev.env` (0600, outside the repo). Load with
  `set -a; . ~/.config/omaseed/dev.env; set +a`. Never print them, never commit them: no
  credential is written in the repo. Scripts and tests read `QBT_STRICT_*` from the
  environment, and live strict tests skip when those are unset.
- No `sudo`. If something needed is missing, stop and report it.
- Follow the theme rules in `docs/ARCHITECTURE.md` exactly: no hex colours in QML, only
  `Theme` roles; sizes from `base-size`; fills 4/8/18/22 %; hairlines at 12 %.

## Layout

```
CMakeLists.txt            top-level, Qt 6.8+, C++20, warnings as errors in CI
src/core/                 pure Qt, no QML: api client, sync model, servers, secrets, parsing
src/integration/          dbus, tray, notifications, theme reader, hooks, xdg helpers
src/ui/                   main.cpp, App (app/), QML kit (qml/Kit/), views (qml/Views/)
plugin/                   the companion bar widget (a Quickshell plugin), and its status file
tests/                    QtTest unit tests (core, integration, app) + qmltestrunner tests
data/                     .desktop, icons, hyprland rule snippet, theme-set hook, menu row
packaging/                arch/ PKGBUILD, omarchy/ package.json for omarchy-pkgs
scripts/dev/              test-server.sh and other developer scripts
docs/                     architecture, decisions, the design (spec v2 and the boards), releasing
.github/workflows/ci.yml  CI: Arch container, -DOMASEED_WERROR=ON, ctest -LE live, lint, shellcheck
```

## Commands

```
export PATH="/usr/lib/qt6/bin:$PATH"            # qmllint, qmlformat, qmlls, qmltestrunner
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug  # shared libs + split DWARF outside Release (#364); one build/ per checkout, reused, never a second tree
cmake --build build
ctest --test-dir build --output-on-failure        # unit + qml tests
ctest --test-dir build -L skin-console            # the QML suite again, under the Console skin
ctest --test-dir build -R ':Main$'                 # one QML file, both skins (tst_qml:Main, tst_qml_console:Main; #195)
QT_QPA_PLATFORM=offscreen ./build/omaseed --help  # headless smoke
./build/omaseed                                   # real run under Hyprland
qmllint src/ui/qml/**/*.qml && qmlformat -i <file>
scripts/dev/shellcheck.sh                          # every tracked shell script (also ctest -R shellcheck)
cmake --build build --target update_translations   # after adding or changing a `%n` string: refresh translations/omaseed_en.ts, then fill its singular and plural (ctest -R tst_translations checks; DECISIONS C41)
scripts/dev/test-server.sh start|stop|status|reset|seed [--strict]
scripts/dev/test-server.sh rotate --strict        # new random strict login in dev.env; key kept
scripts/dev/test-server.sh start|stop|status|reset|seed|log --transmission  # Transmission on :8085
scripts/dev/test-server.sh start|stop|status|reset|seed|log --transmission-podman  # Transmission in rootless podman on :8087 (linuxserver/transmission 4.1.3; path map /downloads, /far)
scripts/dev/test-server.sh start|stop|status|reset|seed|log --deluge        # deluge-web on :8086
scripts/dev/transmission-fixtures.py [OUT]           # re-record tests/fixtures/transmission/ from :8085 (its own torrents, removed after)
scripts/dev/deluge-fixtures.py [OUT]                 # re-record tests/fixtures/deluge/ from :8086 (+ :8085 as a peer; its own torrents and labels, removed after)
scripts/dev/foreign-torrents-file.py IN OUT --engine transmission|deluge  # a qBittorrent's torrents export rewritten as that engine's file (manifest engine, labels): the import sheet's crossing blocks without its exporter (#88)
scripts/dev/crossing-file.py OUT --torrents DIR    # a qBittorrent's torrents export with one of each thing another engine can't keep, the same bytes every time: what visual-check.sh opens in the import sheet on a Transmission and a Deluge of the box's own (#259)
scripts/dev/program-torrent.py OUT                 # "Night Train (1959)": a film with Codec/codec_pack.exe, invented pieces, nobody seeds it (C57's program check in the walks)
scripts/dev/fake-diskstats.py OUT DEVICE [--busy PCT]  # a saturated disk played in RAM (OUT on a tmpfs), read through OMASEED_TEST_DISKSTATS=OUT with OMASEED_TEST_ROTATIONAL=DEVICE; never real writers (DECISIONS C63)
scripts/dev/swarm.sh start|seed|status|break CASE|fix|reset|stop   # offline swarm: real downloads on :8081
scripts/dev/swarm.sh leech start [--rate KIB]|status|stop  # a leecher on :8084 pulls from :8081, nonstop: live uploads
```

The walks and boxes below run the app in an [omabox](https://github.com/diogochaves/omabox), an
invisible Omarchy desktop, so nothing opens on the real one:

```
scripts/dev/swarm-walk.sh [OUT] | --interactive   # every torrent state, shown in the app in an omabox
scripts/dev/strict-walk.sh [OUT] | --interactive  # first run + cookie / API key login against :8082, in an omabox
scripts/dev/notify-walk.sh [OUT] | --interactive  # downloads finish: one notice each, a click shows the torrent
scripts/dev/magnet-walk.sh [OUT] | --interactive  # xdg-open a magnet / .torrent: the add sheet, closed, in the tray, duplicate; gio open (D-Bus) while quit; adds from outside where you are (the add window on your workspace, the main window unmoved, the notice; show it; under the menu; joined on another workspace); add before the list; a .torrent from the add window with a file unticked (priority 0 on the server, never written; OMASEED_MAGNET_WALK_FROM=unticked alone, #181); both add sheets at once, each on its own magnet's lookup (#408; =both alone); board 64's add window: two columns for a pack (chips, toolbar, flat, About), a one-file row renamed before the add (read back on the server), a magnet's wait on the right, one column on an 1100 px screen; board 68's program check (chip, line, skip it, undo, a batch row's mark; never added; OMASEED_MAGNET_WALK_FROM=program alone) and its guessed category (four stopped magnets on one tracker, three in films: a fifth opens guessed, Save to follows, clear; =guess alone), then the magnet's wait in three groups (known now with that guess, coming with the list, meanwhile; a faster lookup clock to "may never come"; =wait alone)
scripts/dev/actions-walk.sh [OUT] | --interactive # renames (and the story telling them, C38), categories, tags, auto-TMM, set location (and the story telling filing and places, own and outside omaseed, C43), the action bar (its category and tags lists), outcome strip, mouse picks, delete, skipped files on disk, details › Files' pane (T flat, a kind chip, its box skipping every subtitle, × show all): checked on server and disk (OMASEED_ACTIONS_WALK_FROM=disk); a program in a film added stopped, its Files line, skip it at 0 on qBittorrent, undo (OMASEED_ACTIONS_WALK_FROM=program)
scripts/dev/settings-walk.sh [OUT] | --interactive  # Appearance › Skin (Omarchy, Console, following a fixture console-skin.json in the box), Appearance › In the Omarchy menu (on, Trigger › Torrents › Speeds › Turtle on the box qBittorrent, off: the menu file back byte for byte), General › Agents' gate lines (Fixes allow and Reads off from the row, read back in the box's state.json, put back), the everything palette's settings on the box qBittorrent (a switch flipped from its row and read back in the pane, Skin chosen and put back, `port` + enter landing on Listening port), then the qBittorrent settings pane on a box-owned qBittorrent: sections, switches, Web UI port and API key confirms
scripts/dev/servers-walk.sh [OUT] | --interactive # two qBittorrents: first run, add, switch three ways, an action each side, one folder on both (a delete on one keeps the file the other uses, #400), remove
scripts/dev/backup-walk.sh [OUT] | --interactive  # a qBittorrent's torrents exported and imported through the app, checked on both servers
OMASEED_BACKUP_WALK_FROM=crossing scripts/dev/backup-walk.sh [OUT]  # a library crossing engines and back (#88): a box qBittorrent's export imported into the Transmission playground (:8085, started and stopped if it wasn't up; both read the box's ~/Torrents, through a path map), checked on the daemon (labels, rename, skipped file, verified, seeding or stopped), exported from Transmission, imported into the Deluge playground (:8086, the same way; its one label per torrent, the tags said as left behind, the labels made first), checked on deluge-web's /json, exported from Deluge, imported into an empty box qBittorrent, compared with the source (categories back, no tags); the files' sha256 unchanged. Without DELUGE_TEST_PASS (the environment or dev.env) the Deluge stage is skipped and said
OMASEED_BACKUP_WALK_FROM=hybrids scripts/dev/backup-walk.sh [OUT]  # what a crossing can't carry into Transmission (#257, C62) and the names it keeps (#354, C64): six KiB torrents of 16 KiB pieces made by the box qBittorrent's creator (a padded hybrid, a hybrid whose padding repeats a name, a v2-only one, a hybrid with a conflicting .pad/ file there first, a pack without its top folder, Half Done exported at 50 %), exported and imported into the Transmission playground (:8085, started if not up; its rename_partial_files turned on for the stage, put back after): the sheet's red line (2), the padding line with its size, the no-top-folder line, the .part line with its switch keep their names on, import 4; on the daemon the padded one 100 % and seeding, the conflict stopped short, Half Done stopped at 50 % (omaseed's own check, C65), the refused absent, rename_partial_files on again; the result names them and says the setting is on again, no Not done; pads sparse; no *.part in ~/Torrents; sha256 unchanged. With DELUGE_TEST_PASS the same file into :8086: no new line, five 100 %, Half Done left stopped. Both daemons cleaned after
OMASEED_BACKUP_WALK_FROM=partback scripts/dev/backup-walk.sh [OUT]  # a library leaving Transmission gets its .part names back (#361, C66): two KiB torrents of its own made in RAM (/tmp, an hour old, half their bytes wrong), added to the Transmission playground (:8085, started if not up; rename_partial_files on for the stage, put back after) and verified to 50 % with their unfinished files named .part (on disk); omaseed in a box with the RAM folder bound in and in the path map: Settings › Transmission › Backup's yellow line (2 have unfinished files named .part…) with its switch name unfinished files back on; the export: the result names them back, the setting off while checked and on again; no .part left, rename_partial_files on, both still 50 %, no partialNames in the import journal; then .part again, the switch off with space, a second export: the warning repeated, nothing renamed. The torrents and the RAM folder removed after
scripts/dev/error-walk.sh [OUT] | --interactive   # a torrent goes into error: the row's cause, the error block, one notice
scripts/dev/agent-walk.sh [OUT] | --interactive   # the words an agent asks (status, errors, log, moves; --json and plain), on the Transmission playground then :8081: no-log, not-current, unknown-server, --skill and AGENTS.md; the skill: skill and skill library printed (do's exit codes, the missing-files path), skill link in the box's home (~/.agents, ~/.claude; a folder of its own at ~/.codex left), status, a second link, unlink (only ours), AGENTS.md the printed map; the acting part on three Transmission torrents (board 67, C50): the gate (do --list, Fixes off, never, --delete-files, Reads off set in the Agents row: status 5, skin list 0), do recheck allowed (strip and journal · by an agent), --dry-run, the ask (↵ alone nothing, tab+↵ allows, esc refuses, OMASEED_ASK_TIMEOUT_MS unanswered; "Asking in omaseed's window…"), locate (wrong folder, half, right: 100 % on the daemon, the story's Located), remove (healthy refused; files gone: asked, kept, add back from the strip and from the row's sheet), --plan (a refused dry run, one ask with a torrent unticked; a move line on a copy already there: its group "Use the copies in TO · 1", one ask), help agents (--for gemini); then :8081: a torrent in error (cause, fix, its log line, needs you), moved from the window (moves: landed, move back), log --since, do move asked (j- job, server and disk, moves' id, story) and do move-back by that id; omaseed quit: exit 3
scripts/dev/skins-walk.sh [OUT] | --interactive   # user skins (#221, C37): skin list, skin clone (its file, a second clone refused), check (drawn, a token dropped, a broken file exit 1), skin use with the app open (live, a save repaints), the Skin row (yours, its yellow line for a drop and a broken file), skin use omarchy, skin use with omaseed quit (state.json, other keys kept), warm.v2 drawn at start
scripts/dev/layouts-walk.sh [OUT] | --interactive # layouts (#288, C49), unpinned (OMASEED_LAYOUT=""): omarchy at a new install, a row's edit (Speeds, through the palette) clones it into mine ("Saved as your layout mine."), an agent's save redraws, a key out of range dropped (the yellow line), a broken file drawn as omarchy ("Fix the file first"), layout clone (exists, bad-name), layout use live, unknown-layout, use with omaseed quit (state.json, other keys kept, drawn at start), check --layout's picture (no QML warning) and exit 1 for a broken file, a state.json from before layouts migrated into mine-2; then placements (#289, C59): a layout with rail.side right and statusLine top chosen live (library, seed, log, a 900 × 700 window, the alt-speed choice opening under the chip, `l` to the rail and `h` back; OMASEED_LAYOUTS_WALK_FROM=placements alone)
scripts/dev/menu-walk.sh [OUT] | --interactive    # the one menu: tray, bar widget ⋯ and the window's mark (ctrl+.), a server's menu from the rail, server switches, quit
scripts/dev/stuck-walk.sh [OUT] | --interactive   # finished into a full disk (a 24 MiB tmpfs in a user namespace of its own: no password): the stuck move's red block, then a recheck moves it; then the add's room with a temp folder (a box qBittorrent's in its /tmp tmpfs, overfilled by a fake torrent): two lines, the first red, the switch off (download_path ""), on (the temp folder), a category's own incomplete folder
OMASEED_STUCK_WALK_FROM=temp scripts/dev/stuck-walk.sh [OUT]  # the temp-folder part alone
scripts/dev/drive-walk.sh [OUT] | --interactive   # board 71 (C60): stalled downloads on a box qBittorrent whose drive fake-diskstats plays as a 99 % busy hard disk from RAM (C63, no real load): the status line's word, ↓'s mark, the card and its two links (show the N: the drive's downloads only; queue settings), "something else on this machine", the word gone after BZ2's minute under 70 %, never on a drive not read as a hard disk; while saturated, `status` as an agent reads it (BZ8: drives[], whySlow with stop-downloads' hashes matched to the box qBittorrent's downloads, Slow/Way out lines) and the box qBittorrent SIGSTOPped (a timeout: BZ7's "busy writing to FOLDER" once, the body not repeating it, status's line keeping it; gone after SIGCONT)
scripts/dev/big-walk.sh [OUT] | --interactive     # a box qBittorrent with 3,500 generated torrents (app-box.sh --big), omaseed's stall probe (OMASEED_STALL_LOG): the first load, Space held through polls (#314), do --plan with 1,370 rechecks and its sync (#323); each stage's longest stall, failed over OMASEED_BIG_LIMIT_MS (500); OMASEED_BIG_N, OMASEED_BIG_BUILD=build-release
scripts/dev/big-library.py BACKUP CONFIG CONTENT BOX_CONTENT [N]  # N torrents (3500) straight into a qBittorrent profile, complete and seeding; sparse files, zero-piece hashes (C63)
scripts/dev/space-walk.sh [OUT] | --interactive   # board 69 (C58): Space on a box qBittorrent with ~40 small torrents (made in the box's /tmp RAM, sparse for size; six in its HOME, one elsewhere, two incomplete, three trackerless) and two offline trackers in the box (127.0.0.1 private, 127.0.0.2 public; swarm-tracker.py's seedsByHash plays 0, 1, 4, 38 seeders): a shot by folder, drive and tracker, `b` cycling and a click on the switch, a strip per group, "private", elsewhere by drive, by tracker's bytes equal to `omaseed space --by tracker --json`, the grouping kept after a restart (state.json); a tracker's name clicked (the rail goes there), its strip's alone clicked (seeds:alone, the same torrents in rows, ctrl+a, esc)
scripts/dev/search-walk.sh [OUT] | --interactive  # search: invented plugins installed in Settings, a search filling in, failed and slow plugins, a magnet and a link (through its plugin) added and downloaded, × esc clears, uninstall, the rail (a plugin unticked, a type, recent, an off plugin and install a plugin… to the pane), folded: plugins ▾ back, manage plugins… to the pane, no Python (Python gone from under the box qBittorrent: the empty state says so); OMASEED_SEARCH_WALK_FROM=nopython for that stage alone
scripts/dev/search-plugins.py make DIR [--slow S] # four invented nova3 search plugins answering with the offline swarm's torrents (never a real site)
scripts/dev/create-walk.sh [OUT] | --interactive  # create a torrent (#146): + add ▾, public (strip, seeding, the .torrent read back), the band, private (saved, passkey only as dots), the round trip both ways, errors, cancel
scripts/dev/move-walk.sh [OUT] | --interactive    # folder and selection moves, queue, places, partial pack, move back (the loose files too), recheck (~12 min; OMASEED_MOVE_WALK_FROM=loose|copy|selection|sheet|history|big|music|remote; copy: the copies already there, board 72)
scripts/dev/transmission-walk.sh [OUT] | --interactive  # on the Transmission playground (:8085, started, seeded and wiped if it wasn't up): the add's two lines with incomplete_dir on (no switch; put back), add with a label and a save path, rename (its folder too, and the story says so), move, a label on and one off (one folded story line), a label and a location set through the RPC (the story: outside omaseed), delete with files; each checked on the daemon and on disk; Settings › Transmission › Backup with the daemon's .torrent files out of sight (their folder…, export links…); then, where omaseed sees the disks (the box again with --ro-bind), Backup's export to a file (read back: its manifest, a record and a .torrent per torrent), a name already at the destination (left out: Transmission would replace it) and a move that copies, frozen halfway: the busy band's "N of M there"
OMASEED_TRANSMISSION_WALK_FROM=podman scripts/dev/transmission-walk.sh [OUT]  # the same on the podman Transmission (:8087) with a path map: first run finds the container, daemon checks on its paths, disk checks on the mapped ones, open folder resolves to this machine's path, Backup's export through "their folder…" (the container's torrents folder as this machine has it) read back
scripts/dev/deluge-walk.sh [OUT] | --interactive  # on the Deluge playground (:8086, started, seeded and wiped if it wasn't up): first contact with no daemon and the server sheet's daemon step, add with a label and a save path, a magnet's files from Deluge's prefetch (a metadata-only peer, scripts/dev/metadata-peer.py), the add's two lines with move_completed on (switch off: download_location = Save to; on: move_completed_path = Save to; put back), rename (name only), relabel and label off (the story: one folded line, none for the add's own label or the plugin's flip), the Label plugin off and on, a ratio limit that removes, a label set through deluge-web (changed outside omaseed), a label with a folder on a waiting torrent (Will land in), a move, a big move with Deluge's % (deluged slowed), the move Deluge drops silently (failed, never resent), a failed move paused until a recheck, one Settings › Deluge switch, delete with files; each checked on deluge-web's /json and on disk
scripts/dev/engines-walk.sh [OUT] | --interactive  # Transmission as people run it (#252), on daemons of its own (:8096 with a login, :8097 rpc-url /seedbox/ behind HTTPS on :8098, 4.0.6 and 3.00 in podman on :8099 and :8093), a box per stage: auth (no login asks for one, a wrong one, the right one in the keyring), https-path (the web UI address pasted, trust the self-signed certificate, the RPC found beside it, the pin saved), old (C14 E3 refusal, no save anyway), remote (disks the box can't see, no path map: open folder, Move…, free space, Space by drive); OMASEED_ENGINES_WALK_FROM|ONLY=auth|https-path|old|remote
scripts/dev/tls-proxy.py --listen PORT --to http://127.0.0.1:PORT --cert F --key F  # an HTTPS reverse proxy on loopback, request and answer passed through (the engines walk's stand-in for nginx or Caddy)
omabox check run [--approve] --base .local/visual --plugin plugin -- scripts/dev/visual-check.sh  # the walks' screens against a baseline: same, or what changed
OMASEED_BUILD=/usr/bin omabox check run --approve --base DIR --plugin plugin -- scripts/dev/visual-check.sh  # a baseline from the installed release: the branch's build compared with DIR shows only what the branch changed
OMASEED_SKIN=console omabox check run [--approve] --keep fonts --base .local/visual-console --plugin plugin -- scripts/dev/visual-check.sh  # the same in the Console skin, its own baseline
XDG_CONFIG_HOME=SCRATCH XDG_CACHE_HOME=SCRATCH ./build/omaseed skin list|clone F N   # user skins (C37): list and clone need no display, bus or server; never on the real ~/.config/omaseed
XDG_CONFIG_HOME=SCRATCH XDG_CACHE_HOME=SCRATCH ./build/omaseed check NAME [--theme T]  # what a skin reads and drops, and a picture (offscreen, no bus: safe outside a box); exit 0 drawn, 1 drawn as Omarchy's
XDG_CONFIG_HOME=SCRATCH XDG_CACHE_HOME=SCRATCH ./build/omaseed layout list|clone F N   # layouts (C49): list and clone need no display, bus or server; never on the real ~/.config/omaseed (layout use reaches a running omaseed over the bus: only in a box)
XDG_CONFIG_HOME=SCRATCH XDG_CACHE_HOME=SCRATCH ./build/omaseed check --layout NAME [SKIN] [--display rows|table|space|console]  # the real window on demo data in that layout, one picture (offscreen, no bus); exit 0 drawn, 1 drawn as omarchy, 2 usage
XDG_CONFIG_HOME=SCRATCH OMASEED_BUILD=$PWD/build OMASEED_CHECK_THEMES="tokyo-night catppuccin-latte" omabox check run --approve --base DIR -- data/agents/skin-check.sh NAME  # a user skin under each theme, in boxes (the guide's scenario; --approve keeps the baseline, then without: same or changed)
scripts/dev/manual-box.sh [--headless] | down          # throwaway desktop for manual tests: omaseed installed, two qBittorrents (public :8090, private :8091)
scripts/dev/move-library.sh [-b BOX] [--server S]  # the move test library in a box's qBittorrent: 109 torrents (4 partial packs), /tmp/fast, a clash, a read-only dest
scripts/dev/app-box.sh up [-b NAME] [--build DIR] [--handlers] [--qbt [--big N] [--and-transmission] [--and-deluge] | --transmission | --deluge [--and-playground] | --transmission-podman] [--ro-bind DIR] [--first-run]  # agents: build/omaseed in a box on :8081 (--qbt: the box's own qBittorrent, --big N: it starts with N generated torrents, the box's HOME in RAM, --and-transmission: the Transmission playground :8085 saved too, with a path map to the box's ~/Torrents, --and-deluge: the Deluge playground's deluge-web :8086 saved too, the same path map, its password in the box's keyring; --transmission: the Transmission playground :8085, --and-playground (with it or --deluge): :8081 saved too; --transmission-podman: the podman Transmission :8087 with its path map, its folders bound in, a podman stand-in for first run; --deluge: the Deluge playground's deluge-web :8086, its password in the box's keyring; --ro-bind: a folder seen in the box; --first-run: no server saved), swarm .torrents in ~/Downloads
scripts/dev/app-box.sh restart | shot | down [-b NAME]  # relaunch after a rebuild (the log has Qt's output), a window shot, away
scripts/dev/app-box.sh api [-b NAME] [--server public|private] [-X M] PATH [CURL ARGS]  # the box's qBittorrent (playground, or a manual box's own, signed in)
```

`docs/TESTING.md` is the guide: the layers, the order (automated first, then a person's pass from
`docs/manual-tests/`), and the rules (test scripts committed and re-runnable, research repros in
`scripts/dev/research/`, `scripts/dev/fastresume.py` to read what qBittorrent saved).

A box is a new install, so omaseed starts on the rows display there (DECISIONS C24 H4). Every
walk pins its display with `OMASEED_DISPLAY=rows|table|space` (each scope starts on it;
app-box.sh passes it through): the walks that read the table pin the table, the swarm walk adds a
rows pass and ends on space, and ctest pins the table for every test.
`OMASEED_LAYOUT=NAME` pins the layout for a run and writes nothing (C49 design point 4:
edits stay in memory); ctest, app-box.sh and every walk pin `omarchy`, the layouts walk alone
none (set and empty). `OMASEED_SKIN=omarchy|console|NAME` picks the skin the same way (Omarchy's when unset; #171; a
user skin's NAME too, C37), and
`omaseed --theme-roles --skin NAME` prints the grounds as that skin paints them.

Anything that can open a window, reach the session D-Bus or the keyring runs in an omabox or
through `ctest`, never straight on the desktop. Test binaries force Qt's offscreen platform
even when run directly; `OMASEED_TEST_PLATFORM` overrides that, and only inside an omabox.

Visual checks: run the app in a box, take a window shot (`app-box.sh shot`), and look at the
image. That shot is 1280 px wide (`--full` for the whole size), and every walk leaves 1280 px
copies of its shots in its output's `look/` (`scripts/dev/look.sh`): read those, and a full
shot, or `shot -g` on the part, only for a detail (#251). Close what you open. A theme switch
(`omarchy-theme-set <name>`) inside a box is fine; on a real desktop, note the theme first
(`cat ~/.local/state/omarchy/current/theme.name`) and put it back afterwards.

## Conventions

- Small commits, imperative subject, body says why. Every commit builds and passes tests.
- C++: `.hpp/.cpp`, `camelCase` methods, `m_` members, Qt naming, no raw `new` outside Qt
  parent ownership, `QStringLiteral`, no exceptions across Qt boundaries.
- QML: one component per file, `Kit/` components take only `Theme` tokens, views take models.
  `required property` for model data. No `Component.onCompleted` hacks for layout.
- Shell is shellcheck-clean (`scripts/dev/shellcheck.sh`, `.shellcheckrc`). Point each
  non-constant `source` at its file with `# shellcheck source=…`; any other exception is a
  per-line `# shellcheck disable=SCxxxx # reason`, never a behaviour change.
- Tests before UI: every `core` class ships with a QtTest. Kit components ship a
  `tst_<Name>.qml`.
- A comment that rests on a ruling cites it (`docs/DECISIONS.md Q19`, `docs/12 §3`). A new
  ruling the code depends on gets an entry in `docs/DECISIONS.md`.
