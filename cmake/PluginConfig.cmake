# Shared configuration for the LV2 and CLAP plugins
# The LV2 minor version has to be incremented when adding ports; an odd minor
# or micro version denotes a development version.
set (BATTEUR_LV2_VERSION_MINOR   5)
set (BATTEUR_LV2_VERSION_MICRO   0)
set (PLUGIN_NAME                 "batteur")
set (PLUGIN_DISPLAY_NAME         "Batteur")
set (PLUGIN_COMMENT              "Backing drummer plugin")
set (PLUGIN_URI                  "https://github.com/paulfd/batteur")
set (PLUGIN_REPOSITORY           "https://github.com/paulfd/batteur")
set (PLUGIN_AUTHOR               "Paul Ferrand")
set (PLUGIN_EMAIL                "paul@ferrand.cc")
set (PLUGIN_SPDX_LICENSE_ID      "ISC")
set (PLUGIN_BUNDLE_IDENTIFIER    "cc.ferrand.batteur")

# Relative destinations are resolved against the install prefix (so --prefix works)
if (WIN32)
    set (LV2PLUGIN_INSTALL_DIR "lv2" CACHE STRING
        "Install destination for LV2 bundle [default: lv2]")
    set (CLAPPLUGIN_INSTALL_DIR "clap" CACHE STRING
        "Install destination for CLAP plugin [default: clap]")
elseif (APPLE)
    set (LV2PLUGIN_INSTALL_DIR "Library/Audio/Plug-Ins/LV2" CACHE STRING
        "Install destination for LV2 bundle [default: Library/Audio/Plug-Ins/LV2]")
    set (CLAPPLUGIN_INSTALL_DIR "Library/Audio/Plug-Ins/CLAP" CACHE STRING
        "Install destination for CLAP plugin [default: Library/Audio/Plug-Ins/CLAP]")
else()
    set (LV2PLUGIN_INSTALL_DIR "lib/lv2" CACHE STRING
        "Install destination for LV2 bundle [default: lib/lv2]")
    set (CLAPPLUGIN_INSTALL_DIR "lib/clap" CACHE STRING
        "Install destination for CLAP plugin [default: lib/clap]")
endif()
