#!/bin/bash
# Build and check a device archive. Distribution is a separate step in Organizer.
set -euo pipefail
cd "$(dirname "$0")"
export CPM_SOURCE_CACHE="${CPM_SOURCE_CACHE:-$PWD/build/cpm}"
name=Batteur
signing=(-allowProvisioningUpdates)
if [[ ${1:-} == --unsigned ]]; then
    shift
    name=Batteur-unsigned
    signing=(CODE_SIGNING_ALLOWED=NO)
fi
(cd .. && cmake --preset ios "$@")
if [[ $name == Batteur ]] && ! grep -Eq '^BATTEUR_IOS_TEAM:STRING=.+' build/xcode/CMakeCache.txt; then
    echo "Supply -DBATTEUR_IOS_TEAM=YOUR_TEAM_ID or use ./ios/archive.sh --unsigned for a local check." >&2
    exit 1
fi

archive="$PWD/build/archives/$name-$(date +%Y%m%d-%H%M%S).xcarchive"
mkdir -p build/archives
xcodebuild -project build/xcode/batteur.xcodeproj -scheme BatteurApp \
    -configuration Release -destination 'generic/platform=iOS' \
    -derivedDataPath build/DerivedData -archivePath "$archive" "${signing[@]}" archive
python3 -B scripts/verify_archive.py "$archive" build/xcode/CMakeCache.txt
if [[ $name == Batteur ]]; then
    codesign --verify --deep --strict --verbose=2 "$archive/Products/Applications/Batteur.app"
fi
echo "Archive checked at $archive"
