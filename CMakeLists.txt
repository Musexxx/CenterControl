cmake_minimum_required(VERSION 3.16)

project(CenterControl VERSION 0.1 LANGUAGES CXX)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MINGW)
    add_compile_options(
        $<$<CONFIG:Debug>:-g3>
        $<$<CONFIG:Debug>:-O0>
        $<$<CONFIG:RelWithDebInfo>:-g>
        $<$<CONFIG:RelWithDebInfo>:-O2>
    )
    add_link_options(
        $<$<CONFIG:Debug>:-g>
        $<$<CONFIG:RelWithDebInfo>:-g>
    )
endif()

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
find_package(Qt6 COMPONENTS Network REQUIRED)
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets WebSockets)  # 添加WebSockets组件
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets WebSockets)
set(PROJECT_SOURCES
    main.cpp
    mainwindow.cpp
    mainwindow_config.cpp
    mainwindow_ui_table.cpp
    mainwindow_config_ops.cpp
    mainwindow_actions.cpp
    mainwindow_manual_upload.cpp
    mainwindow_websocket.cpp
    mainwindow_upload_state.cpp
    mainwindow_ui_docks.cpp
    mainwindow_sync.cpp
    mainwindow.h
    mainwindow.ui
    workorder.h
    archivepoller.h
    archivepoller.cpp
    workordercoordinator.h
    workordercoordinator.cpp
    autoclosemessagebox.h
    autoclosemessagebox.cpp
    logger.h
    logger.cpp
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(CenterControl
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
        workorderselectiondialog.h
        workorderselectiondialog.cpp
        logdeletiondialog.h
        logdeletiondialog.cpp
        resources.qrc
        websocketserver.h websocketserver.cpp
        autouploadmanager.h
        autouploadmanager.cpp
    )

# Define target properties for Android with Qt 6 as:
#    set_property(TARGET CenterControl APPEND PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR
#                 ${CMAKE_CURRENT_SOURCE_DIR}/android)
# For more information, see https://doc.qt.io/qt-6/qt-add-executable.html#target-creation
else()
    if(ANDROID)
        add_library(CenterControl SHARED
            ${PROJECT_SOURCES}
        )
# Define properties for Android with Qt 5 after find_package() calls as:
#    set(ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android")
    else()
        add_executable(CenterControl
            ${PROJECT_SOURCES}
        )
    endif()
endif()

if(MINGW)
    find_program(CMAKE_OBJCOPY NAMES objcopy x86_64-w64-mingw32-objcopy REQUIRED)
    add_custom_command(TARGET CenterControl POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} --only-keep-debug
                $<TARGET_FILE:CenterControl>
                $<TARGET_FILE_DIR:CenterControl>/CenterControl.debug
        COMMAND ${CMAKE_OBJCOPY} --add-gnu-debuglink=$<TARGET_FILE_DIR:CenterControl>/CenterControl.debug
                $<TARGET_FILE:CenterControl>
        VERBATIM
    )
endif()

target_link_libraries(CenterControl PRIVATE Qt${QT_VERSION_MAJOR}::Widgets)

target_link_libraries(CenterControl PRIVATE Qt6::Widgets Qt6::Network)
target_link_libraries(CenterControl PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::WebSockets  # 新增WebSockets模块链接
)
# Qt for iOS sets MACOSX_BUNDLE_GUI_IDENTIFIER automatically since Qt 6.1.
# If you are developing for iOS or macOS you should consider setting an
# explicit, fixed bundle identifier manually though.
if(${QT_VERSION} VERSION_LESS 6.1.0)
  set(BUNDLE_ID_OPTION MACOSX_BUNDLE_GUI_IDENTIFIER com.example.CenterControl)
endif()
set_target_properties(CenterControl PROPERTIES
    ${BUNDLE_ID_OPTION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

include(GNUInstallDirs)
install(TARGETS CenterControl
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(CenterControl)
endif()
