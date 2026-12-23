# Configuration for this plugin
# TODO: generate version from git
# The minor version has to be incremented when adding ports; an odd minor or
# micro version denotes a development version
set (LV2PLUGIN_VERSION_MINOR   2)
set (LV2PLUGIN_VERSION_MICRO   1)
set (LV2PLUGIN_NAME            "batteur")
set (LV2PLUGIN_COMMENT         "Backing drummer plugin")
set (LV2PLUGIN_URI             "https://github.com/paulfd/batteur")
set (LV2PLUGIN_REPOSITORY      "https://github.com/paulfd/batteur")
set (LV2PLUGIN_AUTHOR          "Paul Ferrand")
set (LV2PLUGIN_EMAIL           "paul@ferrand.cc")
set (LV2PLUGIN_SPDX_LICENSE_ID "ISC")

# Relative destinations are resolved against the install prefix (so --prefix works)
if (MSVC)
    set (LV2PLUGIN_INSTALL_DIR "lv2" CACHE STRING
    "Install destination for LV2 bundle [default: lv2]")
else()
    set (LV2PLUGIN_INSTALL_DIR "lib/lv2" CACHE STRING
    "Install destination for LV2 bundle [default: lib/lv2]")
endif()
