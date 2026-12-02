#!/usr/bin/env python3
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from disk_editor import DiskImage

def ensure_dir(disk, path):
    if path == "/" or disk.path_resolve(path) >= 0:
        return
    parts = [p for p in path.split("/") if p]
    cur = ""
    for p in parts:
        cur += "/" + p
        if disk.path_resolve(cur) < 0:
            disk.mkdir(cur)

def main():
    if len(sys.argv) < 3:
        print("Usage: upload_tree.py <disk.img> <rootfs_dir>")
        sys.exit(1)
    img_path = sys.argv[1]
    root_dir = os.path.abspath(sys.argv[2])
    disk = DiskImage(img_path, 4096)
    try:
        for dirpath, _, filenames in os.walk(root_dir):
            rel = os.path.relpath(dirpath, root_dir)
            guest_dir = "/" if rel == "." else "/" + rel.replace(os.sep, "/")
            ensure_dir(disk, guest_dir)
            for fn in filenames:
                src = os.path.join(dirpath, fn)
                dst = (guest_dir.rstrip("/") + "/" + fn) if guest_dir != "/" else ("/" + fn)
                disk.put(src, dst)
    finally:
        disk.close()
    print("✓ Uploaded rootfs to", img_path)

if __name__ == "__main__":
    main()
