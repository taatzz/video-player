cmake_minimum_required(VERSION 3.16)

project(player VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---- 第三方依赖路径 ----
set(FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/ffmpeg")
set(SDL2_ROOT   "${CMAKE_CURRENT_SOURCE_DIR}/SDL2")

# D:\QtFluentWidgets\install 中的预编译库只提供 MSVC x64 版本，
# 编译器与 Qt 必须同为 MSVC，否则会在链接阶段报 ABI 不匹配。
if(NOT MSVC)
    message(FATAL_ERROR "QtFluentWidgets 预编译包为 MSVC 版本，请使用 MSVC 编译器并搭配 msvc2019_64 的 Qt。")
endif()

list(PREPEND CMAKE_PREFIX_PATH "D:/QtFluentWidgets/install")
if(NOT Qt6_DIR)
    list(PREPEND CMAKE_PREFIX_PATH "D:/QT/6.5.3/msvc2019_64")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(QtFluentWidgets CONFIG REQUIRED)

if(Qt6_DIR MATCHES "mingw")
    message(FATAL_ERROR "当前 Qt 为 MinGW 版本：${Qt6_DIR}，与 MSVC 编译器 ABI 不兼容。请将 CMAKE_PREFIX_PATH 指向 D:/QT/6.5.3/msvc2019_64 后重新配置（建议删除 build 目录重建缓存）。")
endif()

# qt_standard_project_setup() 只会开启 AUTOMOC / AUTOUIC，不会开启 AUTORCC，
# 必须显式打开，否则 resources.qrc 不参与编译，运行时图标全部找不到。
set(CMAKE_AUTORCC ON)
qt_standard_project_setup()

qt_add_executable(${PROJECT_NAME}
    main.cpp
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui
    control.cpp
    control.h
    video_widget.cpp
    video_widget.h
    volumedialog.cpp
    volumedialog.h
    filesdialog.cpp
    filesdialog.h
    qssmanager.cpp
    qssmanager.h
    resources.qrc

    core/common.hpp
    core/IAudioOutput.h
    core/IVideoRenderer.h
    core/player.cpp
    core/player.h
    core/SDLaudio.cpp
    core/SDLaudio.h
    core/SDLRenderer.cpp
    core/SDLRenderer.h
)

set_target_properties(${PROJECT_NAME} PROPERTIES
    MACOSX_BUNDLE FALSE
)

target_include_directories(${PROJECT_NAME} PRIVATE
    "${FFMPEG_ROOT}/include"
    "${SDL2_ROOT}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/core"
)

# 程序的 main 由 Qt 提供，禁止 SDL.h 把 main 重定义成 SDL_main；
# PLAYER_SOURCE_DIR 用于运行期定位源码目录里的 QSS 文件，方便编辑保存后热更新
target_compile_definitions(${PROJECT_NAME} PRIVATE
    SDL_MAIN_HANDLED
    PLAYER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_directories(${PROJECT_NAME} PRIVATE
    "${FFMPEG_ROOT}/lib"
    "${SDL2_ROOT}/lib"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    QtFluentWidgets::QtFluentWidgets

    avcodec
    avfilter
    avformat
    avutil
    swresample
    swscale

    SDL2
)

# 把运行期依赖的 DLL 复制到可执行文件旁边，
# 避免启动时报找不到 QtFluentWidgets / rlottie / FFmpeg / SDL2 的 DLL。
if(WIN32)
    file(GLOB FFMPEG_DLLS CONFIGURE_DEPENDS "${FFMPEG_ROOT}/bin/*.dll")
    # avdevice 没有参与链接，不需要拷贝
    list(FILTER FFMPEG_DLLS EXCLUDE REGEX "avdevice-.*\\.dll$")

    set(SDL2_DLL "${SDL2_ROOT}/bin/SDL2.dll")
    if(NOT EXISTS "${SDL2_DLL}")
        message(FATAL_ERROR "缺少 SDL2 运行时库：${SDL2_DLL}")
    endif()

    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:QtFluentWidgets::QtFluentWidgets>"
            "$<TARGET_FILE:rlottie::rlottie>"
            ${FFMPEG_DLLS}
            "${SDL2_DLL}"
            "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
        COMMENT "复制运行时依赖 DLL（QtFluentWidgets / rlottie / FFmpeg / SDL2）"
        VERBATIM
    )
endif()

# 把 QSS 样式目录复制到运行目录，保证程序脱离源码目录也能加载样式
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/styles"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/styles"
    COMMENT "复制 QSS 样式文件到运行目录"
    VERBATIM
)

include(GNUInstallDirs)
install(TARGETS ${PROJECT_NAME}
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
