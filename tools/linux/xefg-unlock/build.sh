#!/usr/bin/env bash
# Build XeFGUnlock.asi (x86_64 Windows DLL, ASI plugin) with the MinGW-w64 cross compiler.
#
#   bash build.sh            -> writes XeFGUnlock.asi next to this script
#
# The plugin is a standalone port of OptiScaler's XeFG MFG unlock + >2X pacing patches
# (upstream commit bb1619ec, GPL-3.0). See XeFGUnlock.cpp for the OptiScaler.ini [XeFG] keys.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
CXX=${CXX:-x86_64-w64-mingw32-g++}
command -v "$CXX" >/dev/null || { echo "$CXX not found (install mingw-w64)" >&2; exit 1; }
"$CXX" -shared -std=c++17 -Os -s -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -fno-exceptions -fno-rtti \
    -static -static-libgcc -static-libstdc++ \
    -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 \
    -o "$here/XeFGUnlock.asi" "$here/XeFGUnlock.cpp"
echo "built: $here/XeFGUnlock.asi ($(stat -c%s "$here/XeFGUnlock.asi") bytes, sha256 $(sha256sum "$here/XeFGUnlock.asi" | cut -d' ' -f1))"
