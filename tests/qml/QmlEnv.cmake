# The QML suite's folders for one skin (tests/qml/CMakeLists.txt, #195), made fresh before a
# run: ROOT/<Name> for each SOURCE_DIR/tst_<Name>.qml, with an empty Downloads that its
# user-dirs.dirs names. Everything a past run left under ROOT goes first.
# Two folders are made as a used install has them, which the whole suite in one process had
# from the files before: omaseed/ (the config home's, where UserSkins watches for a skins/
# made after the start: with no omaseed/ it has nothing to watch, so tst_Settings' skins
# never listed) and data/ (the data home, where tst_Settings writes a backup).
#   cmake -DROOT=<folder> -DSOURCE_DIR=<tests/qml> -P QmlEnv.cmake
if(NOT ROOT OR NOT SOURCE_DIR)
    message(FATAL_ERROR "QmlEnv.cmake: ROOT and SOURCE_DIR are required")
endif()
file(REMOVE_RECURSE "${ROOT}")
file(GLOB qml_files "${SOURCE_DIR}/tst_*.qml")
foreach(qml_file IN LISTS qml_files)
    get_filename_component(name "${qml_file}" NAME_WE)
    string(REGEX REPLACE "^tst_" "" name "${name}")
    set(dir "${ROOT}/${name}")
    file(MAKE_DIRECTORY "${dir}/Downloads" "${dir}/omaseed" "${dir}/data")
    file(WRITE "${dir}/user-dirs.dirs" "XDG_DOWNLOAD_DIR=\"${dir}/Downloads\"\n")
endforeach()
