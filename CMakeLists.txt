cmake_minimum_required(VERSION 3.24)

project(omaseed
    VERSION 0.30.0
    DESCRIPTION "Torrents for Omarchy, powered by qBittorrent, Transmission or Deluge"
    HOMEPAGE_URL "https://github.com/diogochaves/omaseed"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(OMASEED_WERROR "Treat compiler warnings as errors (CI turns this on)" OFF)

# #209: worktrees share compiled objects through ccache when it is installed (opt out with
# -DOMASEED_CCACHE=OFF). base_dir makes the cache key independent of the checkout's path.
option(OMASEED_CCACHE "Use ccache when it is installed" ON)
if(OMASEED_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(OMASEED_CCACHE_PROGRAM ccache)
    if(OMASEED_CCACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER
            "${CMAKE_COMMAND};-E;env;CCACHE_BASEDIR=${CMAKE_SOURCE_DIR};CCACHE_NOHASHDIR=1;${OMASEED_CCACHE_PROGRAM}")
    endif()
endif()
option(BUILD_TESTING "Build the unit and QML tests" ON)

# #364: a development tree was 22-26 GB, every test a static copy of the app with full debug
# info. Outside Release the four C++ libraries are shared, so their code is linked once, and
# debug info goes once per object into a .dwo, never into each linked test. The package
# (Release) stays one static binary.
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(omaseed_shared_default OFF)
else()
    set(omaseed_shared_default ON)
endif()
option(OMASEED_SHARED_LIBS "Build omaseed's C++ libraries shared (default outside Release)"
    ${omaseed_shared_default})
if(OMASEED_SHARED_LIBS)
    set(OMASEED_LIBRARY_TYPE SHARED)
else()
    set(OMASEED_LIBRARY_TYPE STATIC)
endif()
option(OMASEED_SPLIT_DWARF "Keep debug info out of linked binaries (-gsplit-dwarf)" ON)
if(OMASEED_SPLIT_DWARF AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options("$<$<CONFIG:Debug,RelWithDebInfo>:-gsplit-dwarf>")
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Sql Qml Quick QuickControls2 QuickLayouts DBus Svg Widgets LinguistTools)
if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test QuickTest)
endif()
find_package(Qt6Keychain REQUIRED)

qt_standard_project_setup(REQUIRES 6.8)

# Every Qt CMake policy this Qt knows about, explicitly on its modern behaviour, so the
# configure step is silent no matter which Qt version builds us.
foreach(policy QTP0001 QTP0002 QTP0003 QTP0004 QTP0005)
    if(QT_KNOWN_POLICY_${policy})
        qt_policy(SET ${policy} NEW)
    endif()
endforeach()

# All QML modules land under build/qml, so tooling needs a single import path.
set(QT_QML_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/qml")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/OmaseedWarnings.cmake)
include(GNUInstallDirs)

add_subdirectory(src)
add_subdirectory(data)

if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
endif()

add_custom_target(lint
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/scripts/dev/lint.sh" "${CMAKE_BINARY_DIR}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Running qmllint and clang-format --dry-run --Werror"
    USES_TERMINAL
    VERBATIM
)
