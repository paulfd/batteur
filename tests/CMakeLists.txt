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

if(BATTEUR_LV2 OR BATTEUR_CLAP)
    add_executable(plugin_core_test
        PluginCoreT.cpp
        main.cpp
    )
    target_link_libraries(plugin_core_test PRIVATE batteur::plugin_core Catch2::Catch2)
    add_test(NAME plugin_core_test COMMAND plugin_core_test)
    set_tests_properties(plugin_core_test PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

if(BATTEUR_LV2)
    find_package(Threads REQUIRED)
    foreach(_lv2_test lv2_plugin_test lv2_stress_test)
        if(_lv2_test STREQUAL "lv2_plugin_test")
            set(_src Lv2PluginT.cpp)
        else()
            set(_src Lv2StressT.cpp)
        endif()
        add_executable(${_lv2_test} "${_src}" Lv2TestHost.h)
        target_include_directories(${_lv2_test} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/lv2"
            "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/lv2/external/ardour"
            "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/lv2/external/mod"
        )
        target_link_libraries(${_lv2_test} PRIVATE
            batteur::plugin_core
            batteur::lv2
            ${CMAKE_DL_LIBS}
            Threads::Threads
        )
        add_dependencies(${_lv2_test} batteur_lv2)
    endforeach()

    add_test(NAME lv2_plugin_test
        COMMAND lv2_plugin_test "$<TARGET_FILE:batteur_lv2>" "${CMAKE_CURRENT_SOURCE_DIR}/../beats/Rock Driving.json")
    add_test(NAME lv2_stress_test
        COMMAND lv2_stress_test "$<TARGET_FILE:batteur_lv2>"
            "${CMAKE_CURRENT_SOURCE_DIR}/../beats/Rock Driving.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/../beats/Jazz Ballad.json")
endif()

if(BATTEUR_CLAP)
    add_executable(clap_plugin_test
        ClapPluginT.cpp
        main.cpp
    )
    target_include_directories(clap_plugin_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/clap")
    target_link_libraries(clap_plugin_test PRIVATE batteur_clap_core Catch2::Catch2)
    add_test(NAME clap_plugin_test COMMAND clap_plugin_test)
    set_tests_properties(clap_plugin_test PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
