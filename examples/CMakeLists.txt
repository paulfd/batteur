# Standalone-capable: when built from a separate project, find the installed
# batteur package; when built as part of batteur itself, reuse its targets.
cmake_minimum_required(VERSION 3.19)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(batteur-example C)
    find_package(batteur CONFIG REQUIRED)
endif()

add_executable(batteur-example play_beat.c)
target_link_libraries(batteur-example PRIVATE batteur::batteur)
