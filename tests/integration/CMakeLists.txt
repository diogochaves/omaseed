omaseed_add_test(tst_appidentity
    SOURCES tst_appidentity.cpp
    LIBRARIES omaseed::integration
)

omaseed_add_test(tst_autostart
    SOURCES tst_autostart.cpp
    LIBRARIES omaseed::integration
)

omaseed_add_test(tst_notifier
    SOURCES tst_notifier.cpp FakeNotificationServer.hpp
    LIBRARIES omaseed::integration
)

omaseed_add_test(tst_motionpreference
    SOURCES tst_motionpreference.cpp
    LIBRARIES omaseed::integration
)

omaseed_add_test(tst_xdg
    SOURCES tst_xdg.cpp
    LIBRARIES omaseed::integration Qt6::DBus Qt6::Gui
)

omaseed_add_test(tst_themereader
    SOURCES tst_themereader.cpp
    LIBRARIES omaseed::integration
)

# #171: a skin file read and checked, all or nothing (the console skin's design note).
omaseed_add_test(tst_skinreader
    SOURCES tst_skinreader.cpp
    LIBRARIES omaseed::integration
)

# #222 (DECISIONS C37 U1): the person's skins folder, its name rule and its reads.
omaseed_add_test(tst_userskins
    SOURCES tst_userskins.cpp
    LIBRARIES omaseed::integration
)

# #222 (DECISIONS C37 U3): Omarchy's token values in C++ held to the QML's fallbacks.
omaseed_add_test(tst_layoutblocks
    SOURCES tst_layoutblocks.cpp
    LIBRARIES omaseed::core
    DEFINES OMASEED_SOURCE_QML_DIR="${PROJECT_SOURCE_DIR}/src/ui/qml"
)

omaseed_add_test(tst_skintokens
    SOURCES tst_skintokens.cpp
    LIBRARIES omaseed::integration
    DEFINES OMASEED_SOURCE_QML_DIR="${PROJECT_SOURCE_DIR}/src/ui/qml"
)

# #223 (DECISIONS C37 U3, U6): skin list and skin clone's answers, and the file a clone writes.
omaseed_add_test(tst_skinwords
    SOURCES tst_skinwords.cpp
    LIBRARIES omaseed::integration
)

# #171 step 2: Follow the desktop's rule and watcher, and the reader's skin choice.
omaseed_add_test(tst_desktopskin
    SOURCES tst_desktopskin.cpp
    LIBRARIES omaseed::integration
)

omaseed_add_test(tst_themeresolver
    SOURCES tst_themeresolver.cpp
    LIBRARIES omaseed::integration
)

omaseed_add_test(tst_singleinstance
    SOURCES tst_singleinstance.cpp
    LIBRARIES omaseed::integration
    DEFINES OMASEED_DATA_DIR="${CMAKE_SOURCE_DIR}/data"
)

omaseed_add_test(tst_tray
    SOURCES tst_tray.cpp
    LIBRARIES omaseed::integration Qt6::Svg Qt6::Widgets
)

# tests/fixtures/themes: Omarchy's own themes' colors.toml (MIT), every one checked on every
# ground (docs/DECISIONS.md C30 F7).
omaseed_add_test(tst_themecontrast
    SOURCES tst_themecontrast.cpp
    LIBRARIES omaseed::integration
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
)

# #76: `omaseed --theme-roles`, the roles as Theme resolved them, as JSON.
omaseed_add_test(tst_themeroles
    SOURCES tst_themeroles.cpp
    LIBRARIES omaseed::integration
)

# Under Hyprland, Hyprland owns the window edge and its corners.
omaseed_add_test(tst_themecorners
    SOURCES tst_themecorners.cpp
    LIBRARIES omaseed::integration
)

# #14: the bar widget's heartbeat and the tray icon rule it drives.
omaseed_add_test(tst_widgetheartbeat
    SOURCES tst_widgetheartbeat.cpp
    LIBRARIES omaseed::integration
)

# #13: io.github.diogochaves.omaseed.Status on a private dbus-daemon.
# #73: the shared menu of the tray and the bar widget (docs/33 §11).
omaseed_add_test(tst_barmenu
    SOURCES tst_barmenu.cpp
    LIBRARIES omaseed::integration omaseed::i18n
)

omaseed_add_test(tst_statusbus
    SOURCES tst_statusbus.cpp
    LIBRARIES omaseed::integration Qt6::DBus
)

# DECISIONS C45 V3 (#163): io.github.diogochaves.omaseed.Agent beside Status, on a private
# dbus-daemon.
omaseed_add_test(tst_agentbus
    SOURCES tst_agentbus.cpp
    LIBRARIES omaseed::integration Qt6::DBus
)

# DECISIONS C45 V19 (#163): the guide's library part, and AGENTS.md and CLAUDE.md beside it.
omaseed_add_test(tst_agentguide
    SOURCES tst_agentguide.cpp
    LIBRARIES omaseed::integration
)

# DECISIONS C48 (#286, docs/65 §3–4): the skill's pages in data/agents/skill/, their budget.
omaseed_add_test(tst_skillpages
    SOURCES tst_skillpages.cpp
    LIBRARIES Qt6::Core
    DEFINES OMASEED_SOURCE_SKILL_DIR="${PROJECT_SOURCE_DIR}/data/agents/skill"
)

# DECISIONS C48 AS6–AS8, AS10 (#286, docs/65 §5): `omaseed skill link | unlink | status`'s
# links into each agent's skill folder, every case in a temporary HOME.
omaseed_add_test(tst_skilllinker
    SOURCES tst_skilllinker.cpp
    LIBRARIES omaseed::integration
)

# DECISIONS C48 AS8 a (#286, docs/65 §5): Settings › General's Skill line, SkillLinker's status,
# link and unlink on a worker thread, every case in a temporary HOME.
omaseed_add_test(tst_agentskill
    SOURCES tst_agentskill.cpp
    LIBRARIES omaseed::integration
)

omaseed_add_test(tst_statuswriter
    SOURCES tst_statuswriter.cpp
    LIBRARIES omaseed::integration
    DEFINES OMASEED_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures"
)

omaseed_add_test(tst_barwidgetinstaller
    SOURCES tst_barwidgetinstaller.cpp
    LIBRARIES omaseed::integration
)

# #70, docs/34 D7 a, D9 a: omaseed's two archives as MIME types, installed (the "mime"
# component, into a temporary prefix) and read back; the .desktop entry does not open them.
omaseed_add_test(tst_mimetypes
    SOURCES tst_mimetypes.cpp
    DEFINES
        OMASEED_CMAKE_COMMAND="${CMAKE_COMMAND}"
        OMASEED_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
)
