#!/bin/bash
exec /home/ipoleksenko/Project/IPO_OS_Software/toolchain_x86_64/x86_64-buildroot-linux-musl/sysroot/lib/ld-musl-x86_64.so.1 \
  --library-path /home/ipoleksenko/Project/IPO_OS_Software/ports/sysroot/usr/lib:/home/ipoleksenko/Project/IPO_OS_Software/toolchain_x86_64/x86_64-buildroot-linux-musl/sysroot/lib \
  "$@"
