#!/usr/bin/env bash
set -euo pipefail

SMP_VAL="${1:-1}"
ROOT="/home/ipoleksenko/Project/IPO_OS_Software"
DISK="/home/ipoleksenko/Project/IPO_OS/build/disks/disk.img"
WIN_ART="/mnt/c/Users/IPOleksenko/.gemini/antigravity/brain/1f44c883-da47-41f8-b4ac-bfb4fb028287"

cp /mnt/d/Projects/Project/IPO_OS_Software/drivers/posix.c "$ROOT/drivers/posix.c"
cp /mnt/d/Projects/Project/IPO_OS_Software/ports/ipo_wayland/ipo_wayland.c "$ROOT/ports/ipo_wayland/ipo_wayland.c"

cd "$ROOT"
make drivers

# Rebuild libipo_wayland_host.so
source "$ROOT/ports/env_x86_64.sh"
cd "$ROOT/ports/ipo_wayland"
$CC -shared -fPIC -O2 -I"$PREFIX/include" ipo_wayland.c xdg-shell-protocol.c \
  -L"$PREFIX/lib" -lwayland-server -lpthread -o "$PREFIX/lib/libipo_wayland_host.so"
$STRIP --strip-unneeded "$PREFIX/lib/libipo_wayland_host.so"

# Upload updated posix driver, libipo_wayland_host.so, and XKB data
python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$ROOT/build/drivers/posix" /drivers/posix
python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$PREFIX/lib/libipo_wayland_host.so" /usr/lib/libipo_wayland_host.so

if [ "${UPLOAD_XKB:-0}" = "1" ]; then
  rm -rf /tmp/xkb_stage
  mkdir -p /tmp/xkb_stage/usr/share/X11
  cp -rL /usr/share/X11/xkb /tmp/xkb_stage/usr/share/X11/xkb
  python3 "$ROOT/ports/upload_tree.py" "$DISK" /tmp/xkb_stage
fi

if [ "${UPLOAD_ICONS:-0}" = "1" ]; then
  rm -rf /tmp/icon_stage
  mkdir -p /tmp/icon_stage/usr/share/icons/Adwaita/cursors /tmp/icon_stage/usr/share/icons/default
  cp -L /usr/share/icons/Adwaita/cursors/* /tmp/icon_stage/usr/share/icons/Adwaita/cursors/
  cat > /tmp/icon_stage/usr/share/icons/default/index.theme << 'EOF'
[Icon Theme]
Inherits=Adwaita
EOF
  cat > /tmp/icon_stage/usr/share/icons/Adwaita/index.theme << 'EOF'
[Icon Theme]
Name=Adwaita
Directories=cursors
[cursors]
Size=24
EOF
  python3 "$ROOT/ports/upload_tree.py" "$DISK" /tmp/icon_stage
fi

LOG="$ROOT/ports/qemu_gtk_test.log"
MON="/tmp/qmon_gtk_test.sock"
INPIPE="/tmp/qser_in_gtk"
rm -f "$LOG" "$MON" "$INPIPE" /tmp/gtk_snap.ppm
mkfifo "$INPIPE"

qemu-system-x86_64 \
  -M pc -cpu qemu64,+rdrand -smp "$SMP_VAL" -m 1024 \
  -vga std -device virtio-tablet-pci \
  -drive "format=raw,file=$DISK,if=ide,index=0,file.locking=off" -snapshot \
  -netdev user,id=net0,net=192.168.7.0/24,host=192.168.7.1,dns=192.168.7.3,dhcpstart=192.168.7.2 -device rtl8139,netdev=net0 \
  -display none -monitor "unix:$MON,server,nowait" \
  -serial stdio -no-reboot -no-shutdown \
  < "$INPIPE" > "$LOG" 2>&1 &
QPID=$!

# Keep pipe open while feeding commands; wait for boot then launch gtk_test
exec 3>"$INPIPE"
for _ in $(seq 1 40); do
  if [ -f "$LOG" ] && grep -q 'Autorun complete' "$LOG" 2>/dev/null; then
    break
  fi
  sleep 0.5
done
sleep 1
printf '/applications/gtk_test\n' >&3

# Wait up to 60s for gtk_main + initial paint OR early exit/crash after gtk_test starts
FOUND_MAIN=0
for i in $(seq 1 120); do
  if ! kill -0 "$QPID" 2>/dev/null; then
    break
  fi
  AFTER=$(sed -n '/\/applications\/gtk_test/,$p' "$LOG" 2>/dev/null || true)
  if printf '%s' "$AFTER" | grep -q 'entering gtk_main'; then
    FOUND_MAIN=1
    sleep 4
    break
  fi
  if printf '%s' "$AFTER" | grep -qE 'Return value:|emergency terminated|page-fault'; then
    sleep 1
    break
  fi
  sleep 0.5
done

if kill -0 "$QPID" 2>/dev/null; then
  printf 'screendump /tmp/gtk_snap.ppm\nquit\n' | socat - "UNIX-CONNECT:$MON" >/dev/null 2>&1 || true
fi
exec 3>&- || true
wait "$QPID" 2>/dev/null || true
rm -f "$INPIPE" "$MON"

if [ -f /tmp/gtk_snap.ppm ]; then
  ffmpeg -y -i /tmp/gtk_snap.ppm "$ROOT/ports/gtk_test.png" >/dev/null 2>&1 || true
  if [ -d "$WIN_ART" ]; then
    cp "$ROOT/ports/gtk_test.png" "$WIN_ART/gtk_test.png"
  fi
fi

echo "FOUND_MAIN=$FOUND_MAIN SMP=$SMP_VAL"
echo "=== LOG TAIL ==="
tail -n 80 "$LOG" 2>/dev/null || true
