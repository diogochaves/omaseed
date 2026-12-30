omaseed_add_test(tst_version
    SOURCES tst_version.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_apierror
    SOURCES tst_apierror.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_errorwords
    SOURCES tst_errorwords.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_bencode
    SOURCES tst_bencode.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_librarydisplays
    SOURCES tst_librarydisplays.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_librarymatch
    SOURCES tst_librarymatch.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_rowwords
    SOURCES tst_rowwords.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_searchwords
    SOURCES tst_searchwords.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_searchresults
    SOURCES tst_searchresults.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_searchsession_fake
    SOURCES tst_searchsession_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_searchmodel
    SOURCES tst_searchmodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_searchplugins_fake
    SOURCES tst_searchplugins_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_metadatalookup
    SOURCES tst_metadatalookup.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentextras
    SOURCES tst_torrentextras.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_filekinds
    SOURCES tst_filekinds.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_programcheck
    SOURCES tst_programcheck.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_categoryguess
    SOURCES tst_categoryguess.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_privatetrackers
    SOURCES tst_privatetrackers.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_magnetlink
    SOURCES tst_magnetlink.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_freespace
    SOURCES tst_freespace.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_drivekind
    SOURCES tst_drivekind.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_stallprobe
    SOURCES tst_stallprobe.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_drivewatch
    SOURCES tst_drivewatch.cpp
    LIBRARIES omaseed::core omaseed::i18n
)

# DECISIONS C47 I8–I10 (#275): the temp folder per engine, and the room downloads promise.
omaseed_add_test(tst_tempfolder
    SOURCES tst_tempfolder.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_promisedroom
    SOURCES tst_promisedroom.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_pathmap
    SOURCES tst_pathmap.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_shareddata
    SOURCES tst_shareddata.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_landingfiles
    SOURCES tst_landingfiles.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_incomingroom
    SOURCES tst_incomingroom.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_librarycrossing
    SOURCES tst_librarycrossing.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentshapes
    SOURCES tst_torrentshapes.cpp
    LIBRARIES omaseed::core
)

# C62 XC2 b: the zero-filled pad files written beside a crossing's data, never over anything.
omaseed_add_test(tst_paddingfiles
    SOURCES tst_paddingfiles.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_renameplan
    SOURCES tst_renameplan.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_renamedisk
    SOURCES tst_renamedisk.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_peerinput
    SOURCES tst_peerinput.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_piecestates
    SOURCES tst_piecestates.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentfile
    SOURCES tst_torrentfile.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_torrentfolderscan
    SOURCES tst_torrentfolderscan.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# The live tests' URL guard (tests/LiveServer.hpp): nothing may reach :8080.
omaseed_add_test(tst_liveserver
    SOURCES tst_liveserver.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentfile_live LIVE
    SOURCES tst_torrentfile_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_certificatepin
    SOURCES tst_certificatepin.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# Trust on first use (issue #2) against a qbittorrent-nox of its own serving HTTPS.
omaseed_add_test(tst_qbtclient_tls_live LIVE
    SOURCES tst_qbtclient_tls_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_server
    SOURCES tst_server.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_serverstore
    SOURCES tst_serverstore.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_enginekind
    SOURCES tst_enginekind.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_enginerecognizer
    SOURCES tst_enginerecognizer.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# C84: a redirect never carries a login, a cookie or a body to another origin.
omaseed_add_test(tst_redirects
    SOURCES tst_redirects.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# The same against the real Transmission (:8085) and deluge-web (:8086) test servers.
omaseed_add_test(tst_enginerecognizer_live LIVE
    SOURCES tst_enginerecognizer_live.cpp
    LIBRARIES omaseed::core Qt6::Network
)

omaseed_add_test(tst_serverdetector
    SOURCES tst_serverdetector.cpp
    LIBRARIES omaseed::core Qt6::Network
)

omaseed_add_test(tst_serverlistmodel
    SOURCES tst_serverlistmodel.cpp
    LIBRARIES omaseed::core Qt6Keychain::Qt6Keychain
)

omaseed_add_test(tst_secretstore
    SOURCES tst_secretstore.cpp
    LIBRARIES omaseed::core Qt6Keychain::Qt6Keychain
)

omaseed_add_test(tst_qbtclient_actions_fake
    SOURCES tst_qbtclient_actions_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_qbtclient_search_fake
    SOURCES tst_qbtclient_search_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_qbtclient_creator_fake
    SOURCES tst_qbtclient_creator_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_qbtclient_actions_live LIVE
    SOURCES tst_qbtclient_actions_live.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_qbtclient_fake
    SOURCES tst_qbtclient_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_serverpreferences
    SOURCES tst_serverpreferences.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_qbtclient_live LIVE
    SOURCES tst_qbtclient_live.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_format
    SOURCES tst_format.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentmodel
    SOURCES tst_torrentmodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_categorymodel
    SOURCES tst_categorymodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_tagmodel
    SOURCES tst_tagmodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_trackermerge
    SOURCES tst_trackermerge.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_trackermodel
    SOURCES tst_trackermodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_globalstate
    SOURCES tst_globalstate.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_filtermodel
    SOURCES tst_filtermodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_scopesentence
    SOURCES tst_scopesentence.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_filtercounts
    SOURCES tst_filtercounts.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_statefile
    SOURCES tst_statefile.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_filesviewstate
    SOURCES tst_filesviewstate.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_syncengine_fixtures
    SOURCES tst_syncengine_fixtures.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_syncengine_pending
    SOURCES tst_syncengine_pending.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_syncengine_edits
    SOURCES tst_syncengine_edits.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_syncengine_live LIVE
    SOURCES tst_syncengine_live.cpp
    LIBRARIES omaseed::core
)

# --- T3.4: the details pane ---------------------------------------------------------------
omaseed_add_test(tst_qbtengine_details_fake
    SOURCES tst_qbtengine_details_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentfilesmodel
    SOURCES tst_torrentfilesmodel.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_torrenttrackersmodel
    SOURCES tst_torrenttrackersmodel.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_torrentpeersmodel
    SOURCES tst_torrentpeersmodel.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_torrentwebseedsmodel
    SOURCES tst_torrentwebseedsmodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentdetails
    SOURCES tst_torrentdetails.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_torrentdetails_live LIVE
    SOURCES tst_torrentdetails_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_webseeds_live LIVE
    SOURCES tst_webseeds_live.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# docs/11 D1 — the add sheet's file picker, over the .torrent fixtures.
omaseed_add_test(tst_addfilesmodel
    SOURCES tst_addfilesmodel.cpp
    LIBRARIES omaseed::core omaseed::i18n
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_seedledger
    SOURCES tst_seedledger.cpp
    LIBRARIES omaseed::core Qt6::Sql
)
# A zone whose clocks change, for the daylight-saving test; the rest is zone-agnostic.
set_tests_properties(tst_seedledger PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_LOGGING_RULES=qt.qml.*=false;TZ=Europe/Lisbon"
)

omaseed_add_test(tst_seedconsole
    SOURCES tst_seedconsole.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_weeklyrecap
    SOURCES tst_weeklyrecap.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_beeswarm
    SOURCES tst_beeswarm.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_speedsets
    SOURCES tst_speedsets.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_altschedule
    SOURCES tst_altschedule.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_altspeed
    SOURCES tst_altspeed.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C36 M9: the notice of a speed pick made outside the window.
omaseed_add_test(tst_altpickwords
    SOURCES tst_altpickwords.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C32 D8 a: turtle and burst, two presets for the one alternative set.
omaseed_add_test(tst_altpresets
    SOURCES tst_altpresets.cpp
    LIBRARIES omaseed::core Qt6::Network
)

omaseed_add_test(tst_pausehold
    SOURCES tst_pausehold.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_altpresets_live LIVE
    SOURCES tst_altpresets_live.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_statusdigest
    SOURCES tst_statusdigest.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_tararchive
    SOURCES tst_tararchive.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentsbackup
    SOURCES tst_torrentsbackup.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# C50 GT6 (#295): a removed torrent kept 30 days in its own folder, to add back.
omaseed_add_test(tst_removedkeep
    SOURCES tst_removedkeep.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_torrentsbackup_live LIVE
    SOURCES tst_torrentsbackup_live.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_omaseedbackup
    SOURCES tst_omaseedbackup.cpp
    LIBRARIES omaseed::core Qt6::Sql
)

omaseed_add_test(tst_torrentproblem
    SOURCES tst_torrentproblem.cpp
    LIBRARIES omaseed::core
)

# docs/44 D13 (#121): what a failed move left in the destination.
omaseed_add_test(tst_partialcopies
    SOURCES tst_partialcopies.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_problemlog
    SOURCES tst_problemlog.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_failurelines
    SOURCES tst_failurelines.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_problemlog_failures
    SOURCES tst_problemlog_failures.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_serverlog
    SOURCES tst_serverlog.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_serverlog_live LIVE
    SOURCES tst_serverlog_live.cpp
    LIBRARIES omaseed::core
)

# #32, docs/24 §5–§6: a qBittorrent's settings as a file, and the import's preview.
omaseed_add_test(tst_qbtsettingsbackup
    SOURCES tst_qbtsettingsbackup.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #70, docs/34 D8 a and D6 a: a file known by its contents; another server's settings from
# omaseed's copies when it can't be read.
omaseed_add_test(tst_backupformat
    SOURCES tst_backupformat.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# #70, docs/34 D6 a: another server's settings through a client of its own, from the :8081
# playground and a throwaway qBittorrent with a password login.
omaseed_add_test(tst_qbtsettingsfetch_live LIVE
    SOURCES tst_qbtsettingsfetch_live.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# #32: export from the :8081 playground; a round trip between two throwaway qBittorrents.
omaseed_add_test(tst_qbtsettingsbackup_live LIVE
    SOURCES tst_qbtsettingsbackup_live.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# #81: recorded qBittorrent replies give the same rows, roles and counts as before E1.
omaseed_add_test(tst_qbt_golden
    SOURCES tst_qbt_golden.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #81: the engine-neutral layer, and the one translator from qBittorrent into it.
omaseed_add_test(tst_torrentpatch
    SOURCES tst_torrentpatch.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_qbttranslate
    SOURCES tst_qbttranslate.cpp
    LIBRARIES omaseed::core
)

# #82: the interface itself, with a fake engine of the test's own driving SyncEngine.
omaseed_add_test(tst_engineclient
    SOURCES tst_engineclient.cpp
    LIBRARIES omaseed::core
)

# #82: qBittorrent behind EngineClient, both ways, against a fake server.
omaseed_add_test(tst_qbtengine
    SOURCES tst_qbtengine.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# #85: the differ an engine without deltas goes through (C14 E2 a).
omaseed_add_test(tst_snapshotdiffer
    SOURCES tst_snapshotdiffer.cpp
    LIBRARIES omaseed::core
)

# #85: Transmission's answers in omaseed's terms, from answers recorded off a real daemon
# (tests/fixtures/transmission, scripts/dev/transmission-fixtures.py).
omaseed_add_test(tst_transmissiontranslate
    SOURCES tst_transmissiontranslate.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #85: Transmission behind EngineClient, against a fake daemon: the session id, Basic auth,
# the refusal below 4.1, the poll and its 50 s gap, every action's request.
omaseed_add_test(tst_transmissionengine
    SOURCES tst_transmissionengine.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# The same against the real Transmission test server (:8085, test-server.sh --transmission).
omaseed_add_test(tst_transmissionengine_live LIVE
    SOURCES tst_transmissionengine_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #88, C40 X3: a Transmission's torrents written to a TorrentsBackup file, against the fake
# daemon: record fields, the .torrent read from the daemon's folder or the one given, links.
omaseed_add_test(tst_transmissiontorrentsexport
    SOURCES tst_transmissiontorrentsexport.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# The same against the real Transmission test server (:8085), read back.
omaseed_add_test(tst_transmissiontorrentsexport_live LIVE
    SOURCES tst_transmissiontorrentsexport_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #88, C40 X4-X7: a TorrentsBackup file laid onto a Transmission, against the fake daemon: the
# add, what follows it, renames before a verify, links finished later, the journal.
omaseed_add_test(tst_transmissiontorrentsimport
    SOURCES tst_transmissiontorrentsimport.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# The same against the real Transmission test server (:8085): export, remove keeping the
# data, import, 100 %.
omaseed_add_test(tst_transmissiontorrentsimport_live LIVE
    SOURCES tst_transmissiontorrentsimport_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #88, C40 X4-X7: a TorrentsBackup file laid onto a Deluge, against the fake deluge-web: the
# add and its options, the label, renames waited for before the recheck, links finished
# later, the journal.
omaseed_add_test(tst_delugetorrentsimport
    SOURCES tst_delugetorrentsimport.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# The same against the real deluge-web test server (:8086; DELUGE_TEST_PASS in the
# environment): data on disk under other names, a skipped file, a label; no top folder.
omaseed_add_test(tst_delugetorrentsimport_live LIVE
    SOURCES tst_delugetorrentsimport_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #87: Deluge's answers in omaseed's terms, from answers recorded off a real deluge-web 2.2
# (tests/fixtures/deluge, scripts/dev/deluge-fixtures.py).
omaseed_add_test(tst_delugetranslate
    SOURCES tst_delugetranslate.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #87: Deluge behind EngineClient, against a fake deluge-web: the password and its cookie, a
# session that runs out, the daemon step, the poll through the differ, every action's call.
omaseed_add_test(tst_delugeengine
    SOURCES tst_delugeengine.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #294, C50 GT2: pointAt, re-pointing a torrent over files already there, per engine against
# the fakes (setLocation, torrent_set_location move:false, core.move_storage).
omaseed_add_test(tst_pointat
    SOURCES tst_pointat.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# The same on the playgrounds (:8081, :8085, :8086): nothing at the new place or the old one is
# moved, replaced or deleted, and a recheck finds the torrent whole (research/294-locate).
omaseed_add_test(tst_pointat_live LIVE
    SOURCES tst_pointat_live.cpp
    LIBRARIES omaseed::core Qt6::Network
)

# The same against the real deluge-web test server (:8086, test-server.sh --deluge;
# DELUGE_TEST_PASS from dev.env in the environment).
omaseed_add_test(tst_delugeengine_live LIVE
    SOURCES tst_delugeengine_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# #88, C40 X3: a Deluge's torrents written to a TorrentsBackup file, against the fake
# deluge-web: record fields, the .torrent read from the daemon's state folder or the one
# given, links.
omaseed_add_test(tst_delugetorrentsexport
    SOURCES tst_delugetorrentsexport.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

# The same against the real deluge-web test server (:8086), read back.
omaseed_add_test(tst_delugetorrentsexport_live LIVE
    SOURCES tst_delugetorrentsexport_live.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_foldertree
    SOURCES tst_foldertree.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_foldermodel
    SOURCES tst_foldermodel.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_loosefiles
    SOURCES tst_loosefiles.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_emptyfolders
    SOURCES tst_emptyfolders.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_loosecarry
    SOURCES tst_loosecarry.cpp
    LIBRARIES omaseed::core
)
# The same test's full-disk case, on a 1 MiB tmpfs in a user namespace (no root); skipped
# where user namespaces aren't allowed.
add_test(NAME tst_loosecarry_full
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/run-small-fs.sh" $<TARGET_FILE:tst_loosecarry> fullDestination)
set_tests_properties(tst_loosecarry_full PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/tests/data-home"
)

omaseed_add_test(tst_moveplan
    SOURCES tst_moveplan.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_actionoutcome
    SOURCES tst_actionoutcome.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_movehistory
    SOURCES tst_movehistory.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_storyrecord
    SOURCES tst_storyrecord.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_checkedstart
    SOURCES tst_checkedstart.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_movejob
    SOURCES tst_movejob.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_movejob_live LIVE
    SOURCES tst_movejob_live.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_skippedondisk
    SOURCES tst_skippedondisk.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C17 D3, C29 (#389): "add it again" never leaves a torrent with nothing to bring it back.
omaseed_add_test(tst_addagainjob
    SOURCES tst_addagainjob.cpp
    LIBRARIES omaseed::core Qt6::Network
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures"
)

omaseed_add_test(tst_freeskippedjob
    SOURCES tst_freeskippedjob.cpp
    LIBRARIES omaseed::core
)
# The same file by another path (#398), as tst_deletekeeps_pool below.
add_test(NAME tst_freeskippedjob_pool
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/run-pool-fs.sh" $<TARGET_FILE:tst_freeskippedjob>
        aFileAnotherPathReachesStays)
set_tests_properties(tst_freeskippedjob_pool PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/tests/data-home"
)

# Board 44 on a real ntfs3 loop image through udisks, against the playground (#118, #120).
omaseed_add_test(tst_skipped_ntfs3_live LIVE
    SOURCES tst_skipped_ntfs3_live.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_selectionhold
    SOURCES tst_selectionhold.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_torrentstory
    SOURCES tst_torrentstory.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_skippedoutlook
    SOURCES tst_skippedoutlook.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_announcemask
    SOURCES tst_announcemask.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_createplan
    SOURCES tst_createplan.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_createtrackers
    SOURCES tst_createtrackers.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_madehere
    SOURCES tst_madehere.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_createjob_fake
    SOURCES tst_createjob_fake.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_omarchymenufile
    SOURCES tst_omarchymenufile.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
)

omaseed_add_test(tst_omarchymenublock
    SOURCES tst_omarchymenublock.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
)

# DECISIONS C45 V1, V2, V4, V13 (#163): the words' table, arguments, pages, exits, failures.
omaseed_add_test(tst_agentwords
    SOURCES tst_agentwords.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C50 GT3, GT8 (#291): what an agent may do, by kind; the agents section.
omaseed_add_test(tst_agentgate
    SOURCES tst_agentgate.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C45 V17 (#293): the program that started `omaseed do`, from /proc/PID/stat.
omaseed_add_test(tst_procparent
    SOURCES tst_procparent.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C50 GT2 (#294): do locate's find, each file's relative path and size in a folder.
omaseed_add_test(tst_locatecheck
    SOURCES tst_locatecheck.cpp
    LIBRARIES omaseed::core
)

# #297 (DECISIONS C50 GT7): help agents' deny rules, each agent's syntax, the rules left out.
omaseed_add_test(tst_agentdeny
    SOURCES tst_agentdeny.cpp
    LIBRARIES omaseed::core
)

# #296 (DECISIONS C50 GT4): an agent's plan read: usage, a never word kept, groups, last line.
omaseed_add_test(tst_agentplan
    SOURCES tst_agentplan.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C61 FT8 (#330): the journal's line for each copy a move used.
omaseed_add_test(tst_copyjournal
    SOURCES tst_copyjournal.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C45 V4, V6, V7, V8 (#163): the envelope, the options, --server's match, the reads'
# JSON from plain inputs.
omaseed_add_test(tst_agentanswers
    SOURCES tst_agentanswers.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C52 (#315): space, where the library's bytes are, and its lines.
omaseed_add_test(tst_agentspace
    SOURCES tst_agentspace.cpp
    LIBRARIES omaseed::core
)

# #314, C58 SB10–SB11: the sums `omaseed space` and the window's Space share.
omaseed_add_test(tst_spacesums
    SOURCES tst_spacesums.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C56 RF2 (#346): a delete keeps what isn't its torrents'.
omaseed_add_test(tst_deletekeeps
    SOURCES tst_deletekeeps.cpp
    LIBRARIES omaseed::core
)
# A pool and the drive under it (#373), and a bind mount (#397), on an overlay in a user namespace (no root); skipped
# where that isn't allowed.
add_test(NAME tst_deletekeeps_pool
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/run-pool-fs.sh" $<TARGET_FILE:tst_deletekeeps>
        aPoolAndItsDriveAreOneFile aSharerThroughAnotherPathKeepsItsFiles
        aSharerThroughAnotherPathKeepsTheSource aSharerThroughEachOfTwoPoolsKeepsItsFile)
set_tests_properties(tst_deletekeeps_pool PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/tests/data-home"
)

# DECISIONS C56 RF1 (#327): which torrent owns which file, and what none owns.
omaseed_add_test(tst_fileownership
    SOURCES tst_fileownership.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C85 RC1 (#400): each saved server's content paths, as last seen.
omaseed_add_test(tst_otherlibraries
    SOURCES tst_otherlibraries.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C56 RF1 (#327): files, its word, its JSON and its lines.
omaseed_add_test(tst_agentfiles
    SOURCES tst_agentfiles.cpp
    LIBRARIES omaseed::core
)

# DECISIONS C45 V8, V12 (#163): the reads' JSON as a terminal shows it.
omaseed_add_test(tst_agenttext
    SOURCES tst_agenttext.cpp
    LIBRARIES omaseed::core
)

omaseed_add_test(tst_layoutreader
    SOURCES tst_layoutreader.cpp
    LIBRARIES omaseed::core
)

# #288 (DECISIONS C49 LY1 a): the person's layouts folder, its name rule, its reads, the watch.
omaseed_add_test(tst_userlayouts
    SOURCES tst_userlayouts.cpp
    LIBRARIES omaseed::core
)

# #288 (DECISIONS C49 LY3 a): one key edited in a layout file's own text, a clone, a free name.
omaseed_add_test(tst_layoutfile
    SOURCES tst_layoutfile.cpp
    LIBRARIES omaseed::core
)

# #288 (DECISIONS C49 LY12 a): an install's arrangement before layouts, as a layout's keys.
omaseed_add_test(tst_layoutmigration
    SOURCES tst_layoutmigration.cpp
    LIBRARIES omaseed::core
)

# #365, #366: every test binary's scratch files and data home in RAM (tests/OffscreenDefault.cpp,
# DECISIONS C63).
omaseed_add_test(tst_testenv
    SOURCES tst_testenv.cpp
    LIBRARIES omaseed::core
)
