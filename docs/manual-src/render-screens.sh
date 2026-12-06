#!/bin/sh
# Rebuilds screens.json from the firmware's own drawing code. Run from the repo root:
#   docs/manual-src/render-screens.sh
set -e
here=docs/manual-src
tmp=$(mktemp -d)
c++ -std=c++17 -O1 -Isrc/core -Isrc/core/ui -Ithird_party "$here/screens.cpp" src/core/*.cpp src/core/ui/*.cpp -o "$tmp/screens"
(cd "$tmp" && ./screens)
python3 "$here/screens_to_json.py" "$tmp" "$here/screens.json"
rm -rf "$tmp"
