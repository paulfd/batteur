# The tools use the internal C++ API, so link the object library
# (works on all platforms, no need for exported symbols)
add_executable(batteur-serialize serialize.cpp)
target_link_libraries (batteur-serialize batteur_objects fmt::fmt)

add_executable(batteur-sty2json sty2batteur.cpp)
target_link_libraries (batteur-sty2json batteur_objects fmt::fmt)

if (NOT MSVC)
    install (TARGETS batteur-serialize batteur-sty2json
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        COMPONENT "runtime")
endif()
