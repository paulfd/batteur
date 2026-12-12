# Development UI (BATTEUR_UI=ON): an ImGui window that plays a batteur beat
# description through an SFZ instrument (rendered by sfizz) on the default
# audio output device (miniaudio). Optional; the extra CPM dependencies are
# declared in cmake/BatteurDeps.cmake.

set (BATTEUR_UI_SOURCES
    main.cpp
    AudioEngine.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)

add_executable (batteur-ui ${BATTEUR_UI_SOURCES})

# The tool uses the internal C++ API, so link the object library
# (works on all platforms, no need for exported symbols)
target_link_libraries (batteur-ui PRIVATE
    batteur_objects
    glfw
    sfizz::sfizz
    cxxopts::cxxopts
)

target_include_directories (batteur-ui PRIVATE
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)

# miniaudio is a single-header library; the implementation is compiled
# in AudioEngine.cpp, only the include directory is needed here
target_include_directories (batteur-ui SYSTEM PRIVATE ${miniaudio_SOURCE_DIR})

find_package (Threads REQUIRED)
target_link_libraries (batteur-ui PRIVATE Threads::Threads)

if (WIN32)
    target_link_libraries (batteur-ui PRIVATE opengl32 winmm ole32 dsound uuid)
elseif (APPLE)
    target_link_libraries (batteur-ui PRIVATE
        "-framework OpenGL"
        "-framework CoreFoundation"
        "-framework CoreAudio"
        "-framework AudioUnit"
        "-framework AudioToolbox"
    )
else()
    find_package (OpenGL REQUIRED)
    target_link_libraries (batteur-ui PRIVATE OpenGL::GL ${CMAKE_DL_LIBS} m)
endif()

if (NOT MSVC)
    install (TARGETS batteur-ui
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT "runtime")
endif()
