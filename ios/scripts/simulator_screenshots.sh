#!/bin/bash
# Capture the packaged product on the hosted Mac, using its installed iOS runtime.
set -euo pipefail

output="$PWD/build/screenshots"
mkdir -p "$output"
unzip -q build/Batteur-iOS-Simulator.zip -d "$RUNNER_TEMP/simulator-product"
app="$RUNNER_TEMP/simulator-product/Batteur.app"
./run.sh iphone --app "$app" --screenshot "$output/iPhone.png"
./run.sh iphone --app "$app" --audio-midi --screenshot "$output/iPhone-Audio-MIDI.png"
./run.sh ipad --app "$app" --screenshot "$output/iPad.png"
./run.sh ipad --landscape --app "$app" --screenshot "$output/iPad-Landscape.png"
