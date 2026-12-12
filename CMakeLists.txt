cmake_minimum_required(VERSION 3.19)
project (batteur VERSION 0.1.0 LANGUAGES CXX C)
set (PROJECT_DESCRIPTION "A library to play backing drum parts live.")

# External configuration CMake scripts
set (CMAKE_MODULE_PATH "${CMAKE_MODULE_PATH};${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include (BatteurConfig)

set(BUILD_TESTING OFF CACHE BOOL "Disable third-party tests [default: OFF]")

option (BATTEUR_LV2               "Enable LV2 plug-in build [default: OFF]" OFF)
option (BATTEUR_TESTS             "Enable tests build [default: OFF]" OFF)
option (BATTEUR_TOOLS             "Enable tools build [default: OFF]" OFF)
option (BATTEUR_SHARED            "Build the library as a shared library [default: ON]" ON)
option (BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY "Only download dependencies into the CPM cache if needed" OFF)

# Third-party dependencies (CPM + vendored external/)
include (BatteurDeps)
if (BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    return()
endif()

### Main lib
set (BATTEUR_SOURCES
    src/BeatDescription.cpp
    src/FileReadingHelpers.cpp
    src/Player.cpp
)

# Internal object library, linked into the tests and the LV2 plug-in
# (which must stay self-contained and not depend on exported symbols)
add_library(batteur_objects OBJECT ${BATTEUR_SOURCES})
if (MSVC)
    target_compile_definitions(batteur_objects PUBLIC NOMINMAX)
endif()
target_link_libraries(batteur_objects PUBLIC
    batteur::fmidi
    batteur::atomic_queue
    nlohmann_json::nlohmann_json
    tl::expected
)
target_include_directories(batteur_objects PUBLIC src)
set_target_properties(batteur_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)

if (BATTEUR_SHARED)
    add_library(batteur SHARED src/wrapper.cpp)
    target_compile_definitions(batteur PRIVATE BATTEUR_EXPORT_SYMBOLS)
    set_target_properties (batteur PROPERTIES
        SOVERSION ${PROJECT_VERSION_MAJOR}
        OUTPUT_NAME batteur
        PUBLIC_HEADER "src/batteur.h"
    )
else()
    add_library(batteur STATIC src/wrapper.cpp)
endif()
target_link_libraries(batteur PRIVATE batteur_objects)
target_include_directories(batteur PUBLIC src)
set_target_properties(batteur PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(batteur::batteur ALIAS batteur)

if (BATTEUR_SHARED AND NOT MSVC)
    install (TARGETS batteur
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        COMPONENT "runtime")
endif()

if (BATTEUR_TESTS)
    enable_testing()
    add_subdirectory (tests)
endif()

if (BATTEUR_LV2)
add_subdirectory (lv2)
endif()

if (BATTEUR_TOOLS)
add_subdirectory (tools)
endif()
