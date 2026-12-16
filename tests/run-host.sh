#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
component_dir="$project_dir/components/yierbubu"
build_dir=${TMPDIR:-/tmp}/yierbubu-host-test
mkdir -p "$build_dir"
c++ -std=c++17 -O2 -Wall -Wextra -I"$project_dir/tests/stubs" -I"$component_dir" \
  "$project_dir/tests/render_smoke.cpp" "$component_dir/canvas2d.cpp" \
  "$component_dir/orig_bear.cpp" "$component_dir/orig_devices.cpp" "$component_dir/pet_logic.cpp" \
  -o "$build_dir/render_smoke"
"$build_dir/render_smoke"
c++ -std=c++17 -O2 -Wall -Wextra -I"$component_dir" \
  "$project_dir/tests/assets_check.cpp" -o "$build_dir/assets_check"
"$build_dir/assets_check" "$project_dir/assets/assets.bin"
c++ -std=c++17 -O2 -Wall -Wextra -I"$project_dir/tests/stubs" -I"$component_dir" \
  "$project_dir/tests/sprite_blit_test.cpp" "$component_dir/pet_sprites.cpp" -lz \
  -o "$build_dir/sprite_blit_test"
"$build_dir/sprite_blit_test"
if [ -f "$project_dir/assets/fast_frames.bin" ]; then
  python3 "$project_dir/tests/check_fast_frames.py" \
    "$project_dir/assets/assets.bin" "$project_dir/assets/fast_frames.bin"
fi

if [ -f "$project_dir/assets/fast_frames_hd.bin" ]; then
  c++ -std=c++17 -O2 -I"$project_dir/tests/stubs" -I"$component_dir" \
    "$project_dir/tests/fast_pack_test.cpp" "$component_dir/pet_sprites.cpp" -lz \
    -o "$build_dir/fast_pack_test"
  "$build_dir/fast_pack_test" "$project_dir/assets/fast_frames_hd.bin"
fi

c++ -std=c++17 -O2 -Wall -Wextra -I"$component_dir" "$project_dir/tests/screen_idle_test.cpp" -o "$build_dir/screen_idle_test"
"$build_dir/screen_idle_test"
