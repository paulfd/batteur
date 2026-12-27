set(BATTEUR_UI_RESOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/InstrumentSans-Regular.ttf"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/InstrumentSans-Medium.ttf"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/InstrumentSans-SemiBold.ttf"
)
add_embedded_resources(batteur_ui_resources "batteur_ui_resources.h" "resources" "${BATTEUR_UI_RESOURCES}")

find_package(Threads REQUIRED)
add_library(batteur_ui STATIC EXCLUDE_FROM_ALL
    BeatBrowser.cpp
    BeatBrowser.h
    Dial.cpp
    Dial.h
    DialModel.h
    Editor.cpp
    Editor.h
    EditorHost.h
    GestureLogic.h
    NowPanel.cpp
    NowPanel.h
    Panels.cpp
    Panels.h
    StandaloneSettings.h
    SwitchBar.cpp
    SwitchBar.h
    TapTempo.h
    Theme.h
    Widgets.cpp
    Widgets.h
)
add_library(batteur::ui ALIAS batteur_ui)
set_target_properties(batteur_ui PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(batteur_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(batteur_ui SYSTEM PRIVATE "${visage_SOURCE_DIR}/visage_graphics/third_party")
target_link_libraries(batteur_ui
    PUBLIC
        batteur::plugin_core
    PRIVATE
        batteur::platform
        batteur_ui_resources
        visage
        Threads::Threads
)
