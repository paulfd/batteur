if(XCODE)
    include(cmake/SfizzXcode.cmake)
endif()

add_library(MobileEngine STATIC Engine/Engine.cpp)
target_include_directories(MobileEngine PUBLIC Engine PRIVATE "${PROJECT_SOURCE_DIR}/plugins/ui")
target_link_libraries(MobileEngine PRIVATE batteur::plugin_core sfizz::static)

include(cmake/Notices.cmake)

if(IOS)
    set(BATTEUR_IOS_BUNDLE_ID "cc.ferrand.batteur.ios" CACHE STRING "iOS application identifier")
    set(BATTEUR_IOS_TEAM "" CACHE STRING "Apple development team ID for automatic signing")
    set(BATTEUR_IOS_VERSION "1.0" CACHE STRING "App Store version")
    set(BATTEUR_IOS_BUILD "1" CACHE STRING "App Store build number")
    if(NOT BATTEUR_IOS_VERSION MATCHES "^[0-9]+[.][0-9]+([.][0-9]+)?$" OR
       NOT BATTEUR_IOS_BUILD MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Use a version like 1.0 or 1.0.1 and a positive integer build number")
    endif()

    enable_language(Swift OBJCXX)
    target_sources(MobileEngine PRIVATE Engine/MIDI.mm)
    set(resources App/Assets.xcassets App/PrivacyInfo.xcprivacy "${CMAKE_CURRENT_BINARY_DIR}/ThirdParty.txt")
    set_source_files_properties(${resources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    add_executable(BatteurApp MACOSX_BUNDLE ${resources}
        App/Batteur.swift App/Session.swift App/Stage.swift
        App/Connections.swift App/SFZImport.swift App/Performance.swift App/Dial.swift App/Feel.swift App/Switches.swift)
    target_link_libraries(BatteurApp PRIVATE MobileEngine "-framework CoreMIDI"
        "-framework CoreAudioKit" "-framework AVFoundation" "-framework AVKit" "-lc++")
    # Keep the C and C++ warning and architecture flags out of swiftc.
    set_target_properties(BatteurApp PROPERTIES
        COMPILE_OPTIONS ""
        OUTPUT_NAME Batteur
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/App/Info.plist"
        XCODE_GENERATE_SCHEME YES
        XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS YES
        XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT "$<IF:$<CONFIG:Debug>,dwarf,dwarf-with-dsym>"
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${BATTEUR_IOS_BUNDLE_ID}"
        XCODE_ATTRIBUTE_MARKETING_VERSION "${BATTEUR_IOS_VERSION}"
        XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "${BATTEUR_IOS_BUILD}"
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
        XCODE_ATTRIBUTE_SKIP_INSTALL NO
        XCODE_ATTRIBUTE_INSTALL_PATH "$(LOCAL_APPS_DIR)"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_SWIFT_VERSION "5.0"
        XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/Engine/MIDI.h")
    if(BATTEUR_IOS_TEAM)
        set_property(TARGET BatteurApp PROPERTY XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${BATTEUR_IOS_TEAM}")
    endif()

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
