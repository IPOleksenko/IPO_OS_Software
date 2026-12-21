#!/usr/bin/env python3
"""
Populate an IPO_OS filesystem image with applications, toolchains, libraries,
headers, fonts, the root autorun script, and all files under data/.
"""

import argparse
import os
import sys
import subprocess
from pathlib import Path

# Add current tools directory to sys.path so disk_editor can be imported
tools_dir = Path(__file__).resolve().parent
if str(tools_dir) not in sys.path:
    sys.path.insert(0, str(tools_dir))

from disk_editor import DiskImage, DiskError


def safe_mkdir(disk, path):
    parts = disk.split_escaped_path(path)
    if not parts:
        return
    cur_ino = 1
    cur_path = ""
    for comp in parts:
        parent_ino = cur_ino
        cur_path = f"{cur_path}/{comp}"
        ent = disk.find_entry(parent_ino, comp)
        if ent:
            existing = ent['inode']
            inode = disk.read_inode(existing)
            if inode['mode'] & 1:
                if not disk.dir_is_valid(existing):
                    print(f"Repairing corrupted directory on disk: {cur_path}")
                    disk.repair_dir(existing, parent_ino)
                cur_ino = existing
                continue
            if not disk.delete(cur_path):
                raise DiskError(f"path exists and is not a directory: {cur_path}")
        disk.mkdir(cur_path)
        ent = disk.find_entry(parent_ino, comp)
        if not ent:
            raise DiskError(f"failed to resolve created directory: {cur_path}")
        cur_ino = ent['inode']


def safe_put(disk, src_path, dest_path):
    try:
        disk.put(str(src_path), dest_path)
    except Exception as e:
        print(f"Warning putting {src_path} -> {dest_path}: {e}")


def safe_put_executable(disk, src_path, dest_path):
    safe_put(disk, src_path, dest_path)


def upload_directory_tree(disk, root_dir: Path):
    if not root_dir.is_dir():
        return 0
    count = 0
    for dirpath, _, filenames in os.walk(root_dir):
        rel = os.path.relpath(dirpath, root_dir)
        guest_dir = "/" if rel == "." else "/" + rel.replace(os.sep, "/")
        parts = [p for p in guest_dir.split("/") if p]
        cur = ""
        for p in parts:
            cur += "/" + p
            safe_mkdir(disk, cur)
        for fn in sorted(filenames):
            src = Path(dirpath) / fn
            if src.is_file():
                dst = (guest_dir.rstrip("/") + "/" + fn) if guest_dir != "/" else ("/" + fn)
                safe_put(disk, src, dst)
                count += 1
    return count


def load_applications_to_disk(
    image_path: str | Path,
    project_root: Path | None = None,
    apps_dir: Path | None = None,
    toolchain_dir: Path | None = None,
    fonts_dir: Path | None = None,
    start_lba: int = 4096,
    dry_run: bool = False,
    auto_format: bool = False,
    with_firefox: bool | None = None,
) -> int:
    """
    Populates the specified disk image with applications, libraries, headers, and assets.

    :param image_path: Path to the target disk image (e.g. disk.img).
    :param project_root: Root directory of IPO_OS_Software (defaults to auto-detected root).
    :param apps_dir: Directory containing compiled application .bin binaries.
    :param toolchain_dir: Directory containing compiled in-OS toolchain .elf binaries.
    :param fonts_dir: Directory containing .fnt font files.
    :param start_lba: Starting LBA sector of the IPO_FS partition (default: 4096).
    :param dry_run: If True, simulate actions without writing.
    :param auto_format: If True, formats unformatted disk images automatically.
    :return: 0 on success, non-zero on error.
    """
    if project_root is None:
        project_root = Path(__file__).resolve().parent.parent

    if not image_path:
        raise ValueError("Target disk image path must be specified.")

    image = Path(image_path).resolve()
    print(f"Target disk image: {image}")

    if not image.exists():
        if dry_run:
            print(f"[Dry Run] Note: Target disk {image} does not exist yet (would be loaded).")
        else:
            raise FileNotFoundError(
                f"Disk image '{image}' does not exist. "
                f"Create and boot it in IPO_OS (or run 'make format-disk DISK={image}') so IPO_OS formats IPO_FS on startup."
            )

    if auto_format:
        raise RuntimeError(
            "External IPO_FS formatting (--format) is disabled: IPO_FS must be formatted when booting IPO_OS "
            "(run 'make format-disk DISK=...' or boot IPO_OS on the disk first)."
        )

    # Resolve directories
    if apps_dir is None:
        apps_dir = project_root / "build" / "applications"
    else:
        apps_dir = Path(apps_dir).resolve()

    if toolchain_dir is None:
        toolchain_dir = project_root / "build" / "toolchain"
    else:
        toolchain_dir = Path(toolchain_dir).resolve()

    if fonts_dir is None:
        fonts_dir = project_root / "build" / "fonts"
        if not fonts_dir.exists() or not any(fonts_dir.glob("*.fnt")):
            fallback_fonts = project_root / "assets" / "fonts"
            if fallback_fonts.exists() and any(fallback_fonts.glob("*.fnt")):
                fonts_dir = fallback_fonts
    else:
        fonts_dir = Path(fonts_dir).resolve()

    if dry_run:
        print("[Dry Run] Would load applications from:", apps_dir)
        print("[Dry Run] Would load toolchain from:", toolchain_dir)
        print("[Dry Run] Would load fonts from:", fonts_dir)
        return 0

    # Open existing OS-formatted filesystem (never format externally)
    try:
        disk = DiskImage(str(image), start_lba=start_lba, require_format=False)
    except DiskError as e:
        raise RuntimeError(
            f"Filesystem on {image} is not mounted/formatted ({e}). "
            f"External formatting is disabled; boot IPO_OS on this disk (or run 'make format-disk DISK={image}') "
            f"so IPO_OS formats IPO_FS on startup."
        )

    try:
        _populate_disk_contents(
            disk=disk,
            image=image,
            project_root=project_root,
            apps_dir=apps_dir,
            toolchain_dir=toolchain_dir,
            fonts_dir=fonts_dir,
            with_firefox=with_firefox,
        )
    finally:
        disk.close()
    print(f"✓ Successfully populated IPO_OS filesystem image: {image}")
    return 0


def _populate_disk_contents(
    disk: DiskImage,
    image: Path,
    project_root: Path,
    apps_dir: Path,
    toolchain_dir: Path,
    fonts_dir: Path,
    with_firefox: bool | None,
) -> None:
    # Mandatory OS system directories
    safe_mkdir(disk, "/applications")
    safe_mkdir(disk, "/kmods")
    safe_mkdir(disk, "/drivers")
    safe_mkdir(disk, "/data")
    safe_mkdir(disk, "/etc")
    safe_mkdir(disk, "/lib")
    safe_mkdir(disk, "/fonts")
    safe_mkdir(disk, "/include")
    for sdir in (
        "/system",
        "/system/config",
        "/system/services",
        "/system/themes",
        "/system/layouts",
        "/system/icons",
        "/system/meta",
        "/system/fonts",
        "/system/data",
        "/home",
        "/home/user",
        "/home/user/Desktop",
        "/home/user/Documents",
        "/home/user/Downloads",
        "/home/user/Pictures",
        "/home/user/Music",
        "/home/user/Videos",
        "/saves",
    ):
        safe_mkdir(disk, sdir)
    for stale_drv in (
        "/drivers/linux_de", "/drivers/linux_de.kmd",
        "/drivers/rtl8139", "/drivers/rtl8139.kmd",
        "/drivers/midi", "/drivers/midi.kmd",
        "/drivers/ashen_sys", "/drivers/ashen_sys.kmd",
        "/drivers/custom_proto", "/drivers/custom_proto.kmd",
        "/drivers/posix", "/drivers/posix.kmd",
        "/drivers/slate", "/drivers/slate.kmd",
        "/drivers/microphone", "/drivers/microphone.kmd",
        "/drivers/touchpad", "/drivers/touchpad.kmd",
        "/drivers/gamepad", "/drivers/gamepad.kmd",
        "/kmods/midi", "/kmods/midi.kmd",
    ):
        try:
            disk.delete(stale_drv)
        except Exception:
            pass

    # Autorun file
    autorun_file = project_root / "assets" / "autorun"
    if autorun_file.exists():
        safe_put(disk, autorun_file, "/autorun")
    else:
        try:
            disk.cat("/autorun")
        except Exception:
            try:
                disk.write_text("/autorun", "")
            except Exception:
                pass

    # 1. Upload applications
    if apps_dir.exists():
        app_files = sorted(apps_dir.rglob("*.bin"))
        print(f"Uploading {len(app_files)} application binary(ies) to /applications...")
        for app in app_files:
            app_name = app.name[:-4] if app.name.endswith(".bin") else app.name
            safe_put_executable(disk, app, f"/applications/{app_name}")
            meta_src = project_root / "applications" / app_name / f"{app_name}.meta"
            if meta_src.exists():
                safe_put(disk, meta_src, f"/system/meta/{app_name}.meta")
        try:
            for existing, _ in disk.ls("/applications"):
                if existing.endswith(".meta"):
                    disk.delete(f"/applications/{existing}")
        except Exception:
            pass

    # 1b. Upload executable Ring-0 kernel module apps to /kmods
    kmods_dir = project_root / "build" / "kmods"
    if kmods_dir.is_dir():
        try:
            for existing, _ in disk.ls("/kmods"):
                if existing.endswith(".kmd"):
                    disk.delete(f"/kmods/{existing}")
        except Exception:
            pass
        kmod_apps = sorted(
            p for p in kmods_dir.iterdir()
            if p.is_file() and "." not in p.name
        )
        if kmod_apps:
            print(f"Uploading {len(kmod_apps)} executable kernel module(s) to /kmods...")
            for mod in kmod_apps:
                safe_put_executable(disk, mod, f"/kmods/{mod.name}")

    # 1c. Upload executable driver applications to /drivers
    drivers_dir = project_root / "build" / "drivers"
    if drivers_dir.is_dir():
        try:
            for existing, _ in disk.ls("/drivers"):
                if existing.endswith(".kmd"):
                    disk.delete(f"/drivers/{existing}")
        except Exception:
            pass
        drv_apps = sorted(
            p for p in drivers_dir.iterdir()
            if p.is_file() and "." not in p.name
        )
        if drv_apps:
            print(f"Uploading {len(drv_apps)} executable driver(s) to /drivers...")
            for drv in drv_apps:
                safe_put_executable(disk, drv, f"/drivers/{drv.name}")

    # Upload all data files while preserving their directory structure.
    data_dir = project_root / "data"
    if data_dir.is_dir():
        data_entries = sorted(data_dir.rglob("*"))
        data_dirs = [entry for entry in data_entries if entry.is_dir()]
        for directory in sorted(data_dirs, key=lambda entry: (len(entry.relative_to(data_dir).parts), entry)):
            relative = directory.relative_to(data_dir).as_posix()
            safe_mkdir(disk, f"/data/{relative}")

        data_files = [entry for entry in data_entries if entry.is_file()]
        print(f"Uploading {len(data_files)} data file(s) to /data...")
        for data_file in data_files:
            relative = data_file.relative_to(data_dir).as_posix()
            safe_put(disk, data_file, f"/data/{relative}")

    # 2. Upload toolchain binaries
    tool_map = {
        "gcc": toolchain_dir / "gcc.elf",
        "g++": toolchain_dir / "g++.elf",
        "ld": toolchain_dir / "ld.elf",
        "as": toolchain_dir / "as.elf",
        "ar": toolchain_dir / "ar.elf",
        "ranlib": toolchain_dir / "ranlib.elf",
        "objcopy": toolchain_dir / "objcopy.elf",
        "objdump": toolchain_dir / "objdump.elf",
        "readelf": toolchain_dir / "readelf.elf",
        "nm": toolchain_dir / "nm.elf",
        "strip": toolchain_dir / "strip.elf",
        "nasm": toolchain_dir / "nasm.elf",
        "micropython": toolchain_dir / "python.elf",
        "lua": toolchain_dir / "lua" / "lua.elf",
        "luac": toolchain_dir / "lua" / "luac.elf",
    }

    uploaded_tools = 0
    for tool_name, tool_path in tool_map.items():
        if tool_path.exists():
            safe_put_executable(disk, tool_path, f"/applications/{tool_name}")
            uploaded_tools += 1
    if uploaded_tools > 0:
        print(f"Uploaded {uploaded_tools} toolchain executables to /applications.")

    # 3. Upload fonts
    if fonts_dir.exists():
        font_files = sorted(fonts_dir.glob("*.fnt"))
        if font_files:
            print(f"Uploading {len(font_files)} system font(s) to /fonts...")
            for font in font_files:
                dest = f"/fonts/{font.name}"
                disk.put(str(font), dest)

    # 4. Upload compiler headers recursively (preserves GL/, ipo/, kernel/, sys/, c++/, etc.)
    tcc_include = project_root / "applications" / "tcc" / "include"
    if tcc_include.exists():
        for h in sorted(tcc_include.rglob("*")):
            if h.is_file():
                rel = h.relative_to(tcc_include).as_posix()
                if "/" in rel:
                    safe_mkdir(disk, f"/include/{rel.rsplit('/', 1)[0]}")
                safe_put(disk, h, f"/include/{rel}")

    include_dir = project_root / "include"
    if not include_dir.exists():
        include_dir = project_root / "applications" / "include"
    if include_dir.exists():
        all_entries = sorted(include_dir.rglob("*"))
        inc_dirs = [d for d in all_entries if d.is_dir()]
        for d in sorted(inc_dirs, key=lambda p: (len(p.relative_to(include_dir).parts), p)):
            safe_mkdir(disk, f"/include/{d.relative_to(include_dir).as_posix()}")
        for h in [f for f in all_entries if f.is_file()]:
            safe_put(disk, h, f"/include/{h.relative_to(include_dir).as_posix()}")

    # 5. Upload C/C++ runtime and libraries
    lib_dir = project_root / "build" / "lib"
    lib_files = [
        "libc.a",
        "libm.a",
        "libstdc++.a",
        "libgcc.a",
        "crt0.o",
        "crti.o",
        "crtn.o",
        "crt1.o",
        "libtcc1.a",
        "libapp.a",
        "libapp_api.a",
    ]
    has_lib = any((lib_dir / lf).exists() for lf in lib_files)
    if has_lib:
        for lf in lib_files:
            p = lib_dir / lf
            if p.exists():
                safe_put(disk, p, f"/lib/{lf}")

        linker_script = project_root / "lib" / "linker.ld"
        if not linker_script.exists():
            linker_script = project_root / "applications" / "lib" / "linker.ld"
        if linker_script.exists():
            safe_put(disk, linker_script, "/lib/linker.ld")

        safe_mkdir(disk, "/lib/python")

    # Remove deprecated custom browser binary if present
    try:
        disk.delete("/applications/browser")
    except Exception:
        pass

    # 5b. Upload generated/system .ico icons and customizable layout files
    icons_dir = project_root / "build" / "system" / "icons"
    if not icons_dir.is_dir() or not any(icons_dir.glob("*.ico")):
        gen_script = project_root / "tools" / "generate_icons.py"
        if gen_script.is_file():
            subprocess.run(
                [sys.executable, str(gen_script), "--project-root", str(project_root), "--out-dir", str(icons_dir)],
                check=False,
            )
    if icons_dir.is_dir():
        for stale_sense_sub in ("/system/icons/SENSE: The Game/icon.ico", "/system/icons/SENSE: The Game",
                                "/system/icons/SENSE-The-Game/icon.ico", "/system/icons/SENSE-The-Game"):
            try:
                disk.delete(stale_sense_sub)
            except Exception:
                pass
        try:
            for existing, _ in disk.ls("/system/icons"):
                if existing.endswith(".bmp"):
                    disk.delete(f"/system/icons/{existing}")
        except Exception:
            pass
        ico_files = sorted(icons_dir.glob("*.ico"))
        if ico_files:
            print(f"Uploading {len(ico_files)} system/application .ico icon(s) to /system/icons...")
            for ico in ico_files:
                safe_put(disk, ico, f"/system/icons/{ico.name}")

    sense_ico = project_root / "third_party" / "SENSE-The-Game" / "app" / "src" / "main" / "assets" / "icon.ico"
    if sense_ico.is_file():
        safe_put(disk, sense_ico, "/system/icons/sense.ico")

    layouts_dir = project_root / "assets" / "layouts"
    if layouts_dir.is_dir():
        for stale_lay in ("/system/layouts/win11_modern.lay", "/system/layouts/win10_classic.lay"):
            try:
                disk.delete(stale_lay)
            except Exception:
                pass
        lay_files = sorted(layouts_dir.glob("*.lay"))
        if lay_files:
            print(f"Uploading {len(lay_files)} layout profile(s) to /system/layouts...")
            for lf in lay_files:
                safe_put(disk, lf, f"/system/layouts/{lf.name}")

    app_meta_dir = project_root / "assets" / "app_meta"
    if app_meta_dir.is_dir():
        meta_files = sorted(app_meta_dir.glob("*.meta"))
        if meta_files:
            print(f"Uploading {len(meta_files)} application metadata file(s) to /system/meta...")
            for mf in meta_files:
                safe_put(disk, mf, f"/system/meta/{mf.name}")

    # 6. Upload Firefox (x86_64 ELF64) + Alpine/GTK3/Wayland sysroot when present and disk has enough space (or --with-firefox)
    ports_dir = project_root / "ports"
    ff_rootfs = ports_dir / "ff_rootfs"
    base_rootfs = ports_dir / "rootfs"
    have_ff_stage = (ff_rootfs / "applications" / "ff" / "firefox").is_file()
    disk_bytes = image.stat().st_size if image.exists() else 0
    should_stage_ff = have_ff_stage and (
        with_firefox is True or (with_firefox is None and disk_bytes >= 384 * 1024 * 1024)
    )
    if should_stage_ff:
        print("Uploading Firefox (ports/rootfs + ports/ff_rootfs)...")
        n_base = upload_directory_tree(disk, base_rootfs)
        n_ff = upload_directory_tree(disk, ff_rootfs)
        print(f"Uploaded Firefox runtime ({n_base} sysroot files, {n_ff} Firefox files).")
    elif have_ff_stage and with_firefox is None:
        print(
            f"Note: Skipping Firefox rootfs (~300MB) because {image.name} is < 384MB; "
            "use DISK_SIZE_MB=2048 (or >= 512MB) or --with-firefox to bundle /applications/ff."
        )


def main():
    parser = argparse.ArgumentParser(
        description="Load all built applications, libraries, headers, toolchains, and tests into an IPO_OS disk image."
    )
    repo_root = Path(__file__).resolve().parent.parent

    # Allow specifying disk image via positional argument, --disk, -d, or --image
    parser.add_argument(
        "disk_pos",
        nargs="?",
        type=Path,
        default=None,
        help="Optional path to target disk image file (positional shortcut).",
    )
    parser.add_argument(
        "-d",
        "--disk",
        "--image",
        dest="disk_flag",
        type=Path,
        default=None,
        help="Path to target disk image file (e.g. build/disk.img or /path/to/IPO_OS/build/disk.img).",
    )
    parser.add_argument(
        "--project-root",
        type=Path,
        default=repo_root,
        help="Root directory of the IPO_OS_Software repository.",
    )
    parser.add_argument(
        "--start-lba",
        type=int,
        default=4096,
        help="Starting LBA of IPO_FS partition (default: 4096).",
    )
    parser.add_argument(
        "--apps-dir",
        type=Path,
        default=None,
        help="Directory with compiled application binaries (default: build/applications).",
    )
    parser.add_argument(
        "--toolchain-dir",
        type=Path,
        default=None,
        help="Directory with toolchain binaries (default: build/toolchain).",
    )
    parser.add_argument(
        "--fonts-dir",
        type=Path,
        default=None,
        help="Directory with .fnt font files (default: build/fonts or assets/fonts).",
    )
    parser.add_argument(
        "--format",
        action="store_true",
        dest="auto_format",
        help="Disabled: external formatting is not allowed; format on IPO_OS startup instead.",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Show what would be copied without modifying the disk image.",
    )
    parser.add_argument(
        "--with-firefox",
        action="store_true",
        default=None,
        help="Force-include ports/rootfs and ports/ff_rootfs (Firefox 128.5.0esr) on the disk image.",
    )
    parser.add_argument(
        "--no-firefox",
        action="store_false",
        dest="with_firefox",
        help="Skip ports/rootfs and ports/ff_rootfs even on >= 1GB disk images.",
    )
    args = parser.parse_args()

    # Determine target disk image path:
    # 1. --disk / -d / --image flag
    # 2. Positional disk argument
    # 3. Environment variable IPO_DISK or DISK
    target_disk = None
    if args.disk_flag:
        target_disk = args.disk_flag
    elif args.disk_pos:
        target_disk = args.disk_pos
    elif os.environ.get("IPO_DISK"):
        target_disk = Path(os.environ["IPO_DISK"])
    elif os.environ.get("DISK"):
        target_disk = Path(os.environ["DISK"])
    else:
        print(
            "Error: Target disk path must be specified explicitly.\n"
            "Usage:\n"
            "  python3 tools/load_applications.py --disk /path/to/disk.img\n"
            "  python3 tools/load_applications.py /path/to/disk.img\n"
            "  make load-apps DISK=/path/to/disk.img\n"
            "  ./load_to_disk.sh /path/to/disk.img",
            file=sys.stderr,
        )
        return 1

    if target_disk and target_disk.name in ("IPO_OS.bin", "IPO_OS.img", "IPO_OS.iso"):
        print(
            f"Error: Target '{target_disk}' is the OS kernel/boot binary, not a filesystem disk!\n"
            f"Please specify the disk image path explicitly (e.g. DISK=path/to/disk/disk.img).",
            file=sys.stderr,
        )
        return 1


    try:
        return load_applications_to_disk(
            image_path=target_disk,
            project_root=args.project_root,
            apps_dir=args.apps_dir,
            toolchain_dir=args.toolchain_dir,
            fonts_dir=args.fonts_dir,
            start_lba=args.start_lba,
            dry_run=args.dry_run,
            auto_format=args.auto_format,
            with_firefox=args.with_firefox,
        )
    except Exception as e:
        print(f"Error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
