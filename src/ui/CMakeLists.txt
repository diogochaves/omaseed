# The omaseed executable. The QML lives in three modules under qml/; each one is a static
# library whose plugin is linked here, so the types are registered from the resources.
qt_add_executable(omaseed
    main.cpp
    Check.cpp
    Check.hpp
    Words.cpp
    Words.hpp
)

add_subdirectory(app)
add_subdirectory(qml)
# After every target whose strings it reads (C41, #197).
add_subdirectory(i18n)

target_link_libraries(omaseed
    PRIVATE
        omaseed::app
        omaseed::core
        omaseed::i18n
        omaseed::integration
        omaseed::warnings
        omaseed-kitplugin
        omaseed-qmlplugin
        omaseed-viewsplugin
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::Widgets
)

# `--install-bar-widget` from a development build finds the source tree's plugin/ last, after
# the installed copies, and `omaseed skill link` the source tree's skill (DECISIONS C48); a
# Release build (the package) never carries the builder's path.
target_compile_definitions(omaseed PRIVATE
    "$<$<NOT:$<CONFIG:Release>>:OMASEED_SOURCE_PLUGIN_DIR=\"${PROJECT_SOURCE_DIR}/plugin\">"
    "$<$<NOT:$<CONFIG:Release>>:OMASEED_SOURCE_SKILL_DIR=\"${PROJECT_SOURCE_DIR}/data/agents/skill\">"
)

set_target_properties(omaseed PROPERTIES
    WIN32_EXECUTABLE FALSE
    MACOSX_BUNDLE FALSE
)

# The binary itself (T1.4 left this for T5.1's packaging work; data/CMakeLists.txt installs
# the desktop integration files that go with it).
install(TARGETS omaseed
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

# A development build's four libraries are shared (#364): install them beside it, in a folder
# of omaseed's own, and let the installed binary find them there, so `cmake --install` of a
# Debug tree runs (app-box.sh installs one into every manual box). The package (Release)
# links them in and installs none of this.
if(OMASEED_SHARED_LIBS)
    set(omaseed_private_libdir "${CMAKE_INSTALL_LIBDIR}/omaseed")
    set_target_properties(omaseed PROPERTIES
        INSTALL_RPATH "$ORIGIN/../${omaseed_private_libdir}")
    foreach(lib omaseed-core omaseed-integration omaseed-app omaseed-i18n)
        set_target_properties(${lib} PROPERTIES INSTALL_RPATH "$ORIGIN")
        install(TARGETS ${lib} LIBRARY DESTINATION "${omaseed_private_libdir}")
    endforeach()
endif()
