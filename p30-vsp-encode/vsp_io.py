"""Shared P30 IP20 DMA heap and IRQ helpers. Use one decoder per process."""
import ctypes as c
import fcntl
import mmap
import os
from pathlib import Path
import re
import struct


def irq_count():
    for line in Path("/proc/interrupts").read_text(errors="replace").splitlines():
        if re.search(r"\bsprd-vsp\b|\bvsp\b|32000000\.video-codec", line, re.I):
            return sum(map(int, re.match(r"\s*\d+:((?:\s+\d+)+)", line)[1].split()))
    return None


class Buffer:
    def __init__(self, heap, length):
        if not 0 < length <= 0x10000000 or length % mmap.PAGESIZE:
            raise ValueError("expected page-aligned DMA allocation inside VAU aperture")
        req = bytearray(struct.pack("<QIIQ", length, 0, os.O_RDWR | os.O_CLOEXEC, 0))
        fcntl.ioctl(heap, 0xc0184800, req)  # DMA_HEAP_IOCTL_ALLOC
        self.fd = struct.unpack_from("<I", req, 8)[0]
        self.mem = mmap.mmap(self.fd, length, flags=mmap.MAP_SHARED)
        self.ptr = c.addressof(c.c_char.from_buffer(self.mem))
        self.dev = 0

    def sync(self, flags):
        fcntl.ioctl(self.fd, 0x40086200, struct.pack("<Q", flags))

    def map_vsp(self, fd):
        if self.dev:
            raise RuntimeError("duplicate mapping")
        req = bytearray(struct.pack("<i4xQQB7x", self.fd, 0, 0, 1))
        fcntl.ioctl(fd, 0xc0206d0b, req)
        size, self.dev = struct.unpack_from("<QQ", req, 8)
        print(f"dmabuf={self.fd} iova={self.dev:#x} size={size}")
        if (size != len(self.mem) or not 0x20000000 <= self.dev <= 0x30000000 - size
                or self.dev % 4096):
            raise RuntimeError("unexpected VSP mapping")
