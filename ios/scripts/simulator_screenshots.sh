#!/bin/bash
# Capture the packaged product on the hosted Mac, using its installed iOS runtime.
set -euo pipefail

output="$PWD/build/screenshots"
unzip -q build/Batteur-iOS-Simulator.zip -d "$RUNNER_TEMP/simulator-product"
app="$RUNNER_TEMP/simulator-product/Batteur.app"
./run.sh iphone --app "$app" --screenshots "$output"
./run.sh ipad --app "$app" --screenshots "$output"
