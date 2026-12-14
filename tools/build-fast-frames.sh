#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
component_dir="$project_dir/components/yierbubu"
build_dir=${TMPDIR:-/tmp}/yierbubu-host-test
mkdir -p "$build_dir"
c++ -std=c++17 -O2 -I"$project_dir/tests/stubs" -I"$component_dir" \
  "$project_dir/tools/build_fast_frames.cpp" "$component_dir/canvas2d.cpp" \
  "$component_dir/orig_bear.cpp" "$component_dir/orig_devices.cpp" "$component_dir/pet_logic.cpp" \
  "$component_dir/pet_sprites.cpp" -lz -o "$build_dir/build_fast_frames"
"$build_dir/build_fast_frames" "$project_dir/assets/assets.bin" "$project_dir/assets/fast_frames.bin"
