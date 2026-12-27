add_library(batteur_platform STATIC EXCLUDE_FROM_ALL
    Desktop.h
    Filesystem.h
    Settings.cpp
    Settings.h
)
add_library(batteur::platform ALIAS batteur_platform)
target_include_directories(batteur_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(batteur_platform PUBLIC nlohmann_json::nlohmann_json)
set_target_properties(batteur_platform PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(APPLE)
    target_sources(batteur_platform PRIVATE Desktop.mm)
    target_compile_options(batteur_platform PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_link_libraries(batteur_platform PRIVATE "-framework AppKit" "-framework CoreServices" "-framework Foundation")
else()
    target_sources(batteur_platform PRIVATE Desktop.cpp)
endif()

if(WIN32)
    target_link_libraries(batteur_platform PRIVATE ole32 shell32 uuid)
elseif(NOT APPLE)
    find_package(X11 REQUIRED)
    find_package(PkgConfig)
    if(PkgConfig_FOUND)
        pkg_check_modules(DBUS dbus-1)
    endif()
    if(DBUS_FOUND)
        target_sources(batteur_platform PRIVATE Portal.cpp Portal.h)
        target_compile_definitions(batteur_platform PRIVATE BATTEUR_HAS_PORTAL)
        target_include_directories(batteur_platform SYSTEM PRIVATE ${DBUS_INCLUDE_DIRS})
        target_link_libraries(batteur_platform PRIVATE X11::xcb ${CMAKE_DL_LIBS})
    else()
        message(WARNING "Without D-Bus headers (libdbus-1-dev), Linux file dialogs fall back to zenity or kdialog")
    endif()
endif()
