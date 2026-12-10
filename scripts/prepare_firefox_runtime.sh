#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
FF="$ROOT/ports/build/firefox-128.5.0"
OBJ="$FF/obj-x86_64-unknown-linux-musl"
STAGE="$ROOT/ports/ff_rootfs"
ROOTFS="$ROOT/ports/rootfs"
SYSROOT="$ROOT/ports/sysroot"
PREFIX="$SYSROOT/usr"
STRIP_BIN="$ROOT/toolchain_x86_64/bin/x86_64-linux-strip"

# 1. Build Firefox via mach only if staged libxul.so is missing and sources exist
if [ ! -f "$STAGE/applications/ff/libxul.so" ]; then
  if [ -d "$FF" ]; then
    PY311="${PY311:-$(command -v python3.11 || echo /home/ipoleksenko/.local/share/uv/python/cpython-3.11.18-linux-x86_64-gnu/bin/python3.11)}"
    mkdir -p /tmp/py311_lib
    if [ -f /usr/lib/llvm-21/lib/libclang-21.so.1 ]; then
      ln -sf /usr/lib/llvm-21/lib/libclang-21.so.1 /tmp/py311_lib/libclang.so
    fi
    export CARGO_BUILD_JOBS="${CARGO_BUILD_JOBS:-1}"
    export MOZ_PARALLEL_BUILD="${MOZ_PARALLEL_BUILD:-2}"
    cd "$FF"
    if [ ! -f "$OBJ/dist/bin/libxul.so" ]; then
      echo "[firefox] Building Firefox 128.5.0esr via ./mach build..."
      "$PY311" ./mach build -j"${MOZ_PARALLEL_BUILD}"
    fi
    echo "[firefox] Packaging Firefox via ./mach package..."
    "$PY311" ./mach package
    PKG="$OBJ/dist/firefox"
    if [ ! -d "$PKG" ]; then
      echo "ERROR: $PKG not found after ./mach package" >&2
      exit 1
    fi
    rm -rf "$STAGE"
    mkdir -p "$STAGE/applications/ff"
    cp -aL "$PKG/." "$STAGE/applications/ff/"
    rm -f "$STAGE/applications/ff/pingsender" "$STAGE/applications/ff/minidump-analyzer" || true
    if [ -x "$STRIP_BIN" ]; then
      find "$STAGE/applications/ff" -type f \( -name '*.so*' -o -name 'firefox' -o -name 'firefox-bin' -o -name 'glxtest' -o -name 'vaapitest' \) | while read -r f; do
        "$STRIP_BIN" --strip-unneeded "$f" 2>/dev/null || true
      done
    fi
  else
    echo "[firefox] Note: $STAGE/applications/ff/libxul.so and $FF not found; skipping Firefox runtime stage."
    exit 0
  fi
fi

# 2. Sync libipo_wayland_host.so and libasound.so.2
mkdir -p "$ROOTFS/usr/lib" "$STAGE/applications/ff"
if [ -f "$ROOTFS/usr/lib/libipo_wayland_host.so" ]; then
  mkdir -p "$PREFIX/lib"
  cp -f "$ROOTFS/usr/lib/libipo_wayland_host.so" "$PREFIX/lib/libipo_wayland_host.so"
  cp -f "$ROOTFS/usr/lib/libipo_wayland_host.so" "$STAGE/applications/ff/libipo_wayland_host.so"
fi

if [ ! -f "$ROOTFS/usr/lib/libasound.so.2" ] && [ -f "$PREFIX/lib/libasound.so.2.0.0" ]; then
  cp -L "$PREFIX/lib/libasound.so.2.0.0" "$ROOTFS/usr/lib/libasound.so.2"
  if [ -x "$STRIP_BIN" ]; then
    "$STRIP_BIN" --strip-unneeded "$ROOTFS/usr/lib/libasound.so.2" 2>/dev/null || true
  fi
fi

# 3. Ensure libipo_wayland_host.so is first in dependentlibs.list
if [ -f "$STAGE/applications/ff/dependentlibs.list" ]; then
  if ! head -n 1 "$STAGE/applications/ff/dependentlibs.list" | tr -d '\r' | grep -qx 'libipo_wayland_host.so'; then
    tr -d '\r' < "$STAGE/applications/ff/dependentlibs.list" | grep -vx 'libipo_wayland_host.so' > /tmp/deplibs.tmp || true
    { echo 'libipo_wayland_host.so'; cat /tmp/deplibs.tmp; } > "$STAGE/applications/ff/dependentlibs.list"
    rm -f /tmp/deplibs.tmp
  fi
fi

# 4. Stage XKB and Adwaita cursor theme into ports/rootfs if available on host
if [ ! -d "$ROOTFS/usr/share/X11/xkb" ] && [ -d /usr/share/X11/xkb ]; then
  mkdir -p "$ROOTFS/usr/share/X11"
  cp -rL /usr/share/X11/xkb "$ROOTFS/usr/share/X11/xkb"
fi

if [ ! -d "$ROOTFS/usr/share/icons/Adwaita/cursors" ] && [ -d /usr/share/icons/Adwaita/cursors ]; then
  mkdir -p "$ROOTFS/usr/share/icons/Adwaita/cursors" "$ROOTFS/usr/share/icons/default"
  cp -L /usr/share/icons/Adwaita/cursors/* "$ROOTFS/usr/share/icons/Adwaita/cursors/"
  printf '[Icon Theme]\nInherits=Adwaita\n' > "$ROOTFS/usr/share/icons/default/index.theme"
  printf '[Icon Theme]\nName=Adwaita\nDirectories=cursors\n[cursors]\nSize=24\n' > "$ROOTFS/usr/share/icons/Adwaita/index.theme"
fi

# 5. Ensure musl / network / SSL / Firefox prefs & start page
mkdir -p \
  "$STAGE/applications/ff/defaults/pref" \
  "$STAGE/applications/ff/browser/defaults/preferences" \
  "$STAGE/etc/firefox/defaults/pref" \
  "$STAGE/etc/ssl/certs"

if [ ! -f "$STAGE/etc/ld-musl-x86_64.path" ]; then
  printf '/lib\n/usr/lib\n/applications/ff\n' > "$STAGE/etc/ld-musl-x86_64.path"
fi
if [ ! -f "$STAGE/etc/resolv.conf" ]; then
  printf 'nameserver 192.168.7.3\n' > "$STAGE/etc/resolv.conf"
fi
if [ ! -f "$STAGE/etc/hosts" ]; then
  printf '127.0.0.1 localhost\n' > "$STAGE/etc/hosts"
fi
if [ ! -f "$STAGE/etc/ssl/certs/ca-certificates.crt" ] && [ -f /etc/ssl/certs/ca-certificates.crt ]; then
  cp -L /etc/ssl/certs/ca-certificates.crt "$STAGE/etc/ssl/certs/ca-certificates.crt"
fi

if [ ! -f "$STAGE/applications/ff/defaults/pref/ipo_os.js" ]; then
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
pref("browser.startup.homepage", "about:blank");
pref("startup.homepage_welcome_url", "");
pref("startup.homepage_welcome_url.additional", "");
pref("startup.homepage_override_url", "");
pref("browser.newtabpage.enabled", false);
EOF
fi
cp -f "$STAGE/applications/ff/defaults/pref/ipo_os.js" "$STAGE/applications/ff/browser/defaults/preferences/ipo_os.js"
cp -f "$STAGE/applications/ff/defaults/pref/ipo_os.js" "$STAGE/etc/firefox/defaults/pref/ipo_os.js"
