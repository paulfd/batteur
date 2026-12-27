include(PluginConfig)

add_subdirectory(core)

if(BATTEUR_LV2)
    add_subdirectory(lv2)
endif()

if(BATTEUR_CLAP)
    add_subdirectory(clap)
endif()
