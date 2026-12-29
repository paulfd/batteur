if(XCODE)
    include(cmake/SfizzXcode.cmake)
endif()

add_library(MobileEngine STATIC Engine/Engine.cpp)
target_include_directories(MobileEngine PUBLIC Engine PRIVATE "${PROJECT_SOURCE_DIR}/plugins/ui")
target_link_libraries(MobileEngine PRIVATE batteur::plugin_core sfizz::static)

if(IOS)
    enable_language(Swift OBJCXX)
    target_sources(MobileEngine PRIVATE Engine/MIDI.mm)
    set_source_files_properties(App/Assets.xcassets PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    add_executable(BatteurApp MACOSX_BUNDLE App/Assets.xcassets
        App/Batteur.swift App/Session.swift App/Stage.swift
        App/Connections.swift App/SFZImport.swift App/Performance.swift App/Dial.swift App/Switches.swift)
    target_link_libraries(BatteurApp PRIVATE MobileEngine "-framework CoreMIDI"
        "-framework CoreAudioKit" "-framework AVFoundation" "-framework AVKit" "-lc++")
    # Keep the C and C++ warning and architecture flags out of swiftc.
    set_target_properties(BatteurApp PROPERTIES
        COMPILE_OPTIONS ""
        OUTPUT_NAME Batteur
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/App/Info.plist"
        XCODE_GENERATE_SCHEME YES
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.paulfd.batteur"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_SWIFT_VERSION "5.0"
        XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/Engine/MIDI.h")
    add_custom_command(TARGET BatteurApp POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-Dbatteur_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-Dsfizz_SOURCE_DIR=${sfizz_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyResources.cmake"
        VERBATIM)
else()
    add_executable(MobileTests Tests/Smoke.cpp)
    target_link_libraries(MobileTests PRIVATE MobileEngine)
    add_test(NAME MobilePlayback COMMAND MobileTests
        "${PROJECT_SOURCE_DIR}/web/site/kits" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/SinglePart.json")
endif()
