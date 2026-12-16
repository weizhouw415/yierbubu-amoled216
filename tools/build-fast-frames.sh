#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
component_dir="$project_dir/components/yierbubu"
build_dir=${TMPDIR:-/tmp}/yierbubu-host-test
capture_dir=${YIERBUBU_CAPTURE_DIR:-"$project_dir/../board-projects/board_apps/assets/idle"}
mkdir -p "$build_dir"
if [ ! -d "$capture_dir" ]; then
  echo "Missing original captured frames: $capture_dir (set YIERBUBU_CAPTURE_DIR)" >&2
  exit 1
fi
for source in build_fast_frames build_capture_backgrounds; do
  c++ -std=c++17 -O2 -I"$project_dir/tests/stubs" -I"$component_dir" \
    "$project_dir/tools/$source.cpp" "$component_dir/canvas2d.cpp" \
    "$component_dir/orig_bear.cpp" "$component_dir/orig_devices.cpp" "$component_dir/pet_logic.cpp" \
    "$component_dir/pet_sprites.cpp" -lz -o "$build_dir/$source"
done
"$build_dir/build_fast_frames" "$project_dir/assets/assets.bin" "$build_dir/base_frames.bin"
"$build_dir/build_capture_backgrounds" "$project_dir/assets/assets.bin" "$build_dir"
python3 "$project_dir/tools/pack_capture_frames.py" "$build_dir/base_frames.bin" "$capture_dir" \
  "$build_dir" "$project_dir/assets/fast_frames_hd.bin"
