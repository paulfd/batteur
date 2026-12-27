add_library(batteur_miniaudio STATIC EXCLUDE_FROM_ALL
    miniaudio.c
    miniaudio_config.h
)
target_include_directories(batteur_miniaudio SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${miniaudio_SOURCE_DIR}"
)
find_package(Threads REQUIRED)
target_link_libraries(batteur_miniaudio PUBLIC Threads::Threads)
if(UNIX AND NOT APPLE)
    target_link_libraries(batteur_miniaudio PUBLIC ${CMAKE_DL_LIBS} m)
endif()
if(APPLE)
    target_link_libraries(batteur_miniaudio PUBLIC
        "-framework CoreAudio"
        "-framework AudioToolbox"
        "-framework CoreFoundation"
    )
endif()
set_target_properties(batteur_miniaudio PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(batteur_libremidi INTERFACE)
target_include_directories(batteur_libremidi SYSTEM INTERFACE "${libremidi_SOURCE_DIR}/include")
target_compile_definitions(batteur_libremidi INTERFACE LIBREMIDI_HEADER_ONLY=1)
if(WIN32)
    target_compile_definitions(batteur_libremidi INTERFACE LIBREMIDI_WINMM=1)
    target_link_libraries(batteur_libremidi INTERFACE winmm)
elseif(APPLE)
    target_compile_definitions(batteur_libremidi INTERFACE LIBREMIDI_COREMIDI=1)
    target_link_libraries(batteur_libremidi INTERFACE
        "-framework CoreMIDI"
        "-framework CoreFoundation"
    )
else()
    find_package(ALSA)
    if(ALSA_FOUND)
        target_compile_definitions(batteur_libremidi INTERFACE LIBREMIDI_ALSA=1)
        target_include_directories(batteur_libremidi SYSTEM INTERFACE ${ALSA_INCLUDE_DIRS})
        target_link_libraries(batteur_libremidi INTERFACE ${CMAKE_DL_LIBS})
    else()
        message(WARNING "ALSA development files not found; MIDI hardware input will be disabled in standalone")
    endif()
endif()

add_library(batteur_standalone_core STATIC EXCLUDE_FROM_ALL
    App.cpp
    App.h
    Audio.cpp
    Audio.h
    KitManager.cpp
    KitManager.h
    Midi.cpp
    Midi.h
    MidiMapper.cpp
    MidiMapper.h
)
target_include_directories(batteur_standalone_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(batteur_standalone_core
    PUBLIC
        batteur_clap_core
        sfizz::static
    PRIVATE
        batteur::platform
        batteur_libremidi
        batteur_miniaudio
)
target_compile_definitions(batteur_standalone_core PRIVATE
    "BATTEUR_PLUGIN_VERSION=\"${PROJECT_VERSION}\""
    "BATTEUR_SOURCE_KITS_DIR=\"${PROJECT_SOURCE_DIR}/web/site/kits\""
)
set_target_properties(batteur_standalone_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

add_executable(batteur_standalone
    Platform.h
    main.cpp
)
if(APPLE)
    target_sources(batteur_standalone PRIVATE Platform.mm)
    target_compile_options(batteur_standalone PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_link_libraries(batteur_standalone PRIVATE "-framework AppKit" "-framework Foundation")
else()
    target_sources(batteur_standalone PRIVATE Platform.cpp)
    if(UNIX)
        find_package(X11 REQUIRED)
        target_link_libraries(batteur_standalone PRIVATE X11::X11)
    endif()
endif()

target_link_libraries(batteur_standalone PRIVATE
    batteur_standalone_core
    batteur::ui
    batteur::platform
    cxxopts::cxxopts
)
target_compile_definitions(batteur_standalone PRIVATE
    "BATTEUR_PLUGIN_VERSION=\"${PROJECT_VERSION}\""
)
set_target_properties(batteur_standalone PROPERTIES
    OUTPUT_NAME "batteur"
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(APPLE)
    set_target_properties(batteur_standalone PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "batteur"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.github.paulfd.batteur"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
    )
    add_custom_command(TARGET batteur_standalone POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${PROJECT_SOURCE_DIR}/web/site/kits"
            "$<TARGET_BUNDLE_CONTENT_DIR:batteur_standalone>/Resources/kits"
        COMMENT "Copying bundled SFZ drum kits into app bundle"
    )
else()
    set_target_properties(batteur_standalone PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
    )
    if(WIN32)
        set_target_properties(batteur_standalone PROPERTIES WIN32_EXECUTABLE TRUE)
    endif()
    add_custom_command(TARGET batteur_standalone POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${PROJECT_SOURCE_DIR}/web/site/kits"
            "$<TARGET_FILE_DIR:batteur_standalone>/kits"
        COMMENT "Copying bundled SFZ drum kits next to standalone binary"
    )
endif()

foreach(_config Debug Release RelWithDebInfo MinSizeRel ${CMAKE_BUILD_TYPE} ${CMAKE_CONFIGURATION_TYPES})
    string(TOUPPER "${_config}" _upper)
    set_property(TARGET batteur_standalone PROPERTY RUNTIME_OUTPUT_DIRECTORY_${_upper} "${PROJECT_BINARY_DIR}")
endforeach()

batteur_set_plugin_link_options(batteur_standalone)

include(GNUInstallDirs)
if(APPLE)
    install(TARGETS batteur_standalone BUNDLE DESTINATION "/Applications" COMPONENT "standalone")
else()
    install(TARGETS batteur_standalone RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT "standalone")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/web/site/kits" DESTINATION "${CMAKE_INSTALL_DATADIR}/batteur" COMPONENT "standalone")
endif()
