# Render demo (BATTEUR_RENDER=ON): plays a batteur beat description through an
# SFZ instrument (rendered by sfizz) into a WAV file. Optional; the extra CPM
# dependencies are declared in cmake/BatteurDeps.cmake.

add_executable (batteur-render
    main.cpp
    Performer.cpp
)

# The tool uses the internal C++ API, so link the object library
# (works on all platforms, no need for exported symbols)
target_link_libraries (batteur-render PRIVATE
    batteur_objects
    sfizz::static
    cxxopts::cxxopts
)

# miniaudio is a single-header library, used here for its WAV encoder
target_include_directories (batteur-render SYSTEM PRIVATE ${miniaudio_SOURCE_DIR})

find_package (Threads REQUIRED)
target_link_libraries (batteur-render PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

if (NOT MSVC)
    install (TARGETS batteur-render
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT "runtime")
endif()
