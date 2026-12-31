project(batteur)

set(BATTEUR_TEST_SOURCES
    BehaviorT.cpp
    EdgeCasesT.cpp
    FeelT.cpp
    FilesT.cpp
    FileReadingT.cpp
    HelpersT.cpp
    PerformerT.cpp
    PlayerT.cpp
    StyFileT.cpp
    StyFixtures.cpp
    Timeline.cpp
    VariedBeatT.cpp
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
        COMMAND lv2_plugin_test "$<TARGET_FILE:batteur_lv2>" "${CMAKE_CURRENT_SOURCE_DIR}/../beats/Rock.json")
    add_test(NAME lv2_stress_test
        COMMAND lv2_stress_test "$<TARGET_FILE:batteur_lv2>"
            "${CMAKE_CURRENT_SOURCE_DIR}/../beats/Rock.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/../beats/Jazz Swing.json")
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

if(BATTEUR_LV2 OR BATTEUR_CLAP OR BATTEUR_STANDALONE)
    add_executable(ui_logic_test
        UiLogicT.cpp
        main.cpp
    )
    target_include_directories(ui_logic_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/core"
    )
    target_link_libraries(ui_logic_test PRIVATE batteur::plugin_core Catch2::Catch2)
    if(BATTEUR_STANDALONE)
        target_sources(ui_logic_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/standalone/MidiMapper.cpp")
        target_include_directories(ui_logic_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/standalone")
        target_link_libraries(ui_logic_test PRIVATE nlohmann_json::nlohmann_json)
        target_compile_definitions(ui_logic_test PRIVATE BATTEUR_TEST_MIDI_MAPPER=1)
    endif()
    add_test(NAME ui_logic_test COMMAND ui_logic_test)
    set_tests_properties(ui_logic_test PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

if(BATTEUR_LV2 AND BATTEUR_LV2_UI)
    add_executable(lv2_ui_test
        Lv2UiT.cpp
        Lv2TestHost.h
        main.cpp
    )
    target_include_directories(lv2_ui_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/lv2"
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/lv2/external/ardour"
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/lv2/external/mod"
    )
    target_link_libraries(lv2_ui_test PRIVATE
        batteur_lv2_ui_bridge
        batteur::plugin_core
        batteur::lv2
        Catch2::Catch2
        ${CMAKE_DL_LIBS}
        Threads::Threads
    )
    target_compile_definitions(lv2_ui_test PRIVATE
        "BATTEUR_LV2_PLUGIN_PATH=\"$<TARGET_FILE:batteur_lv2>\""
    )
    add_dependencies(lv2_ui_test batteur_lv2)
    add_test(NAME lv2_ui_test COMMAND lv2_ui_test)
    set_tests_properties(lv2_ui_test PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

if(BATTEUR_STANDALONE)
    add_executable(standalone_test
        StandaloneT.cpp
        main.cpp
    )
    target_include_directories(standalone_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/standalone"
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/platform"
        "${CMAKE_CURRENT_SOURCE_DIR}/../plugins/ui"
    )
    target_link_libraries(standalone_test PRIVATE
        batteur_standalone_core
        batteur::platform
        Catch2::Catch2
    )
    add_test(NAME standalone_test COMMAND standalone_test)
    set_tests_properties(standalone_test PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

