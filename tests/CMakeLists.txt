project(batteur)

set(BATTEUR_TEST_SOURCES
    BehaviorT.cpp
    EdgeCasesT.cpp
    FilesT.cpp
    FileReadingT.cpp
    HelpersT.cpp
    PerformerT.cpp
    PlayerT.cpp
    StyFileT.cpp
    StyFixtures.cpp
    Timeline.cpp
    WrapperT.cpp
    ../render/Performer.cpp
    ../src/wrapper.cpp
    main.cpp
)
add_executable(batteur_tests ${BATTEUR_TEST_SOURCES})
target_include_directories(batteur_tests PRIVATE ../render)
target_link_libraries(batteur_tests PRIVATE batteur_objects Catch2::Catch2)

file(COPY "files" DESTINATION ${CMAKE_BINARY_DIR}/tests)
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/../beats" DESTINATION ${CMAKE_BINARY_DIR})

# The file-based tests expect fixtures under tests/files and beats relative to the working directory.
add_test(NAME batteur_tests COMMAND batteur_tests)
set_tests_properties(batteur_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
