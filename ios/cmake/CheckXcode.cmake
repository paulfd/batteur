# Detect an incomplete Xcode installation before project() probes the compilers.
execute_process(COMMAND xcodebuild -checkFirstLaunchStatus
    RESULT_VARIABLE first_launch OUTPUT_QUIET ERROR_VARIABLE xcode_error)
if(NOT first_launch EQUAL 0)
    message(FATAL_ERROR
        "Xcode setup is incomplete. Open the full Xcode app and finish installing "
        "its components, or run 'sudo xcodebuild -runFirstLaunch'. "
        "Then retry 'cmake --fresh --preset ios'.\n${xcode_error}")
endif()
