set(BATTEUR_LV2_BUNDLE_DIR "${PROJECT_BINARY_DIR}/${PLUGIN_NAME}.lv2")

add_library(batteur_lv2 MODULE
    InlineDisplay.cpp
    InlineDisplay.h
    Lv2Entry.cpp
    Lv2Plugin.cpp
    Lv2Plugin.h
    Lv2State.cpp
    Lv2UiProtocol.h
    Lv2Uris.h
    Midnam.cpp
    Midnam.h
    ModHmi.cpp
    ModHmi.h
    Ports.h
    ttl/batteur.ttl.in
    ttl/manifest.ttl.in
    ttl/modgui.ttl.in
)
target_include_directories(batteur_lv2 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/external/ardour"
    "${CMAKE_CURRENT_SOURCE_DIR}/external/mod"
)
target_link_libraries(batteur_lv2 PRIVATE
    batteur::plugin_core
    batteur::lv2
)
set_target_properties(batteur_lv2 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "${PLUGIN_NAME}"
    LIBRARY_OUTPUT_DIRECTORY "${BATTEUR_LV2_BUNDLE_DIR}/Contents/Binary/$<0:>"
)
foreach(_config Debug Release RelWithDebInfo MinSizeRel ${CMAKE_BUILD_TYPE} ${CMAKE_CONFIGURATION_TYPES})
    string(TOUPPER "${_config}" _upper)
    set_property(TARGET batteur_lv2 PROPERTY LIBRARY_OUTPUT_DIRECTORY_${_upper} "${BATTEUR_LV2_BUNDLE_DIR}/Contents/Binary")
endforeach()
batteur_set_plugin_link_options(batteur_lv2 "${CMAKE_CURRENT_SOURCE_DIR}/lv2.version")

# Headless LV2 UI atom bridge (shared between batteur_lv2_ui and tests)
add_library(batteur_lv2_ui_bridge STATIC EXCLUDE_FROM_ALL
    Lv2UiBridge.cpp
    Lv2UiBridge.h
    Lv2UiProtocol.h
    Lv2Uris.h
    Ports.h
)
target_include_directories(batteur_lv2_ui_bridge PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(batteur_lv2_ui_bridge PRIVATE "${PROJECT_SOURCE_DIR}/plugins/ui")
target_link_libraries(batteur_lv2_ui_bridge PUBLIC batteur::plugin_core batteur::lv2)
set_target_properties(batteur_lv2_ui_bridge PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Separate Visage UI module (C++20) when BATTEUR_LV2_UI=ON and not MOD build
set(LV2_UI_LINK "")
set(LV2_UI_MANIFEST "")
if(BATTEUR_LV2_UI)
    add_library(batteur_lv2_ui MODULE Lv2Ui.cpp)
    target_link_libraries(batteur_lv2_ui PRIVATE
        batteur_lv2_ui_bridge
        batteur::ui
        batteur::lv2
    )
    set_target_properties(batteur_lv2_ui PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        PREFIX ""
        OUTPUT_NAME "${PLUGIN_NAME}_ui"
        LIBRARY_OUTPUT_DIRECTORY "${BATTEUR_LV2_BUNDLE_DIR}/Contents/Binary/$<0:>"
    )
    foreach(_config Debug Release RelWithDebInfo MinSizeRel ${CMAKE_BUILD_TYPE} ${CMAKE_CONFIGURATION_TYPES})
        string(TOUPPER "${_config}" _upper)
        set_property(TARGET batteur_lv2_ui PROPERTY LIBRARY_OUTPUT_DIRECTORY_${_upper} "${BATTEUR_LV2_BUNDLE_DIR}/Contents/Binary")
    endforeach()
    batteur_set_plugin_link_options(batteur_lv2_ui "${CMAKE_CURRENT_SOURCE_DIR}/lv2ui.version")

    if(WIN32)
        set(_lv2_ui_type "WindowsUI")
    elseif(APPLE)
        set(_lv2_ui_type "CocoaUI")
    else()
        set(_lv2_ui_type "X11UI")
    endif()
    set(LV2_UI_LINK "ui:ui <${PLUGIN_URI}#ui> ;")
    set(LV2_UI_MANIFEST "
<${PLUGIN_URI}#ui>
    a ui:${_lv2_ui_type} ;
    ui:binary <Contents/Binary/${PLUGIN_NAME}_ui${CMAKE_SHARED_MODULE_SUFFIX}> ;
    lv2:requiredFeature urid:map, ui:parent, ui:idleInterface ;
    lv2:optionalFeature ui:touch, ui:resize ;
    lv2:extensionData ui:idleInterface, ui:resize ;
    ui:portNotification [
        ui:plugin <${PLUGIN_URI}> ;
        lv2:symbol \"out\" ;
        ui:protocol atom:eventTransfer
    ] .
")
endif()

# Generate preset banks and presets from beats/*.json
file(GLOB BEAT_FILES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/beats/*.json")
list(SORT BEAT_FILES)
set(SEEN_BANKS "")
set(BEAT_BANKS "")
set(BEAT_PRESETS "")

foreach(BEAT_FILE IN LISTS BEAT_FILES)
    get_filename_component(BEAT_STEM "${BEAT_FILE}" NAME_WE)
    file(READ "${BEAT_FILE}" BEAT_JSON)
    string(JSON BEAT_GROUP ERROR_VARIABLE _group_err GET "${BEAT_JSON}" "group")
    if(_group_err OR BEAT_GROUP STREQUAL "")
        set(BEAT_GROUP "Other")
    endif()

    string(REGEX REPLACE "[^A-Za-z0-9]" "" BANK_SYMBOL "${BEAT_GROUP}")
    if(NOT BANK_SYMBOL IN_LIST SEEN_BANKS)
        list(APPEND SEEN_BANKS "${BANK_SYMBOL}")
        string(APPEND BEAT_BANKS
"<${PLUGIN_URI}#bank_${BANK_SYMBOL}>
    a pset:Bank ;
    rdfs:label \"${BEAT_GROUP}\" .

")
    endif()

    string(REGEX REPLACE "[^A-Za-z0-9]" "" BEAT_SYMBOL "${BEAT_STEM}")
    string(REPLACE " " "%20" BEAT_PATH "beats/${BEAT_STEM}.json")
    string(APPEND BEAT_PRESETS
"<${PLUGIN_URI}#${BEAT_SYMBOL}>
    a pset:Preset ;
    rdfs:label \"${BEAT_STEM}\" ;
    lv2:appliesTo <${PLUGIN_URI}> ;
    pset:bank <${PLUGIN_URI}#bank_${BANK_SYMBOL}> ;
    state:state [ <${PLUGIN_URI}:beatDescription> <${BEAT_PATH}> ] .

")
endforeach()

set(MODGUI_SEE_ALSO ", <modgui.ttl>")

file(MAKE_DIRECTORY "${BATTEUR_LV2_BUNDLE_DIR}")
configure_file(ttl/manifest.ttl.in "${BATTEUR_LV2_BUNDLE_DIR}/manifest.ttl" @ONLY)
configure_file(ttl/batteur.ttl.in "${BATTEUR_LV2_BUNDLE_DIR}/${PLUGIN_NAME}.ttl" @ONLY)
configure_file(ttl/modgui.ttl.in "${BATTEUR_LV2_BUNDLE_DIR}/modgui.ttl" @ONLY)

add_custom_command(TARGET batteur_lv2 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/modgui"
        "${BATTEUR_LV2_BUNDLE_DIR}/modgui"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/beats"
        "${BATTEUR_LV2_BUNDLE_DIR}/beats"
)

# Install bundle cleanly on all platforms
install(TARGETS batteur_lv2
    LIBRARY DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${PLUGIN_NAME}.lv2/Contents/Binary"
    RUNTIME DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${PLUGIN_NAME}.lv2/Contents/Binary"
    COMPONENT "lv2"
)
if(BATTEUR_LV2_UI)
    install(TARGETS batteur_lv2_ui
        LIBRARY DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${PLUGIN_NAME}.lv2/Contents/Binary"
        RUNTIME DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${PLUGIN_NAME}.lv2/Contents/Binary"
        COMPONENT "lv2"
    )
endif()
install(FILES
    "${BATTEUR_LV2_BUNDLE_DIR}/manifest.ttl"
    "${BATTEUR_LV2_BUNDLE_DIR}/${PLUGIN_NAME}.ttl"
    "${BATTEUR_LV2_BUNDLE_DIR}/modgui.ttl"
    DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${PLUGIN_NAME}.lv2"
    COMPONENT "lv2"
)
install(DIRECTORY
    "${CMAKE_CURRENT_SOURCE_DIR}/modgui"
    "${PROJECT_SOURCE_DIR}/beats"
    DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${PLUGIN_NAME}.lv2"
    COMPONENT "lv2"
)
