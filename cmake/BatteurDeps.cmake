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
if(BATTEUR_USE_SYSTEM_DEPS)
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
    OPTIONS
        "EXPECTED_BUILD_TESTS OFF"
)

# 3. Catch2 v3 (only needed when tests are enabled)
if(BATTEUR_TESTS)
    if(BATTEUR_USE_SYSTEM_DEPS)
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
            OPTIONS
                "CATCH_INSTALL_DOCS OFF"
                "CATCH_INSTALL_EXTRAS OFF"
                "CATCH_BUILD_TESTING OFF"
        )
    endif()
endif()

# 4. fmt (only needed when the development tools are enabled)
if(BATTEUR_TOOLS)
    if(BATTEUR_USE_SYSTEM_DEPS)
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
            OPTIONS
                "FMT_TEST OFF"
                "FMT_DOC OFF"
                "FMT_INSTALL OFF"
                "BUILD_SHARED_LIBS OFF"
        )
    endif()
endif()

# Vendored: fmidi (jpcima/fmidi) in external/fmidi
add_library(batteur_fmidi STATIC "${PROJECT_SOURCE_DIR}/external/fmidi/sources/fmidi/fmidi_mini.cpp")
add_library(batteur::fmidi ALIAS batteur_fmidi)
target_include_directories(batteur_fmidi SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}/external/fmidi/sources")
target_compile_definitions(batteur_fmidi PUBLIC "FMIDI_STATIC=1" "FMIDI_DISABLE_DESCRIBE_API=1")
set_target_properties(batteur_fmidi PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Vendored: moodycamel atomic_queue in external/atomic_queue
add_library(batteur_atomic_queue INTERFACE)
add_library(batteur::atomic_queue ALIAS batteur_atomic_queue)
target_include_directories(batteur_atomic_queue SYSTEM INTERFACE "${PROJECT_SOURCE_DIR}/external/atomic_queue/include")
