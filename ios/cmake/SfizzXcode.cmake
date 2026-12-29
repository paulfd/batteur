# Xcode disambiguates duplicate basenames with hashes, but CMake's
# TARGET_OBJECTS list still passes the unqualified .o paths to libtool.
# Give each modulation source a unique translation unit in the build tree.
get_target_property(sources sfizz_core_objects SOURCES)
foreach(name IN ITEMS ADSREnvelope FlexEnvelope LFO)
    set(original "sfizz/modulations/sources/${name}.cpp")
    if(original IN_LIST sources)
        set(wrapper "${CMAKE_CURRENT_BINARY_DIR}/SfizzMod${name}.cpp")
        file(CONFIGURE OUTPUT "${wrapper}"
            CONTENT "#include \"${sfizz_SOURCE_DIR}/src/${original}\"\n")
        list(REMOVE_ITEM sources "${original}")
        list(APPEND sources "${wrapper}")
    endif()
endforeach()
set_property(TARGET sfizz_core_objects PROPERTY SOURCES "${sources}")
