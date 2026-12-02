#!/usr/bin/env bash
set -euo pipefail

ROOT="/home/ipoleksenko/Project/IPO_OS_Software"
FF="$ROOT/ports/build/firefox-128.5.0"
PY311="/home/ipoleksenko/.local/share/uv/python/cpython-3.11.18-linux-x86_64-gnu/bin/python3.11"

mkdir -p /tmp/py311_lib
ln -sf /usr/lib/llvm-21/lib/libclang-21.so.1 /tmp/py311_lib/libclang.so

export CARGO_BUILD_JOBS=1
export MOZ_PARALLEL_BUILD=2
export PATH="/home/ipoleksenko/.local/bin:/home/ipoleksenko/.cargo/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"

cd "$FF"
set +o pipefail
"$PY311" ./mach build -j2 2>&1 | awk '{if (length($0) > 300) print substr($0, 1, 200) "...[cut]"; else print $0; fflush()}' > "$ROOT/ports/ff_build.log"
RC=${PIPESTATUS[0]}
echo "FF_EXIT=$RC" >> "$ROOT/ports/ff_build.log"
exit "$RC"
