#!/bin/bash
# Run from any directory. The native engine tests also work on Linux.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
python3 -B -m unittest discover -s Tests -p "test_*.py"
if [[ $(uname -s) == Darwin ]]; then
    xcrun swiftc App/Performance.swift Tests/PerformanceTests.swift -o build/PerformanceTests
    build/PerformanceTests
    echo "Swift performance controls passed"
    xcrun swiftc App/SFZImport.swift Tests/SFZImportTests.swift -o build/SFZImportTests
    build/SFZImportTests
elif command -v swiftc >/dev/null; then
    swiftc App/Performance.swift Tests/PerformanceTests.swift -o build/PerformanceTests
    build/PerformanceTests
else
    echo "Swift compiler unavailable. Running the portable engine tests only." >&2
fi
cmake -S .. -B build/native -DBATTEUR_IOS=ON -DBATTEUR_EXAMPLES=OFF -DENABLE_LTO=OFF -DCPM_SOURCE_CACHE="${CPM_SOURCE_CACHE:-$PWD/build/cpm}"
cmake --build build/native --target MobileTests --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
ctest --test-dir build/native --no-tests=error --output-on-failure
