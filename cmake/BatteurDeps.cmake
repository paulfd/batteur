# Third-party dependencies for batteur.
#
# Packaged dependencies are fetched with CPM (cmake/CPM.cmake). Set
# CPM_SOURCE_CACHE (or ship a cache in external/cpm-cache) to build
# offline, or BATTEUR_USE_SYSTEM_DEPS=ON to prefer system packages.
# A few dependencies without usable packages stay vendored under
# external/ and are wrapped here as batteur:: targets.

# Automatically pick up bundled offline CPM cache if present
if(NOT CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
    if(EXISTS "${PROJECT_SOURCE_DIR}/external/cpm-cache")
        set(CPM_SOURCE_CACHE "${PROJECT_SOURCE_DIR}/external/cpm-cache" CACHE PATH "Bundled CPM source cache")
        message(STATUS "Using bundled CPM source cache: ${CPM_SOURCE_CACHE}")
    endif()
endif()

include(CPM)

option(BATTEUR_USE_SYSTEM_DEPS "Prefer system packages for CPM dependencies" OFF)

if(BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    if(NOT CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
        message(WARNING "BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY is ON, but CPM_SOURCE_CACHE is not set.")
    endif()
    set(CPM_USE_LOCAL_PACKAGES OFF)
    set(CPM_LOCAL_PACKAGES_ONLY OFF)
elseif(BATTEUR_USE_SYSTEM_DEPS)
    set(CPM_USE_LOCAL_PACKAGES ON)
endif()

# CMake 3.24+ supports find_package(... GLOBAL); on 3.19-3.23 promote imported targets manually
set(_batteur_fp_global "")
set(_batteur_fp_config_global "CONFIG")
if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.24")
    set(_batteur_fp_global "GLOBAL")
    set(_batteur_fp_config_global "CONFIG GLOBAL")
endif()

function(_batteur_promote_imported_global)
    if(CMAKE_VERSION VERSION_LESS "3.24")
        foreach(_tgt IN LIST ARGN)
            if(TARGET "${_tgt}")
                get_target_property(_imp "${_tgt}" IMPORTED)
                if(_imp)
                    set_target_properties("${_tgt}" PROPERTIES IMPORTED_GLOBAL TRUE)
                endif()
            endif()
        endforeach()
    endif()
endfunction()

# 1. nlohmann/json (JSON beat descriptions)
if(NOT BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY AND BATTEUR_USE_SYSTEM_DEPS)
    find_package(nlohmann_json REQUIRED ${_batteur_fp_config_global})
    _batteur_promote_imported_global(nlohmann_json::nlohmann_json)
else()
    CPMAddPackage(
        NAME nlohmann_json
        VERSION 3.12.0
        GITHUB_REPOSITORY nlohmann/json
        GIT_TAG v3.12.0
        FIND_PACKAGE_ARGUMENTS "${_batteur_fp_config_global}"
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        OPTIONS
            "JSON_BuildTests OFF"
            "JSON_Install OFF"
    )
endif()

# 2. tl::expected (header-only, no std::expected before C++23)
CPMAddPackage(
    NAME expected
    VERSION 1.3.1
    GITHUB_REPOSITORY TartanLlama/expected
    GIT_TAG v1.3.1
    EXCLUDE_FROM_ALL YES
    SYSTEM YES
    DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
    OPTIONS
        "EXPECTED_BUILD_TESTS OFF"
)

# 3. Catch2 v3 (only needed when tests are enabled)
if(BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY OR BATTEUR_TESTS)
    if(NOT BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY AND BATTEUR_USE_SYSTEM_DEPS)
        find_package(Catch2 3 REQUIRED ${_batteur_fp_config_global})
        _batteur_promote_imported_global(Catch2::Catch2)
    else()
        CPMAddPackage(
            NAME Catch2
            VERSION 3.8.0
            GITHUB_REPOSITORY catchorg/Catch2
            GIT_TAG v3.8.0
            FIND_PACKAGE_ARGUMENTS "${_batteur_fp_config_global}"
            EXCLUDE_FROM_ALL YES
            SYSTEM YES
            DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
            OPTIONS
                "CATCH_INSTALL_DOCS OFF"
                "CATCH_INSTALL_EXTRAS OFF"
                "CATCH_BUILD_TESTING OFF"
        )
    endif()
endif()

# 4. fmt (only needed when the development tools are enabled)
if(BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY OR BATTEUR_TOOLS)
    if(NOT BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY AND BATTEUR_USE_SYSTEM_DEPS)
        find_package(fmt REQUIRED ${_batteur_fp_config_global})
        _batteur_promote_imported_global(fmt::fmt)
    else()
        CPMAddPackage(
            NAME fmt
            VERSION 11.2.0
            GITHUB_REPOSITORY fmtlib/fmt
            GIT_TAG 11.2.0
            FIND_PACKAGE_ARGUMENTS "${_batteur_fp_config_global}"
            EXCLUDE_FROM_ALL YES
            SYSTEM YES
            DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
            OPTIONS
                "FMT_TEST OFF"
                "FMT_DOC OFF"
                "FMT_INSTALL OFF"
                "BUILD_SHARED_LIBS OFF"
        )
    endif()
endif()

# 5. Development UI and render demo (BATTEUR_UI, BATTEUR_RENDER): sfizz renders the
#    SFZ instrument, miniaudio plays the audio or writes it to a WAV file, and
#    cxxopts parses the command line.
#    These are development-only dependencies, always fetched with CPM (sfizz, imgui
#    and miniaudio have no reliable system packages); CPM_SOURCE_CACHE and the
#    offline flow still apply.
if(BATTEUR_UI OR BATTEUR_RENDER)
    if(CMAKE_VERSION VERSION_LESS "3.23")
        message(FATAL_ERROR
            "BATTEUR_UI and BATTEUR_RENDER require CMake 3.23+ to fetch the sfizz git submodules; found ${CMAKE_VERSION}")
    endif()

    # sfizz vendors its own dependencies as git submodules (abseil, simde, ...),
    # so ask FetchContent to fetch them recursively.
    CPMAddPackage(
        NAME sfizz
        VERSION 1.2.3
        GITHUB_REPOSITORY sfztools/sfizz
        GIT_TAG 1.2.3
        GIT_SUBMODULES_RECURSE TRUE
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        OPTIONS
            "SFIZZ_SHARED OFF"
            "SFIZZ_RENDER OFF"
            "SFIZZ_JACK OFF"
            "SFIZZ_TESTS OFF"
            "SFIZZ_BENCHMARKS OFF"
            "SFIZZ_DEMOS OFF"
            "SFIZZ_DEVTOOLS OFF"
            "ENABLE_LTO OFF"
            # Pure-C wavpack: the MASM path breaks when batteur's global
            # /Zc:__cplusplus leaks into the assembler flags
            "WAVPACK_ENABLE_ASM OFF"
    )

    # miniaudio: single-header audio playback and WAV encoding; the implementation is
    # compiled by each tool, only the include directory is needed here.
    CPMAddPackage(
        NAME miniaudio
        VERSION 0.11.22
        GITHUB_REPOSITORY mackron/miniaudio
        GIT_TAG 0.11.22
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
    )

    # cxxopts: command-line parsing for both tools
    CPMAddPackage(
        NAME cxxopts
        VERSION 3.2.1
        GITHUB_REPOSITORY jarro2783/cxxopts
        GIT_TAG v3.2.1
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        OPTIONS
            "CXXOPTS_BUILD_EXAMPLES OFF"
            "CXXOPTS_BUILD_TESTS OFF"
            "CXXOPTS_ENABLE_INSTALL OFF"
    )
endif()

# 6. Development UI only: Dear ImGui + GLFW + OpenGL draw the window.
if(BATTEUR_UI)
    # Dear ImGui: the core sources and the GLFW/OpenGL3 backends are compiled
    # directly by the ui/ target (see ui/CMakeLists.txt). ImGui releases ship no
    # root CMakeLists.txt, which is fine: CPM only needs the sources then.
    CPMAddPackage(
        NAME imgui
        VERSION 1.93.1
        GITHUB_REPOSITORY ocornut/imgui
        GIT_TAG v1.93.1
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
    )

    CPMAddPackage(
        NAME glfw
        VERSION 3.4
        GITHUB_REPOSITORY glfw/glfw
        GIT_TAG 3.4
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        OPTIONS
            "GLFW_BUILD_EXAMPLES OFF"
            "GLFW_BUILD_TESTS OFF"
            "GLFW_BUILD_DOCS OFF"
            "GLFW_INSTALL OFF"
            "GLFW_BUILD_WAYLAND OFF"
            "BUILD_SHARED_LIBS OFF"
    )
endif()

# 7. LV2 headers (plugin specification)
option(BATTEUR_USE_SYSTEM_LV2 "Use LV2 headers preinstalled on system" OFF)
if((BATTEUR_LV2 AND NOT BATTEUR_USE_SYSTEM_LV2) OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    CPMAddPackage(
        NAME lv2
        GITHUB_REPOSITORY lv2/lv2
        GIT_TAG v1.18.10
        DOWNLOAD_ONLY YES
    )
endif()

# 8. CLAP headers and C++ helper classes
if(BATTEUR_CLAP OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    CPMAddPackage(
        NAME clap
        GITHUB_REPOSITORY free-audio/clap
        GIT_TAG 195b42a004144fab0b3cf95e9c067187d15365b7 # 1.2.10
        DOWNLOAD_ONLY YES
    )
    CPMAddPackage(
        NAME clap-helpers
        GITHUB_REPOSITORY free-audio/clap-helpers
        GIT_TAG a380c978f429103e08afc1d17e9efbf3e3c96ee2 # main, 2026-11
        DOWNLOAD_ONLY YES
    )
endif()

if(BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    return()
endif()

# Interface target for LV2 headers
if(BATTEUR_LV2)
    add_library(batteur_lv2_headers INTERFACE)
    add_library(batteur::lv2 ALIAS batteur_lv2_headers)
    if(BATTEUR_USE_SYSTEM_LV2)
        find_path(LV2_INCLUDE_DIR "lv2/core/lv2.h")
        if(NOT LV2_INCLUDE_DIR)
            message(FATAL_ERROR "Cannot find lv2/core/lv2.h include directory")
        endif()
        message(STATUS "Found system lv2: ${LV2_INCLUDE_DIR}")
        target_include_directories(batteur_lv2_headers SYSTEM INTERFACE "${LV2_INCLUDE_DIR}")
    else()
        target_include_directories(batteur_lv2_headers SYSTEM INTERFACE "${lv2_SOURCE_DIR}/include")
    endif()
endif()

# Interface target for CLAP + clap-helpers headers
if(BATTEUR_CLAP)
    add_library(batteur_clap_headers INTERFACE)
    add_library(batteur::clap ALIAS batteur_clap_headers)
    target_include_directories(batteur_clap_headers SYSTEM INTERFACE
        "${clap_SOURCE_DIR}/include"
        "${clap-helpers_SOURCE_DIR}/include"
    )
endif()

# Vendored: fmidi (jpcima/fmidi) in external/fmidi
add_library(batteur_fmidi OBJECT "${PROJECT_SOURCE_DIR}/external/fmidi/sources/fmidi/fmidi_mini.cpp")
add_library(batteur::fmidi ALIAS batteur_fmidi)
target_include_directories(batteur_fmidi SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}/external/fmidi/sources")
target_compile_definitions(batteur_fmidi PUBLIC "FMIDI_STATIC=1" "FMIDI_DISABLE_DESCRIBE_API=1")
set_target_properties(batteur_fmidi PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Vendored: moodycamel atomic_queue in external/atomic_queue
add_library(batteur_atomic_queue INTERFACE)
add_library(batteur::atomic_queue ALIAS batteur_atomic_queue)
target_include_directories(batteur_atomic_queue SYSTEM INTERFACE "${PROJECT_SOURCE_DIR}/external/atomic_queue/include")
