#!/usr/bin/env python3
mb = "/home/ipoleksenko/Project/IPO_OS_Software/ports/build/firefox-128.5.0/toolkit/components/remote/moz.build"
with open(mb, "r") as f:
    s = f.read()

old_mb = '    else:\n        SOURCES += [\n            "nsGTKRemoteServer.cpp",'
new_mb = '    elif CONFIG["MOZ_X11"]:\n        SOURCES += [\n            "nsGTKRemoteServer.cpp",'
if old_mb in s:
    s = s.replace(old_mb, new_mb, 1)
    with open(mb, "w") as f:
        f.write(s)
    print("Patched moz.build OK")
else:
    print("moz.build already patched or pattern not found")

rs = "/home/ipoleksenko/Project/IPO_OS_Software/ports/build/firefox-128.5.0/toolkit/components/remote/nsRemoteService.cpp"
with open(rs, "r") as f:
    r = f.read()

r = r.replace(
    '#  else\n#    include "nsGTKRemoteServer.h"',
    '#  elif defined(MOZ_X11)\n#    include "nsGTKRemoteServer.h"',
    1,
)
r = r.replace(
    '#  elif defined(MOZ_X11)\n#    include "nsGTKRemoteServer.h"\n#    include "nsXRemoteClient.h"\n#  endif',
    '#  elif defined(MOZ_X11)\n#    include "nsGTKRemoteServer.h"\n#    include "nsXRemoteClient.h"\n#  else\n#    include "nsRemoteClient.h"\n#    include "nsRemoteServer.h"\n#  endif',
    1,
)
r = r.replace(
    '#  else\n  client = MakeUnique<nsXRemoteClient>();\n#  endif',
    '#  elif defined(MOZ_X11)\n  client = MakeUnique<nsXRemoteClient>();\n#  else\n  return REMOTE_NOT_FOUND;\n#  endif',
    1,
)
r = r.replace(
    '#  else\n  mRemoteServer = MakeUnique<nsGTKRemoteServer>();\n#  endif',
    '#  elif defined(MOZ_X11)\n  mRemoteServer = MakeUnique<nsGTKRemoteServer>();\n#  else\n  return;\n#  endif',
    1,
)
with open(rs, "w") as f:
    f.write(r)
print("Patched nsRemoteService.cpp OK")
