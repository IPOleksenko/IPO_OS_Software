#!/usr/bin/env bash
set -euo pipefail

ROOT="/home/ipoleksenko/Project/IPO_OS_Software"
FF="$ROOT/ports/build/firefox-128.5.0"
OBJ="$FF/obj-x86_64-unknown-linux-musl"
STRIP_BIN="$ROOT/toolchain_x86_64/bin/x86_64-linux-strip"

make -C "$OBJ/toolkit/xre" -j"$(nproc)"
make -C "$OBJ/toolkit/library" -j"$(nproc)"

$STRIP_BIN --strip-unneeded -o "$ROOT/ports/ff_rootfs/applications/ff/libxul.so" "$OBJ/dist/bin/libxul.so"
python3 "$ROOT/tools/disk_editor.py" -i "$ROOT/ports/ff_disk.img" put "$ROOT/ports/ff_rootfs/applications/ff/libxul.so" /applications/ff/libxul.so
"$ROOT/scripts/stage_firefox_disk.sh"
