# The web demo: batteur and sfizz in a single WebAssembly module, and the page
# around them. It is a project of its own, configured with emcmake (see README.md).
cmake_minimum_required(VERSION 3.23)
project(batteur-web LANGUAGES C CXX)

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "Configure this project with emcmake, see web/README.md")
endif()

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# The library, which also brings CPM
set(BATTEUR_SHARED OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/.." batteur EXCLUDE_FROM_ALL)
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/CPM.cmake")

# Newer than the last release, for the instruments loaded from memory.
# Build against a local checkout with -DCPM_sfizz_SOURCE=/path/to/sfizz
CPMAddPackage(
    NAME sfizz
    GITHUB_REPOSITORY sfztools/sfizz
    GIT_TAG 7713881ddb3ae648a126f49b26e966edb3b77421
    EXCLUDE_FROM_ALL YES
    OPTIONS
        # Threads need HTTP headers that GitHub Pages does not send
        "SFIZZ_THREADS OFF"
        "SFIZZ_SHARED OFF"
)

set(SITE_DIR "${CMAKE_BINARY_DIR}/site")

add_executable(batteur_web src/engine.cpp)
target_compile_features(batteur_web PRIVATE cxx_std_17)
target_link_libraries(batteur_web PRIVATE batteur::batteur sfizz::static)
target_link_options(batteur_web PRIVATE
    --no-entry
    -sMODULARIZE
    -sEXPORT_ES6
    -sENVIRONMENT=web,worklet
    -sALLOW_MEMORY_GROWTH
    -sINITIAL_MEMORY=64MB
    -sSTACK_SIZE=1MB
    -sINCOMING_MODULE_JS_API=instantiateWasm
    "-sEXPORTED_FUNCTIONS=_malloc,_free"
    "-sEXPORTED_RUNTIME_METHODS=ccall,HEAPU8,HEAPF32"
)
set_target_properties(batteur_web PROPERTIES
    OUTPUT_NAME batteur
    RUNTIME_OUTPUT_DIRECTORY "${SITE_DIR}"
)

# Assemble a folder that can be served as it is
find_program(NODE_EXECUTABLE node REQUIRED)
add_custom_target(site ALL
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/site" "${SITE_DIR}"
    COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/list-beats.mjs"
        "${CMAKE_CURRENT_SOURCE_DIR}/../beats" "${SITE_DIR}/beats"
    DEPENDS batteur_web
    VERBATIM
)
