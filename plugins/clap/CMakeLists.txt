add_library(batteur_clap_core STATIC
    ClapPlugin.cpp
    ClapPlugin.h
    Factory.cpp
    Ids.h
    Parameters.cpp
    Parameters.h
    PresetDiscovery.cpp
    PresetDiscovery.h
    Session.cpp
    Session.h
    UiQueue.h
)
target_include_directories(batteur_clap_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/plugins/ui"
)
target_link_libraries(batteur_clap_core
    PUBLIC
        batteur::plugin_core
        batteur::clap
)
target_compile_definitions(batteur_clap_core PRIVATE
    "BATTEUR_PLUGIN_VERSION=\"${PROJECT_VERSION}\""
)
set_target_properties(batteur_clap_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(BATTEUR_LTO_SUPPORTED)
    set_target_properties(batteur_clap_core PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()

if(BATTEUR_CLAP)
    add_library(batteur_clap MODULE Entry.cpp)
    target_link_libraries(batteur_clap PRIVATE batteur_clap_core)

    if(BATTEUR_CLAP_UI)
        target_sources(batteur_clap PRIVATE ClapPluginUi.cpp)
        target_compile_definitions(batteur_clap PRIVATE BATTEUR_CLAP_UI=1)
        target_link_libraries(batteur_clap PRIVATE batteur::ui)
        set_target_properties(batteur_clap PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
    endif()

    if(APPLE)
        configure_file(Info.plist.in "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
        set_target_properties(batteur_clap PROPERTIES
            BUNDLE TRUE
            BUNDLE_EXTENSION "clap"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
            OUTPUT_NAME "${PLUGIN_NAME}"
            LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
        )
        foreach(_config Debug Release RelWithDebInfo MinSizeRel ${CMAKE_BUILD_TYPE} ${CMAKE_CONFIGURATION_TYPES})
            string(TOUPPER "${_config}" _upper)
            set_property(TARGET batteur_clap PROPERTY LIBRARY_OUTPUT_DIRECTORY_${_upper} "${PROJECT_BINARY_DIR}")
        endforeach()
    else()
        set_target_properties(batteur_clap PROPERTIES
            PREFIX ""
            OUTPUT_NAME "${PLUGIN_NAME}"
            SUFFIX ".clap"
            LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
            RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
        )
        foreach(_config Debug Release RelWithDebInfo MinSizeRel ${CMAKE_BUILD_TYPE} ${CMAKE_CONFIGURATION_TYPES})
            string(TOUPPER "${_config}" _upper)
            set_property(TARGET batteur_clap PROPERTY LIBRARY_OUTPUT_DIRECTORY_${_upper} "${PROJECT_BINARY_DIR}")
            set_property(TARGET batteur_clap PROPERTY RUNTIME_OUTPUT_DIRECTORY_${_upper} "${PROJECT_BINARY_DIR}")
        endforeach()
    endif()

    batteur_set_plugin_link_options(batteur_clap "${CMAKE_CURRENT_SOURCE_DIR}/clap.version")

    if(APPLE)
        install(TARGETS batteur_clap
            BUNDLE DESTINATION "${CLAPPLUGIN_INSTALL_DIR}"
            COMPONENT "clap"
        )
    else()
        install(TARGETS batteur_clap
            LIBRARY DESTINATION "${CLAPPLUGIN_INSTALL_DIR}"
            RUNTIME DESTINATION "${CLAPPLUGIN_INSTALL_DIR}"
            COMPONENT "clap"
        )
    endif()
endif()
