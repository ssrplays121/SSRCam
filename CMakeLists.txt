cmake_minimum_required(VERSION 3.16)
project(SSRCam VERSION 1.0.0 LANGUAGES C CXX) # x-release-please-version

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SSRCAM_BUILD_APP            "Build the SSRCam GUI application"         ON)
option(SSRCAM_BUILD_TESTS          "Build the SSRCam unit test suite"         ON)
option(SSRCAM_WARNINGS_AS_ERRORS   "Treat compiler warnings as errors"        OFF)
option(SSRCAM_USE_D3D11VA          "Enable D3D11VA hw decode path (Windows)"  ${WIN32})
option(SSRCAM_USE_VAAPI            "Enable VAAPI hw decode path (Linux)"      ${UNIX})
set(SSRCAM_SERVER_JAR "${CMAKE_SOURCE_DIR}/resources/scrcpy-server.jar"
    CACHE FILEPATH "Path to scrcpy-server.jar")

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB   REQUIRED IMPORTED_TARGET libusb-1.0)
pkg_check_modules(AVCODEC  REQUIRED IMPORTED_TARGET libavcodec)
pkg_check_modules(AVUTIL   REQUIRED IMPORTED_TARGET libavutil)
pkg_check_modules(AVFORMAT REQUIRED IMPORTED_TARGET libavformat)
pkg_check_modules(SWSCALE  REQUIRED IMPORTED_TARGET libswscale)
pkg_check_modules(OPUS     REQUIRED IMPORTED_TARGET opus)
find_package(OpenSSL REQUIRED)

# --- Project-scoped compiler warnings (never applied to third_party) --------
add_library(ssrcam_warnings INTERFACE)
if(MSVC)
    target_compile_options(ssrcam_warnings INTERFACE /W4)
    if(SSRCAM_WARNINGS_AS_ERRORS)
        target_compile_options(ssrcam_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(ssrcam_warnings INTERFACE -Wall -Wextra -Wpedantic)
    if(SSRCAM_WARNINGS_AS_ERRORS)
        target_compile_options(ssrcam_warnings INTERFACE -Werror)
    endif()
endif()

# --- Core library (hardware/GUI-independent, shared by app and tests) -------
add_library(ssrcam_core STATIC
    src/adb/adb_crypto.cpp
    src/adb/adb_transport.cpp
    src/stream/device_socket.cpp
    src/video/video_decoder.cpp
    src/audio/audio_decoder.cpp
)
target_include_directories(ssrcam_core PUBLIC src)
target_link_libraries(ssrcam_core
    PUBLIC
        PkgConfig::LIBUSB
        PkgConfig::AVCODEC
        PkgConfig::AVUTIL
        PkgConfig::AVFORMAT
        PkgConfig::SWSCALE
        PkgConfig::OPUS
        OpenSSL::Crypto
    PRIVATE
        ssrcam_warnings
)
target_compile_definitions(ssrcam_core PUBLIC
    $<$<BOOL:${SSRCAM_USE_D3D11VA}>:SSRCAM_USE_D3D11VA>
    $<$<BOOL:${SSRCAM_USE_VAAPI}>:SSRCAM_USE_VAAPI>
)

# --- GUI Application --------------------------------------------------------
if(SSRCAM_BUILD_APP)
    pkg_check_modules(GLFW REQUIRED IMPORTED_TARGET glfw3)
    if(UNIX AND NOT APPLE)
        pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse libpulse-simple)
    endif()

    # Embed scrcpy-server.jar as a byte array header
    if(NOT EXISTS "${SSRCAM_SERVER_JAR}")
        message(FATAL_ERROR
            "Missing ${SSRCAM_SERVER_JAR}. "
            "Place scrcpy-server.jar there or pass -DSSRCAM_SERVER_JAR=<path>.")
    endif()
    set(SERVER_JAR_HEADER ${CMAKE_BINARY_DIR}/generated/embedded_server.h)
    file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/generated)

    add_custom_command(
        OUTPUT ${SERVER_JAR_HEADER}
        COMMAND ${CMAKE_COMMAND}
                -DIN_FILE=${SSRCAM_SERVER_JAR}
                -DOUT_FILE=${SERVER_JAR_HEADER}
                -DSYMBOL=g_scrcpy_server_jar
                -P ${CMAKE_SOURCE_DIR}/cmake/bin2c.cmake
        DEPENDS ${CMAKE_SOURCE_DIR}/cmake/bin2c.cmake ${SSRCAM_SERVER_JAR}
        COMMENT "Embedding scrcpy-server.jar"
        VERBATIM
    )
    add_custom_target(embed_server_jar DEPENDS ${SERVER_JAR_HEADER})

    # Quiet static library for Dear ImGui + GLAD (explicit list excludes imgui_demo.cpp)
    set(IMGUI_SOURCES
        third_party/imgui/imgui.cpp
        third_party/imgui/imgui_draw.cpp
        third_party/imgui/imgui_tables.cpp
        third_party/imgui/imgui_widgets.cpp
        third_party/imgui/backends/imgui_impl_glfw.cpp
        third_party/imgui/backends/imgui_impl_opengl3.cpp
    )
    add_library(imgui_lib STATIC ${IMGUI_SOURCES} third_party/glad/src/glad.c)
    target_include_directories(imgui_lib PUBLIC
        third_party/imgui
        third_party/imgui/backends
        third_party/glad/include
    )
    target_link_libraries(imgui_lib PUBLIC PkgConfig::GLFW)

    if(WIN32)
        add_library(ssrcam_vcam SHARED
            src/vcam/win_dshow/dshow_filter.cpp
            src/vcam/win_dshow/dll_main.cpp
            src/vcam/win_dshow/ssrcam_vcam.def
        )
        target_include_directories(ssrcam_vcam PRIVATE src)
        target_link_libraries(ssrcam_vcam PRIVATE ssrcam_warnings strmiids ole32 oleaut32 uuid)
        if(MINGW)
            target_link_options(ssrcam_vcam PRIVATE -Wl,--kill-at)
        endif()
        set_target_properties(ssrcam_vcam PROPERTIES PREFIX "" OUTPUT_NAME "ssrcam_vcam")
    endif()

    set(APP_SOURCES
        src/main.cpp
        src/app/app_controller.cpp
        src/ui/ui.cpp
    )
    if(WIN32)
        list(APPEND APP_SOURCES src/vcam/vcam_sink_win.cpp src/audio/audio_sink_win.cpp)
    else()
        list(APPEND APP_SOURCES src/vcam/vcam_sink_linux.cpp src/audio/audio_sink_linux.cpp)
    endif()

    add_executable(ssrcam ${APP_SOURCES} ${SERVER_JAR_HEADER})
    add_dependencies(ssrcam embed_server_jar)
    if(WIN32)
        set_target_properties(ssrcam PROPERTIES OUTPUT_NAME "SSRCam")
    else()
        set_target_properties(ssrcam PROPERTIES OUTPUT_NAME "ssrcam")
    endif()

    target_include_directories(ssrcam PRIVATE src ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(ssrcam PRIVATE ssrcam_core ssrcam_warnings imgui_lib)

    if(WIN32)
        target_link_libraries(ssrcam PRIVATE opengl32 ole32 mmdevapi avrt)
    elseif(UNIX)
        target_link_libraries(ssrcam PRIVATE GL dl pthread PkgConfig::PULSE)
    endif()

    target_compile_definitions(ssrcam PRIVATE SSRCAM_VERSION="${PROJECT_VERSION}")
endif()

# --- Unit Tests -------------------------------------------------------------
if(SSRCAM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
