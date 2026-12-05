#!/usr/bin/env bash
# Build the bare Blit3D example (libs/three_d/example) for the devices from
# scratch: the 32blit (STM32H750) at both of its screen sizes, and the
# Allwinner T113. Any compile or link error fails the check, including static
# data overflowing the 32blit's RAM regions. Renderer buffers are heap-allocated
# at run time, so this does not prove they fit in the 32blit's RAM.
#
#   tools/check-3d-devices.sh [build folder]
#
# Runs on x86-64 Linux or WSL. Needs cmake, make, arm-none-eabi-gcc with
# newlib/libstdc++ (or ARM_GCC_DIR=<toolchain>/bin), the T113 toolchain
# (tools/get-t113-toolchain.sh, or T113_TOOLCHAIN_DIR), and a Python with the
# 32blit tools (PYTHON, default python3). Pip3D is fetched at its pinned hash;
# set PIP3D_SOURCE and PIPCORE_SOURCE to use local checkouts instead.
set -u

sdk=$(cd "$(dirname "$0")/.." && pwd)
root=${1:-${TMPDIR:-/tmp}/blit3d-device-check}
python=${PYTHON:-python3}
[ -n "${ARM_GCC_DIR:-}" ] && export PATH="$ARM_GCC_DIR:$PATH"

common=(-G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -D32BLIT_DIR="$sdk" -DPython_EXECUTABLE="$python")
[ -n "${PIP3D_SOURCE:-}" ] && common+=(-DFETCHCONTENT_SOURCE_DIR_PIP3D="$PIP3D_SOURCE")
[ -n "${PIPCORE_SOURCE:-}" ] && common+=(-DFETCHCONTENT_SOURCE_DIR_PIPCORE="$PIPCORE_SOURCE")
[ -n "${T113_TOOLCHAIN_DIR:-}" ] && common+=(-DT113_TOOLCHAIN_DIR="$T113_TOOLCHAIN_DIR")

failed=0
build() {
  local name=$1 toolchain=$2 width=$3 height=$4
  local out="$root/$name-${width}x$height"
  rm -rf "$out"
  mkdir -p "$out"
  if cmake -S "$sdk/libs/three_d/example" -B "$out" "${common[@]}" -DCMAKE_TOOLCHAIN_FILE="$sdk/$toolchain" \
       -DBLIT3D_WIDTH="$width" -DBLIT3D_HEIGHT="$height" > "$out.log" 2>&1 &&
     cmake --build "$out" --parallel "$(nproc)" >> "$out.log" 2>&1; then
    local image
    image=$(find "$out" -maxdepth 1 \( -name '*.blit' -o -name blit_three_d_example \) -printf '%f, %s bytes' -quit)
    echo "PASS $name ${width}x$height ($image)"
  else
    echo "FAIL $name ${width}x$height (log: $out.log)"
    grep -E 'error:|Error|overflowed|will not fit' "$out.log" | sed "s|$sdk/||" | sort -u | head -20
    failed=1
  fi
}

build stm32 32blit.toolchain 160 120
build stm32 32blit.toolchain 320 240
build t113 t113.toolchain 320 240
exit $failed
