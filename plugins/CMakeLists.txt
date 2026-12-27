include(PluginConfig)

add_subdirectory(core)

if(BATTEUR_BUILD_EDITOR OR BATTEUR_STANDALONE)
    add_subdirectory(platform)
endif()

if(BATTEUR_BUILD_EDITOR)
    add_subdirectory(ui)
endif()

if(BATTEUR_LV2)
    add_subdirectory(lv2)
endif()

if(BATTEUR_BUILD_CLAP_CORE)
    add_subdirectory(clap)
endif()

if(BATTEUR_STANDALONE)
    add_subdirectory(standalone)
endif()
