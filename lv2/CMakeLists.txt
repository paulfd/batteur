set (LV2PLUGIN_PRJ_NAME "${PROJECT_NAME}_lv2")

# Set the build directory as <build_dir>/lv2/<plugin_name>.lv2/
set (PROJECT_BINARY_DIR "${PROJECT_BINARY_DIR}/${PROJECT_NAME}.lv2")

# LV2 plugin specific settings
include (LV2Config)

# Keep non build turtle files in IDE
set (LV2PLUGIN_TTL_SRC_FILES
    manifest.ttl.in
    ${PROJECT_NAME}.ttl.in
)
# The plug-in bundle is self-contained: it embeds the C wrapper and the
# internal objects rather than linking the (possibly shared) library
add_library (${LV2PLUGIN_PRJ_NAME} MODULE ${PROJECT_NAME}.c ${PROJECT_SOURCE_DIR}/src/wrapper.cpp ${LV2PLUGIN_TTL_SRC_FILES})
target_link_libraries (${LV2PLUGIN_PRJ_NAME} batteur_objects)
target_include_directories(${LV2PLUGIN_PRJ_NAME} PRIVATE .)

# Explicitely strip all symbols on Linux but lv2_descriptor()
# MacOS linker does not support this apparently https://bugs.webkit.org/show_bug.cgi?id=144555
if (${CMAKE_SYSTEM_NAME} MATCHES "Linux")
    file(COPY lv2.version DESTINATION ${CMAKE_BINARY_DIR}/lv2)
    target_link_libraries(${LV2PLUGIN_PRJ_NAME} "-Wl,--version-script=${CMAKE_BINARY_DIR}/lv2/lv2.version")
endif()
if (MINGW)
    set_target_properties (${LV2PLUGIN_PRJ_NAME} PROPERTIES LINK_FLAGS "-static")
endif()

# Remove the "lib" prefix, rename the target name and build it in the .lv build dir
# <build_dir>/lv2/<plugin_name>_lv2.<ext> to
# <build_dir>/lv2/<plugin_name>.lv2/<plugin_name>.<ext>
set_target_properties (${LV2PLUGIN_PRJ_NAME} PROPERTIES PREFIX "")
set_target_properties (${LV2PLUGIN_PRJ_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")
set_target_properties (${LV2PLUGIN_PRJ_NAME} PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")

# Every beat in the beats directory is a preset, named after its file
file (GLOB BEAT_FILES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/beats/*.json")
list (SORT BEAT_FILES)
set (BEAT_PRESETS "")
foreach (BEAT_FILE IN LISTS BEAT_FILES)
    get_filename_component (BEAT_NAME "${BEAT_FILE}" NAME_WE)
    string (REPLACE " " "" BEAT_SYMBOL "${BEAT_NAME}")
    string (REPLACE " " "%20" BEAT_PATH "beats/${BEAT_NAME}.json")
    string (APPEND BEAT_PRESETS
"  <${LV2PLUGIN_URI}#${BEAT_SYMBOL}>
  a pset:Preset ;
  rdfs:label \"${BEAT_NAME}\" ;
  lv2:appliesTo <${LV2PLUGIN_URI}> ;
  state:state [ <https://github.com/paulfd/batteur:beatDescription> <${BEAT_PATH}> ].

")
endforeach()

# Generate *.ttl files from *.in sources,
# create the destination directory if it doesn't exists and copy needed files
file (MAKE_DIRECTORY ${PROJECT_BINARY_DIR})
configure_file (manifest.ttl.in ${PROJECT_BINARY_DIR}/manifest.ttl)
configure_file (${PROJECT_NAME}.ttl.in ${PROJECT_BINARY_DIR}/${PROJECT_NAME}.ttl)
configure_file (modgui.ttl.in ${PROJECT_BINARY_DIR}/modgui.ttl)
add_custom_command(TARGET ${LV2PLUGIN_PRJ_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/lv2/modgui"
        "${PROJECT_BINARY_DIR}/modgui"
)

add_custom_command(TARGET ${LV2PLUGIN_PRJ_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/beats"
        "${PROJECT_BINARY_DIR}/beats"
)

# Installation
if (NOT MSVC)
    install (TARGETS ${LV2PLUGIN_PRJ_NAME}
        LIBRARY DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${LV2PLUGIN_NAME}.lv2"
        COMPONENT "lv2")
    install (FILES
        "${PROJECT_BINARY_DIR}/manifest.ttl"
        "${PROJECT_BINARY_DIR}/${PROJECT_NAME}.ttl"
        "${PROJECT_BINARY_DIR}/modgui.ttl"
        DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${LV2PLUGIN_NAME}.lv2")
    install (DIRECTORY
        "${PROJECT_SOURCE_DIR}/lv2/modgui"
        "${PROJECT_SOURCE_DIR}/beats"
        DESTINATION "${LV2PLUGIN_INSTALL_DIR}/${LV2PLUGIN_NAME}.lv2")
endif()