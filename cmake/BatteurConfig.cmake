include(CheckIPOSupported)

set(CMAKE_CXX_STANDARD 17 CACHE STRING "C++ standard to be used")
set(CMAKE_C_STANDARD 99 CACHE STRING "C standard to be used")

# Export the compile_commands.json file
set (CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Only install what's explicitely said
set (CMAKE_SKIP_INSTALL_ALL_DEPENDENCY true)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Set Windows compatibility level to Windows 10 when building the editor, else 7
if (WIN32)
    if (BATTEUR_BUILD_EDITOR)
        add_compile_definitions(_WIN32_WINNT=0x0A00 _USE_MATH_DEFINES NOMINMAX)
    else()
        add_compile_definitions(_WIN32_WINNT=0x601)
    endif()
endif()

# The variable CMAKE_SYSTEM_PROCESSOR is incorrect on Visual studio...
# see https://gitlab.kitware.com/cmake/cmake/issues/15170

if (NOT BATTEUR_SYSTEM_PROCESSOR)
    if(MSVC)
        set(BATTEUR_SYSTEM_PROCESSOR "${MSVC_CXX_ARCHITECTURE_ID}")
    else()
        set(BATTEUR_SYSTEM_PROCESSOR "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
endif()

# Add required flags for the builds
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # No -ffast-math: batteur emits MIDI, not audio -- there is no DSP inner loop to
    # vectorise and no denormals to flush. It also implies -ffinite-math-only, which
    # undermines the infinity/isfinite number handling in json.hpp.
    add_compile_options(-fno-omit-frame-pointer) # For debugging purposes
    if (BATTEUR_SYSTEM_PROCESSOR MATCHES "^(i.86|x86_64)$")
        add_compile_options(-msse2)
    endif()
elseif (CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/utf-8;/Zc:__cplusplus>")
    if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
    if(CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "DLL")
        set(ABSL_MSVC_STATIC_RUNTIME OFF CACHE BOOL "" FORCE)
    else()
        set(ABSL_MSVC_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
    endif()
endif()

# If we build with Clang on Linux use libc++ (libc++ is already the default on macOS)
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT ANDROID AND NOT APPLE)
    set(USE_LIBCPP ON CACHE BOOL "Use libc++ with clang")
    if (USE_LIBCPP)
        add_compile_options(-stdlib=libc++)
        add_link_options(-stdlib=libc++)
        add_link_options(-lc++abi)
    endif()
endif()

# Enable the warnings for the targets which the current directory and its
# subdirectories add after the call. The dependencies don't get them, since we
# don't fix theirs.
function(batteur_enable_warnings)
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_compile_options(-Wall -Wextra)
    endif()
endfunction()

option(BATTEUR_LTO "Enable Link Time Optimization for plugins in Release builds" ON)

set(BATTEUR_LTO_SUPPORTED OFF)
if(BATTEUR_LTO AND NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "armv7l")
    check_ipo_supported(RESULT BATTEUR_LTO_SUPPORTED OUTPUT _batteur_lto_output)
    if(NOT BATTEUR_LTO_SUPPORTED)
        message(WARNING "LTO is not available: ${_batteur_lto_output}")
    endif()
endif()

# Link options shared by all plugin targets. Optional second argument is a
# linker version script path on Linux.
function(batteur_set_plugin_link_options TARGET)
    if(BATTEUR_LTO_SUPPORTED)
        set_target_properties("${TARGET}" PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
    endif()
    if(MINGW)
        target_link_options("${TARGET}" PRIVATE -static)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        if(NOT CMAKE_CXX_FLAGS MATCHES "fsanitize" AND NOT CMAKE_C_FLAGS MATCHES "fsanitize")
            if(USE_LIBCPP AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
                target_link_options("${TARGET}" PRIVATE -static-libgcc -Wl,--as-needed)
            else()
                target_link_options("${TARGET}" PRIVATE -static-libstdc++ -static-libgcc -Wl,--as-needed)
            endif()
        endif()
        if(ARGC GREATER 1 AND NOT "${ARGV1}" STREQUAL "")
            target_link_options("${TARGET}" PRIVATE "-Wl,--version-script=${ARGV1}")
            set_property(TARGET "${TARGET}" APPEND PROPERTY LINK_DEPENDS "${ARGV1}")
        endif()
    elseif(APPLE)
        target_link_options("${TARGET}" PRIVATE -Wl,-dead_strip)
    endif()
endfunction()

# Don't show build information when building a different project
function (show_build_info_if_needed)
    if (CMAKE_PROJECT_NAME STREQUAL "batteur")
        message (STATUS "
Project name:                  ${PROJECT_NAME}
C++ standard:                  ${CMAKE_CXX_STANDARD} (20 for Visage UI targets)
Build type:                    ${CMAKE_BUILD_TYPE}${CMAKE_CONFIGURATION_TYPES}
Build processor:               ${BATTEUR_SYSTEM_PROCESSOR}
Build as shared library:       ${BATTEUR_SHARED}
Build using LTO:               ${BATTEUR_LTO_SUPPORTED} (plugins, Release)
Build LV2 plug-in:             ${BATTEUR_LV2} (MOD: ${BATTEUR_LV2_MOD}, UI: ${BATTEUR_LV2_UI})
Build CLAP plug-in:            ${BATTEUR_CLAP} (UI: ${BATTEUR_CLAP_UI})
Build standalone app:          ${BATTEUR_STANDALONE}
Build render demo:             ${BATTEUR_RENDER}
Build tests:                   ${BATTEUR_TESTS}
Build tools:                   ${BATTEUR_TOOLS}
Use system lv2:                ${BATTEUR_USE_SYSTEM_LV2}
Use libc++:                    ${USE_LIBCPP}

Install prefix:                ${CMAKE_INSTALL_PREFIX}
LV2 destination directory:     ${LV2PLUGIN_INSTALL_DIR}
CLAP destination directory:    ${CLAPPLUGIN_INSTALL_DIR}

Compiler CXX debug flags:      ${CMAKE_CXX_FLAGS_DEBUG}
Compiler CXX release flags:    ${CMAKE_CXX_FLAGS_RELEASE}
Compiler CXX min size flags:   ${CMAKE_CXX_FLAGS_MINSIZEREL}
")
    endif()
endfunction()