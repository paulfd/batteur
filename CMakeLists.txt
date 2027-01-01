cmake_minimum_required(VERSION 3.19)
if(BATTEUR_IOS AND CMAKE_GENERATOR STREQUAL "Xcode" AND CMAKE_SYSTEM_NAME STREQUAL "iOS")
    include(ios/cmake/CheckXcode.cmake)
endif()
project (batteur VERSION 0.1.0 LANGUAGES CXX C)
set (PROJECT_DESCRIPTION "A library to play backing drum parts live.")

if(NOT DEFINED PROJECT_IS_TOP_LEVEL)
    string(COMPARE EQUAL "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}" PROJECT_IS_TOP_LEVEL)
endif()

# External configuration CMake scripts
include (CMakeDependentOption)
set (CMAKE_MODULE_PATH "${CMAKE_MODULE_PATH};${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(BUILD_TESTING OFF CACHE BOOL "Disable third-party tests [default: OFF]")

option (BATTEUR_LV2               "Enable LV2 plug-in build [default: OFF]" OFF)
option (BATTEUR_LV2_MOD           "Build LV2 plug-in for MOD devices without desktop UI [default: OFF]" OFF)
cmake_dependent_option(BATTEUR_LV2_UI "Enable the Visage UI of the LV2 plug-in" ON "BATTEUR_LV2;NOT BATTEUR_LV2_MOD" OFF)
option (BATTEUR_CLAP              "Enable CLAP plug-in build [default: OFF]" OFF)
cmake_dependent_option(BATTEUR_CLAP_UI "Enable the Visage UI of the CLAP plug-in" ON "BATTEUR_CLAP" OFF)
option (BATTEUR_STANDALONE        "Enable the standalone app (Visage + sfizz) [default: OFF]" OFF)
option (BATTEUR_IOS               "Build the iOS app or its native host tests [default: OFF]" OFF)
option (BATTEUR_TESTS             "Enable tests build [default: OFF]" OFF)
option (BATTEUR_TOOLS             "Enable tools build [default: OFF]" OFF)
option (BATTEUR_RENDER            "Enable the batteur-render demo tool (pulls in sfizz, miniaudio, cxxopts) [default: OFF]" OFF)
option (BATTEUR_SHARED            "Build the library as a shared library [default: ON]" ON)
option (BATTEUR_INSTALL           "Generate installation targets" ${PROJECT_IS_TOP_LEVEL})
option (BATTEUR_EXAMPLES          "Enable examples build" ${PROJECT_IS_TOP_LEVEL})
option (BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY "Only download dependencies into the CPM cache if needed" OFF)

set(BATTEUR_BUILD_CLAP_CORE OFF)
set(BATTEUR_BUILD_EDITOR OFF)
if(BATTEUR_CLAP OR BATTEUR_STANDALONE)
    set(BATTEUR_BUILD_CLAP_CORE ON)
endif()
if(BATTEUR_LV2_UI OR BATTEUR_CLAP_UI OR BATTEUR_STANDALONE)
    set(BATTEUR_BUILD_EDITOR ON)
endif()
if(APPLE AND (BATTEUR_BUILD_EDITOR OR BATTEUR_STANDALONE))
    enable_language(OBJC)
    enable_language(OBJCXX)
endif()

include (BatteurConfig)

if(BATTEUR_IOS AND IOS AND XCODE)
    # Include the native engine and its static dependencies in the app's dSYM.
    add_compile_options("$<$<CONFIG:Release>:-g>")
endif()

# Third-party dependencies (CPM + vendored external/)
include (BatteurDeps)
if (BATTEUR_DOWNLOAD_DEPENDENCIES_ONLY)
    return()
endif()

batteur_enable_warnings()

### Main lib
set (BATTEUR_SOURCES
    src/Arrangement.cpp
    src/BeatDescription.cpp
    src/FileReadingHelpers.cpp
    src/Groove.cpp
    src/NoteQueue.cpp
    src/Player.cpp
    src/StyFile.cpp
    src/VariedBeat.cpp
    src/YamahaKits.cpp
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
# Object libraries do not propagate object files transitively through
# another OBJECT library; expose fmidi's objects to consumers of batteur_objects.
target_sources(batteur_objects INTERFACE $<TARGET_OBJECTS:batteur_fmidi>)
target_include_directories(batteur_objects PUBLIC src)
set_target_properties(batteur_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)

if (BATTEUR_SHARED)
    add_library(batteur SHARED src/wrapper.cpp)
    target_compile_definitions(batteur PRIVATE BATTEUR_EXPORT_SYMBOLS)
    set_target_properties (batteur PROPERTIES
        SOVERSION ${PROJECT_VERSION_MAJOR}
        OUTPUT_NAME batteur
    )
    target_link_libraries(batteur PRIVATE batteur_objects)
else()
    # The archive holds all the objects, so that the installed library does not
    # refer to internal targets
    add_library(batteur STATIC src/wrapper.cpp
        $<TARGET_OBJECTS:batteur_objects>
        $<TARGET_OBJECTS:batteur_fmidi>
    )
    target_include_directories(batteur PRIVATE
        $<TARGET_PROPERTY:batteur_objects,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(batteur PRIVATE
        $<TARGET_PROPERTY:batteur_objects,INTERFACE_COMPILE_DEFINITIONS>)
endif()
set_target_properties(batteur PROPERTIES PUBLIC_HEADER "src/batteur.h")
target_include_directories(batteur PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
set_target_properties(batteur PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(batteur::batteur ALIAS batteur)

if (BATTEUR_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)
    install (TARGETS batteur EXPORT batteur-targets
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        COMPONENT "runtime")
    install (EXPORT batteur-targets
        FILE batteurTargets.cmake
        NAMESPACE batteur::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/batteur)
    configure_file(cmake/batteurConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/batteurConfig.cmake" @ONLY)
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/batteurConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)
    install (FILES
        "${CMAKE_CURRENT_BINARY_DIR}/batteurConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/batteurConfigVersion.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/batteur)
endif()

if (BATTEUR_TESTS)
    enable_testing()
    add_subdirectory (tests)
endif()

if (BATTEUR_LV2 OR BATTEUR_CLAP OR BATTEUR_STANDALONE OR BATTEUR_IOS)
    add_subdirectory (plugins)
endif()

if (BATTEUR_IOS)
    if (NOT IOS)
        enable_testing()
    endif()
    add_subdirectory (ios)
endif()

if (BATTEUR_TOOLS)
add_subdirectory (tools)
endif()

if (BATTEUR_RENDER)
add_subdirectory (render)
endif()

if (BATTEUR_EXAMPLES)
add_subdirectory (examples)
endif()

show_build_info_if_needed()
