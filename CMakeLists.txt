cmake_minimum_required(VERSION 3.16)

project(player VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
list(PREPEND CMAKE_PREFIX_PATH "D:\\QtFluentWidgets\\install")
if(NOT Qt6_DIR)
    list(PREPEND CMAKE_PREFIX_PATH "D:/QT/6.5.3/msvc2019_64")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(QtFluentWidgets CONFIG REQUIRED)
# D:\QtFluentWidgets\install 中的预编译库只提供 MSVC x64 版本，
# 编译器与 Qt 必须同为 MSVC，否则会在链接阶段报 ABI 不匹配。
if(NOT MSVC)
    message(FATAL_ERROR "QtFluentWidgets 预编译包为 MSVC 版本，请使用 MSVC 编译器并搭配 msvc2019_64 的 Qt。")
endif()
if(Qt6_DIR MATCHES "mingw")
    message(FATAL_ERROR "当前 Qt 为 MinGW 版本：${Qt6_DIR}，与 MSVC 编译器 ABI 不兼容。请将 CMAKE_PREFIX_PATH 指向 D:/QT/6.5.3/msvc2019_64 后重新配置（建议删除 build 目录重建缓存）。")
endif()

qt_standard_project_setup()

qt_add_executable(${PROJECT_NAME}
    main.cpp
    mainwindow.cpp
    mainwindow.h
    control.h
    control.cpp
    volumedialog.h
    volumedialog.cpp

    mainwindow.ui
)

option(TEST_CONSOLE_SUBSYSTEM "以控制台子系统构建，便于 PowerShell 同步等待并查看日志" ON)

set_target_properties(${PROJECT_NAME} PROPERTIES
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE FALSE
)

target_link_libraries(${PROJECT_NAME} PRIVATE 
    Qt${QT_VERSION_MAJOR}::Widgets 
    QtFluentWidgets::QtFluentWidgets
)

# 把运行期依赖的 DLL 复制到可执行文件旁边，避免启动时报找不到 QtFluentWidgets.dll / rlottie.dll
if(WIN32)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:QtFluentWidgets::QtFluentWidgets>"
            "$<TARGET_FILE:rlottie::rlottie>"
            "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
        COMMENT "复制 QtFluentWidgets / rlottie 运行时 DLL"
    )
endif()

include(GNUInstallDirs)
install(TARGETS ${PROJECT_NAME}
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
