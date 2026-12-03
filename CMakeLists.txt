cmake_minimum_required(VERSION 3.16)
project(SSRCam VERSION 0.1.0 LANGUAGES C CXX) # x-release-please-version

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SSRCAM_USE_D3D11VA "Enable D3D11VA hw decode path (Windows)" ${WIN32})
option(SSRCAM_USE_VAAPI  "Enable VAAPI hw decode path (Linux)"      ${UNIX})

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)
pkg_check_modules(AVCODEC  REQUIRED IMPORTED_TARGET libavcodec)
pkg_check_modules(AVUTIL   REQUIRED IMPORTED_TARGET libavutil)
pkg_check_modules(AVFORMAT REQUIRED IMPORTED_TARGET libavformat)
pkg_check_modules(SWSCALE  REQUIRED IMPORTED_TARGET libswscale)
pkg_check_modules(OPUS     REQUIRED IMPORTED_TARGET opus)
pkg_check_modules(GLFW     REQUIRED IMPORTED_TARGET glfw3)

find_package(OpenSSL REQUIRED)

if(UNIX AND NOT APPLE)
    pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse libpulse-simple)
endif()

# --- Embed scrcpy-server.jar as a byte array header -------------------------
# NOTE: this repo does not ship scrcpy-server.jar (separate Apache-2.0
# licensed binary from the Genymobile/scrcpy project). Drop a copy at
# resources/scrcpy-server.jar before configuring. See README.md.
set(SERVER_JAR ${CMAKE_SOURCE_DIR}/resources/scrcpy-server.jar)
set(SERVER_JAR_HEADER ${CMAKE_BINARY_DIR}/generated/embedded_server.h)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/generated)

add_custom_command(
    OUTPUT ${SERVER_JAR_HEADER}
    COMMAND ${CMAKE_COMMAND}
            -DIN_FILE=${SERVER_JAR}
            -DOUT_FILE=${SERVER_JAR_HEADER}
            -DSYMBOL=g_scrcpy_server_jar
            -P ${CMAKE_SOURCE_DIR}/cmake/bin2c.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/cmake/bin2c.cmake ${SERVER_JAR}
    COMMENT "Embedding scrcpy-server.jar"
    VERBATIM
)
add_custom_target(embed_server_jar DEPENDS ${SERVER_JAR_HEADER})

# --- Sources ------------------------------------------------------------
set(SOURCES
    src/main.cpp
    src/adb/adb_crypto.cpp
    src/adb/adb_transport.cpp
    src/stream/device_socket.cpp
    src/video/video_decoder.cpp
    src/audio/audio_decoder.cpp
    src/app/app_controller.cpp
    src/ui/ui.cpp
)

if(WIN32)
    list(APPEND SOURCES src/vcam/vcam_sink_win.cpp src/audio/audio_sink_win.cpp)
else()
    list(APPEND SOURCES src/vcam/vcam_sink_linux.cpp src/audio/audio_sink_linux.cpp)
endif()

if(WIN32)
    add_library(ssrcam_vcam SHARED
        src/vcam/win_dshow/dshow_filter.cpp
        src/vcam/win_dshow/dll_main.cpp
        src/vcam/win_dshow/ssrcam_vcam.def
    )
    target_include_directories(ssrcam_vcam PRIVATE src)
    target_link_libraries(ssrcam_vcam PRIVATE strmiids ole32 oleaut32 uuid)
    if(MINGW)
        target_link_options(ssrcam_vcam PRIVATE -Wl,--kill-at)
    endif()
    set_target_properties(ssrcam_vcam PROPERTIES PREFIX "" OUTPUT_NAME "ssrcam_vcam")
endif()

add_executable(ssrcam ${SOURCES} ${SERVER_JAR_HEADER})
add_dependencies(ssrcam embed_server_jar)
if(WIN32)
    set_target_properties(ssrcam PROPERTIES OUTPUT_NAME "SSRCam")
else()
    set_target_properties(ssrcam PROPERTIES OUTPUT_NAME "ssrcam")
endif()

target_include_directories(ssrcam PRIVATE
    src
    ${CMAKE_BINARY_DIR}/generated
    third_party/imgui
    third_party/imgui/backends
    third_party/glad/include
)

# ImGui + glad are vendored, not fetched
file(GLOB IMGUI_SOURCES
    third_party/imgui/*.cpp
    third_party/imgui/backends/imgui_impl_glfw.cpp
    third_party/imgui/backends/imgui_impl_opengl3.cpp
)
target_sources(ssrcam PRIVATE ${IMGUI_SOURCES} third_party/glad/src/glad.c)

target_link_libraries(ssrcam PRIVATE
    PkgConfig::LIBUSB
    PkgConfig::AVCODEC
    PkgConfig::AVUTIL
    PkgConfig::AVFORMAT
    PkgConfig::SWSCALE
    PkgConfig::OPUS
    PkgConfig::GLFW
    OpenSSL::Crypto
)

if(WIN32)
    target_link_libraries(ssrcam PRIVATE opengl32 ole32 mmdevapi avrt)
elseif(UNIX)
    target_link_libraries(ssrcam PRIVATE GL dl pthread PkgConfig::PULSE)
endif()

target_compile_definitions(ssrcam PRIVATE
    SSRCAM_VERSION="${PROJECT_VERSION}"
    $<$<BOOL:${SSRCAM_USE_D3D11VA}>:SSRCAM_USE_D3D11VA>
    $<$<BOOL:${SSRCAM_USE_VAAPI}>:SSRCAM_USE_VAAPI>
)
