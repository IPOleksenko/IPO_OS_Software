#!/bin/bash
set -e
source /home/ipoleksenko/Project/IPO_OS_Software/ports/env_x86_64.sh
ROOTFS=/home/ipoleksenko/Project/IPO_OS_Software/ports/rootfs
rm -rf "$ROOTFS"
mkdir -p "$ROOTFS/lib" "$ROOTFS/usr/lib" "$ROOTFS/usr/share/glib-2.0/schemas" "$ROOTFS/usr/share/fonts" "$ROOTFS/etc/fonts" "$ROOTFS/tmp" "$ROOTFS/applications"

# musl dynamic linker
cp -L "$TC/x86_64-buildroot-linux-musl/sysroot/lib/ld-musl-x86_64.so.1" "$ROOTFS/lib/ld-musl-x86_64.so.1"
cp -L "$TC/x86_64-buildroot-linux-musl/sysroot/usr/lib/libstdc++.so.6" "$ROOTFS/usr/lib/libstdc++.so.6"
cp -L "$TC/x86_64-buildroot-linux-musl/sysroot/lib/libgcc_s.so.1" "$ROOTFS/usr/lib/libgcc_s.so.1"

# Sysroot shared libraries by SONAME
LIBS=(
  libz.so.1
  libexpat.so.1
  libffi.so.8
  libpcre2-8.so.0
  libpng16.so.16
  libjpeg.so.62
  libsqlite3.so.0
  libfreetype.so.6
  libfontconfig.so.1
  libfribidi.so.0
  libpixman-1.so.0
  libharfbuzz.so.0
  libglib-2.0.so.0
  libgobject-2.0.so.0
  libgio-2.0.so.0
  libgmodule-2.0.so.0
  libcairo.so.2
  libcairo-gobject.so.2
  libpango-1.0.so.0
  libpangocairo-1.0.so.0
  libpangoft2-1.0.so.0
  libgdk_pixbuf-2.0.so.0
  libatk-1.0.so.0
  libxkbcommon.so.0
  libepoxy.so.0
  libwayland-client.so.0
  libwayland-server.so.0
  libwayland-cursor.so.0
  libwayland-egl.so.1
  libgdk-3.so.0
  libgtk-3.so.0
  libipo_wayland_host.so
)

for lib in "${LIBS[@]}"; do
  if [ -e "$PREFIX/lib/$lib" ]; then
    cp -L "$PREFIX/lib/$lib" "$ROOTFS/usr/lib/$lib"
    $STRIP --strip-unneeded "$ROOTFS/usr/lib/$lib" || true
  else
    echo "WARNING: missing $lib"
  fi
done

$STRIP --strip-unneeded "$ROOTFS/lib/ld-musl-x86_64.so.1" "$ROOTFS/usr/lib/libstdc++.so.6" "$ROOTFS/usr/lib/libgcc_s.so.1" || true

# Fontconfig + DejaVuSans + GLib schemas
cp /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf "$ROOTFS/usr/share/fonts/DejaVuSans.ttf"
cat > "$ROOTFS/etc/fonts/fonts.conf" << 'EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
  <dir>/usr/share/fonts</dir>
  <cachedir>/tmp/fontconfig</cachedir>
</fontconfig>
EOF
"$PREFIX/bin/glib-compile-schemas" "$PREFIX/share/glib-2.0/schemas"
cp "$PREFIX/share/glib-2.0/schemas/gschemas.compiled" "$ROOTFS/usr/share/glib-2.0/schemas/gschemas.compiled"

# Test GTK3 binary
cp "$PREFIX/bin/gtk_test" "$ROOTFS/applications/gtk_test"
$STRIP --strip-unneeded "$ROOTFS/applications/gtk_test"

du -sh "$ROOTFS"
