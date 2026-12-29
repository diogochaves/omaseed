# Architecture

omaseed is one process and one binary. It has no torrent engine: everything it shows and does
goes through a server's API, qBittorrent's public Web UI API v2 (2.15), Transmission's
JSON-RPC 2.0 (4.1 and later) or deluge-web's JSON API (Deluge 2.1 and later), against one or
more servers, local or remote. C++20 and Qt 6 Quick, built with CMake.

## Layers

Three static libraries and the executable. Each layer only depends on the ones above it.

**`omaseed-core`** (`src/core/`): Qt Core and Network only, no QML, every class unit-tested.

- `EngineClient` (`src/core/engines/`, [DECISIONS.md](DECISIONS.md) C14), one per server: the
  only way anything talks to a server. It covers the connection and sign-in, the probe and
  the feature record, the sync, the details, the actions, the labels, the limits and the add,
  and speaks omaseed's types both ways: answers come back as the neutral types below, actions
  settle with `Done`, an add with an `AddResult`, and what goes out (file priorities, share
  limits as `RatioLimit` / `MinutesLimit`, `AddOptions`) leaves as omaseed's values for the
  engine to spell. **Errors are values, never exceptions** (`ApiError`, and `Reply` /
  `Result`, the generic future and value every call hands back; `mapReply` turns one into
  another): no call throws, and every failure reaches the UI as data it can show. A call an
  engine can't make settles as "not supported", and the feature record says so beforehand.
- `QbtEngine` (`src/core/engines/qbt/`) is qBittorrent behind it. It wraps `QbtClient`, the
  transport: Bearer API key (qBittorrent 5.2 and later) with cookie login as the fallback, a
  request queue with retry and back-off, a typed method per endpoint. Only code in that
  directory includes `QbtClient.hpp`; the tests that need the wire itself go through
  `tests/QbtWire.hpp`.
- The engine-neutral layer (`src/core/engines/`, [DECISIONS.md](DECISIONS.md) C14): the
  models never read an engine's wire format. `Torrent` holds typed fields, its state as a
  `TorrentStatus` (a phase such as downloading, seeding, checking or stopped, flags for
  stalled, queued, forced and finished, and the engine's own word kept for details), and
  explicit values where engines use sentinels (no estimate, an infinite ratio, a share limit
  that follows the server's default). A `TorrentPatch` is some of those fields with the set of
  the ones it carries; `Torrent::apply()` merges one and reports the `TorrentField`s that
  moved, which `TorrentModel` maps to roles. A `SyncDelta` is one poll's change (full or
  partial: torrent patches, removed ids, categories, tags, trackers, server state); the
  details models take `TorrentProperties`, `ContentFile`s, `TrackerEntry`s (DHT, PeX and LSD
  as peer sources), a `PeersDelta`, web seed URLs and piece states; the log models a typed
  `LogEntry`. The rail's groups, the Status column's word and whether an ETA means anything
  are derived from phase and flags in one place (`Torrent.cpp`), so Q16 holds for any
  engine that maps its states. `EngineFeatures` says what a server can do, resolved from its
  engine and version (for qBittorrent, files before the add from Web API 2.11.9 and a
  share-limit action from 2.15.1, everything else always), including which of qBittorrent's
  own surfaces it has.
- `QbtTranslate` (`src/core/engines/qbt/`) is the only code that turns qBittorrent's JSON into
  those types, the demo data's included; the wire's sentinels end there. `QbtEngine` does the
  way out (FilePriority's numbers, -2 and -1 share limits, the add's form, the share-limit
  action's names).
- `TransmissionEngine` (`src/core/engines/transmission/`, C14 E3, C25) is Transmission 4.1
  and later behind the same interface: `TransmissionRpc` is the transport (JSON-RPC 2.0, the
  409 and its session id, Basic auth, the endpoint as given), `TransmissionTranslate` the only
  code that reads its JSON (its feature record included), and `SnapshotDiffer` (beside the
  interface, for any engine without deltas) turns its whole objects into a `SyncDelta`: a poll
  asks for the torrents active in the last 60 s with the removed ids, and everything after a
  gap. Transmission's integer ids stay inside it. Its settings are its session's:
  `ServerPreferences` reads and writes them through `EngineClient::sessionPreferences` when
  the feature record says `sessionSettings` (Settings › Transmission).
- `DelugeEngine` (`src/core/engines/deluge/`, C14, C25) is Deluge 2.1 and later through
  deluge-web, the same way: `DelugeRpc` is the transport (JSON-RPC 1, one call per POST,
  `auth.login` with the password and its session cookie, signed in again once on "Not
  authenticated"), `DelugeTranslate` the only code that reads its JSON (its feature record
  included: labels from the Label plugin in the categories' place, `categoriesAreLabels`; a
  move's own %; an error that pauses, `pausesOnError`). A poll asks `web.update_ui` first (a
  core call hangs while deluge-web has no daemon, which reads as a down server, "no
  daemon"), then the session's totals, and `SnapshotDiffer` turns the whole list into a
  `SyncDelta`. The daemon deluge-web drives is stored with the server (K10) and connected
  only when deluge-web has none. Its settings are core.conf's (Settings › Deluge, with its
  Plugins), read and written through `sessionPreferences` as Transmission's are. Deluge
  keeps no all-time totals, so the seed console's ledger books its session's (K34).
- qBittorrent's own surfaces live beside its engine and take a `QbtEngine`, which App hands
  them through `App::qbtEngine()` when the feature record says the server has them
  (docs/36 §4.4): `ServerPreferences` (Settings › qBittorrent), `QbtSettingsExport`,
  `QbtSettingsImport` and `QbtSettingsFetch` (its settings as a file, and back, and another
  server's read aside), `TorrentsExport` and `TorrentsImport` (C9's file holds qBittorrent's
  rows). The log face and the problem log read the engine's log through `EngineClient::log`
  (`engineLog`), and the add sheet's metadata lookup through `fetchMetadata`.
  `AddAgainJob` (board 28's add again, C17 D3) is one too (`addAgain`), and so are
  `SearchSession` and `SearchPlugins` (search through its plugins, C26; `search`) and
  `CreateJob` (a torrent made by its torrent creator, C27; `createTorrent`, Web API 2.10.4).
  `FreeSkippedJob` goes through `EngineClient`, as do Pause Torrents and Resume Torrents
  (`PauseHold`, C36 M10: `running()` and `stoppedAmong()`) and the turtle and burst presets
  (`AltPresets`, C32 D8 a: `setGlobalLimits()` and `setAltSpeed()`).
- A torrent omaseed stopped for a check is started by `CheckedStart` alone, a move's job's too (C88
  RU). `SyncEngine::askRan()` says which ran.
- Which engine a server runs (#84, [DECISIONS.md](DECISIONS.md) C25 K1–K12): `Server` stores
  its `EngineKind` and the version from the last contact (servers.json v2; a v1 entry is a
  qBittorrent). `EngineRecognizer` answers a server's test before it signs in: the address
  picks the engine asked first, each is asked once without credentials, through its own
  reader beside its engine (`QbtFingerprint`, `TransmissionFingerprint`,
  `DelugeFingerprint`), and the first that answers as itself wins. `engineSupport()` says
  whether this build drives it and refuses a version too old, in words. `ServerDetector`
  (first run) only connects to each engine's usual port and reads processes and config
  files, never HTTP. App's `testServer` then runs the engine's own signed-in probe for a
  qBittorrent or a Transmission, and for a Deluge also asks deluge-web which daemons it knows,
  for the server sheet's daemon step (K10).
- `SyncEngine` polls the engine's `sync(cursor)` (qBittorrent's `sync/maindata` with `rid`,
  Transmission's and Deluge's diffed polls) and
  applies each answer, a `SyncDelta`, to `TorrentModel`, `CategoryModel`, `TagModel`,
  `TrackerModel` and `GlobalState`. It polls every
  1.5 s while the window shows, 5 s while hidden and 15 s after an error. It raises the events
  that notifications are built from: a torrent completed, a server lost or back. A torrent
  option asked of the server shows at once as a pending patch until the polls confirm it
  (M12).
- `TorrentFilterModel` sorts and filters the table (status, category, tag, tracker, text);
  `FilterCounts` derives the rail's counts.
- The details tabs have their own models (`TorrentDetails`, `TorrentFilesModel`,
  `TorrentTrackersModel`, `TorrentPeersModel`, `TorrentWebSeedsModel`, `PieceStates`).
- Parsing: `Bencode`, `TorrentFile` and `MagnetLink` read names, sizes and info-hashes for the
  add sheet and duplicate detection. `MetadataLookup` asks the engine for a magnet's file list
  before the add, and `PrivateTrackers` says which magnets it can't get one for
  ([DECISIONS.md](DECISIONS.md) C5). `TorrentProblem` and `ProblemLog` explain an errored
  torrent from qBittorrent's own log, and the failures only that log knows: a move, rename,
  web seed or .torrent copy that didn't happen ([DECISIONS.md](DECISIONS.md) C2).
  `ServerLog` reads the whole log for the log face while it shows, and `LogFilterModel` narrows
  it by level, words and torrent (C3).
- `ErrorWords` is the one table of plain words for what went wrong: an `ApiError` and what it
  was about become a headline naming the server or torrent, a line on what happens next, and
  the technical text for "details" ([DECISIONS.md](DECISIONS.md) C12).
- `ActionOutcome` words what a quick action on torrents came to ("3 stopped", "NAME didn't
  move", "2 moved to PATH, 1 didn't"), and `ActionOutcomes` holds the one strip on show and
  each row's mark, for the strip over the rows' foot (C18 D1–D3, C24 H8).
- Servers and settings: `Server`, `ServerStore` (`servers.json`), `SecretStore` (the keyring
  through qtkeychain, a 0600 file under `secrets/` when there is none), `StateFile`,
  `CertificatePin` (trust on first use).
- Features built on top: `SeedConsole`, `SeedLedger` and `WeeklyRecap` (the seed console),
  `OmaseedBackup`, `AutoBackup` and `TarArchive` (backups), `BackupFormat` (which of the
  backup files a file is, by its contents), `TorrentsBackup` (the torrents file's format),
  `LibraryMatch`,
  `FreeSpace` and `SharedData` (what the add and delete sheets know about files already on
  disk), `RenamePlan`, `RenameRun` (its order and waits) and `RenameDisk` (what a rename would land on).
- Who uses a file ([DECISIONS.md](DECISIONS.md) C56, C68, C85 RC1): `FileOwnership` (the library's
  torrents, by text and by place), `FilePlaces` (where folders really are), `DeleteKeeps` (a delete
  that keeps what isn't its torrents') and `OtherLibraries` (what the other saved servers'
  torrents use, as last seen, saved under `~/.config/omaseed/libraries/`).
- Skipped files and the disk ([DECISIONS.md](DECISIONS.md) C17): `SkippedOnDisk` (what a
  torrent's skipped files hold on this machine's disk, and the plan to free it),
  `FreeSkippedJob` and `AddAgainJob` (`SkippedJobs`: the free, and a hybrid or a v2-only
  torrent added again, C29), and
  `SelectionHold` (a big widening of a selection waits 3 s before it is sent).
- Moving a folder or a selection ([DECISIONS.md](DECISIONS.md) C15, C16: every move is a job):
  `FolderTree` (the library's save paths as the rail's folders), `MovePlan` (the preflight:
  targets by rule (a folder's structure, one folder, each its own for move back), room per
  drive, writability, shared data, files already at a target), `LooseFiles` (the files no torrent owns, failing closed),
  `ServerFolder` (what the server lists of a folder through `EngineClient::folderContent`,
  for a server whose disks this machine can't see: C16 L13), and
  `MoveJob`, which sends the plan in waves and follows it for hours, saved under
  `~/.config/omaseed/moves/`. `MoveJob` hears and asks in neutral terms; `MoveFeed` ties
  it to the server (`EngineClient::setLocation`, the polls, the bytes at a target for live
  progress, and a failed move from one source per engine: qBittorrent's log through
  `ProblemLog`, or the torrent itself going into error, Transmission's and Deluge's; board 47
  §4; and on Deluge a move it took and never started, read as failed after two polls and
  3 s, since it says nothing). On an engine that answers nothing while it moves (Transmission, C25 K22) it sends one
  torrent at a time, and `SyncEngine` holds its polls meanwhile: "busy moving", not a lost
  server. `MoveHistory` keeps the moves that landed (the
  last 20 or 30 days, per server, in `state.json`), and says what each one's move back would do
  per torrent (C18). In the app, `MoveController` puts them together for the window (its
  sheet's half in `MoveControllerSheet.cpp`); `App::setLocation` starts a job.

**`omaseed-integration`** (`src/integration/`): the desktop, through Qt DBus and Gui.

- `ThemeReader` and `Theme`: read the current Omarchy theme's `colors.toml` and `shell.toml`
  (the bundled Tokyo Night when Omarchy is absent), watch them, and repaint live. A theme hook
  can also ask for a reload over D-Bus. QML never sees `Theme` by that name: `Omaseed.Kit`
  registers it as `ThemeBase`, and its `Theme` singleton is `Kit/Theme.qml`, which derives from
  it and adds the one thing C++ can't give a binding, a `space(px)` that reads `spaceScale`
  ([DECISIONS.md](DECISIONS.md) C28, #156).
- `SingleInstance`: `org.freedesktop.Application` on `io.github.diogochaves.omaseed`; a second
  launch hands its magnets and `.torrent` files to the first one and raises it, and
  `omaseed --quit` asks it to quit; `omaseed --open add|search|settings` starts it on that page
  or asks the running one through `ActivateAction` ([DECISIONS.md](DECISIONS.md) C36 M5).
  `QuitSignals` turns SIGTERM, SIGINT and SIGHUP into the
  same quit as the tray's, so what the app writes on quit is written.
- `Tray` (StatusNotifierItem), `Notifier` (`org.freedesktop.Notifications` with actions), `Xdg`
  (file manager, MIME handlers, clipboard), `Autostart`, `HyprlandEvents`.
- The companion bar widget's side: `StatusWriter` writes the status file it reads, `StatusBus`
  takes its commands, `WidgetHeartbeat` tells the tray when the widget is there, and
  `BarWidget` / `BarWidgetInstaller` put it in the shell. `BarMenu` is the one menu the tray
  and the widget's ⋯ both show, built once and answered by App
  ([DECISIONS.md](DECISIONS.md) C13). The file's format is in
  [`plugin/STATUS.md`](../plugin/STATUS.md).
- An agent's way in ([DECISIONS.md](DECISIONS.md) C45, board 62): `omaseed status|errors|log|moves`
  run before Qt's parser (`src/ui/Words`, on a QCoreApplication: no display). `core/AgentWords`
  holds the word table (with `do`, `check` and `skin` reserved), the argument parser, the help
  and word pages and the exit map; `AgentClient` calls the running omaseed on the session bus;
  `AgentBus` exports `io.github.diogochaves.omaseed.Agent` (`Status`, `Errors`, `Log`, `Moves`:
  a JSON string in, one out) beside `Status`, answered by `app/AgentService`, which builds plain
  inputs from App's models for `core/AgentAnswers` (pure: the JSON). `core/AgentText` turns an
  answer into the lines printed without `--json`. The guide is a skill
  ([DECISIONS.md](DECISIONS.md) C48, board 65): one source, `data/agents/skill/` (`SKILL.md`,
  the map, and `ref/library.md`, `skins.md`, `files.md`, the pages), installed as is to
  `share/omaseed/agents/skill/` and compiled as the resource `:/omaseed/agents/skill/`.
  `AgentGuide` is its generator: `map()`, `pages()`, `page(name)`, and `printedMap()` (each
  `ref: X.md` as `omaseed skill X`), which every start writes to `~/.config/omaseed/AGENTS.md`
  under omaseed's header and which `omaseed skill`, `skill PAGE` and `--skill` print.
  `SkillLinker` (pure file work) finds the skill folder (`$OMASEED_SKILL_DIR`, the XDG data
  dirs, beside the binary, a build's source tree) and answers `skill link|unlink|status`: a
  link named `omaseed` in each agent's skill folder (Omarchy's list: `~/.agents/skills`,
  `~/.claude/skills`, and Codex, pi, Gemini, Hermes when installed), "ours" by its link text,
  never a folder or link of the person's; `SkillWords` gives its JSON and lines. `AgentSkill`
  runs it on a worker thread for Settings › General › Agents (`App.agentSkill`, the row's
  Skill line under `SettingsRow.below`). Nothing links at start or from the package.

**`omaseed-app`** (`src/ui/app/`): `App`, the one object QML talks to. It owns the servers, the
engine client, the sync engine and the models, and turns key presses and clicks into engine
calls. It keeps the chosen server's feature record, resolved after the probe from engine and
version, and shows it to QML as `App.features`.

**`omaseed`** (`src/ui/`): `main.cpp` and the QML.

- `qml/Kit/`: the component kit (buttons, fields, sheets, the table's pieces). Kit components
  take only `Theme` tokens and each has a `tests/qml/tst_<Name>.qml`.
- `qml/Views/`: the screens, built from the kit; views take models. The window has three
  faces: the library, the seed console (`Console`) and qBittorrent's log (`LogView`, only
  where the engine has one).
- `Keymap.qml` maps keys to actions per focus area and feeds the command palette and the `?`
  sheet. It also says which action needs which engine feature (`offered()`): the actions menu,
  the palette, the `?` sheet and the keys leave out what `App.features` says the server can't
  do, as the add and Limits sheets do with their fields ([DECISIONS.md](DECISIONS.md) C14 E4).

**`plugin/`** is the bar widget itself, a Quickshell plugin (`chaves.omaseed`). It never talks
to the torrent server: it reads the status file and sends commands over D-Bus.

Network calls run on the main thread through Qt's async API; only bencode parsing and hashing
of large `.torrent` files go to `QtConcurrent`.

Everything omaseed keeps lives in `~/.config/omaseed/`: `servers.json`, `state.json` (window,
columns, filters) and `secrets/` when there is no keyring. No database.

Strings ([DECISIONS.md](DECISIONS.md) C41): every visible string is `qsTr()` in QML or `tr()`
in C++, written in English. A new count goes in as `%n` (`qsTr("%n servers", "", count)`)
rather than `count === 1 ? … : …` around two strings (older code still does that), and
`translations/omaseed_en.ts` gives it its singular and plural. That file is Qt's plurals-only catalogue for the source language: lupdate
fills it from the app's targets (`cmake --build build --target update_translations`, on demand,
never at build), lrelease compiles it at build time into `:/i18n/omaseed_en.qm`, and
`omaseed::i18n::installTranslations` (`src/ui/i18n/`) loads it before the QML engine. It is the
base for real translations later. `tst_translations` fails on a `%n` string without both forms
or one the file doesn't have.

## Theme rules

Every QML file follows these, so the app looks like the Omarchy shell and repaints when the
theme changes.

1. Colours only through `Theme.<role>`: `background`, `foreground`, `dimForeground`,
   `brightForeground`, `accent`, `muted`, `red`, `yellow`, `orange`, `green`, `cyan`, `blue`,
   `magenta`, and the torrent states (`stateDownloading`, `stateSeeding`, `stateStopped`,
   `stateError`, `stateChecking`, `stateQueued`, `stateStalled`). No hex colours in QML. These
   are the colours on the window's own ground.
2. Fills through `Theme.fill(alpha)`: 0.04 idle, 0.08 hover or cursor, 0.18 selected, 0.24
   selected under the cursor, 0.22 pressed. Borders 0.40 idle, 0.25 hover. Hairlines 0.12. A
   theme whose text reads on nothing at a fill's alpha has that fill held lower
   (`Theme.fillCap`; everforest 0.215, DECISIONS C30 F6).
3. Text on a fill takes its colour from the ground it is painted on, never from rule 1
   (DECISIONS C30 F1–F7). `Theme.on.<ground>` holds every text role (`foreground`,
   `dimForeground`, `brightForeground`, the palette, the states) resolved on that ground at
   4.5:1 with the least lift, once per theme change, and the ground's `fill`, which is what
   to paint: `window`, `idle`, `hover`, `cursor`, `selected`, `selectedCursor`, `pressed`; the
   tints `warning` (the yellow bands), `attention`, `danger` (a selected danger button),
   `ticked`, `accentIdle`, `turtle` and `burst` (the alternative speeds' chip); fills inside a 4 % block, `blockIdle`, `blockHover`,
   `blockSelected`, `blockSelectedCursor`, `blockPressed`, `highlight`; and fills over the
   hover fill (the action bar, a hovered settings row), `hoverIdle`, `hoverHover`,
   `hoverSelected`, `hoverPressed` (#188). A control with states keeps a `Kit/Ink` on
   `Theme.ground(selected, cursor, hovered, pressed)` (`Theme.groundIn(block, …)` inside a
   block; `Theme.within(block, plain)` nests any plain ground), which eases the colours with
   the fill's 120 ms change; its words read `ink.dimForeground`, `ink[stateRole]`, and a
   colour handed in by a caller goes through `ink.of(colour)`. A static band reads
   `Theme.on.warning.dimForeground` and paints `Theme.on.warning.fill`. Kit text (`Label`,
   `KeyHints`, `KeyCap`, `TableHeader`) takes the `ink` it sits on; `Button`, `IconButton`,
   `Chip`, `Field`, `Toggle` and `RailRow` take the `block` they rest on (a settings row's control,
   `block: row.ground`). A new ground is a ThemeInk in
   `ThemeGrounds`, which `tst_themecontrast` and `contrast-board.py --check` then cover.
4. Sizes from the shell's `base-size`: `Theme.font.caption|small|body|subtitle|title|heading|display`
   (× 0.833 / 0.917 / 1 / 1.083 / 1.167 / 1.333 / 2), spacing through `Theme.space(px)`. A
   binding of `Theme.space(…)` alone follows a base-size change like one of `Theme.font.*`.
5. The window is `Theme.background` at `Theme.windowAlpha` with a 1 px edge, `accent` when
   active and `muted` when not. The ground is opaque (`windowAlpha` 1) unless Settings ›
   Appearance › Window is translucent, which takes the launcher's alpha or the transparency
   set there (DECISIONS C24 H13). Popups, sheets and palettes are opaque with an `accent` edge.
6. Corner radius is the skin's (`Theme.cornerRadius`): Omarchy's skin takes Hyprland's
   rounding, 0 by default; a skin may set px or keep `"hyprland"` (DECISIONS C31). Never
   hardcode rounding.
7. The font is the skin's: `Theme.valueFamily` for values and `Theme.labelFamily` for labels,
   both fontconfig's `monospace` in Omarchy's skin. Icons are glyphs named once in
   `Kit/Glyphs.qml`, Nerd Font glyphs in Omarchy's skin; a skin may map a name to its own
   glyph or an icon font's ligature (`ms:<name>`), with Omarchy's glyph as the fallback.
8. Every colour is a binding, never a copy: a theme change repaints without a restart. A skin
   change does too.

## Skins

A skin is the form, never the colours (DECISIONS C31): which roles and alphas paint which
grounds, line widths, cuts, rounding, fonts, the voices of labels, densities, glyphs and kana.
Each built-in skin is `src/ui/skins/<name>/skin.json`, with its faces in
`src/ui/skins/<name>/faces/<Seam>.qml`, compiled into `Omaseed.Kit` (kept out of qmldir).
Omarchy's file sets nothing: its values are Theme.qml's and Glyphs.qml's defaults, its faces
today's drawing. `integration/SkinReader` reads a file into `Theme.skin` (name, version, what
it dropped, the missing fonts); QML reads tokens through `Theme.skinTokens`, `Theme.token(group,
key, fallback)` and `Theme.n(name, px)` for a density, always with Omarchy's value as the
fallback, and a component branches on a token's value, never on the skin's name (the ctest
`skin_lint`). Four seams draw what is not a value: `Plate`, `SelectionMark`, `Meter`, `Lamp`,
each a Kit component with a fixed API whose body `Kit/FaceLoader` loads from `Theme.face(seam)`.
The choice is Settings › Appearance › Skin (state.json's `appearance.skin`); `OMASEED_SKIN`
(`omarchy`, `console`, `desktop`) pins it for a run, as tests and walks do. The QML suite runs
once per skin, one ctest per file, labels `skin-omarchy` (`tst_qml:<Name>`) and `skin-console`
(`tst_qml_console:<Name>`);
`scripts/dev/visual-check.sh` has a pass per skin, each with its own baseline.

**User skins (C37).** A person's skin is `skins/<name>/skin.json` under
`$XDG_CONFIG_HOME/omaseed/`, data only, and `OMASEED_SKIN` takes its name too. The reader
(`SkinReader`) is the built-ins' own: every token it can't use is a `SkinDrop {token, value,
why}` in `Skin.drops`, in the order met, and the skin is drawn without it; `description` and
`cloned_from` are read, `$schema` ignored. Faces name a built-in skin in every skin
(`{"Plate": "console"}`), so `Theme.face(seam)` loads `skins/<that skin>/faces/<Seam>.qml`; a
user skin's `faces/` folder never loads. Omarchy's values are written out once in
`SkinReader::omarchyTokens()` (`contextualTokens()` lists those whose value depends on where
they are drawn, left out of a clone), and `tst_skintokens` reads the QML to keep that table
equal to the fallbacks.

- `integration/UserSkins`: the folder, its name rule (`^[A-Za-z0-9][A-Za-z0-9._-]{0,62}$`, not
  ending in `.`, never `omarchy`, `console` or `desktop` in any case), the list, the read and
  the watch (`skins/` and its parent, each folder, each `skin.json`; 250 ms debounce, compared
  by content). `ThemeReader::Paths::skinsDir` points it; empty means no user skins (tests).
  A change to the drawn skin repaints as a theme change does; a choice whose skin doesn't read
  draws Omarchy's and is kept. The log line `skin: NAME (choice C, fonts F)` ends
  ` · dropped N` or ` · not drawn: WHY`.
- `App.userSkins` and `Theme.skin.drops`/`description` feed the Skin row's second line (yours,
  a chip per skin, past three one **yours ▾**, open folder) and its yellow line.
- `integration/SkinWords`: the JSON and lines of `skin list|clone|use` and `check`, and
  `pick(skinsDir, name)`, the one check every word makes of a name. `list` and `clone` answer in
  the CLI on a `QCoreApplication`; `skin use` calls `UseSkin` on the Agent interface, and with
  no omaseed running saves `appearance.skin` itself (`StateFile::readStrict`: never over a
  state.json that doesn't parse).
- `src/ui/Check.cpp` (`runCheck`) answers `check`: offscreen, the software scene graph, both bus
  addresses pointed nowhere, the skin pinned, `App` in demo mode on the person's theme (or
  `--theme`, `ThemeReader::Paths::themeDir`), `Views/CheckSheet.qml` (the fixed sheet: rows,
  table, a menu, a sheet, a notice, each seam in each state) grabbed after two frames into
  `~/.cache/omaseed/check/NAME[@THEME].png`. `ThemeInk::lifts` gives what C30's floor lifted;
  check reports only the lifts Omarchy's skin in the same theme doesn't need.
- The skin half of the guide is the skill's `ref/skins.md` (`omaseed skill skins`), its loop
  and wish map in `SKILL.md`; see the agent's way in above.
  `SkinReader::schema()` is `~/.config/omaseed/skin.schema.json`, beside `AGENTS.md` (JSON Schema 2020-12, one `$defs`
  entry per kind, each token a `$ref` with Omarchy's value as `default`), rewritten only while
  its first key is omaseed's `$comment`; `tests/SchemaCheck.hpp` validates against it in tests.
- `data/agents/skin-check.sh`, installed to `share/omaseed/agents/`, is a scenario for
  `omabox check run`: `omaseed --demo table` with each skin under each theme, checkpoints
  `SKIN.THEME`.

## Layouts

A layout is where things sit, never how they look (DECISIONS C49, board 66): the library's
display, the rows display's groups, the table's columns and widths, the rail's groups and
width, the details' placement, tabs and sizes, the seed console's blocks, the speeds and the
add window's columns. It is `layouts/<name>/layout.json` under `$XDG_CONFIG_HOME/omaseed/`,
data only, every key optional (a missing one is the built-in `omarchy`'s), with a skin's
folder, name and version rules; `omarchy` is written out in C++ and never on disk.

- `core/LayoutBlocks`: every list a layout may arrange (the rail's groups, the rows groups in
  the board's names, the table's 30 columns with 10 shown, the details tabs, the console's
  eleven blocks in three columns, the placements offered), written once for the reader, the
  schema and the window. `tst_layoutblocks` reads the QML copies (TorrentTable's columns,
  Details' tab numbers and `shownTabs`, LibraryRows' labels, Rail's `groupOrder`, Console's
  `blockComponents` and `halfWeights`) so they can't drift.
- `core/LayoutReader`: the file read whole or not at all (unparseable, no version or newer:
  drawn as omarchy with the reason, the choice kept); a key it can't use is a `LayoutDrop {key,
  value, why}` (an unknown key or block, a block named twice, a width outside 32–1200, a value
  not offered, a guard: needs you, Name, attention and now shown, needs you and attention
  first, servers last, one details tab). `resolved()` lays a file over omarchy; `schema()` is
  `layout.schema.json`, written by `AgentGuide` beside `skin.schema.json`.
- `core/LayoutFile`: one key edited in the file's own text (every other byte kept), `clone`
  (every key out, `cloned_from`), `create` (the migration's keys), `freeName` (`mine`,
  `mine-2`); atomic writes, never into a file that doesn't read or is newer.
- `core/UserLayouts`: the folder, the list and the watch (UserSkins' debounce, compared by what
  reads). `core/LayoutMigration`: a state.json without `appearance.layout` read for what it
  arranged (the three Arrangement rows, the Servers switch, the rail's width, the library's
  display, the default server's table); only what differs from omarchy is kept.
- **In force:** `App.layout` (`ui/app/LayoutInForce`, set up in `AppLayout.cpp`) is the layout
  drawn, every key resolved, with what was asked for, why it isn't drawn, its drops and whether
  an edit can be kept. The choice is state.json's `appearance.layout`; `OMASEED_LAYOUT` pins a
  run and, like the demo, keeps edits in memory. Each Arrangement row, the columns palette, a
  header drag, a grip, the split's release and `I` call `App.layout.edit(key, value)`: the
  first on omarchy clones it into `mine` and chooses it (`savedAs`), a file that doesn't read
  is never written. A save of the drawn file redraws; each redraw logs `layout: NAME` with
  ` (pinned)`, ` · dropped N` or ` · not drawn: WHY`. The migration is drawn at the first start
  and written with the run's first state.json write. During v0.27.x the old keys (the
  Arrangement rows, the per-server table) are still written from the chosen layout, so an
  older omaseed shows the same window.
- `integration/LayoutWords`: `layout list|clone|use` and `check --layout`'s answers. `list` and
  `clone` need no display or bus; `layout use` calls `UseLayout` on the Agent interface
  (`live: false` while the run is pinned) and with none running saves the choice itself.
  `check --layout NAME [SKIN] [--display D]` (`src/ui/Check.cpp`) draws the real Main window on
  demo data at 1440×960 spec px, offscreen, into `~/.cache/omaseed/check/NAME.layout.png`.
- The skill's `ref/layouts.md` (`omaseed skill layouts`) is the agent's half.

## Design

[`05-ui-spec-v2.html`](05-ui-spec-v2.html) is the approved design; the numbered boards after it
(`08-…` to `28-…`) each design one feature or change, and code comments cite them as
`docs/NN §…`. Open them in a browser. [`DECISIONS.md`](DECISIONS.md) keeps the rulings the code
cites by number.
