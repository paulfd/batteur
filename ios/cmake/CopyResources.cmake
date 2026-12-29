# Xcode expands the platform-specific destination at build time. In particular,
# Debug-iphoneos and Debug-iphonesimulator may exist in the same build tree.
if("$ENV{TARGET_BUILD_DIR}" STREQUAL "" OR "$ENV{UNLOCALIZED_RESOURCES_FOLDER_PATH}" STREQUAL "")
    message(FATAL_ERROR "Xcode did not supply a bundle resources destination")
endif()
set(resources "$ENV{TARGET_BUILD_DIR}/$ENV{UNLOCALIZED_RESOURCES_FOLDER_PATH}")
file(COPY "${batteur_SOURCE_DIR}/web/site/kits" DESTINATION "${resources}")
file(COPY_FILE "${batteur_SOURCE_DIR}/LICENSE.md" "${resources}/Batteur.txt" ONLY_IF_DIFFERENT)
file(COPY_FILE "${sfizz_SOURCE_DIR}/LICENSE" "${resources}/sfizz.txt" ONLY_IF_DIFFERENT)
set(fonts "${batteur_SOURCE_DIR}/plugins/ui/resources")
file(COPY "${fonts}/InstrumentSans-Regular.ttf" "${fonts}/InstrumentSans-SemiBold.ttf"
    "${fonts}/OFL-instrument-sans.txt" DESTINATION "${resources}")
