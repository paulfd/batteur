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
        URL "https://github.com/nlohmann/json/archive/refs/tags/v3.12.0.tar.gz"
        FIND_PACKAGE_ARGUMENTS "${_batteur_fp_config_global}"
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        DOWNLOAD_EXTRACT_TIMESTAMP YES
        OPTIONS
            "JSON_BuildTests OFF"
            "JSON_Install OFF"
    )
endif()

# 2. tl::expected (header-only, no std::expected before C++23)
CPMAddPackage(
    NAME expected
    VERSION 1.3.1
    URL "https://github.com/TartanLlama/expected/archive/refs/tags/v1.3.1.tar.gz"
    EXCLUDE_FROM_ALL YES
    SYSTEM YES
    DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
    DOWNLOAD_EXTRACT_TIMESTAMP YES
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
            URL "https://github.com/catchorg/Catch2/archive/refs/tags/v3.8.0.tar.gz"
            FIND_PACKAGE_ARGUMENTS "${_batteur_fp_config_global}"
            EXCLUDE_FROM_ALL YES
            SYSTEM YES
            DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
            DOWNLOAD_EXTRACT_TIMESTAMP YES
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
            URL "https://github.com/fmtlib/fmt/archive/refs/tags/11.2.0.tar.gz"
            FIND_PACKAGE_ARGUMENTS "${_batteur_fp_config_global}"
            EXCLUDE_FROM_ALL YES
            SYSTEM YES
            DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
            DOWNLOAD_EXTRACT_TIMESTAMP YES
            OPTIONS
                "FMT_TEST OFF"
                "FMT_DOC OFF"
                "FMT_INSTALL OFF"
                "BUILD_SHARED_LIBS OFF"
        )
    endif()
endif()

# Helper to download a CPM package and apply patches (modeled on sfizz-ui).
macro(batteur_add_patched_package NAME REPOSITORY VERSION)
    find_package(Git REQUIRED)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ARGN})
    set(_key "${VERSION}")
    foreach(_patch ${ARGN})
        file(SHA256 "${_patch}" _hash)
        string(SHA256 _key "${_key}${_hash}")
    endforeach()
    string(SUBSTRING "${_key}" 0 12 _key)
    CPMAddPackage(
        NAME ${NAME}
        URL "https://github.com/${REPOSITORY}/archive/${VERSION}.tar.gz"
        CUSTOM_CACHE_KEY ${_key}
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
        PATCH_COMMAND "${GIT_EXECUTABLE}" init -q
        COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace ${ARGN}
        COMMAND "${CMAKE_COMMAND}" -E echo "Patches ${_key}"
    )
endmacro()

# 5. Standalone app and render demo (BATTEUR_STANDALONE, BATTEUR_RENDER):
#    sfizz renders the SFZ drum kit (pinned to a commit of develop, for the C
#    API of 2.0 and static FLAC decoding without external libsndfile),
#    miniaudio plays audio / writes WAV.
if(BATTEUR_STANDALONE OR BATTEUR_RENDER OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    if(NOT BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY AND CMAKE_VERSION VERSION_LESS "3.23")
        message(FATAL_ERROR
            "BATTEUR_STANDALONE and BATTEUR_RENDER require CMake 3.23+ to fetch sfizz; found ${CMAKE_VERSION}")
    endif()

    # Pre-declare sfizz's nested CPM deps as archive URLs so SfizzDeps.cmake
    # reuses them without cloning git history and offline warming captures them.
    CPMAddPackage(
        NAME absl
        URL "https://github.com/abseil/abseil-cpp/archive/refs/tags/20260817.0.tar.gz"
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        DOWNLOAD_EXTRACT_TIMESTAMP YES
        OPTIONS
            "BUILD_SHARED_LIBS OFF"
            "ABSL_PROPAGATE_CXX_STD ON"
            "ABSL_ENABLE_INSTALL OFF"
            "CMAKE_CXX_STANDARD 17"
    )
    CPMAddPackage(
        NAME SIMDE
        URL "https://github.com/simd-everywhere/simde/archive/refs/tags/v0.8.2.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    CPMAddPackage(
        NAME pugixml
        URL "https://github.com/zeux/pugixml/archive/refs/tags/v1.15.tar.gz"
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        DOWNLOAD_EXTRACT_TIMESTAMP YES
        OPTIONS
            "PUGIXML_BUILD_SHARED_LIBS OFF"
            "PUGIXML_INSTALL OFF"
    )
    CPMAddPackage(
        NAME dr_libs
        URL "https://github.com/mackron/dr_libs/archive/e4a7765e598e9e54dc0f520b7e4416359bee80cc.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    CPMAddPackage(
        NAME libaiff
        URL "https://github.com/sfztools/libaiff/archive/78864a4a2e769e426be8cfd78ae7f5f72e236c33.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    CPMAddPackage(
        NAME WavPack
        URL "https://github.com/dbry/WavPack/archive/refs/tags/5.9.0.tar.gz"
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        DOWNLOAD_EXTRACT_TIMESTAMP YES
        OPTIONS
            "BUILD_SHARED_LIBS OFF"
            "WAVPACK_BUILD_COOLEDIT_PLUGIN OFF"
            "WAVPACK_BUILD_PROGRAMS OFF"
            "WAVPACK_BUILD_WINAMP_PLUGIN OFF"
            "WAVPACK_ENABLE_LIBCRYPTO OFF"
            "WAVPACK_INSTALL_CMAKE_MODULE OFF"
            "WAVPACK_INSTALL_DOCS OFF"
            "WAVPACK_INSTALL_PKGCONFIG_MODULE OFF"
            "WAVPACK_ENABLE_ASM OFF"
    )

    set(_saved_enable_lto "${ENABLE_LTO}")
    CPMAddPackage(
        NAME sfizz
        URL "https://github.com/sfztools/sfizz/archive/ecef627bc96b5d283451d65de6a2a8c66fd9593b.tar.gz"
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        DOWNLOAD_EXTRACT_TIMESTAMP YES
        OPTIONS
            "SFIZZ_JACK OFF"
            "SFIZZ_RENDER OFF"
            "SFIZZ_TESTS OFF"
            "SFIZZ_DEMOS OFF"
            "SFIZZ_DEVTOOLS OFF"
            "SFIZZ_BENCHMARKS OFF"
            "SFIZZ_SHARED OFF"
            "SFIZZ_STATIC ON"
            "SFIZZ_INSTALL OFF"
            "CMAKE_CXX_STANDARD 17"
            "WAVPACK_ENABLE_ASM OFF"
    )
    if(DEFINED _saved_enable_lto)
        set(ENABLE_LTO "${_saved_enable_lto}" CACHE BOOL "Enable Link Time Optimization" FORCE)
    endif()

    # miniaudio: single-header audio playback and WAV encoding
    CPMAddPackage(
        NAME miniaudio
        URL "https://github.com/mackron/miniaudio/archive/877ea4a7c2601c7b0f2a44e83dfac42e6470fea6.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
endif()

# cxxopts: command-line parsing for standalone and render tools
if(BATTEUR_STANDALONE OR BATTEUR_RENDER OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    CPMAddPackage(
        NAME cxxopts
        VERSION 3.2.1
        URL "https://github.com/jarro2783/cxxopts/archive/refs/tags/v3.2.1.tar.gz"
        EXCLUDE_FROM_ALL YES
        SYSTEM YES
        DOWNLOAD_ONLY ${BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY}
        DOWNLOAD_EXTRACT_TIMESTAMP YES
        OPTIONS
            "CXXOPTS_BUILD_EXAMPLES OFF"
            "CXXOPTS_BUILD_TESTS OFF"
            "CXXOPTS_ENABLE_INSTALL OFF"
    )
endif()

# 6. Visage + FreeType + Vulkan-Headers (plugin UIs and standalone app)
if(BATTEUR_BUILD_EDITOR OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    # Download FreeType and Vulkan-Headers into CPM cache before Visage, so Visage
    # does not hit gitlab.freedesktop.org or GitHub during offline builds.
    # Use -source names so CPM does not pre-populate FetchContent's freetype/vulkan_headers
    # and skip add_subdirectory() inside Visage.
    CPMAddPackage(
        NAME freetype-source
        URL "https://github.com/freetype/freetype/archive/3bd82b5f543bc84ccf2b1d0cdb63b95218099ee6.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    CPMAddPackage(
        NAME vulkan-headers-source
        URL "https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.341.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    CPMAddPackage(
        NAME glslang-source
        URL "https://github.com/KhronosGroup/glslang/archive/refs/tags/vulkan-sdk-1.4.341.0.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    CPMAddPackage(
        NAME spirv-cross-source
        URL "https://github.com/KhronosGroup/SPIRV-Cross/archive/refs/tags/vulkan-sdk-1.4.341.0.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    batteur_add_patched_package(visage-source VitalAudio/visage
        c4b9f297693f1241c12312f4d3121c1c4b4017c5 # main, 2026-12-02 (same as sfizz-ui)
        "${PROJECT_SOURCE_DIR}/cmake/patches/visage-x11-event-loop.patch"
        "${PROJECT_SOURCE_DIR}/cmake/patches/visage-vulkan-placeholder-texture.patch")

    if(NOT BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
        include(FetchContent)
        FetchContent_Declare(freetype
            SOURCE_DIR "${freetype-source_SOURCE_DIR}"
            EXCLUDE_FROM_ALL
        )
        FetchContent_Declare(vulkan_headers
            SOURCE_DIR "${vulkan-headers-source_SOURCE_DIR}"
            EXCLUDE_FROM_ALL
        )
        FetchContent_Declare(glslang
            SOURCE_DIR "${glslang-source_SOURCE_DIR}"
            EXCLUDE_FROM_ALL
        )
        FetchContent_Declare(spirv_cross
            SOURCE_DIR "${spirv-cross-source_SOURCE_DIR}"
            EXCLUDE_FROM_ALL
        )
        CPMAddPackage(
            NAME visage
            SOURCE_DIR "${visage-source_SOURCE_DIR}"
            EXCLUDE_FROM_ALL YES
            SYSTEM YES
            OPTIONS
                "VISAGE_BUILD_EXAMPLES OFF"
                "VISAGE_BUILD_TESTS OFF"
                "VISAGE_WAYLAND OFF"
        )
    endif()
endif()

# 6b. libremidi (header-only MIDI input for standalone app)
if(BATTEUR_STANDALONE OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    batteur_add_patched_package(libremidi celtera/libremidi
        390707b5d18b590509e823386f03fa712ef6ac1b # v5.4.3
        "${PROJECT_SOURCE_DIR}/cmake/patches/libremidi-msvc-noexcept.patch")
endif()

# 7. LV2 headers (plugin specification)
option(BATTEUR_USE_SYSTEM_LV2 "Use LV2 headers preinstalled on system" OFF)
if((BATTEUR_LV2 AND NOT BATTEUR_USE_SYSTEM_LV2) OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    CPMAddPackage(
        NAME lv2
        URL "https://github.com/lv2/lv2/archive/refs/tags/v1.18.10.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
endif()

# 8. CLAP headers and C++ helper classes
if(BATTEUR_BUILD_CLAP_CORE OR BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    CPMAddPackage(
        NAME clap
        URL "https://github.com/free-audio/clap/archive/195b42a004144fab0b3cf95e9c067187d15365b7.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
    )
    CPMAddPackage(
        NAME clap-helpers
        URL "https://github.com/free-audio/clap-helpers/archive/a380c978f429103e08afc1d17e9efbf3e3c96ee2.tar.gz"
        DOWNLOAD_ONLY YES
        DOWNLOAD_EXTRACT_TIMESTAMP YES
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
if(BATTEUR_BUILD_CLAP_CORE)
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
