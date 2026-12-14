#!/usr/bin/env python3
"""
Format disk image via IPO_OS kernel in headless QEMU.
"""

import argparse
import os
import struct
import subprocess
import sys
import time
from pathlib import Path

FS_START_LBA = 4096
SECTOR_SIZE = 512
IPO_FS_MAGIC = b"IPO_FS\x00\x00"


def inject_mbr_partition_table(boot_sector: bytes, total_sectors: int) -> bytes:
    """Injects MBR Partition 1 entry at bytes 446..461 of sector 0."""
    if len(boot_sector) < 512:
        boot_sector = boot_sector.ljust(512, b"\x00")
    mbr = bytearray(boot_sector[:512])

    part_count = min(max(0, total_sectors - FS_START_LBA), 0xFFFFFFFF)
    part1_entry = struct.pack(
        "<B3sB3sII",
        0x80,                 # Bootable active
        b"\x00\x20\x21",      # CHS start
        0x83,                 # Type 0x83 (Linux / IPO_FS)
        b"\xfe\xff\xff",      # CHS end
        FS_START_LBA,         # LBA Start: 4096
        part_count,           # Sectors count
    )

    mbr[446:462] = part1_entry
    mbr[462:510] = b"\x00" * (510 - 462)
    mbr[510] = 0x55
    mbr[511] = 0xAA
    return bytes(mbr)


def is_disk_formatted(disk_path: Path) -> bool:
    """Check if disk has valid IPO_FS superblock at FS_START_LBA."""
    if not disk_path.exists() or disk_path.stat().st_size < (FS_START_LBA + 1) * SECTOR_SIZE:
        return False
    try:
        with open(disk_path, "rb") as f:
            f.seek(FS_START_LBA * SECTOR_SIZE)
            magic = f.read(8)
            return magic[:6] == b"IPO_FS"
    except Exception:
        return False


def main():
    parser = argparse.ArgumentParser(description="Format virtual disk using IPO_OS native kernel in QEMU.")
    repo_root = Path(__file__).resolve().parent.parent
    sibling_os_image = repo_root.parent / "IPO_OS" / "build" / "IPO_OS.bin"
    parser.add_argument("--disk", type=Path, default=repo_root / "build" / "disks" / "disk.img", help="Target disk image")
    parser.add_argument(
        "--os-image",
        type=Path,
        default=sibling_os_image if sibling_os_image.exists() else None,
        help="Unified OS bootable binary (IPO_OS.bin)",
    )
    parser.add_argument("--boot", type=Path, default=repo_root / "build" / "boot" / "boot.bin", help="Bootloader binary")
    parser.add_argument("--kernel", type=Path, default=repo_root / "build" / "kernel" / "kernel.bin", help="Kernel binary")
    parser.add_argument("--qemu", type=str, default="qemu-system-x86_64", help="QEMU executable")
    parser.add_argument("--size-mb", type=int, default=2048, help="Disk size in megabytes (default: 2048)")
    parser.add_argument("--force", action="store_true", help="Force reformat even if already formatted")
    parser.add_argument("--timeout", type=float, default=120.0, help="Maximum timeout in seconds to wait for OS mount")
    args = parser.parse_args()

    disk_path = args.disk.resolve()
    os_image = args.os_image.resolve() if args.os_image else None
    boot_bin = args.boot.resolve()
    kernel_bin = args.kernel.resolve()

    # Check if disk already contains an embedded bootloader in LBA 0
    has_embedded_boot = False
    if disk_path.exists() and disk_path.stat().st_size >= (FS_START_LBA + 10) * SECTOR_SIZE and not args.force:
        with open(disk_path, "rb") as f:
            s0 = f.read(512)
        has_embedded_boot = (s0[510:512] == b"\x55\xaa" and any(b != 0 for b in s0[:446]))

    if not has_embedded_boot:
        if os_image is not None:
            if not os_image.exists():
                print(f"Error: {os_image} not found.", file=sys.stderr)
                return 1
        elif not boot_bin.exists() or not kernel_bin.exists():
            print(f"Error: {boot_bin} or {kernel_bin} not found. Specify --os-image IPO_OS.bin or build boot/kernel first.", file=sys.stderr)
            return 1

    # Check if disk is already formatted
    if not args.force and is_disk_formatted(disk_path):
        print(f"Disk {disk_path} is already formatted with IPO_FS.")
        return 0

    if disk_path.exists() and disk_path.stat().st_size >= 1024 * 1024:
        total_bytes = disk_path.stat().st_size
        size_mb = total_bytes // (1024 * 1024)
    else:
        size_mb = args.size_mb
        total_bytes = size_mb * 1024 * 1024

    total_sectors = total_bytes // SECTOR_SIZE

    print(f"Preparing {disk_path} ({size_mb} MB) for in-kernel formatting...")
    disk_path.parent.mkdir(parents=True, exist_ok=True)

    # Create / zero the disk image if needed or forced
    if not disk_path.exists() or args.force:
        with open(disk_path, "wb") as f:
            f.seek(total_bytes - 1)
            f.write(b"\x00")
        has_embedded_boot = False

    if has_embedded_boot:
        # Boot the disk itself directly over AHCI so IPO_OS formats its own IPO_FS partition.
        qemu_cmd = [
            args.qemu,
            "-M", "pc",
            "-cpu", "qemu64,+rdrand",
            "-m", "1024",
            "-device", "ahci,id=ahci0",
            "-drive", f"format=raw,file={disk_path},if=none,id=tgt0,file.locking=off",
            "-device", "ide-hd,drive=tgt0,bus=ahci0.0",
            "-vga", "std",
            "-display", "none",
            "-serial", "stdio",
            "-monitor", "none",
            "-no-reboot",
            "-no-shutdown",
        ]
    else:
        # Clear 0x55AA temporarily before booting helper kernel so ipo_fs_install selects AHCI data disk cleanly.
        with open(disk_path, "r+b") as f:
            f.seek(0)
            sector0 = bytearray(f.read(512).ljust(512, b"\x00"))
            if sector0[510:512] == b"\x55\xaa":
                sector0[510:512] = b"\x00\x00"
                f.seek(0)
                f.write(sector0)

        boot_kernel_img = repo_root / "build" / "boot_kernel.img"
        if os_image is not None:
            boot_kernel_data = os_image.read_bytes()
        else:
            with open(boot_bin, "rb") as fb, open(kernel_bin, "rb") as fk:
                boot_kernel_data = fb.read().ljust(512, b"\x00")[:512] + (b"\x00" * (33 * 512)) + fk.read()
        pad = (len(boot_kernel_data) + 511) // 512 * 512
        boot_kernel_data = boot_kernel_data.ljust(pad, b"\x00")
        with open(boot_kernel_img, "wb") as fbk:
            fbk.write(boot_kernel_data)

        qemu_cmd = [
            args.qemu,
            "-M", "pc",
            "-cpu", "qemu64,+rdrand",
            "-m", "1024",
            "-drive", f"format=raw,file={boot_kernel_img},if=ide,index=0,file.locking=off",
            "-device", "ahci,id=ahci0",
            "-drive", f"format=raw,file={disk_path},if=none,id=tgt0,file.locking=off",
            "-device", "ide-hd,drive=tgt0,bus=ahci0.0",
            "-vga", "std",
            "-display", "none",
            "-serial", "stdio",
            "-monitor", "none",
            "-no-reboot",
            "-no-shutdown",
        ]

    print("Booting IPO_OS kernel in headless mode to format & mount filesystem...")
    proc = subprocess.Popen(
        qemu_cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        bufsize=1
    )

    t0 = time.time()
    mounted = False
    log_lines = []

    try:
        while time.time() - t0 < args.timeout:
            line = proc.stdout.readline()
            if not line:
                if proc.poll() is not None:
                    break
                time.sleep(0.05)
                continue

            stripped = line.strip()
            log_lines.append(stripped)

            if "Formatting" in stripped or "[ipo_fs] Format " in stripped or "[ipo_fs] Updated GPT" in stripped:
                print(f"  [kernel] {stripped}")
            elif "Mounted IPO_FS" in stripped:
                print(f"  [kernel] {stripped}")
                mounted = True
                break

    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=1)

    if not mounted:
        print("Error: IPO_OS did not mount the filesystem within the timeout period.", file=sys.stderr)
        print("Last serial output lines:", file=sys.stderr)
        for l in log_lines[-15:]:
            print(f"  {l}", file=sys.stderr)
        return 1

    # Ensure MBR partition table is present on data-only disks after OS format finishes.
    if not has_embedded_boot:
        with open(disk_path, "r+b") as f:
            f.seek(0)
            sector0 = f.read(512)
            if sector0[510:512] != b"\x55\xaa":
                updated_mbr = inject_mbr_partition_table(sector0, total_sectors)
                f.seek(0)
                f.write(updated_mbr)

    # Verify that the disk actually contains the superblock
    if not is_disk_formatted(disk_path):
        print(f"Error: {disk_path} did not contain valid IPO_FS superblock after OS format.", file=sys.stderr)
        return 1

    elapsed = time.time() - t0
    print(f"✓ IPO_FS filesystem formatted and mounted by IPO_OS kernel in {elapsed:.2f}s.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

