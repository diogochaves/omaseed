# omaseed-app: the composition root. Pure C++ (no QML), so the executable and the tests can
# both build the whole app object graph and drive it.
qt_add_library(omaseed-app ${OMASEED_LIBRARY_TYPE}
    AddLookups.cpp
    AddLookups.hpp
    AddRoute.cpp
    AddRoute.hpp
    App.cpp
    App.hpp
    AppAgents.cpp
    AppBarMenu.cpp
    AppLayout.cpp
    AppLibrary.cpp
    AppCreate.cpp
    AppMove.cpp
    AppOmarchyMenu.cpp
    AppOtherServers.cpp
    AppRoom.cpp
    AppScope.cpp
    AppSearch.cpp
    AppServers.cpp
    AppSharedData.cpp
    AppChecked.cpp
    AppSkipped.cpp
    AppStory.cpp
    AppTorrentsBackup.cpp
    DemoData.cpp
    DemoData.hpp
    LayoutInForce.cpp
    LayoutInForce.hpp
    MoveController.cpp
    MoveControllerSheet.cpp
    MoveWords.hpp
    MoveController.hpp
    StatusService.cpp
    StatusService.hpp
    AgentAsk.cpp
    AgentAsk.hpp
    AgentDo.cpp
    AgentDoPlan.cpp
    AgentFiles.cpp
    AppAdd.cpp
    AppHelpers.hpp
    AppDelete.cpp
    AppDrives.cpp
    DriveRead.cpp
    DriveRead.hpp
    SpaceDrives.cpp
    SpaceDrives.hpp
    OwnershipRead.cpp
    OwnershipRead.hpp
    AgentDo.hpp
    AgentService.cpp
    AgentService.hpp
)
add_library(omaseed::app ALIAS omaseed-app)

target_include_directories(omaseed-app PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")

target_link_libraries(omaseed-app
    PUBLIC omaseed::core omaseed::integration Qt6::Core Qt6::Qml
    # T4.3: App::copyToClipboard (QClipboard) and App::pickDirectory (QFileDialog).
    PRIVATE omaseed::warnings Qt6::Gui Qt6::Widgets
)
