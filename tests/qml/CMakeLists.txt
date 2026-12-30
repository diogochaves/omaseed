# qmltestrunner harness. The Kit plugin is linked in, so `import Omaseed.Kit` resolves from
# the module's own resources and needs no import path.
omaseed_add_test(tst_qml
    NO_TEST
    XDG_DIR "${CMAKE_BINARY_DIR}/tests/qml-env/direct"
    SOURCES tst_qml.cpp
    LIBRARIES Qt6::Qml Qt6::Quick Qt6::QuickTest omaseed::i18n omaseed::integration omaseed-kitplugin omaseed-viewsplugin omaseed-qmlplugin
    DEFINES QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
# No ctest runs the whole suite in one process: each file runs on its own (#195, below). The
# binary still runs them all when started without `-input` (build/tests/tst_qml).

# One ctest per file per skin (#195), so `ctest -j` runs them side by side and a failure names
# its file: `tst_qml:<Name>` under Omarchy's skin, the default (OMASEED_SKIN unset, so the skin
# choice a test makes is drawn), and `tst_qml_console:<Name>` with OMASEED_SKIN=console pinned
# (#171, the console skin's design note "Tests"). `ctest -L skin-console` picks one skin,
# `-R ':Main$'` one file in both. Each file of each skin has its own folder,
# build/tests/qml-env/<skin>/<Name>, so no two runs share a state.json, a HOME, a Downloads or a
# plugins folder, and none starts from what another left.
file(GLOB qml_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_*.qml")
foreach(skin omarchy console)
    if(skin STREQUAL "omarchy")
        set(qml_prefix tst_qml)
        set(qml_skin_env "")
    else()
        set(qml_prefix tst_qml_${skin})
        set(qml_skin_env "OMASEED_SKIN=${skin}")
    endif()
    set(qml_root "${CMAKE_BINARY_DIR}/tests/qml-env/${skin}")

    # Every run of a skin starts from fresh folders: tests/qml/QmlEnv.cmake removes the skin's
    # folder and makes one per file. Switching the bar widget off keeps its link
    # (BarWidget::remove) and the Agents row links the skill under HOME (#286), so a run would
    # otherwise leave both for the next.
    add_test(NAME ${qml_prefix}_env_clean
        COMMAND ${CMAKE_COMMAND} -DROOT=${qml_root} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/QmlEnv.cmake")
    set_tests_properties(${qml_prefix}_env_clean PROPERTIES FIXTURES_SETUP ${qml_prefix}_env)

    foreach(qml_file IN LISTS qml_files)
        get_filename_component(qml_name "${qml_file}" NAME_WE)
        string(REGEX REPLACE "^tst_" "" qml_name "${qml_name}")
        set(qml_test "${qml_prefix}:${qml_name}")
        set(qml_env "${qml_root}/${qml_name}")
        add_test(NAME ${qml_test} COMMAND tst_qml -input "${qml_file}")
        # A layout loop (#201 F23) never hands the event loop back to a quick test, and quick
        # tests have no function watchdog: the run ends at this, not ctest's 25 minutes.
        set_tests_properties(${qml_test} PROPERTIES
            LABELS "qml;skin-${skin}" TIMEOUT 400 FIXTURES_REQUIRED ${qml_prefix}_env)
        # Theme is the real reader, so the QML tests would otherwise assert against whatever
        # theme and base size this machine happens to run: XDG points at the file's own empty
        # folder, and the reader falls back to the bundled Tokyo Night at base size 12, the
        # spec's reference.
        # The add sheet lists the newest .torrent files in Downloads (App.scanDownloads) each
        # time it opens: user-dirs.dirs points it at the folder's own empty Downloads, never
        # $HOME/Downloads of whoever runs the tests; a test that wants files points
        # App.downloadsFolder elsewhere.
        # The bar widget (#17): the tests never run the desktop's `omarchy` (it would change
        # the bar of whoever runs them), so App.barWidget is unavailable unless a test points
        # it at `true`; the widget it links is the source tree's.
        # The Agents row's link the skill (#286, DECISIONS C48) links into the agents' folders
        # under HOME: the tests' own home, never the person's (tst_qml.cpp checks it too), with
        # the source tree's skill to link.
        # XDG_DATA_HOME, after the base's shared one, so it wins: the seed ledger and backups
        # an App makes (#31) are the file's own too, where they can't be in RAM (#366,
        # tests/OffscreenDefault.cpp).
        set_tests_properties(${qml_test} PROPERTIES ENVIRONMENT "${omaseed_test_env}")
        set_property(TEST ${qml_test} APPEND PROPERTY ENVIRONMENT
            "XDG_STATE_HOME=${qml_env}"
            "XDG_CONFIG_HOME=${qml_env}"
            "XDG_DATA_HOME=${qml_env}/data"
            "OMASEED_OMARCHY=omaseed-tests-have-no-omarchy"
            "OMASEED_OMARCHY_SHELL=omaseed-tests-have-no-omarchy"
            "OMASEED_PLUGIN_DIR=${PROJECT_SOURCE_DIR}/plugin"
            "HOME=${qml_env}/home"
            "OMASEED_SKILL_DIR=${PROJECT_SOURCE_DIR}/data/agents/skill"
            ${qml_skin_env}
        )
    endforeach()
endforeach()

# Kit/KeyWatch's alt against the window losing the focus, which offscreen QML tests can't move
# (DECISIONS C24 H10).
omaseed_add_test(tst_keywatch
    SOURCES tst_keywatch.cpp
    LIBRARIES Qt6::Quick omaseed-kit
)
target_include_directories(tst_keywatch PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/qml/Kit")
