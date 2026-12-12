# The tool uses the internal C++ API, so link the object library
# (works on all platforms, no need for exported symbols)
add_executable(batteur-serialize serialize.cpp)
target_link_libraries (batteur-serialize batteur_objects fmt::fmt)

if (NOT MSVC)
    install (TARGETS batteur-serialize
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        COMPONENT "runtime")
endif()
