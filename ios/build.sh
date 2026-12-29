#!/bin/bash
# Regenerate the project first so newly added Swift files are always included.
set -euo pipefail
cd "$(dirname "$0")"
export CPM_SOURCE_CACHE="${CPM_SOURCE_CACHE:-$PWD/build/cpm}"
(cd .. && cmake --preset ios "$@")
xcodebuild -project build/xcode/batteur.xcodeproj -scheme BatteurApp \
    -configuration Debug -destination 'generic/platform=iOS Simulator' \
    -derivedDataPath build/DerivedData CODE_SIGNING_ALLOWED=NO build
