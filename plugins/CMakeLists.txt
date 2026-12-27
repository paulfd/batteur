include(PluginConfig)

add_subdirectory(core)

if(BATTEUR_PLUGIN_UI)
    message(STATUS "BATTEUR_PLUGIN_UI is ON: the Visage plugin UI is planned for a follow-up step; the EditorHost seam is available in plugins/ui/.")
endif()

if(BATTEUR_LV2)
    add_subdirectory(lv2)
endif()

if(BATTEUR_CLAP)
    add_subdirectory(clap)
endif()
