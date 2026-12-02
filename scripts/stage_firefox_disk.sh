#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
FF="$ROOT/ports/build/firefox-128.5.0"
OBJ="$FF/obj-x86_64-unknown-linux-musl"
DISK="$ROOT/ports/ff_disk.img"
STAGE="$ROOT/ports/ff_rootfs"
ROOTFS="$ROOT/ports/rootfs"
PY311="/home/ipoleksenko/.local/share/uv/python/cpython-3.11.18-linux-x86_64-gnu/bin/python3.11"

if [ -d "/mnt/d/Projects/Project/IPO_OS_Software" ] && [ "$ROOT" != "/mnt/d/Projects/Project/IPO_OS_Software" ]; then
  WIN_ROOT="/mnt/d/Projects/Project/IPO_OS_Software"
  cp "$WIN_ROOT/drivers/posix.c" "$ROOT/drivers/posix.c"
  sed -i 's/\r$//' "$ROOT/drivers/posix.c"
  cp "$WIN_ROOT/drivers/posix_asm.asm" "$ROOT/drivers/posix_asm.asm"
  sed -i 's/\r$//' "$ROOT/drivers/posix_asm.asm"
  cp "$WIN_ROOT/ports/ipo_wayland/ipo_wayland.c" "$ROOT/ports/ipo_wayland/ipo_wayland.c"
  sed -i 's/\r$//' "$ROOT/ports/ipo_wayland/ipo_wayland.c"
  if [ -f "$WIN_ROOT/ports/ipo_wayland/ipo_xkb_us.h" ]; then
    cp "$WIN_ROOT/ports/ipo_wayland/ipo_xkb_us.h" "$ROOT/ports/ipo_wayland/ipo_xkb_us.h"
    sed -i 's/\r$//' "$ROOT/ports/ipo_wayland/ipo_xkb_us.h"
  fi
fi

echo "[stage_firefox] Building posix driver and libipo_wayland_host.so..."
make -C "$ROOT" drivers

source "$ROOT/ports/env_x86_64.sh"
cd "$ROOT/ports/ipo_wayland"
$CC -shared -fPIC -O2 -I"$PREFIX/include" ipo_wayland.c xdg-shell-protocol.c \
  -L"$PREFIX/lib" -lwayland-server -lpthread -o "$PREFIX/lib/libipo_wayland_host.so"
$STRIP --strip-unneeded "$PREFIX/lib/libipo_wayland_host.so"

mkdir -p "$ROOTFS/usr/lib"
cp -f "$PREFIX/lib/libipo_wayland_host.so" "$ROOTFS/usr/lib/libipo_wayland_host.so"
if [ ! -f "$ROOTFS/usr/lib/libasound.so.2" ] && [ -f "$PREFIX/lib/libasound.so.2.0.0" ]; then
  cp -L "$PREFIX/lib/libasound.so.2.0.0" "$ROOTFS/usr/lib/libasound.so.2"
  $STRIP --strip-unneeded "$ROOTFS/usr/lib/libasound.so.2" 2>/dev/null || true
fi

if [ "${REPACKAGE:-0}" = "1" ] || [ ! -f "$STAGE/applications/ff/libxul.so" ]; then
  cd "$FF"
  mkdir -p /tmp/py311_lib
  ln -sf /usr/lib/llvm-21/lib/libclang-21.so.1 /tmp/py311_lib/libclang.so
  echo "[stage_firefox] Running ./mach package..."
  "$PY311" ./mach package
  PKG="$OBJ/dist/firefox"
  if [ ! -d "$PKG" ]; then
    echo "ERROR: $PKG not found after mach package"
    exit 1
  fi
  rm -rf "$STAGE"
  mkdir -p "$STAGE/applications/ff" "$STAGE/etc/ssl/certs" "$STAGE/usr/share/ipo_test"
  cp -aL "$PKG/." "$STAGE/applications/ff/"
  rm -f "$STAGE/applications/ff/pingsender" "$STAGE/applications/ff/minidump-analyzer" || true
  find "$STAGE/applications/ff" -type f \( -name '*.so*' -o -name 'firefox' -o -name 'firefox-bin' -o -name 'glxtest' -o -name 'vaapitest' \) | while read -r f; do
    $STRIP --strip-unneeded "$f" 2>/dev/null || true
  done
fi

mkdir -p "$STAGE/applications/ff/defaults/pref" "$STAGE/applications/ff/browser/defaults/preferences" "$STAGE/etc/ssl/certs" "$STAGE/usr/share/ipo_test"
cp -f "$PREFIX/lib/libipo_wayland_host.so" "$STAGE/applications/ff/libipo_wayland_host.so"

# Prepend libipo_wayland_host.so to dependentlibs.list so XPCOM dlopen() starts compositor first
if [ -f "$STAGE/applications/ff/dependentlibs.list" ]; then
  grep -vx 'libipo_wayland_host.so' "$STAGE/applications/ff/dependentlibs.list" > /tmp/deplibs.tmp || true
  { echo 'libipo_wayland_host.so'; cat /tmp/deplibs.tmp; } > "$STAGE/applications/ff/dependentlibs.list"
  rm -f /tmp/deplibs.tmp
fi

cat > "$STAGE/etc/ld-musl-x86_64.path" << 'EOF'
/lib
/usr/lib
/applications/ff
EOF

cat > "$STAGE/etc/resolv.conf" << 'EOF'
nameserver 192.168.7.3
EOF
cat > "$STAGE/etc/hosts" << 'EOF'
127.0.0.1 localhost
EOF
if [ -f /etc/ssl/certs/ca-certificates.crt ]; then
  cp -L /etc/ssl/certs/ca-certificates.crt "$STAGE/etc/ssl/certs/ca-certificates.crt"
fi

cat > "$STAGE/applications/ff/defaults/pref/ipo_os.js" << 'EOF'
pref("browser.tabs.remote.autostart", false);
pref("browser.tabs.remote.autostart.2", false);
pref("browser.tabs.remote.separateFileUriProcess", false);
pref("browser.tabs.remote.separatePrivilegedMozillaWebContentProcess", false);
pref("extensions.webextensions.remote", false);
pref("fission.autostart", false);
pref("network.process.enabled", false);
pref("media.rdd-process.enabled", false);
pref("media.utility-process.enabled", false);
pref("dom.ipc.forkserver.enable", false);
pref("security.sandbox.content.level", 0);
pref("security.sandbox.gpu.level", 0);
pref("layers.acceleration.disabled", true);
pref("gfx.webrender.software", true);
pref("gfx.x11-egl.force-disabled", true);
pref("browser.shell.checkDefaultBrowser", false);
pref("browser.startup.homepage_override.mstone", "ignore");
pref("browser.sessionstore.resume_from_crash", false);
pref("browser.warnOnQuit", false);
pref("datareporting.policy.dataSubmissionEnabled", false);
pref("datareporting.policy.dataSubmissionPolicyBypassNotification", true);
pref("datareporting.policy.dataSubmissionPolicyAcceptedVersion", 2);
pref("datareporting.policy.currentPolicyVersion", 2);
pref("datareporting.policy.dataSubmissionPolicyNotifiedTime", "1700000000000");
pref("datareporting.policy.firstRunURL", "");
pref("datareporting.healthreport.uploadEnabled", false);
pref("toolkit.telemetry.enabled", false);
pref("toolkit.telemetry.reportingpolicy.firstRun", false);
pref("browser.aboutwelcome.enabled", false);
pref("browser.newtab.preload", false);
pref("browser.newtabpage.activity-stream.feeds.section.topstories", false);
pref("browser.newtabpage.activity-stream.feeds.topsites", false);
pref("browser.newtabpage.activity-stream.feeds.system.topsites", false);
pref("browser.newtabpage.activity-stream.showSponsored", false);
pref("browser.newtabpage.activity-stream.showSponsoredTopSites", false);
pref("network.dns.disableIPv6", true);
pref("network.captive-portal-service.enabled", false);
pref("captivedetect.canonicalURL", "");
pref("network.connectivity-service.enabled", false);
pref("security.OCSP.enabled", 0);
pref("services.settings.server", "");
pref("browser.region.update.enabled", false);
pref("app.normandy.enabled", false);
pref("app.update.enabled", false);
pref("extensions.getAddons.cache.enabled", false);
pref("browser.region.network.url", "");
pref("browser.search.geoSpecificDefaults", false);
pref("media.autoplay.default", 0);
pref("media.autoplay.blocking_policy", 0);
pref("browser.dom.window.dump.enabled", true);
pref("browser.startup.homepage", "file:///usr/share/ipo_test/index.html");
pref("startup.homepage_welcome_url", "");
pref("startup.homepage_welcome_url.additional", "");
pref("startup.homepage_override_url", "");
pref("browser.newtabpage.enabled", false);
EOF
cp -f "$STAGE/applications/ff/defaults/pref/ipo_os.js" "$STAGE/applications/ff/browser/defaults/preferences/ipo_os.js"

cat > "$STAGE/usr/share/ipo_test/index.html" << 'EOF'
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>Mozilla Firefox 128 ESR on IPO_OS</title>
<style>
  body { font-family: sans-serif; background: #0f172a; color: #f8fafc; margin: 24px; }
  .card { background: #1e293b; border: 2px solid #38bdf8; border-radius: 12px; padding: 20px; max-width: 760px; }
  h1 { color: #38bdf8; margin-top: 0; }
  .badge { display: inline-block; background: #0284c7; color: #fff; padding: 4px 10px; border-radius: 6px; font-weight: bold; }
  #js-out { margin-top: 14px; padding: 12px; background: #0b1120; border-left: 4px solid #22c55e; font-family: monospace; }
</style>
</head>
<body>
  <div class="card">
    <span class="badge">x86_64 ELF64 + Gecko + WebRender + GTK3 Wayland</span>
    <h1>Mozilla Firefox 128.5.0esr on IPO_OS</h1>
    <p>Original Gecko, SpiderMonkey, Stylo, Necko, and XUL running natively inside IPO_OS 64-bit POSIX layer.</p>
    <div id="js-out">Running JavaScript check...</div>
  </div>
  <script>
    const ua = navigator.userAgent;
    const sum = [1, 2, 3, 4, 5].reduce((a, b) => a + b, 0);
    document.getElementById("js-out").textContent =
      "SpiderMonkey JS OK | sum=" + sum + " | Screen=" + screen.width + "x" + screen.height + " | UA=" + ua;
    if (window.dump) window.dump("[ipo_test] JS_DOM_OK sum=" + sum + "\n");
  </script>
</body>
</html>
EOF

NEED_FULL=0
if [ ! -f "$DISK" ] || [ "${REBUILD_DISK:-0}" = "1" ]; then
  NEED_FULL=1
  echo "[stage_firefox] Creating clean 2048MB disk image at $DISK..."
  dd if=/dev/zero of="$DISK" bs=1M count=2048 status=none
  dd if="/home/ipoleksenko/Project/IPO_OS/build/IPO_OS.bin" of="$DISK" bs=512 conv=notrunc status=none
  make -C "$ROOT" format-disk DISK="$DISK" OS_IMAGE="/home/ipoleksenko/Project/IPO_OS/build/IPO_OS.bin"
  make -C "$ROOT" load-apps DISK="$DISK" DISK_SIZE_MB=2048
fi

echo "[stage_firefox] Uploading updated posix driver and firefox launcher..."
python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$ROOT/build/drivers/posix" /drivers/posix
if [ -f "$ROOT/build/applications/firefox/firefox.bin" ]; then
  python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$ROOT/build/applications/firefox/firefox.bin" /applications/firefox
fi

if [ "$NEED_FULL" = "1" ] || [ "${UPLOAD_DEPS:-0}" = "1" ]; then
  rm -rf /tmp/xkb_stage /tmp/icon_stage
  mkdir -p /tmp/xkb_stage/usr/share/X11 /tmp/icon_stage/usr/share/icons/Adwaita/cursors /tmp/icon_stage/usr/share/icons/default
  cp -rL /usr/share/X11/xkb /tmp/xkb_stage/usr/share/X11/xkb
  cp -L /usr/share/icons/Adwaita/cursors/* /tmp/icon_stage/usr/share/icons/Adwaita/cursors/
  printf '[Icon Theme]\nInherits=Adwaita\n' > /tmp/icon_stage/usr/share/icons/default/index.theme
  printf '[Icon Theme]\nName=Adwaita\nDirectories=cursors\n[cursors]\nSize=24\n' > /tmp/icon_stage/usr/share/icons/Adwaita/index.theme
  python3 "$ROOT/ports/upload_tree.py" "$DISK" "$ROOTFS"
  python3 "$ROOT/ports/upload_tree.py" "$DISK" /tmp/xkb_stage
  python3 "$ROOT/ports/upload_tree.py" "$DISK" /tmp/icon_stage
  python3 "$ROOT/ports/upload_tree.py" "$DISK" "$STAGE"
else
  python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$ROOTFS/usr/lib/libipo_wayland_host.so" /usr/lib/libipo_wayland_host.so
  python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$ROOTFS/usr/lib/libasound.so.2" /usr/lib/libasound.so.2
  python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$STAGE/applications/ff/libipo_wayland_host.so" /applications/ff/libipo_wayland_host.so
  python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$STAGE/applications/ff/dependentlibs.list" /applications/ff/dependentlibs.list
  rm -rf /tmp/ff_pref_stage
  mkdir -p /tmp/ff_pref_stage/applications/ff/defaults/pref /tmp/ff_pref_stage/applications/ff/browser/defaults/preferences /tmp/ff_pref_stage/etc/firefox/defaults/pref
  cp -f "$STAGE/applications/ff/defaults/pref/ipo_os.js" /tmp/ff_pref_stage/applications/ff/defaults/pref/ipo_os.js
  cp -f "$STAGE/applications/ff/defaults/pref/ipo_os.js" /tmp/ff_pref_stage/applications/ff/browser/defaults/preferences/ipo_os.js
  cp -f "$STAGE/applications/ff/defaults/pref/ipo_os.js" /tmp/ff_pref_stage/etc/firefox/defaults/pref/ipo_os.js
  python3 "$ROOT/ports/upload_tree.py" "$DISK" /tmp/ff_pref_stage
  python3 "$ROOT/tools/disk_editor.py" -i "$DISK" put "$STAGE/usr/share/ipo_test/index.html" /usr/share/ipo_test/index.html
fi

du -sh "$STAGE/applications/ff" "$DISK"
echo "[stage_firefox] Done!"
