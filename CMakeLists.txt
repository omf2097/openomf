cmake_minimum_required(VERSION 3.16)

# Options
OPTION(USE_TESTS "Build unittests" OFF)
OPTION(USE_TOOLS "Build tools" OFF)
OPTION(USE_LIBPNG "Build with libpng support" ON)
OPTION(USE_SANITIZERS "Enable Asan and Ubsan" OFF)
OPTION(USE_FATAL_SANITIZERS "Make Asan and Ubsan errors fatal" OFF)
OPTION(USE_TIDY "Use clang-tidy for checks" OFF)
OPTION(USE_FORMAT "Use clang-format for checks" OFF)
OPTION(BUILD_LANGUAGES "Build Language Files" ON)
OPTION(USE_COLORS "Use colors in log output" ON)
OPTION(USE_OPUSFILE "Support ogg/opus music files" ON)
option(USE_XMP "Enable XMP module playback" ON)
OPTION(USE_EXTENDED_PALETTE "Use 1024-color extended palette instead of 256" ON)
OPTION(ENABLE_MODMANAGER "Enable modmanager" ON)

OPTION(USE_MINIUPNPC "Use miniupnpc for port forwarding" ON)
OPTION(USE_NATPMP "Use natpmp for port forwarding" ON)
OPTION(USE_ARGTABLE "Use argtable for parsing commandline arguments" ON)
OPTION(USE_CONFUSE "Use confuse for config file persistence" ON)
OPTION(USE_ZIP "Use zip (required for mods)" ON)
OPTION(ENABLE_NETPLAY "Enable network play" ON)
OPTION(ENABLE_CONSOLE "Enable debug console" ON)

if(MIN_LIB_BUILD)
    message(STATUS "Building with minimal deps (for CI check)")
    set(USE_MINIUPNPC OFF)
    set(USE_NATPMP OFF)
    set(USE_ARGTABLE OFF)
    set(USE_CONFUSE OFF)
    set(USE_ZIP OFF)
    set(USE_LIBPNG OFF)
    set(ENABLE_NETPLAY OFF)
    set(ENABLE_CONSOLE OFF)
    # turn off features that rely on these 3rd party deps
    set(USE_TOOLS OFF)
    set(BUILD_LANGUAGES OFF)
    set(ENABLE_MODMANAGER OFF)
endif()

if(NOT ENABLE_NETPLAY)
    set(USE_MINIUPNPC OFF)
    set(USE_NATPMP OFF)
endif()

# vcpkg features must be set before project()
if(USE_TESTS)
    list(APPEND VCPKG_MANIFEST_FEATURES use-tests)
endif()
if(USE_MINIUPNPC)
    list(APPEND VCPKG_MANIFEST_FEATURES miniupnpc)
endif()
if(USE_NATPMP)
    list(APPEND VCPKG_MANIFEST_FEATURES natpmp)
endif()
if(USE_CONFUSE)
    list(APPEND VCPKG_MANIFEST_FEATURES confuse)
endif()
if(USE_LIBPNG)
    list(APPEND VCPKG_MANIFEST_FEATURES libpng)
endif()
if(ENABLE_NETPLAY)
    list(APPEND VCPKG_MANIFEST_FEATURES enet)
endif()

if(USE_TOOLS AND NOT USE_ARGTABLE)
    message(FATAL_ERROR "Cannot USE_TOOLS without USE_ARGTABLE.\n Please either turn tools off by setting USE_TOOLS=OFF or enable the argtable dependency with USE_ARGTABLE=ON")
endif()
if(BUILD_LANGUAGES AND NOT USE_ARGTABLE)
    message(FATAL_ERROR "Cannot BUILD_LANGUAGES without USE_ARGTABLE.\n Please either turn language-building off by setting BUILD_LANGUAGES=OFF or enable the argtable dependency with USE_ARGTABLE=ON")
endif()
if(ENABLE_MODMANAGER AND NOT USE_CONFUSE)
    # FIXME: modmanager should use config.h instead of directly depending on libconfuse. yes, config.h would need to be taught new tricks.
    message(FATAL_ERROR "Cannot currently ENABLE_MODMANAGER without USE_CONFUSE.\n Please either turn the modmanager off by setting ENABLE_MODMANAGER=OFF or enable the confuse dependency with USE_CONFUSE=ON")
endif()
if(ENABLE_MODMANAGER AND NOT USE_ZIP)
    message(FATAL_ERROR "Cannot ENABLE_MODMANAGER without USE_ZIP.\n Please either turn the modmanager off by setting ENABLE_MODMANAGER=OFF or enable the confuse dependency with USE_ZIP=ON")
endif()

project(OpenOMF C)

if(CMAKE_TOOLCHAIN_FILE MATCHES "psn00b" OR CMAKE_C_COMPILER MATCHES "mipsel-none-elf")
    set(PSX ON)
endif()

# Build capabilities are configured by the caller (e.g. a CI toolchain job).
# Defaults preserve the existing desktop configuration.
set(OMF_AUDIO_BACKENDS "sdl" CACHE STRING "Semicolon-separated audio backend plugins")
set(OMF_VIDEO_RENDERERS "opengl3" CACHE STRING "Semicolon-separated renderer plugins")
#set(OMF_INPUT_BACKENDS "null" CACHE STRING "Semicolon-separated input backend plugins")
set(OMF_INPUT_BACKENDS "sdl;null" CACHE STRING "Semicolon-separated input backend plugins")
option(OMF_STRIP_GNU_BINARIES "Strip GNU Release binaries at link time" ON)

set(OMF_USE_SDL_AUDIO_DRIVER OFF)
if("sdl" IN_LIST OMF_AUDIO_BACKENDS)
    set(OMF_USE_SDL_AUDIO_DRIVER ON)
endif()
set(OMF_USE_OPENGL_RENDERER OFF)
if("opengl3" IN_LIST OMF_VIDEO_RENDERERS)
    set(OMF_USE_OPENGL_RENDERER ON)
endif()
set(OMF_USE_SDL_INPUT_BACKEND OFF)
if("sdl" IN_LIST OMF_INPUT_BACKENDS)
    set(OMF_USE_SDL_INPUT_BACKEND ON)
endif()
set(OMF_USE_SDL2 OFF)
if(OMF_USE_SDL_AUDIO_DRIVER OR OMF_USE_OPENGL_RENDERER OR OMF_USE_SDL_INPUT_BACKEND)
    set(OMF_USE_SDL2 ON)
endif()

# Generate compile_commands.json so editors can find the correct headers.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(USE_PCH ON)
if(USE_PCH AND USE_TIDY)
    message(WARNING "clang-tidy is broken with PCH. Disabling PCH.")
    set(USE_PCH OFF)
endif()

function(omf_target_precompile_headers)
    if(NOT USE_PCH)
        return()
    endif()
    target_precompile_headers(${ARGN})
endfunction()

# These flags are used for all builds
set(CMAKE_C_STANDARD 11)
if(MSVC)
    # remove cmake's default /W3 to avoid warning D9025
    string(REGEX REPLACE "/W3" "" CMAKE_C_FLAGS "${CMAKE_C_FLAGS}")
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /permissive- /W4 /WX")
    # Disable select warnings:
    # C4100: unreferenced formal parameter
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /wd4100")
    # C4244: implicit conversion, possible loss of data
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /wd4244")
    # C4267: implicit conversion from size_t, possible loss of data
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /wd4267")
    # _CRT_SECURE_NO_WARNINGS: disable warnings when calling functions like strncpy or sscanf
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /D_CRT_SECURE_NO_WARNINGS")

    # Error on certain warnings:
    # C4013: call to undefined function
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4013")
    # C4146: unary minus operator applied to unsigned type, result still unsigned
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4146")
    # C4245: signed const to unsigned
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4245")
    # C4255: function declaration missing arguments
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4255")
    # C4305: truncation from double to float
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4305")
    # C4701: potentially uninitialized local variable used
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4701")
    # C4668: undefined symbol used as compiler directive (will evaluate to 0).
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4668")
    # C4702: unreachable code
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /we4702")
else()
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra -Wno-unused-parameter -Wformat=2 -pedantic -Wvla")
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wformat-signedness")
    endif()
    set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} -ggdb -Werror -fno-omit-frame-pointer")
    set(CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO} -g -O2 -fno-omit-frame-pointer -DNDEBUG")
    set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE} -O2 -DNDEBUG")
    set(CMAKE_C_FLAGS_MINSIZEREL "${CMAKE_C_FLAGS_MINSIZEREL} -Os -DNDEBUG")
endif()

# Detect C11 uchar.h instead of assuming its availability from the OS.
# All targets, including tools and tests, share this compatibility setting.
include("cmake-scripts/DetectUchar.cmake")

# Enable AddressSanitizer if requested
if(USE_SANITIZERS)
    if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
        add_compile_options("/fsanitize=address")
        message(STATUS "Development: Asan enabled. Ubsan is unsupported by MSVC.")
    else()
        add_compile_options("-fsanitize=address,undefined")
        add_link_options("-fsanitize=address,undefined")
        if(USE_FATAL_SANITIZERS)
            add_compile_options("-fno-sanitize-recover=all")
            add_link_options("-fno-sanitize-recover=all")
            message(STATUS "Development: Asan and Ubsan errors will be fatal")
        endif()
        message(STATUS "Development: Asan and Ubsan enabled")
    endif()
else()
    message(STATUS "Development: Asan and Ubsan disabled")
endif()

# match vcpkg crt linkage
if(MSVC AND VCPKG_TARGET_TRIPLET MATCHES "-windows-static$")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
elseif(MSVC AND VCPKG_TARGET_TRIPLET MATCHES "-windows-static-md$")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

#configure version
include("cmake-scripts/version.cmake")
set_source_files_properties("src/main.c" PROPERTIES COMPILE_DEFINITIONS SHA1_HASH="${SHA1_HASH}")
set(VERSION_DEFINITIONS V_MAJOR=${VERSION_MAJOR} V_MINOR=${VERSION_MINOR} V_PATCH=${VERSION_PATCH} V_LABEL="${VERSION_LABEL}")
set_source_files_properties("src/game/utils/version.c" PROPERTIES COMPILE_DEFINITIONS "${VERSION_DEFINITIONS}")

if(WIN32)
    # prevent Windows.h from automatically defining as many macros
    add_definitions(-DWIN32_LEAN_AND_MEAN)

    if(NOT MINGW)
        # set source charset & runtime charset to utf-8
        add_compile_options("/utf-8")
    endif()
endif()

# openomf core dependencies
include("cmake-scripts/Dependencies.cmake")

# Find OpenOMF core sources
file(GLOB_RECURSE OPENOMF_SRC
    LIST_DIRECTORIES OFF
    CONFIGURE_DEPENDS
    RELATIVE ${CMAKE_SOURCE_DIR}
    "src/*/*.c" "src/*/*.h"
)

# Build vendored dependencies only when the feature needs their sources.
if(NOT USE_ARGTABLE)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/vendored/argtable/")
endif()
if(NOT USE_ZIP)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/vendored/zip/")
endif()
if(NOT USE_XMP)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/audio/music_sources/psm_source\\.[ch]$")
endif()
if(NOT USE_OPUSFILE)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/audio/music_sources/opus_source\\.[ch]$")
endif()
if(NOT ENABLE_NETPLAY)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/controller/net_controller\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/controller/spec_controller\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/game/scenes/lobby\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/game/scenes/mainmenu/menu_listen\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/game/scenes/mainmenu/menu_connect\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/game/netplay\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/game/utils/nat\\.c$")
else()
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/game/netplay_stub\\.c$")
endif()

if(NOT ENABLE_CONSOLE)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/console/console_cmd\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/console/console\\.c$")
else()
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/console/console_stub\\.c$")
endif()

if(NOT PSX)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/errno_ps1\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/file_ps1\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/time_ps1\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/mutex_null\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/msgbox_null\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/path_ps1\\.c$")
else()
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/time_sdl\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/mutex_sdl\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/msgbox_sdl\\.c$")
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/platform/path_sdl\\.c$")
endif()

if(NOT OMF_USE_SDL_INPUT_BACKEND)
    list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/controller/game_controller_db\\.c$")
endif()

# Remove all player plugin source code from OPENOMF_SRC
list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/audio/backends/.*/")
# Keep the NULL test backend in Debug unless already selected explicitly.
if(NOT "null" IN_LIST OMF_AUDIO_BACKENDS)
    list(APPEND OPENOMF_SRC
        "$<$<CONFIG:Debug>:src/audio/backends/null/null_audio_backend.c>"
        "$<$<CONFIG:Debug>:src/audio/backends/null/null_audio_backend.h>"
    )
    list(APPEND AUDIO_C_DEFINES "$<$<CONFIG:Debug>:ENABLE_NULL_AUDIO_BACKEND>")
endif()
foreach(PLUGIN ${OMF_AUDIO_BACKENDS})
    # add render plugin sources
    file(GLOB_RECURSE PLUGIN_SRC
        LIST_DIRECTORIES OFF
        CONFIGURE_DEPENDS
        RELATIVE ${CMAKE_SOURCE_DIR}
        "src/audio/backends/${PLUGIN}/*.c"
        "src/audio/backends/${PLUGIN}/*.h"
    )
    list(APPEND OPENOMF_SRC ${PLUGIN_SRC})
    # hook render plugin into video.c
    string(TOUPPER "${PLUGIN}" PLUGIN_UPPER)
    list(APPEND AUDIO_C_DEFINES "ENABLE_${PLUGIN_UPPER}_AUDIO_BACKEND")
    message(STATUS "Enabled audio backend plugin '${PLUGIN}'")
endforeach ()
set_source_files_properties("src/audio/audio.c" PROPERTIES COMPILE_DEFINITIONS "${AUDIO_C_DEFINES}")

# Remove all null-source code from OPENOMF_SRC
list(FILTER OPENOMF_SRC EXCLUDE REGEX "(sound|music)_sources/null_")
# Enable null sources in debug builds, for automated testing
list(APPEND OPENOMF_SRC
    "$<$<CONFIG:Debug>:src/audio/sound_sources/null_sound_source.c>"
    "$<$<CONFIG:Debug>:src/audio/sound_sources/null_sound_source.h>"
    "$<$<CONFIG:Debug>:src/audio/music_sources/null_music_source.c>"
    "$<$<CONFIG:Debug>:src/audio/music_sources/null_music_source.h>"
)
set_source_files_properties("src/game/audio/audio_sources.c"
    PROPERTIES COMPILE_DEFINITIONS "$<$<CONFIG:Debug>:ENABLE_NULL_AUDIO_SOURCES>")

# Remove all render plugin source code from OPENOMF_SRC
list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/video/renderers/.*/")
# Keep the NULL test renderer in Debug unless already selected explicitly.
if(NOT "null" IN_LIST OMF_VIDEO_RENDERERS)
    list(APPEND OPENOMF_SRC
      "$<$<CONFIG:Debug>:src/video/renderers/null/null_renderer.c>"
      "$<$<CONFIG:Debug>:src/video/renderers/null/null_renderer.h>"
    )
    list(APPEND VIDEO_C_DEFINES "$<$<CONFIG:Debug>:ENABLE_NULL_RENDERER>")
endif()
foreach(PLUGIN ${OMF_VIDEO_RENDERERS})
    # add render plugin sources
    file(GLOB_RECURSE PLUGIN_SRC
        LIST_DIRECTORIES OFF
        CONFIGURE_DEPENDS
        RELATIVE ${CMAKE_SOURCE_DIR}
        "src/video/renderers/${PLUGIN}/*.c"
        "src/video/renderers/${PLUGIN}/*.h"
    )
    list(APPEND OPENOMF_SRC ${PLUGIN_SRC})
    # hook render plugin into video.c
    string(TOUPPER "${PLUGIN}" PLUGIN_UPPER)
    list(APPEND VIDEO_C_DEFINES "ENABLE_${PLUGIN_UPPER}_RENDERER")
    message(STATUS "Enabled video backend plugin '${PLUGIN}'")
endforeach()
set_source_files_properties("src/video/video.c" PROPERTIES COMPILE_DEFINITIONS "${VIDEO_C_DEFINES}")

# Remove all input backend plugin source code from OPENOMF_SRC
list(FILTER OPENOMF_SRC EXCLUDE REGEX "^src/input/backends/.*/")
# Keep the NULL test backend in Debug unless already selected explicitly.
if(NOT "null" IN_LIST OMF_INPUT_BACKENDS)
    list(APPEND OPENOMF_SRC
        "$<$<CONFIG:Debug>:src/input/backends/null/null_input_backend.c>"
        "$<$<CONFIG:Debug>:src/input/backends/null/null_input_backend.h>"
    )
    list(APPEND INPUT_C_DEFINES "$<$<CONFIG:Debug>:ENABLE_NULL_INPUT_BACKEND>")
endif()
foreach(PLUGIN ${OMF_INPUT_BACKENDS})
    # add input plugin sources
    file(GLOB_RECURSE PLUGIN_SRC
        LIST_DIRECTORIES OFF
        CONFIGURE_DEPENDS
        RELATIVE ${CMAKE_SOURCE_DIR}
        "src/input/backends/${PLUGIN}/*.c"
        "src/input/backends/${PLUGIN}/*.h"
    )
    list(APPEND OPENOMF_SRC ${PLUGIN_SRC})
    # hook input plugin into input.c
    string(TOUPPER "${PLUGIN}" PLUGIN_UPPER)
    list(APPEND INPUT_C_DEFINES "ENABLE_${PLUGIN_UPPER}_INPUT_BACKEND")
    message(STATUS "Enabled input backend plugin '${PLUGIN}'")
endforeach()
set_source_files_properties("src/input/input.c" PROPERTIES COMPILE_DEFINITIONS "${INPUT_C_DEFINES}")

# Build core sources first as an object library
# this can then be reused in tests and main executable to speed things up
add_library(openomf_core OBJECT ${OPENOMF_SRC})
target_compile_definitions(openomf_core PUBLIC
    "$<$<CONFIG:Debug>:DEBUGMODE>"
    "$<$<BOOL:${USE_EXTENDED_PALETTE}>:USE_EXTENDED_PALETTE>"
    "$<$<BOOL:${ENABLE_MODMANAGER}>:ENABLE_MODMANAGER>"
    "$<$<BOOL:${ENABLE_NETPLAY}>:ENABLE_NETPLAY>"
    "$<$<BOOL:${ENABLE_CONSOLE}>:ENABLE_CONSOLE>"
    "$<$<BOOL:${OMF_USE_SDL2}>:OMF_USE_SDL2>"
    "$<$<BOOL:${PSX}>:PSX>"
)
if(OMF_USE_SDL2)
    omf_target_precompile_headers(openomf_core PUBLIC "<SDL.h>")
endif()
if(ENABLE_NETPLAY)
    omf_target_precompile_headers(openomf_core PUBLIC "<enet/enet.h>")
endif()
if(OMF_USE_OPENGL_RENDERER)
    omf_target_precompile_headers(openomf_core PUBLIC "<epoxy/gl.h>")
endif()

# Match all variants of GCC and Clang.
if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    set_source_files_properties("${CMAKE_SOURCE_DIR}/src/vendored/argtable/argtable3.c"
        PROPERTIES COMPILE_OPTIONS "-Wno-format-nonliteral"
    )
endif()
if(OMF_USE_SDL2)
    target_link_libraries(openomf_core PUBLIC openomf::SDL2)
endif()
if(USE_XMP)
    target_link_libraries(openomf_core PRIVATE openomf::xmp)
endif()

if(OMF_USE_OPENGL_RENDERER)
    target_link_libraries(openomf_core PRIVATE openomf::epoxy)
endif()
if(OMF_USE_SDL_AUDIO_DRIVER)
    target_link_libraries(openomf_core PRIVATE openomf::SDL2_mixer)
endif()

if(ENABLE_NETPLAY)
    message(STATUS "Network play is enabled.")
    target_link_libraries(openomf_core PRIVATE openomf::enet)
else()
    message(STATUS "Network play is disabled.")
endif()

if(ENABLE_CONSOLE)
    message(STATUS "Debug console is enabled.")
else()
    message(STATUS "Debug console is disabled.")
endif()

if(USE_LIBPNG)
    message(STATUS "libpng support is enabled.")
    target_link_libraries(openomf_core PRIVATE openomf::png)
else()
    message(STATUS "libpng support is disabled -- screenshots not available!")
endif()

if(USE_ZIP)
    target_link_libraries(openomf_core PRIVATE
        openomf::zip
    )
endif()

if(USE_OPUSFILE)
    message(STATUS "libopusfile support is enabled.")
    target_link_libraries(openomf_core PRIVATE openomf::opusfile)
else()
    message(STATUS "libopusfile support is disabled -- ogg/opus music not available!")
endif()

if(USE_MINIUPNPC)
    target_link_libraries(openomf_core PUBLIC openomf::miniupnpc)
endif()

if(USE_NATPMP)
    target_link_libraries(openomf_core PUBLIC openomf::natpmp)
endif()

if(USE_ARGTABLE)
    target_link_libraries(openomf_core PUBLIC openomf::argtable)
endif()

if(USE_CONFUSE)
    target_link_libraries(openomf_core PUBLIC openomf::confuse)
endif()

list(APPEND CORELIBS openomf_core)

if(WIN32 AND NOT MINGW)
    omf_target_precompile_headers(openomf_core PUBLIC
        "<windows.h>"
    )
endif()

if(USE_COLORS)
    # If user wants terminal colors. This is mainly for log, but can be used elsewhere too.
    add_definitions(-DUSE_COLORS)
    message(STATUS "Enabled terminal colors")
endif()

# Set icon for windows executable
if(WIN32)
    SET(ICON_RESOURCE "resources/icons/openomf.rc")
endif()

# Only strip on GCC (clang does not appreciate)
if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND OMF_STRIP_GNU_BINARIES)
    set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE} -Wl,-s")
    set(CMAKE_C_FLAGS_MINSIZEREL "${CMAKE_C_FLAGS_MINSIZEREL} -Wl,-s")
endif()

set(COREINCS
    src
    ${CMAKE_CURRENT_BINARY_DIR}/src/
)

# MingW build should add mingw32 lib
if(MINGW)
    set(CORELIBS mingw32 ${CORELIBS})
endif()

# On windows, add winsock2, winmm, and shlwapi
if(WIN32)
    set(CORELIBS ${CORELIBS} ws2_32 winmm shlwapi)
endif()

# On unix platforms, add libm (sometimes needed, it seems)
# FIXME: Detect -lm instead of USE_ARGTABLE
if(UNIX AND USE_ARGTABLE)
    SET(CORELIBS ${CORELIBS} m)
endif()

# Set include directories for all builds
include_directories(${COREINCS})

# Build the game binary
if(PSX)
    psn00bsdk_add_executable(openomf STATIC src/main.c src/engine.c)
else()
    add_executable(openomf src/main.c src/engine.c ${ICON_RESOURCE})
endif()
set_property(TARGET openomf PROPERTY
    VS_DEBUGGER_ENVIRONMENT "OPENOMF_SHADER_DIR=${CMAKE_CURRENT_BINARY_DIR}/shaders
OPENOMF_RESOURCE_DIR=${CMAKE_CURRENT_BINARY_DIR}/resources")
set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT openomf)

# Copy shader resources only for the OpenGL renderer.
if(OMF_USE_OPENGL_RENDERER)
    add_custom_target(
        copy_shaders ALL
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/shaders ${CMAKE_BINARY_DIR}/shaders
    )
    add_dependencies(openomf copy_shaders)
endif()

# Build tools if requested
set(TOOL_TARGET_NAMES)
if(BUILD_LANGUAGES OR USE_TOOLS)
    add_executable(languagetool tools/languagetool/main.c)
    list(APPEND TOOL_TARGET_NAMES languagetool)
endif()
if (USE_TOOLS)
    add_executable(bktool tools/bktool/main.c
        tools/shared/animation_misc.c
        tools/shared/conversions.c)
    add_executable(aftool tools/aftool/main.c
        tools/shared/animation_misc.c
        tools/shared/conversions.c)
    add_executable(fixedpoint_tool
        src/utils/fixedpt.c
        tools/fixedpoint_tool/main.c)
    add_executable(soundtool tools/soundtool/main.c)
    add_executable(afdiff tools/afdiff/main.c)
    add_executable(rectool tools/rectool/main.c tools/shared/pilot.c)
    add_executable(pcxtool tools/pcxtool/main.c)
    add_executable(pictool tools/pictool/main.c)
    add_executable(scoretool tools/scoretool/main.c)
    add_executable(trntool tools/trntool/main.c tools/shared/pilot.c)
    add_executable(altpaltool tools/altpaltool/main.c)
    add_executable(chrtool tools/chrtool/main.c tools/shared/pilot.c)
    add_executable(fonttool tools/fonttool/main.c)
    add_executable(setuptool tools/setuptool/main.c tools/shared/pilot.c)
    add_executable(stringparser tools/stringparser/main.c)

    list(APPEND TOOL_TARGET_NAMES
        bktool
        aftool
        soundtool
        afdiff
        rectool
        pcxtool
        pictool
        scoretool
        trntool
        altpaltool
        fonttool
        chrtool
        setuptool
        stringparser
    )
    message(STATUS "Development: CLI tools enabled")
else()
    message(STATUS "Development: CLI tools disabled")
endif()

# Linting via clang-tidy
if(USE_TIDY)
    set_target_properties(openomf PROPERTIES C_CLANG_TIDY "clang-tidy")
    set_target_properties(openomf_core PROPERTIES C_CLANG_TIDY "clang-tidy")
    foreach(TARGET ${TOOL_TARGET_NAMES})
        set_target_properties(${TARGET} PROPERTIES C_CLANG_TIDY "clang-tidy")
    endforeach()
    message(STATUS "Development: clang-tidy enabled")
else()
    message(STATUS "Development: clang-tidy disabled")
endif()

# Formatting via clang-format
if(USE_FORMAT)
    include(cmake-scripts/ClangFormat.cmake)
    file(GLOB_RECURSE SRC_FILES
        LIST_DIRECTORIES OFF
        CONFIGURE_DEPENDS
        RELATIVE ${CMAKE_SOURCE_DIR}
        "src/*.h"
        "src/*.c"
        "tools/*.c"
        "tools/*.h"
        "testing/*.c"
        "testing/*.h"
    )
    clangformat_setup(${SRC_FILES})
    message(STATUS "Development: clang-format enabled")
else()
    message(STATUS "Development: clang-format disabled")
endif()

if(WIN32)
    # Don't show console in windows release builds (but enable if debug mode)
    set_target_properties(openomf PROPERTIES WIN32_EXECUTABLE "$<IF:$<CONFIG:Debug>,OFF,ON>")

    # Make sure console apps are always in terminal output mode.
    foreach(TARGET ${TOOL_TARGET_NAMES})
        set_target_properties(${TARGET} PROPERTIES WIN32_EXECUTABLE OFF)
    endforeach()
endif()

if(MINGW)
    # Use static libgcc when on mingw
    target_link_options(openomf PRIVATE -static-libgcc)
    foreach(TARGET ${TOOL_TARGET_NAMES})
        target_link_options(${TARGET} PRIVATE -static-libgcc)
        set_target_properties(${TARGET} PROPERTIES LINK_FLAGS "-mconsole")
    endforeach()

    # Don't show console on mingw in release builds (but enable if debug mode)
    if (NOT ${CMAKE_BUILD_TYPE} MATCHES "Debug")
        set_target_properties(openomf PROPERTIES LINK_FLAGS "-mwindows")
    else ()
        set_target_properties(openomf PROPERTIES LINK_FLAGS "-mconsole")
    endif ()
endif()

# Make sure libraries are linked
target_link_libraries(openomf PRIVATE ${CORELIBS})
if(OMF_USE_SDL2)
    target_link_libraries(openomf PRIVATE openomf::SDL2main)
endif()
if(OMF_USE_OPENGL_RENDERER)
    target_link_libraries(openomf PRIVATE openomf::epoxy)
endif()
foreach(TARGET ${TOOL_TARGET_NAMES})
    target_link_libraries(${TARGET} PRIVATE ${CORELIBS})
    if(OMF_USE_SDL2)
        target_link_libraries(${TARGET} PRIVATE openomf::SDL2main)
    endif()
    if(OMF_USE_OPENGL_RENDERER)
        target_link_libraries(${TARGET} PRIVATE openomf::epoxy)
    endif()
endforeach()

# Testing stuff
if(CUNIT_FOUND)
    enable_testing()

    file(GLOB_RECURSE TEST_SRC
        LIST_DIRECTORIES OFF
        CONFIGURE_DEPENDS
        RELATIVE ${CMAKE_SOURCE_DIR}
        "testing/*.c"
    )

    add_executable(openomf_test_main ${TEST_SRC})

    # This makes loading test resources possible
    target_compile_definitions(openomf_test_main PRIVATE
                               TESTS_ROOT_DIR="${CMAKE_SOURCE_DIR}/testing")

    target_include_directories(openomf_test_main PRIVATE testing/ src/)
    target_link_libraries(openomf_test_main ${CORELIBS} openomf::cunit)
    if(OMF_USE_SDL2)
        target_link_libraries(openomf_test_main openomf::SDL2main)
    endif()
    if(OMF_USE_OPENGL_RENDERER)
        target_link_libraries(openomf_test_main openomf::epoxy)
    endif()

    if(MSVC)
        target_precompile_headers(openomf_test_main PRIVATE "<stdio.h>")
    endif()

    if(MINGW)
        # Always build as a console executable with mingw
        set_target_properties(openomf_test_main PROPERTIES LINK_FLAGS "-mconsole")
    endif()

    add_test(main openomf_test_main)

    message(STATUS "Development: Unit-tests are enabled")
else()
    message(STATUS "Development: Unit-tests are disabled")
endif()

if(BUILD_LANGUAGES)
    include("cmake-scripts/BuildLanguages.cmake")
endif()

# Copy some resources to destination resources directory to ease development setup.
file(COPY resources/openomf.bk resources/gamecontrollerdb/gamecontrollerdb.txt DESTINATION resources)

set(DOC_FILES
    README.md
    LICENSE
    resources/gamecontrollerdb/LICENSE.gamecontrollerdb
    src/vendored/argtable/LICENSE.argtable3
    src/vendored/zip/LICENSE.zip
    src/vendored/fixedptc/LICENSE.fixedptc
)

# Installation
if(WIN32)
    # On windows, generate a flat directory structure under openomf/ subdir.
    # This way we have an "openomf/" root directory inside the zip file.
    install(TARGETS openomf RUNTIME DESTINATION openomf/ COMPONENT Binaries)
    install(FILES resources/openomf.bk resources/gamecontrollerdb/gamecontrollerdb.txt DESTINATION openomf/resources/ COMPONENT Data)
    install(DIRECTORY shaders/ DESTINATION openomf/shaders COMPONENT Data)
    install(FILES ${DOC_FILES} DESTINATION openomf/ COMPONENT Data)
else()
    # On unixy systems, follow standard.
    install(TARGETS openomf RUNTIME DESTINATION bin COMPONENT Binaries)
    install(FILES ${DOC_FILES} resources/openomf.bk resources/gamecontrollerdb/gamecontrollerdb.txt
            resources/icons/openomf.png resources/flatpak/org.openomf.OpenOMF.desktop
        DESTINATION share/games/openomf/resources/
        COMPONENT Data
    )
    install(DIRECTORY shaders/ DESTINATION share/games/openomf/shaders COMPONENT Data)
endif()

if(PSP)
    # SDL2 and opusfile must appear before the PSP SDK libraries in the linker command.
    target_link_libraries(openomf PRIVATE
        pspvram pspvfpu psphprm pspgu pspge pspdisplay pspctrl pspaudio pspnet
        pspnet_inet pspnet_resolver pspnet_apctl pspwlan psppower pspdebug
    )
    if(NOT OMF_PSP_ICON_PATH)
        set(OMF_PSP_ICON_PATH "${CMAKE_CURRENT_BINARY_DIR}/icon0.png" CACHE FILEPATH "Existing PSP EBOOT icon" FORCE)
    endif()
    if(NOT EXISTS "${OMF_PSP_ICON_PATH}")
        message(FATAL_ERROR
            "PSP icon not found: ${OMF_PSP_ICON_PATH}\n"
            "Provide icon0.png before configuring, or set OMF_PSP_ICON_PATH to an existing image.")
    endif()
    create_pbp_file(TARGET openomf TITLE "OpenOMF" MEMSIZE 1 ICON_PATH "${OMF_PSP_ICON_PATH}")
endif()
