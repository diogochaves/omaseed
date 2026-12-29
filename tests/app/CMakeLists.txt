# The composition root. omaseed-qmlplugin is linked too: without it the QML engine in
# tst_app would not have module `Omaseed` (its types are registered by that static plugin).
omaseed_add_test(tst_app LIVE
    SOURCES tst_app.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration omaseed-qmlplugin Qt6::Qml
)

# APP-7: every `--demo` stays offline; runs the real binary against a trap listener.
omaseed_add_test(tst_demo_offline
    SOURCES tst_demo_offline.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_BINARY="$<TARGET_FILE:omaseed>"
)
add_dependencies(tst_demo_offline omaseed)

# App glue that needs no server (install runner, path map, tray mode, demo isolation).
omaseed_add_test(tst_app_glue
    SOURCES tst_app_glue.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Widgets Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #73: the shared menu of the tray and the bar widget, and "In the bar" (docs/33 §11).
omaseed_add_test(tst_app_barmenu
    SOURCES tst_app_barmenu.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Widgets
)

# #128: SIGTERM, SIGINT, SIGHUP and `omaseed --quit` quit through the tray's quit; the real
# binary, offscreen, on a private bus or none, against a fake qBittorrent.
omaseed_add_test(tst_quit
    SOURCES tst_quit.cpp
    LIBRARIES Qt6::Network Qt6::Sql
    DEFINES OMASEED_BINARY="$<TARGET_FILE:omaseed>"
)
add_dependencies(tst_quit omaseed)

# #143: --help, --version and --theme-roles print with no display at all.
omaseed_add_test(tst_printonly
    SOURCES tst_printonly.cpp
    DEFINES OMASEED_BINARY="$<TARGET_FILE:omaseed>"
)
add_dependencies(tst_printonly omaseed)

# DECISIONS C45 V2, V4, V5, V13 (#163): `omaseed WORD`, the real binary with no display, on a
# private bus or none: pages, usage, not running, no bus, too old, a file named like a word,
# and status from a running omaseed on a stand-in qBittorrent.
omaseed_add_test(tst_words
    SOURCES tst_words.cpp
    LIBRARIES Qt6::DBus Qt6::Network
    DEFINES OMASEED_BINARY="$<TARGET_FILE:omaseed>"
            OMASEED_SOURCE_SKILL_DIR="${PROJECT_SOURCE_DIR}/data/agents/skill"
)
add_dependencies(tst_words omaseed)

# DECISIONS C37 U5, #224: `omaseed check <skin>`, the real binary, with no display and no bus,
# in homes of its own: exits, drops, a light theme, the picture alone written, and the
# picture showing the skin as saved last.
omaseed_add_test(tst_check
    SOURCES tst_check.cpp
    LIBRARIES Qt6::Gui Qt6::Network
    DEFINES OMASEED_BINARY="$<TARGET_FILE:omaseed>"
            OMASEED_THEME_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/themes"
)
add_dependencies(tst_check omaseed)

# docs/DECISIONS.md C30 F7: every text role on every ground, in every theme of
# tests/fixtures/themes and every built-in skin (#171), as the built omaseed resolves them
# (`--theme-roles --skin`, offscreen, no window). A pair under 4.5:1 fails here, and so does
# a mark under WCAG 1.4.11's 3:1 on any ground it sits on (#200, C30 marks: --strict-marks).
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(
        NAME contrast_board_check
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/scripts/dev/contrast-board.py"
                --check "$<TARGET_FILE:omaseed>"
                --themes-root "${PROJECT_SOURCE_DIR}/tests/fixtures/themes"
                --strict-marks
    )
    set_tests_properties(contrast_board_check PROPERTIES TIMEOUT 120)
    # #200: the marks pass on made-up roles, a mark that reads and ones built to fail, so the
    # strict check above can't pass by measuring nothing.
    add_test(
        NAME contrast_board_marks_selftest
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/scripts/dev/contrast-board.py"
                --self-test
    )
endif()

# docs/DECISIONS.md C20 (#107): `p` stops an errored torrent and omaseed remembers the stop.
omaseed_add_test(tst_app_errored
    SOURCES tst_app_errored.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #84 (C25 K4–K9): a server's test recognises its engine, against FakeEngines.
omaseed_add_test(tst_app_engines
    SOURCES tst_app_engines.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #85 (C14 E4, C25): a Transmission server driven in the app, against FakeTransmission and the
# daemon's recorded answers.
omaseed_add_test(tst_app_transmission
    SOURCES tst_app_transmission.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #88 (C40 X1, X3): Settings › Transmission › Backup's export in the app: the engine's exporter,
# whether its .torrent files are read from here, the folder given for them; C66's name-back,
# its words read with the English catalogue (C41).
omaseed_add_test(tst_app_transmissionbackup
    SOURCES tst_app_transmissionbackup.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::i18n omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #88 (C40 X1, X4-X8): a torrents file imported into a Transmission in the app: the engine's
# importer, the sheet's data, the result's words, the links finished later; v2 and hybrid
# torrents (C62, #257) read with the English catalogue (C41).
omaseed_add_test(tst_app_transmissionimport
    SOURCES tst_app_transmissionimport.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::i18n omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #385 (DECISIONS C70): a switch while a qBittorrent's torrents or settings are imported.
omaseed_add_test(tst_app_transferswitch
    SOURCES tst_app_transferswitch.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #88 (C40 X1, X3-X8): a Deluge's torrents exported and imported in the app: the engine's
# exporter and importer, a daemon that tells no folder, the one label and the labels made
# first, the Label plugin off said before and after, the links finished later.
omaseed_add_test(tst_app_delugebackup
    SOURCES tst_app_delugebackup.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #87 (C14 E6, C25): a Deluge server driven in the app, against FakeDeluge and deluge-web's
# recorded answers.
omaseed_add_test(tst_app_deluge
    SOURCES tst_app_deluge.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #180 (DECISIONS C17 D1–D2): the skipped files' reading follows the server's file list, against a
# small fake server whose files sit in a temporary folder.
omaseed_add_test(tst_app_skipped
    SOURCES tst_app_skipped.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# DECISIONS C18 D1–D3 (board 45 §2): a table action's outcome is the strip, against a small
# fake server.
omaseed_add_test(tst_app_outcomes
    SOURCES tst_app_outcomes.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# DECISIONS C38 (#236): omaseed's own renames are the story's record, per server, against a small
# fake server.
omaseed_add_test(tst_app_renames
    SOURCES tst_app_renames.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# DECISIONS C43 (#248): omaseed's own category and tag edits are the story's record too, against
# a small fake server.
omaseed_add_test(tst_app_edits
    SOURCES tst_app_edits.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# docs/DECISIONS.md M12: a torrent option shows at once, against a small fake server.
omaseed_add_test(tst_app_options
    SOURCES tst_app_options.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #275 (DECISIONS C47 I8–I12, on #271's facts): the room of one add through the temp folder,
# against a small fake qBittorrent and pretend drives.
omaseed_add_test(tst_app_room
    SOURCES tst_app_room.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

omaseed_add_test(tst_app_notifications
    SOURCES tst_app_notifications.cpp ../integration/FakeNotificationServer.hpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::DBus
)

# #288 step 3 (DECISIONS C49): the layout in force, its choice, migration and edits.
omaseed_add_test(tst_app_layout
    SOURCES tst_app_layout.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
)

# T4.4 — state.json round trip and the palettes' demo-mode helpers.
omaseed_add_test(tst_app_tablestate
    SOURCES tst_app_tablestate.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
)

# T4.4 — category/tag creation against the :8081 playground (skips when it is not running).
omaseed_add_test(tst_app_palettes_live LIVE
    SOURCES tst_app_palettes_live.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_app_add LIVE
    SOURCES tst_app_add.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# A batch the server takes in part (#380, #387), against fake servers (not live).
omaseed_add_test(tst_app_addbatch
    SOURCES tst_app_addbatch.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# Manual box M18: renames after the add, against a fake server (not live).
omaseed_add_test(tst_app_add_renames
    SOURCES tst_app_add_renames.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# T4.3, against the :8081 playground; QSKIPs the whole file when it is not running.
omaseed_add_test(tst_app_actions LIVE
    SOURCES tst_app_actions.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
)

# T4.5 — the settings half of App, live against the strict server on :8082.
omaseed_add_test(tst_app_servers LIVE
    SOURCES tst_app_servers.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# N1 — the Files tab's priority and rename actions, live against the :8081 playground.
omaseed_add_test(tst_app_files_live LIVE
    SOURCES tst_app_files_live.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# DECISIONS C28 (#159): a tick that doesn't fit on a FAT loop image waits, through App, live
# against the :8081 playground (udisks mounts the image as the user).
omaseed_add_test(tst_app_tickroom_live LIVE
    SOURCES tst_app_tickroom_live.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
)

# docs/16's settings against a real qBittorrent the test starts and throws away (never the
# :8081/:8082 servers): every row's keys, the Web UI cut-offs, the API key rotation. Skips
# without qbittorrent-nox. Live for the lock: it starts servers and runs for a while.
# The schema imports Omaseed.Kit (the speed presets' Glyphs): the Kit plugin is linked in.
omaseed_add_test(tst_qbtsettings_live LIVE
    SOURCES tst_qbtsettings_live.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network Qt6::Qml
              omaseed-kitplugin
    DEFINES OMASEED_QML_DIR="${PROJECT_SOURCE_DIR}/src/ui/qml"
            OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #13: the bar widget's D-Bus actions without a server (describe, demo add, window hand-offs).
omaseed_add_test(tst_statusservice
    SOURCES tst_statusservice.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# DECISIONS C45 V3, V7, V8 (#163): the Agent interface's reads from App's models, against a
# small stand-in qBittorrent; no credential in any answer.
omaseed_add_test(tst_agentservice
    SOURCES tst_agentservice.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)
# `omaseed files` through a pool over the torrent's drive (#398), as core's tst_deletekeeps_pool.
add_test(NAME tst_agentservice_pool
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/../core/run-pool-fs.sh" $<TARGET_FILE:tst_agentservice>
        filesReadsWhoseFilesAreWhose)
set_tests_properties(tst_agentservice_pool PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/tests/data-home"
)

# #292 (DECISIONS C45 V14, V15; C50 GT3, GT5, GT8): `do`'s app side against a stand-in
# qBittorrent: the gate, the checks before anything runs, each fix sent, dry run, pause/resume.
omaseed_add_test(tst_app_agentdo
    SOURCES tst_app_agentdo.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #293 (DECISIONS C45 V14, V15, V17, V18): `do move` and `do move-back` against a stand-in
# qBittorrent whose save paths are a temporary folder: the ask, the job's id, by an agent.
omaseed_add_test(tst_app_agentmove
    SOURCES tst_app_agentmove.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #294 (DECISIONS C50 GT2): `do locate` against a stand-in qBittorrent whose save paths are a
# temporary folder: the find, set location and the recheck, not-found, the refusals, the ask.
omaseed_add_test(tst_app_agentlocate
    SOURCES tst_app_agentlocate.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration omaseed::i18n Qt6::Network
)

# #295 (DECISIONS C50 GT1, GT6): `do remove` against a stand-in qBittorrent whose save path is a
# temporary folder: the guard, the ask, the keep before the remove, and the add back.
omaseed_add_test(tst_app_agentremove
    SOURCES tst_app_agentremove.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# C53: `do delete` against tst_app_agentremove's kind of stand-in: off, board 26's shared-files
# guard (shares-files, the other torrent named), the ask, deleteFiles=true sent, the dry run.
omaseed_add_test(tst_app_agentdelete
    SOURCES tst_app_agentdelete.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# C54 QD1, QD2: `do stop|start|top|bottom|up|down` against a stand-in qBittorrent with a queue:
# stop spares a checking torrent, start through the queue, top and bottom in the order given,
# queueing-off, a plan's top line, the dry run and the ask.
omaseed_add_test(tst_app_agentqueue
    SOURCES tst_app_agentqueue.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# C54 QD3, QD4: `do queueing` against a stand-in qBittorrent's preferences: off, always asks
# (now → after), only the keys given written, already, dry run, a plan's line, not-offered on
# Transmission, status --json's queueing.
omaseed_add_test(tst_app_agentqueueing
    SOURCES tst_app_agentqueueing.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #296 (DECISIONS C50 GT4, GT5): `do --plan` against tst_app_agentremove's stand-in: one off or
# refused line runs none, one ask for the lot, unticked lines, a line refused as it runs, dry run.
omaseed_add_test(tst_app_agentplan
    SOURCES tst_app_agentplan.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #218 (DECISIONS C35 W1, W2, W6): where an add from outside the window opens, and the raise.
omaseed_add_test(tst_addroute
    SOURCES tst_addroute.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
)

# #13: AddSources and the alt-speed calls against the :8081 playground (skips without it).
omaseed_add_test(tst_statusservice_live LIVE
    SOURCES tst_statusservice_live.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #408: the lookups of the two add sheets and the adds that wait for one.
omaseed_add_test(tst_addlookups
    SOURCES tst_addlookups.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration
)

# #44 (docs/29): a magnet's files before the add, against a small fake qBittorrent.
omaseed_add_test(tst_app_magnet
    SOURCES tst_app_magnet.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #146: creating a torrent from a folder, against a fake qBittorrent.
omaseed_add_test(tst_app_create
    SOURCES tst_app_create.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network Qt6::Gui
)

# #145: search, against a fake qBittorrent with invented plugins.
omaseed_add_test(tst_app_search
    SOURCES tst_app_search.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #32: export and import of a qBittorrent's settings, on the demo's offline server.
omaseed_add_test(tst_app_qbtbackup
    SOURCES tst_app_qbtbackup.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #33 (docs/24 §4–§5): torrents exported and imported through App, between two throwaway
# qBittorrents.
omaseed_add_test(tst_app_torrentsbackup_live LIVE
    SOURCES tst_app_torrentsbackup_live.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration omaseed::i18n Qt6::Network
)

# C50 GT6 (#295): a torrent kept, removed and added back through App, on the playgrounds
# (:8081, :8085, :8086).
omaseed_add_test(tst_app_removedkeep_live LIVE
    SOURCES tst_app_removedkeep_live.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# #97 (board 42): moving a folder, as the window sees it, with no server.
omaseed_add_test(tst_movecontroller
    SOURCES tst_movecontroller.cpp
    LIBRARIES omaseed::app omaseed::core
)

# #314: Space on a 10,000-torrent library never holds the window: the whole MainView,
# offscreen, timed by a heartbeat.
omaseed_add_test(tst_app_spacelarge
    SOURCES tst_app_spacelarge.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration omaseed::i18n Qt6::Quick
              omaseed-kitplugin omaseed-viewsplugin omaseed-qmlplugin
)

# #346: OwnershipRead answers even when its client goes away mid-read, or there is none.
omaseed_add_test(tst_app_ownershipread
    SOURCES tst_app_ownershipread.cpp
    LIBRARIES omaseed::app omaseed::core Qt6::Network
)

# DECISIONS C85 RC1 (#400): two saved servers whose torrents use the same files: a delete and
# "Free the space…" on the one keep them.
omaseed_add_test(tst_app_otherservers
    SOURCES tst_app_otherservers.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
)

# DECISIONS C60 BZ1 (#328, A3): the drives under the active torrents, on the three engines'
# fakes and A1's fixture sysfs.
omaseed_add_test(tst_app_drives
    SOURCES tst_app_drives.cpp
    LIBRARIES omaseed::app omaseed::core omaseed::integration Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# DECISIONS C58 SB8 (#315): Space by drive's reading, on a fake storage reader (no disk).
omaseed_add_test(tst_spacedrives
    SOURCES tst_spacedrives.cpp
    LIBRARIES omaseed::app omaseed::core
)
