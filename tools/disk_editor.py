#!/usr/bin/env python3

import argparse
import os
import struct
import sys
import time

try:
    import fcntl
except ImportError:
    fcntl = None

BLOCK_SIZE = 512
IPO_FS_SB_HOST_BUSY = 0x80000000
IPO_FS_SB_HOST_SEQ_MASK = 0x7FFFFFFF
IPO_INODE_EXTENTS = 4
IPO_EXTENT_NODE_EXTENTS = 20
IPO_INODE_TYPE_DIR = 0x1
IPO_INODE_TYPE_FILE = 0x2
IPO_FS_FLAG_LINKED_EXTENTS = 0x0001
IPO_FS_FLAG_DYNAMIC_INODES = 0x0002

SB_FMT = '<8sQIIQQQQQIIQQQQ'
SB_SIZE = struct.calcsize(SB_FMT)

CHUNK_DESC_FMT = '<QQQII'
CHUNK_DESC_SIZE = struct.calcsize(CHUNK_DESC_FMT)
IPO_CHUNK_NODE_CHUNKS = 15
CHUNK_NODE_HDR_FMT = '<IIQ'
CHUNK_NODE_HDR_SIZE = struct.calcsize(CHUNK_NODE_HDR_FMT)

EXTENT_FMT = '<QQII'
EXTENT_SIZE = struct.calcsize(EXTENT_FMT)

INODE_FMT = '<IIQ' + ('QQII' * IPO_INODE_EXTENTS) + 'Q8s'
INODE_SIZE = struct.calcsize(INODE_FMT)
INODES_PER_BLOCK = BLOCK_SIZE // INODE_SIZE
DIRENTRY_HDR_FMT = '<IIIBBBB'
DIRENTRY_HDR_SIZE = struct.calcsize(DIRENTRY_HDR_FMT)


def _pack_direntry_hdr(ino, rec_len, name_len, typ):
    return struct.pack(
        DIRENTRY_HDR_FMT,
        ino & 0xFFFFFFFF,
        rec_len,
        name_len,
        typ,
        (ino >> 32) & 0xFF,
        (ino >> 40) & 0xFF,
        (ino >> 48) & 0xFF,
    )


def _unpack_direntry_hdr(raw_hdr):
    ino_lo, rec_len, name_len, typ, hi0, hi1, hi2 = struct.unpack(DIRENTRY_HDR_FMT, raw_hdr)
    ino = ino_lo | (hi0 << 32) | (hi1 << 40) | (hi2 << 48)
    return ino, rec_len, name_len, typ


class DiskError(Exception):
    pass


class DiskImage:
    def __init__(self, path, start_lba=4096, require_format=False):
        if not os.path.exists(path):
            raise DiskError(f"image not found: {path}")
        self.path = path
        self.start_lba = start_lba
        self.f = open(path, 'r+b', buffering=0)
        self.sb = None
        self._inode_alloc_hint = 0
        self._block_alloc_hint = 0
        self._host_write_active = False
        self._host_flock = False
        self._last_heartbeat = 0.0
        try:
            self._load_superblock()
        except DiskError as e:
            if require_format:
                self.sb = None
            else:
                self.f.close()
                raise

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.close()

    def _begin_host_write(self):
        if self._host_write_active:
            now = time.monotonic()
            if now - self._last_heartbeat >= 0.15 and self.sb is not None:
                seq = ((self.sb.get('reserved', 0) & IPO_FS_SB_HOST_SEQ_MASK) + 1) & IPO_FS_SB_HOST_SEQ_MASK
                if seq == 0:
                    seq = 1
                self.sb['reserved'] = IPO_FS_SB_HOST_BUSY | seq
                self._save_superblock(raw_write=True)
                self._last_heartbeat = now
            return
        if fcntl is not None and not self._host_flock:
            try:
                fcntl.flock(self.f.fileno(), fcntl.LOCK_EX)
                self._host_flock = True
            except OSError:
                pass
        if self.sb is not None:
            try:
                self._load_superblock()
            except DiskError:
                pass
            seq = ((self.sb.get('reserved', 0) & IPO_FS_SB_HOST_SEQ_MASK) + 1) & IPO_FS_SB_HOST_SEQ_MASK
            if seq == 0:
                seq = 1
            self.sb['reserved'] = IPO_FS_SB_HOST_BUSY | seq
            self._save_superblock(raw_write=True)
        self._host_write_active = True
        self._last_heartbeat = time.monotonic()

    def close(self):
        if not self.f or self.f.closed:
            return
        try:
            if self._host_write_active and self.sb is not None:
                self.f.flush()
                try:
                    os.fsync(self.f.fileno())
                except OSError:
                    pass
                seq = ((self.sb.get('reserved', 0) & IPO_FS_SB_HOST_SEQ_MASK) + 1) & IPO_FS_SB_HOST_SEQ_MASK
                if seq == 0:
                    seq = 1
                self.sb['reserved'] = seq
                self._save_superblock(raw_write=True)
                self._host_write_active = False
            self.f.flush()
            try:
                os.fsync(self.f.fileno())
            except OSError:
                pass
        finally:
            if fcntl is not None and self._host_flock:
                try:
                    fcntl.flock(self.f.fileno(), fcntl.LOCK_UN)
                except OSError:
                    pass
                self._host_flock = False
            self.f.close()

    # ================= BLOCK IO =================

    def _seek_block(self, idx):
        if idx < 0:
            raise DiskError(f"invalid negative block index: {idx}")
        self.f.seek((self.start_lba + idx) * BLOCK_SIZE)

    def read_blocks(self, idx, count):
        if count <= 0:
            return b''
        need = count * BLOCK_SIZE
        self._seek_block(idx)
        chunks = []
        got = 0
        while got < need:
            c = self.f.read(need - got)
            if not c:
                raise DiskError("short read")
            chunks.append(c)
            got += len(c)
        return chunks[0] if len(chunks) == 1 else b''.join(chunks)

    def write_blocks(self, idx, data, raw_write=False):
        nbytes = len(data)
        if nbytes == 0:
            return
        if nbytes % BLOCK_SIZE != 0:
            raise DiskError("bad block size")
        if not raw_write:
            self._begin_host_write()
        self._seek_block(idx)
        mv = memoryview(data)
        sent = 0
        while sent < nbytes:
            w = self.f.write(mv[sent:])
            if not w:
                raise DiskError("short write")
            sent += w

    def read_block(self, idx):
        return self.read_blocks(idx, 1)

    def write_block(self, idx, data):
        if len(data) != BLOCK_SIZE:
            raise DiskError("bad block size")
        self.write_blocks(idx, data)

    # ================= SUPERBLOCK =================

    def _load_superblock(self):
        buf = self.read_block(0)
        sb = struct.unpack(SB_FMT, buf[:SB_SIZE])
        if sb[0].rstrip(b'\x00') != b'IPO_FS':
            raise DiskError("not IPO_FS")
        inode_count = sb[4]
        primary_inodes = sb[9]
        dyn_inodes_cnt = sb[13]
        if primary_inodes == 0 and inode_count > 0:
            primary_inodes = max(0, inode_count - dyn_inodes_cnt)
        self.sb = {
            'fs_size_blocks': sb[1],
            'block_size': sb[2],
            'flags': sb[3],
            'inode_count': inode_count,
            'inode_bitmap_start': sb[5],
            'block_bitmap_start': sb[6],
            'inode_table_start': sb[7],
            'data_blocks_start': sb[8],
            'primary_inodes': primary_inodes,
            'reserved': sb[10],
            'dynamic_chunk_tree': sb[11],
            'dynamic_chunks_count': sb[12],
            'dynamic_inodes_count': dyn_inodes_cnt,
            'dynamic_inodes_used': sb[14],
        }

    def _save_superblock(self, raw_write=False):
        magic = b'IPO_FS\x00\x00'
        sb_data = struct.pack(SB_FMT,
            magic,
            self.sb['fs_size_blocks'],
            self.sb['block_size'],
            self.sb['flags'],
            self.sb['inode_count'],
            self.sb['inode_bitmap_start'],
            self.sb['block_bitmap_start'],
            self.sb['inode_table_start'],
            self.sb['data_blocks_start'],
            self.sb['primary_inodes'],
            self.sb.get('reserved', 0),
            self.sb['dynamic_chunk_tree'],
            self.sb['dynamic_chunks_count'],
            self.sb['dynamic_inodes_count'],
            self.sb['dynamic_inodes_used'],
        )
        sb_block = bytearray(self.read_block(0))
        sb_block[:SB_SIZE] = sb_data
        self.write_blocks(0, bytes(sb_block), raw_write=raw_write)

    def format_disk(self, total_inodes=None):
        """Format disk with a new IPO_FS filesystem"""
        # Get disk size  
        self.f.seek(0, 2)  # seek to end
        disk_size = self.f.tell() // BLOCK_SIZE
        total_blocks = disk_size - self.start_lba
        
        if total_blocks < 100:
            raise DiskError("disk too small")

        if total_inodes is None:
            total_inodes = max(1, total_blocks // 16)
        # Calculate layout
        inode_bitmap_blocks = (total_inodes + 4095) // 4096
        block_bitmap_blocks = (total_blocks + 4095) // 4096
        inode_table_blocks = (total_inodes * INODE_SIZE + BLOCK_SIZE - 1) // BLOCK_SIZE
        
        inode_bitmap_start = 1
        block_bitmap_start = inode_bitmap_start + inode_bitmap_blocks
        inode_table_start = block_bitmap_start + block_bitmap_blocks
        data_blocks_start = inode_table_start + inode_table_blocks
        
        # Create superblock
        self.sb = {
            'fs_size_blocks': total_blocks,
            'block_size': BLOCK_SIZE,
            'flags': IPO_FS_FLAG_LINKED_EXTENTS | IPO_FS_FLAG_DYNAMIC_INODES,
            'inode_count': total_inodes,
            'inode_bitmap_start': inode_bitmap_start,
            'block_bitmap_start': block_bitmap_start,
            'inode_table_start': inode_table_start,
            'data_blocks_start': data_blocks_start,
            'primary_inodes': total_inodes,
            'reserved': 0,
            'dynamic_chunk_tree': 0,
            'dynamic_chunks_count': 0,
            'dynamic_inodes_count': 0,
            'dynamic_inodes_used': 0,
        }
        
        # Write superblock
        magic = b'IPO_FS\x00\x00'
        sb_data = struct.pack(SB_FMT,
            magic,
            self.sb['fs_size_blocks'],
            self.sb['block_size'],
            self.sb['flags'],
            self.sb['inode_count'],
            self.sb['inode_bitmap_start'],
            self.sb['block_bitmap_start'],
            self.sb['inode_table_start'],
            self.sb['data_blocks_start'],
            self.sb['primary_inodes'],
            0,
            0,
            0,
            0,
            0,
        )
        # Pad to BLOCK_SIZE
        sb_block = sb_data + b'\x00' * (BLOCK_SIZE - len(sb_data))
        self.write_block(0, sb_block)
        
        # Zero out bitmaps and inode table
        zero_block = b'\x00' * BLOCK_SIZE
        for i in range(inode_bitmap_start, inode_table_start + inode_table_blocks):
            self.write_block(i, zero_block)
        
        # Allocate root inode and create root directory
        self.bitmap_set(inode_bitmap_start, 0, 1)  # inode 1 is root
        root_block = self.allocate_block()
        root_inode = self.empty_inode()
        root_inode['mode'] = IPO_INODE_TYPE_DIR
        root_inode['links_count'] = 2
        root_inode['extents'][0] = {
            'logical_block': 0,
            'physical_block': root_block,
            'block_count': 1,
            'flags': 0,
        }
        dots = bytearray(BLOCK_SIZE)
        dots[:40] = self.pack_dir_dots(1, 1)
        self.write_block(root_block, bytes(dots))
        root_inode['size'] = 40
        self.write_inode(1, root_inode)
        
        # Create /applications directory
        self.bitmap_set(inode_bitmap_start, 1, 1)  # inode 2 is /applications
        app_block = self.allocate_block()
        app_inode = self.empty_inode()
        app_inode['mode'] = IPO_INODE_TYPE_DIR | 0x80000000
        app_inode['links_count'] = 2
        app_inode['extents'][0] = {
            'logical_block': 0,
            'physical_block': app_block,
            'block_count': 1,
            'flags': 0,
        }
        dots = bytearray(BLOCK_SIZE)
        dots[:40] = self.pack_dir_dots(2, 1)
        self.write_block(app_block, bytes(dots))
        app_inode['size'] = 40
        self.write_inode(2, app_inode)
        self.dir_add_entry(1, 'applications', 2, IPO_INODE_TYPE_DIR)

        # Create /autorun file (empty, protected)
        self.bitmap_set(inode_bitmap_start, 2, 1)  # inode 3 is /autorun
        ar_inode = self.empty_inode()
        ar_inode['mode'] = IPO_INODE_TYPE_FILE | 0x80000000
        ar_inode['links_count'] = 1
        self.write_inode(3, ar_inode)
        self.dir_add_entry(1, 'autorun', 3, IPO_INODE_TYPE_FILE)
        
        print("Disk formatted successfully")
    # ================= INODES =================

    def _locate_inode_block_offset(self, ino):
        if ino <= 0 or ino > self.sb['inode_count']:
            raise DiskError("invalid inode")
        if ino <= self.sb['primary_inodes']:
            idx = ino - 1
            return self.sb['inode_table_start'] + idx // INODES_PER_BLOCK, (idx % INODES_PER_BLOCK) * INODE_SIZE
        curr = self.sb.get('dynamic_chunk_tree', 0)
        seen = set()
        while curr != 0 and curr not in seen:
            seen.add(curr)
            raw = self.read_block(curr)
            count, flags, next_node = struct.unpack_from(CHUNK_NODE_HDR_FMT, raw, 0)
            for i in range(min(count, IPO_CHUNK_NODE_CHUNKS)):
                off = CHUNK_NODE_HDR_SIZE + i * CHUNK_DESC_SIZE
                start_ino, tbl_blk, bmp, cnt, free_cnt = struct.unpack_from(CHUNK_DESC_FMT, raw, off)
                if start_ino <= ino < start_ino + cnt:
                    idx = ino - start_ino
                    return tbl_blk + idx // INODES_PER_BLOCK, (idx % INODES_PER_BLOCK) * INODE_SIZE
            curr = next_node
        raise DiskError(f"dynamic inode {ino} chunk not found")

    def read_inode(self, ino):
        block, offset = self._locate_inode_block_offset(ino)
        raw = self.read_block(block)[offset:offset + INODE_SIZE]
        mode, links_count, size = struct.unpack_from('<IIQ', raw, 0)
        extents = []
        for i in range(IPO_INODE_EXTENTS):
            e_off = 16 + i * 24
            l_blk, p_blk, b_cnt, flg = struct.unpack_from('<QQII', raw, e_off)
            extents.append({
                'logical_block': l_blk,
                'physical_block': p_blk,
                'block_count': b_cnt,
                'flags': flg,
            })
        next_extent_node = struct.unpack_from('<Q', raw, 16 + IPO_INODE_EXTENTS * 24)[0]
        return {
            'mode': mode,
            'links_count': links_count,
            'size': size,
            'extents': extents,
            'next_extent_node': next_extent_node,
        }

    def write_inode(self, ino, inode):
        block, offset = self._locate_inode_block_offset(ino)
        buf = bytearray(self.read_block(block))
        packed = bytearray(INODE_SIZE)
        struct.pack_into('<IIQ', packed, 0, inode['mode'], inode['links_count'], inode['size'])
        for i in range(IPO_INODE_EXTENTS):
            ext = inode['extents'][i] if i < len(inode['extents']) else {'logical_block': 0, 'physical_block': 0, 'block_count': 0, 'flags': 0}
            struct.pack_into('<QQII', packed, 16 + i * 24, ext['logical_block'], ext['physical_block'], ext['block_count'], ext['flags'])
        struct.pack_into('<Q8s', packed, 16 + IPO_INODE_EXTENTS * 24, inode.get('next_extent_node', 0), b'\x00' * 8)
        buf[offset:offset + INODE_SIZE] = packed
        self.write_block(block, bytes(buf))

    def empty_inode(self):
        return {
            'mode': 0,
            'links_count': 0,
            'size': 0,
            'extents': [{'logical_block': 0, 'physical_block': 0, 'block_count': 0, 'flags': 0} for _ in range(IPO_INODE_EXTENTS)],
            'next_extent_node': 0,
        }

    def free_block_range(self, phys_start, count):
        if count <= 0:
            return
        data_start = self.sb['data_blocks_start']
        fs_end = self.sb['fs_size_blocks']
        if phys_start < data_start:
            delta = data_start - phys_start
            phys_start += delta
            count -= delta
        if phys_start + count > fs_end:
            count = fs_end - phys_start
        if count <= 0:
            return
        bit_start = phys_start - data_start
        bit_end = bit_start + count
        bits_per_blk = BLOCK_SIZE * 8
        first_blk = bit_start // bits_per_blk
        cur_bit = bit_start
        while cur_bit < bit_end:
            blk_idx = cur_bit // bits_per_blk
            blk_end = min(bit_end, (blk_idx + 1) * bits_per_blk)
            bmap_lba = self.sb['block_bitmap_start'] + blk_idx
            buf = bytearray(self.read_block(bmap_lba))
            local_start = cur_bit - blk_idx * bits_per_blk
            local_end = blk_end - blk_idx * bits_per_blk
            # Clear byte-aligned middle quickly, bit masks at ends
            while local_start < local_end:
                byte_idx = local_start >> 3
                bit_in_byte = local_start & 7
                if bit_in_byte == 0 and (local_end - local_start) >= 8:
                    buf[byte_idx] = 0
                    local_start += 8
                else:
                    buf[byte_idx] &= ~(1 << bit_in_byte) & 0xFF
                    local_start += 1
            self.write_block(bmap_lba, bytes(buf))
            cur_bit = blk_end
        if first_blk < self._block_alloc_hint:
            self._block_alloc_hint = first_blk

    def free_inode_blocks(self, inode):
        # Free primary extents
        for ext in inode.get('extents', []):
            if ext['block_count'] > 0 and ext['physical_block'] >= self.sb['data_blocks_start']:
                self.free_block_range(ext['physical_block'], ext['block_count'])
            ext['block_count'] = 0
            ext['physical_block'] = 0
            ext['logical_block'] = 0

        # Free chained extent nodes
        curr = inode.get('next_extent_node', 0)
        seen = set()
        while curr != 0 and curr not in seen:
            if curr < self.sb['data_blocks_start'] or curr >= self.sb['fs_size_blocks']:
                break
            seen.add(curr)
            raw = self.read_block(curr)
            count, flags, next_node = struct.unpack_from('<IIQ', raw, 0)
            count = min(count, IPO_EXTENT_NODE_EXTENTS)
            for i in range(count):
                e_off = 16 + i * 24
                l_blk, p_blk, b_cnt, flg = struct.unpack_from('<QQII', raw, e_off)
                if b_cnt > 0 and p_blk >= self.sb['data_blocks_start'] and p_blk < self.sb['fs_size_blocks']:
                    self.free_block_range(p_blk, b_cnt)
            self.free_block_range(curr, 1)
            curr = next_node
        inode['next_extent_node'] = 0

    # ================= BITMAPS =================

    def bitmap_get(self, start, bit):
        if bit < 0:
            return 0
        byte = bit // 8
        block = byte // BLOCK_SIZE
        off = byte % BLOCK_SIZE
        if start + block >= self.sb['fs_size_blocks']:
            return 0
        return (self.read_block(start + block)[off] >> (bit & 7)) & 1

    def bitmap_set(self, start, bit, val):
        if bit < 0:
            return
        byte = bit // 8
        block = byte // BLOCK_SIZE
        off = byte % BLOCK_SIZE
        if start + block >= self.sb['fs_size_blocks']:
            return
        buf = bytearray(self.read_block(start + block))
        if val:
            buf[off] |= 1 << (bit & 7)
        else:
            buf[off] &= ~(1 << (bit & 7)) & 0xFF
        self.write_block(start + block, bytes(buf))

    # ================= ALLOCATION =================

    def allocate_inode(self):
        primary_inodes = self.sb['primary_inodes']
        if primary_inodes > 0:
            bits_per_blk = BLOCK_SIZE * 8
            num_bmp_blocks = (primary_inodes + bits_per_blk - 1) // bits_per_blk
            start_b = self._inode_alloc_hint % num_bmp_blocks
            full_ff = b'\xff' * BLOCK_SIZE
            for pass_range in (range(start_b, num_bmp_blocks), range(0, start_b)):
                b = pass_range.start
                end_b = pass_range.stop
                while b < end_b:
                    batch = min(64, end_b - b)
                    chunk = self.read_blocks(self.sb['inode_bitmap_start'] + b, batch)
                    for sub in range(batch):
                        blk_idx = b + sub
                        sec = chunk[sub * BLOCK_SIZE:(sub + 1) * BLOCK_SIZE]
                        if sec == full_ff:
                            continue
                        for byte_idx in range(BLOCK_SIZE):
                            bv = sec[byte_idx]
                            if bv != 0xFF:
                                for bit in range(8):
                                    if not (bv & (1 << bit)):
                                        bit_idx = (blk_idx * bits_per_blk) + (byte_idx * 8) + bit
                                        if bit_idx >= primary_inodes:
                                            break
                                        buf = bytearray(sec)
                                        buf[byte_idx] |= (1 << bit)
                                        self.write_block(self.sb['inode_bitmap_start'] + blk_idx, bytes(buf))
                                        self._inode_alloc_hint = blk_idx
                                        ino = bit_idx + 1
                                        self.write_inode(ino, self.empty_inode())
                                        return ino
                    b += batch
        # Search existing dynamic chunks
        curr = self.sb.get('dynamic_chunk_tree', 0)
        last_node_blk = 0
        last_raw = None
        seen = set()
        while curr != 0 and curr not in seen:
            seen.add(curr)
            raw = bytearray(self.read_block(curr))
            count, flags, next_node = struct.unpack_from(CHUNK_NODE_HDR_FMT, raw, 0)
            for i in range(min(count, IPO_CHUNK_NODE_CHUNKS)):
                off = CHUNK_NODE_HDR_SIZE + i * CHUNK_DESC_SIZE
                start_ino, tbl_blk, bmp, cnt, free_cnt = struct.unpack_from(CHUNK_DESC_FMT, raw, off)
                if free_cnt > 0:
                    for bit in range(cnt):
                        if not (bmp & (1 << bit)):
                            bmp |= (1 << bit)
                            free_cnt -= 1
                            struct.pack_into(CHUNK_DESC_FMT, raw, off, start_ino, tbl_blk, bmp, cnt, free_cnt)
                            self.write_block(curr, bytes(raw))
                            self.sb['dynamic_inodes_used'] += 1
                            self._save_superblock()
                            ino = start_ino + bit
                            self.write_inode(ino, self.empty_inode())
                            return ino
            last_node_blk = curr
            last_raw = raw
            curr = next_node
        # Allocate a new 64-inode dynamic chunk
        chunk_ino_cnt = 64
        tbl_blocks = (chunk_ino_cnt * INODE_SIZE + BLOCK_SIZE - 1) // BLOCK_SIZE
        # Reserve contiguous blocks in data bitmap
        tbl_blk, alloc_cnt = self.allocate_block_range(tbl_blocks, zero=True, require_exact=True)
        if tbl_blk < 0 or alloc_cnt < tbl_blocks:
            return -1
        start_ino = self.sb['inode_count'] + 1
        new_bmp = 1
        new_free = chunk_ino_cnt - 1

        if last_node_blk != 0 and last_raw is not None:
            count, flags, next_node = struct.unpack_from(CHUNK_NODE_HDR_FMT, last_raw, 0)
            if count < IPO_CHUNK_NODE_CHUNKS:
                off = CHUNK_NODE_HDR_SIZE + count * CHUNK_DESC_SIZE
                struct.pack_into(CHUNK_DESC_FMT, last_raw, off, start_ino, tbl_blk, new_bmp, chunk_ino_cnt, new_free)
                struct.pack_into('<I', last_raw, 0, count + 1)
                self.write_block(last_node_blk, bytes(last_raw))
            else:
                new_node_blk = self.allocate_block()
                if new_node_blk < 0:
                    return -1
                node_buf = bytearray(BLOCK_SIZE)
                struct.pack_into(CHUNK_NODE_HDR_FMT, node_buf, 0, 1, 0, 0)
                struct.pack_into(CHUNK_DESC_FMT, node_buf, CHUNK_NODE_HDR_SIZE, start_ino, tbl_blk, new_bmp, chunk_ino_cnt, new_free)
                self.write_block(new_node_blk, bytes(node_buf))
                struct.pack_into('<Q', last_raw, 8, new_node_blk)
                self.write_block(last_node_blk, bytes(last_raw))
        else:
            new_node_blk = self.allocate_block()
            if new_node_blk < 0:
                return -1
            node_buf = bytearray(BLOCK_SIZE)
            struct.pack_into(CHUNK_NODE_HDR_FMT, node_buf, 0, 1, 0, 0)
            struct.pack_into(CHUNK_DESC_FMT, node_buf, CHUNK_NODE_HDR_SIZE, start_ino, tbl_blk, new_bmp, chunk_ino_cnt, new_free)
            self.write_block(new_node_blk, bytes(node_buf))
            self.sb['dynamic_chunk_tree'] = new_node_blk

        self.sb['inode_count'] += chunk_ino_cnt
        self.sb['dynamic_chunks_count'] += 1
        self.sb['dynamic_inodes_count'] += chunk_ino_cnt
        self.sb['dynamic_inodes_used'] += 1
        self.sb['flags'] |= IPO_FS_FLAG_DYNAMIC_INODES
        self._save_superblock()
        return start_ino

    def allocate_block_range(self, max_count, zero=False, require_exact=False):
        if max_count <= 0:
            return -1, 0
        total = self.sb['fs_size_blocks'] - self.sb['data_blocks_start']
        if total <= 0:
            return -1, 0
        bits_per_blk = BLOCK_SIZE * 8
        num_bitmap_blocks = (total + bits_per_blk - 1) // bits_per_blk
        start_b = self._block_alloc_hint % num_bitmap_blocks
        full_ff = b'\xff' * BLOCK_SIZE
        want = min(max_count, bits_per_blk)
        for pass_range in (range(start_b, num_bitmap_blocks), range(0, start_b)):
            b = pass_range.start
            end_b = pass_range.stop
            while b < end_b:
                batch = min(64, end_b - b)
                chunk = self.read_blocks(self.sb['block_bitmap_start'] + b, batch)
                for sub in range(batch):
                    blk_idx = b + sub
                    sec = chunk[sub * BLOCK_SIZE:(sub + 1) * BLOCK_SIZE]
                    if sec == full_ff:
                        continue
                    blk_base_bit = blk_idx * bits_per_blk
                    valid_in_blk = min(bits_per_blk, total - blk_base_bit)
                    if valid_in_blk <= 0:
                        continue
                    # Fast byte-level scan for first free bit, then extend contiguous run
                    byte_lim = (valid_in_blk + 7) // 8
                    run_start = -1
                    run_len = 0
                    for byte_idx in range(byte_lim):
                        bv = sec[byte_idx]
                        if bv == 0xFF:
                            if run_len > 0 and not require_exact:
                                break
                            run_start = -1
                            run_len = 0
                            continue
                        if bv == 0 and run_start >= 0:
                            avail = min(8, valid_in_blk - byte_idx * 8)
                            take = min(avail, want - run_len)
                            run_len += take
                            if run_len >= want:
                                break
                            continue
                        for bit in range(8):
                            local_bit = byte_idx * 8 + bit
                            if local_bit >= valid_in_blk:
                                break
                            if (bv & (1 << bit)) == 0:
                                if run_start < 0:
                                    run_start = local_bit
                                run_len += 1
                                if run_len >= want:
                                    break
                            else:
                                if run_len > 0 and not require_exact:
                                    break
                                run_start = -1
                                run_len = 0
                        if run_len >= want or (run_len > 0 and sec[byte_idx] != 0 and not require_exact and run_start < byte_idx * 8 + 8):
                            # Check if run stopped inside this byte
                            if run_start >= 0 and run_len < want:
                                end_local = run_start + run_len
                                if end_local < (byte_idx + 1) * 8 and not require_exact:
                                    break
                    if run_len > 0 and (not require_exact or run_len >= want):
                        buf = bytearray(sec)
                        cur = run_start
                        end_local = run_start + run_len
                        while cur < end_local:
                            bi = cur >> 3
                            if (cur & 7) == 0 and (end_local - cur) >= 8:
                                buf[bi] = 0xFF
                                cur += 8
                            else:
                                buf[bi] |= (1 << (cur & 7))
                                cur += 1
                        self.write_block(self.sb['block_bitmap_start'] + blk_idx, bytes(buf))
                        phys = self.sb['data_blocks_start'] + blk_base_bit + run_start
                        if zero:
                            zeros = b'\x00' * (min(run_len, 256) * BLOCK_SIZE)
                            zoff = 0
                            while zoff < run_len:
                                zc = min(256, run_len - zoff)
                                self.write_blocks(phys + zoff, zeros[:zc * BLOCK_SIZE])
                                zoff += zc
                        self._block_alloc_hint = blk_idx
                        return phys, run_len
                b += batch
        return -1, 0

    def allocate_block(self):
        phys, _ = self.allocate_block_range(1, zero=True, require_exact=True)
        return phys

    # ================= BLOCKS FOR INODE (LINKED EXTENTS) =================

    def get_block_for_inode(self, inode, logical, alloc=False):
        # 1. Search primary extents
        for ext in inode['extents']:
            if ext['block_count'] > 0:
                if ext['logical_block'] <= logical < ext['logical_block'] + ext['block_count']:
                    return ext['physical_block'] + (logical - ext['logical_block'])

        # 2. Search chained extent nodes
        curr = inode.get('next_extent_node', 0)
        last_node_blk = 0
        last_raw = None
        while curr != 0:
            raw = bytearray(self.read_block(curr))
            count, flags, next_node = struct.unpack_from('<IIQ', raw, 0)
            for i in range(min(count, IPO_EXTENT_NODE_EXTENTS)):
                e_off = 16 + i * 24
                l_blk, p_blk, b_cnt, flg = struct.unpack_from('<QQII', raw, e_off)
                if b_cnt > 0 and l_blk <= logical < l_blk + b_cnt:
                    return p_blk + (logical - l_blk)
            last_node_blk = curr
            last_raw = raw
            curr = next_node

        if not alloc:
            return -1

        # 3. Allocate new block
        blk = self.allocate_block()
        if blk < 0:
            raise DiskError("disk full: no free blocks")

        # Check if we can extend the last primary extent
        for ext in inode['extents']:
            if ext['block_count'] > 0 and ext['logical_block'] + ext['block_count'] == logical and ext['physical_block'] + ext['block_count'] == blk:
                ext['block_count'] += 1
                return blk

        # Check for free slot in primary extents
        for ext in inode['extents']:
            if ext['block_count'] == 0:
                ext['logical_block'] = logical
                ext['physical_block'] = blk
                ext['block_count'] = 1
                ext['flags'] = 0
                return blk

        # Check if last chained node can extend its last extent
        if last_node_blk != 0 and last_raw is not None:
            count, flags, next_node = struct.unpack_from('<IIQ', last_raw, 0)
            if count > 0:
                last_off = 16 + (count - 1) * 24
                l_blk, p_blk, b_cnt, flg = struct.unpack_from('<QQII', last_raw, last_off)
                if l_blk + b_cnt == logical and p_blk + b_cnt == blk:
                    struct.pack_into('<QQII', last_raw, last_off, l_blk, p_blk, b_cnt + 1, flg)
                    self.write_block(last_node_blk, bytes(last_raw))
                    return blk

            if count < IPO_EXTENT_NODE_EXTENTS:
                new_off = 16 + count * 24
                struct.pack_into('<QQII', last_raw, new_off, logical, blk, 1, 0)
                struct.pack_into('<I', last_raw, 0, count + 1)
                self.write_block(last_node_blk, bytes(last_raw))
                return blk

        # Need a new chained node block
        new_node_blk = self.allocate_block()
        if new_node_blk < 0:
            raise DiskError("disk full: no free blocks")

        node_buf = bytearray(BLOCK_SIZE)
        struct.pack_into('<IIQ', node_buf, 0, 1, 0, 0)
        struct.pack_into('<QQII', node_buf, 16, logical, blk, 1, 0)
        self.write_block(new_node_blk, bytes(node_buf))

        if last_node_blk != 0 and last_raw is not None:
            struct.pack_into('<Q', last_raw, 8, new_node_blk)
            self.write_block(last_node_blk, bytes(last_raw))
        else:
            inode['next_extent_node'] = new_node_blk

        return blk

    # ================= PATH =================

    def path_resolve(self, path):
        path = os.path.normpath(path)
        if path == '/':
            return 1
        if not path.startswith('/'):
            return -1
    def split_escaped_path(self, path):
        if not path or not path.startswith('/'):
            return None
        parts = []
        i = 0
        n = len(path)
        while i < n:
            while i < n and path[i] == '/':
                i += 1
            if i >= n:
                break
            comp = []
            while i < n and path[i] != '/':
                if path[i] == '\\' and i + 1 < n and path[i + 1] == '/':
                    comp.append('/')
                    i += 2
                else:
                    comp.append(path[i])
                    i += 1
            name = ''.join(comp)
            if name == '.':
                continue
            if name == '..':
                if parts:
                    parts.pop()
            elif name:
                parts.append(name)
        return parts

    def _resolve_parts(self, parts):
        cur = 1
        for name in parts:
            inode = self.read_inode(cur)
            if not (inode['mode'] & 1):
                return -1
            ent = self.find_entry(cur, name)
            if not ent:
                return -1
            cur = ent['inode']
        return cur

    def path_resolve(self, path):
        parts = self.split_escaped_path(path)
        if parts is None:
            return -1
        return self._resolve_parts(parts)

    def path_parent(self, path):
        parts = self.split_escaped_path(path)
        if not parts:
            return -1, ''
        return self._resolve_parts(parts[:-1]), parts[-1]

    def _collect_extents(self, inode):
        exts = []
        for ext in inode.get('extents', []):
            if ext['block_count'] > 0:
                exts.append((ext['logical_block'], ext['physical_block'], ext['block_count']))
        curr = inode.get('next_extent_node', 0)
        seen = set()
        while curr != 0 and curr not in seen:
            seen.add(curr)
            raw = self.read_block(curr)
            count, _, next_node = struct.unpack_from('<IIQ', raw, 0)
            for i in range(min(count, IPO_EXTENT_NODE_EXTENTS)):
                e_off = 16 + i * 24
                l_blk, p_blk, b_cnt, _ = struct.unpack_from('<QQII', raw, e_off)
                if b_cnt > 0:
                    exts.append((l_blk, p_blk, b_cnt))
            curr = next_node
        return exts

    def read_inode_bytes(self, inode, size, offset):
        if offset >= inode['size'] or size <= 0:
            return b''
        if offset + size > inode['size']:
            size = inode['size'] - offset
        first_block = offset // BLOCK_SIZE
        last_block = (offset + size - 1) // BLOCK_SIZE
        exts = self._collect_extents(inode)
        result = bytearray()
        cur_blk = first_block
        copied = 0
        while cur_blk <= last_block:
            # Find extent covering cur_blk or next extent beyond cur_blk
            hit_phys = -1
            hit_run = 0
            for l_blk, p_blk, b_cnt in exts:
                if l_blk <= cur_blk < l_blk + b_cnt:
                    delta = cur_blk - l_blk
                    hit_phys = p_blk + delta
                    hit_run = min(b_cnt - delta, last_block - cur_blk + 1)
                    break
            if hit_phys <= 0:
                block_offset = offset % BLOCK_SIZE if cur_blk == first_block else 0
                tocopy = min(BLOCK_SIZE - block_offset, size - copied)
                result.extend(b'\x00' * tocopy)
                copied += tocopy
                cur_blk += 1
                continue
            # Read contiguous physical run in batched chunks (up to 2048 blocks = 1 MiB)
            rem_run = hit_run
            while rem_run > 0:
                step = min(rem_run, 2048)
                raw = self.read_blocks(hit_phys, step)
                start_in_raw = offset % BLOCK_SIZE if cur_blk == first_block else 0
                take = min(len(raw) - start_in_raw, size - copied)
                result.extend(raw[start_in_raw:start_in_raw + take])
                copied += take
                cur_blk += step
                hit_phys += step
                rem_run -= step
        return bytes(result)

    def _append_inode_extent_range(self, inode, logical, phys, count, ext_cache):
        """Append contiguous extent [logical..logical+count) -> [phys..phys+count) using cached tail extent node."""
        # 1. Try extending or inserting into primary extents (only when no chained nodes yet)
        if inode.get('next_extent_node', 0) == 0:
            for ext in inode['extents']:
                if ext['block_count'] > 0 and ext['logical_block'] + ext['block_count'] == logical and ext['physical_block'] + ext['block_count'] == phys:
                    ext['block_count'] += count
                    return
            for ext in inode['extents']:
                if ext['block_count'] == 0:
                    ext['logical_block'] = logical
                    ext['physical_block'] = phys
                    ext['block_count'] = count
                    ext['flags'] = 0
                    return
        # 2. Locate tail chained node once if needed
        last_node_blk = ext_cache.get('last_node_blk', 0)
        last_raw = ext_cache.get('last_raw')
        if last_node_blk == 0 and inode.get('next_extent_node', 0) != 0:
            curr = inode['next_extent_node']
            while curr != 0:
                raw = bytearray(self.read_block(curr))
                _, _, next_node = struct.unpack_from('<IIQ', raw, 0)
                last_node_blk = curr
                last_raw = raw
                curr = next_node
            ext_cache['last_node_blk'] = last_node_blk
            ext_cache['last_raw'] = last_raw

        if last_node_blk != 0 and last_raw is not None:
            ecnt, _, _ = struct.unpack_from('<IIQ', last_raw, 0)
            if ecnt > 0:
                last_off = 16 + (ecnt - 1) * 24
                l_blk, p_blk, b_cnt, flg = struct.unpack_from('<QQII', last_raw, last_off)
                if l_blk + b_cnt == logical and p_blk + b_cnt == phys:
                    struct.pack_into('<QQII', last_raw, last_off, l_blk, p_blk, b_cnt + count, flg)
                    self.write_block(last_node_blk, bytes(last_raw))
                    return
            if ecnt < IPO_EXTENT_NODE_EXTENTS:
                new_off = 16 + ecnt * 24
                struct.pack_into('<QQII', last_raw, new_off, logical, phys, count, 0)
                struct.pack_into('<I', last_raw, 0, ecnt + 1)
                self.write_block(last_node_blk, bytes(last_raw))
                return

        # 3. Allocate a new chained extent node block
        new_node_blk = self.allocate_block()
        if new_node_blk < 0:
            raise DiskError("disk full: no free blocks")
        node_buf = bytearray(BLOCK_SIZE)
        struct.pack_into('<IIQ', node_buf, 0, 1, 0, 0)
        struct.pack_into('<QQII', node_buf, 16, logical, phys, count, 0)
        self.write_block(new_node_blk, bytes(node_buf))
        if last_node_blk != 0 and last_raw is not None:
            struct.pack_into('<Q', last_raw, 8, new_node_blk)
            self.write_block(last_node_blk, bytes(last_raw))
        else:
            inode['next_extent_node'] = new_node_blk
        ext_cache['last_node_blk'] = new_node_blk
        ext_cache['last_raw'] = node_buf

    def _write_file_payload(self, target_ino, inode, data: bytes):
        size = len(data)
        # Skip redundant free+rewrite if exact content is already stored cleanly
        if (inode['mode'] & 1) == 0 and inode['links_count'] > 0 and inode['size'] == size:
            if size == 0 or self.read_inode_bytes(inode, size, 0) == data:
                if inode['mode'] == 0:
                    inode['mode'] = 2
                    self.write_inode(target_ino, inode)
                return

        if inode['mode'] == 0:
            inode['mode'] = 2
        if inode['links_count'] == 0:
            inode['links_count'] = 1
        self.free_inode_blocks(inode)
        inode['size'] = 0

        if size > 0:
            total_blocks = (size + BLOCK_SIZE - 1) // BLOCK_SIZE
            rem = total_blocks * BLOCK_SIZE - size
            padded = data + (b'\x00' * rem) if rem else data
            mv = memoryview(padded)
            ext_cache = {}
            logical = 0
            while logical < total_blocks:
                phys, got = self.allocate_block_range(total_blocks - logical, zero=False, require_exact=False)
                if phys < 0 or got <= 0:
                    raise DiskError("disk full: no free blocks")
                # Write newly allocated contiguous run in chunks up to 2048 blocks (1 MiB)
                w_off = 0
                while w_off < got:
                    step = min(got - w_off, 2048)
                    b0 = (logical + w_off) * BLOCK_SIZE
                    b1 = b0 + step * BLOCK_SIZE
                    self.write_blocks(phys + w_off, mv[b0:b1])
                    w_off += step
                self._append_inode_extent_range(inode, logical, phys, got, ext_cache)
                logical += got

        inode['size'] = size
        self.write_inode(target_ino, inode)

    def write_inode_bytes(self, ino, inode, data, offset):
        size = len(data)
        if size == 0:
            return 0
        first_block = offset // BLOCK_SIZE
        last_block = (offset + size - 1) // BLOCK_SIZE
        written = 0
        for b in range(first_block, last_block + 1):
            phys = self.get_block_for_inode(inode, b, alloc=True)
            if phys <= 0:
                break
            block_data = bytearray(self.read_block(phys))
            block_offset = offset % BLOCK_SIZE if b == first_block else 0
            towrite = min(BLOCK_SIZE - block_offset, size - written)
            block_data[block_offset:block_offset + towrite] = data[written:written + towrite]
            self.write_block(phys, bytes(block_data))
            written += towrite
        if offset + written > inode['size']:
            inode['size'] = offset + written
            if ino > 0:
                self.write_inode(ino, inode)
        return written

    def pack_dir_dots(self, self_ino, parent_ino):
        # . -> rec_len = 20, name_len = 1
        d1 = _pack_direntry_hdr(self_ino, 20, 1, IPO_INODE_TYPE_DIR) + b'.\x00\x00\x00'
        # .. -> rec_len = 20, name_len = 2
        d2 = _pack_direntry_hdr(parent_ino, 20, 2, IPO_INODE_TYPE_DIR) + b'..\x00\x00'
        return d1 + d2

    # ================= DIRECTORY =================

    def dir_is_valid(self, dirino):
        din = self.read_inode(dirino)
        if (din['mode'] & 1) == 0 or din['size'] < 40:
            return False
        raw = self.read_inode_bytes(din, din['size'], 0)
        if len(raw) < 40 or len(raw) != din['size']:
            return False
        i0, r0, nl0, _ = _unpack_direntry_hdr(raw[0:DIRENTRY_HDR_SIZE])
        if i0 != dirino or r0 < 20 or (r0 & 3) != 0 or r0 > len(raw) or nl0 != 1 or raw[DIRENTRY_HDR_SIZE:DIRENTRY_HDR_SIZE + 1] != b'.':
            return False
        i1, r1, nl1, _ = _unpack_direntry_hdr(raw[r0:r0 + DIRENTRY_HDR_SIZE])
        if i1 == 0 or r1 < 20 or (r1 & 3) != 0 or (r0 + r1) > len(raw) or nl1 != 2 or raw[r0 + DIRENTRY_HDR_SIZE:r0 + DIRENTRY_HDR_SIZE + 2] != b'..':
            return False
        off = 0
        while off < len(raw):
            if off + DIRENTRY_HDR_SIZE > len(raw):
                return False
            _, rl, nl, _ = _unpack_direntry_hdr(raw[off:off + DIRENTRY_HDR_SIZE])
            if rl < DIRENTRY_HDR_SIZE or (rl & 3) != 0 or off + rl > len(raw) or DIRENTRY_HDR_SIZE + nl > rl:
                return False
            off += rl
        return off == len(raw)

    def repair_dir(self, dirino, parent_ino):
        """Rebuild a corrupted directory block in a fresh block without clobbering any colliding extent."""
        din = self.read_inode(dirino)
        blk = self.allocate_block()
        if blk < 0:
            raise DiskError("no free block")
        dots = bytearray(BLOCK_SIZE)
        dots[:40] = self.pack_dir_dots(dirino, parent_ino)
        self.write_block(blk, bytes(dots))
        din['mode'] = (din['mode'] & ~IPO_INODE_TYPE_FILE) | IPO_INODE_TYPE_DIR
        if din['links_count'] < 2:
            din['links_count'] = 2
        din['extents'] = [
            {'logical_block': 0, 'physical_block': blk, 'block_count': 1, 'flags': 0},
            {'logical_block': 0, 'physical_block': 0, 'block_count': 0, 'flags': 0},
            {'logical_block': 0, 'physical_block': 0, 'block_count': 0, 'flags': 0},
            {'logical_block': 0, 'physical_block': 0, 'block_count': 0, 'flags': 0},
        ]
        din['next_extent_node'] = 0
        din['size'] = 40
        self.write_inode(dirino, din)

    def dir_entries(self, inode):
        size = inode['size']
        if size <= 0:
            return
        raw = self.read_inode_bytes(inode, size, 0)
        offset = 0
        n = len(raw)
        while offset + DIRENTRY_HDR_SIZE <= n:
            ino, rec_len, name_len, typ = _unpack_direntry_hdr(raw[offset:offset + DIRENTRY_HDR_SIZE])
            if rec_len < DIRENTRY_HDR_SIZE or offset + rec_len > n:
                break
            if ino != 0 and name_len > 0 and DIRENTRY_HDR_SIZE + name_len <= rec_len:
                name = raw[offset + DIRENTRY_HDR_SIZE:offset + DIRENTRY_HDR_SIZE + name_len].decode('utf-8', errors='replace')
                yield {'inode': ino, 'type': typ, 'name': name, 'offset': offset, 'rec_len': rec_len}
            offset += rec_len

    def find_entry(self, dirino, name):
        din = self.read_inode(dirino)
        for e in self.dir_entries(din):
            if e['name'] == name:
                return e
        return None

    def dir_add_entry(self, dirino, name, ino, typ):
        din = self.read_inode(dirino)
        if self.find_entry(dirino, name):
            return False
        name_bytes = name.encode('utf-8')
        name_len = len(name_bytes)
        needed_rec_len = (DIRENTRY_HDR_SIZE + name_len + 1 + 3) & ~3

        # Search for a deleted slot (inode == 0) with rec_len >= needed_rec_len
        raw = self.read_inode_bytes(din, din['size'], 0) if din['size'] > 0 else b''
        offset = 0
        target_offset = len(raw)
        actual_rec_len = needed_rec_len
        while offset + DIRENTRY_HDR_SIZE <= len(raw):
            slot_ino, slot_rec_len, _, _ = _unpack_direntry_hdr(raw[offset:offset + DIRENTRY_HDR_SIZE])
            if slot_rec_len < DIRENTRY_HDR_SIZE or offset + slot_rec_len > len(raw):
                break
            if slot_ino == 0 and slot_rec_len >= needed_rec_len:
                target_offset = offset
                actual_rec_len = slot_rec_len
                break
            offset += slot_rec_len

        entry_data = _pack_direntry_hdr(ino, actual_rec_len, name_len, typ) + name_bytes + b'\x00'
        if len(entry_data) < actual_rec_len:
            entry_data += b'\x00' * (actual_rec_len - len(entry_data))

        self.write_inode_bytes(dirino, din, entry_data, target_offset)
        return True

    def dir_remove_entry(self, dirino, name):
        din = self.read_inode(dirino)
        ent = self.find_entry(dirino, name)
        if not ent:
            return False
        hdr = struct.pack('<I', 0)
        self.write_inode_bytes(dirino, din, hdr, ent['offset'])
        return True

    # ================= USER COMMANDS =================

    def ls(self, path='/'):
        ino = self.path_resolve(path)
        if ino < 0:
            raise DiskError("path not found")
        inode = self.read_inode(ino)
        if not (inode['mode'] & 1):
            raise DiskError("not dir")
        return [(e['name'], e['type']) for e in self.dir_entries(inode)]

    def cat(self, path):
        ino = self.path_resolve(path)
        if ino < 0:
            raise DiskError("file not found")
        inode = self.read_inode(ino)
        if inode['mode'] & 1:
            raise DiskError("is dir")
        return self.read_inode_bytes(inode, inode['size'], 0)

    def mkdir(self, path):
        parent, name = self.path_parent(path)

        if parent < 0 or not name:
            raise DiskError("invalid path")

        if self.find_entry(parent, name):
            raise DiskError("already exists")

        ino = self.allocate_inode()
        if ino < 0:
            raise DiskError("no free inode")

        inode = self.empty_inode()
        inode['mode'] = 1  # directory
        inode['links_count'] = 2

        block = self.allocate_block()
        if block < 0:
            raise DiskError("no free block")

        inode['extents'][0] = {
            'logical_block': 0,
            'physical_block': block,
            'block_count': 1,
            'flags': 0,
        }

        # . and ..
        dots = bytearray(BLOCK_SIZE)
        dots[:40] = self.pack_dir_dots(ino, parent)
        self.write_block(block, bytes(dots))

        inode['size'] = 40
        self.write_inode(ino, inode)

        if not self.dir_add_entry(parent, name, ino, 1):
            raise DiskError("dir_add failed")

    def write_text(self, path, text):
        parent, name = self.path_parent(path)
        if parent < 0 or not name:
            raise DiskError("invalid path")
        ino = self.path_resolve(path)
        if ino < 0:
            ino = self.allocate_inode()
            if ino < 0:
                raise DiskError("no inodes")
            inode = self.empty_inode()
            inode['mode'] = 2
            inode['links_count'] = 1
            self.write_inode(ino, inode)
            if not self.dir_add_entry(parent, name, ino, 2):
                raise DiskError("dir_add failed")
        inode = self.read_inode(ino)
        data = text.encode() if isinstance(text, str) else bytes(text)
        self._write_file_payload(ino, inode, data)

    def put(self, localpath, destpath):
        """Copy a local host file into `destpath` on the IPO_FS image."""
        if not os.path.isfile(localpath):
            raise DiskError(f"local file not found: {localpath}")
        with open(localpath, 'rb') as lf:
            data = lf.read()
        # Normalize omitted or dot-like destinations to root
        if destpath is None or destpath == '' or destpath in ('.', './'):
            destpath = '/'

        # If destpath is root, place file inside root with basename
        if destpath == '/':
            parent = 1
            name = os.path.basename(localpath)
            ent = self.find_entry(parent, name)
            target = ent['inode'] if ent else -1
        else:
            parent, name = self.path_parent(destpath)
            if parent < 0:
                raise DiskError('invalid dest path')

            # If the provided destpath is a special name like '.' or '..',
            # treat it as a directory target and place the file inside it
            if name in ('.', '..'):
                name = os.path.basename(localpath)
                ent = self.find_entry(parent, name)
                target = ent['inode'] if ent else -1
            else:
                target = self.path_resolve(destpath)
                if target >= 0:
                    tinode = self.read_inode(target)
                    if tinode['mode'] & 1:
                        parent = target
                        name = os.path.basename(localpath)
                        ent = self.find_entry(parent, name)
                        target = ent['inode'] if ent else -1

        if target < 0:
            ino = self.allocate_inode()
            if ino < 0:
                raise DiskError('no inodes')
            inode = self.empty_inode()
            inode['mode'] = 2
            inode['links_count'] = 1
            self.write_inode(ino, inode)
            if not self.dir_add_entry(parent, name, ino, 2):
                raise DiskError('dir add failed')
            target = ino

        inode = self.read_inode(target)
        if inode['mode'] & 1:
            raise DiskError(f'destination is a directory: {destpath}')
        self._write_file_payload(target, inode, data)
        return True

    def delete(self, path):
        """Delete a file or empty directory at `path`. Returns True on success."""
        parent, name = self.path_parent(path)
        if parent < 0:
            return False
        ent = self.find_entry(parent, name)
        if not ent:
            return False
        ino = ent['inode']
        inode = self.read_inode(ino)
        # protected flag (if set, don't delete)
        if inode['mode'] & 0x80000000:
            return False
        # directory: allow only empty (only '.' and '..')
        if inode['mode'] & 1:
            for e in self.dir_entries(inode):
                if e['name'] not in ('.', '..'):
                    return False
        # remove dir entry from parent
        if not self.dir_remove_entry(parent, name):
            return False

        # free blocks
        self.free_inode_blocks(inode)
        # clear inode bitmap (primary vs dynamic chunk)
        if ino <= self.sb['primary_inodes']:
            self.bitmap_set(self.sb['inode_bitmap_start'], ino - 1, 0)
            blk_idx = (ino - 1) // (BLOCK_SIZE * 8)
            if blk_idx < self._inode_alloc_hint:
                self._inode_alloc_hint = blk_idx
        else:
            curr = self.sb.get('dynamic_chunk_tree', 0)
            seen = set()
            cleared = False
            while curr != 0 and curr not in seen and not cleared:
                seen.add(curr)
                raw = bytearray(self.read_block(curr))
                count, flags, next_node = struct.unpack_from(CHUNK_NODE_HDR_FMT, raw, 0)
                for i in range(min(count, IPO_CHUNK_NODE_CHUNKS)):
                    off = CHUNK_NODE_HDR_SIZE + i * CHUNK_DESC_SIZE
                    start_ino, tbl_blk, bmp, cnt, free_cnt = struct.unpack_from(CHUNK_DESC_FMT, raw, off)
                    if start_ino <= ino < start_ino + cnt:
                        bit = ino - start_ino
                        if bmp & (1 << bit):
                            bmp &= ~(1 << bit)
                            free_cnt += 1
                            struct.pack_into(CHUNK_DESC_FMT, raw, off, start_ino, tbl_blk, bmp, cnt, free_cnt)
                            self.write_block(curr, bytes(raw))
                            if self.sb['dynamic_inodes_used'] > 0:
                                self.sb['dynamic_inodes_used'] -= 1
                                self._save_superblock()
                        cleared = True
                        break
                curr = next_node
        # zero the inode on disk
        self.write_inode(ino, self.empty_inode())
        return True


# ================= CLI =================

def main():
    p = argparse.ArgumentParser()
    p.add_argument('-i', '--image', default='build/disks/disk.img')
    p.add_argument('-s', '--start-lba', type=int, default=4096)
    sub = p.add_subparsers(dest='cmd')
    sub.add_parser('format')
    sub.add_parser('ls').add_argument('path', nargs='?', default='/')
    sub.add_parser('cat').add_argument('path')
    sub.add_parser('mkdir').add_argument('path')
    p_touch = sub.add_parser('touch')
    p_touch.add_argument('path')
    p_touch.add_argument('text', nargs='?')
    p_put = sub.add_parser('put')
    p_put.add_argument('src')
    p_put.add_argument('dest', nargs='?', default='/')
    p_rm = sub.add_parser('rm')
    p_rm.add_argument('path')
    args = p.parse_args()

    require_format = args.cmd == 'format'
    with DiskImage(args.image, args.start_lba, require_format=require_format) as d:
        if args.cmd == 'format':
            d.format_disk()
        elif args.cmd == 'ls':
            for n, t in d.ls(args.path):
                print(n + ('/' if t & 1 else ''))
        elif args.cmd == 'cat':
            sys.stdout.buffer.write(d.cat(args.path))
        elif args.cmd == 'mkdir':
            try:
                d.mkdir(args.path)
            except DiskError as e:
                if "already exists" not in str(e):
                    raise
        elif args.cmd == 'touch':
            if getattr(args, 'text', None) is None:
                d.write_text(args.path, '')
            else:
                if os.path.isfile(args.text):
                    d.put(args.text, args.path)
                else:
                    d.write_text(args.path, args.text)
        elif args.cmd == 'put':
            d.put(args.src, args.dest)
        elif args.cmd == 'rm':
            if not d.delete(args.path):
                print('rm failed', file=sys.stderr); sys.exit(1)


if __name__ == '__main__':
    main()
