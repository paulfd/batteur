set(BUNDLED_BEATS_CPP "${CMAKE_CURRENT_BINARY_DIR}/BundledBeatsData.cpp")
file(GLOB BUNDLED_BEAT_FILES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/beats/*.json")

add_custom_command(
    OUTPUT "${BUNDLED_BEATS_CPP}"
    COMMAND "${CMAKE_COMMAND}"
        "-DBEATS_DIR=${PROJECT_SOURCE_DIR}/beats"
        "-DOUTPUT_FILE=${BUNDLED_BEATS_CPP}"
        -P "${PROJECT_SOURCE_DIR}/cmake/EmbedBeats.cmake"
    DEPENDS ${BUNDLED_BEAT_FILES} "${PROJECT_SOURCE_DIR}/cmake/EmbedBeats.cmake"
    COMMENT "Embedding bundled beats into BundledBeatsData.cpp"
    VERBATIM
)

add_library(batteur_plugin_core STATIC
    BundledBeats.h
    "${BUNDLED_BEATS_CPP}"
    Core.cpp
    Core.h
    GmDrumNames.h
    Host.h
    RetireQueue.h
    Types.h
)
add_library(batteur::plugin_core ALIAS batteur_plugin_core)
target_include_directories(batteur_plugin_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(batteur_plugin_core PUBLIC batteur_objects)
set_target_properties(batteur_plugin_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(BATTEUR_LTO_SUPPORTED)
    set_target_properties(batteur_plugin_core PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()
