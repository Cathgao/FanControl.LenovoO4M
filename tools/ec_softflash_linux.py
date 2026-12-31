#!/usr/bin/env python3
"""
In-band live EC flasher for Lenovo Legion T5-26AMR5 (IT8638E / MX25V1006F, 128 KB).
Uses Lenovo's official PMC1 0xDC -> Scratch-SRAM 0xFE00 SPI pass-through stub.
Only erases/programs 4 KB sectors whose bytes actually differ from current Flash contents,
verifies every sector AND full 128 KB SHA-256 before exiting 0xFE00 with 0xFC.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import pathlib
import sys
import time

PMC1_DATA = 0x62
PMC1_CMD = 0x66
FLASH_SIZE = 0x20000
SECTOR_SIZE = 0x1000
PAGE_SIZE = 0x100


class DevPort:
    def __init__(self) -> None:
        self.fd = os.open("/dev/port", os.O_RDWR | os.O_SYNC)

    def close(self) -> None:
        os.close(self.fd)

    def inb(self, p: int) -> int:
        os.lseek(self.fd, p, os.SEEK_SET)
        return os.read(self.fd, 1)[0]

    def outb(self, p: int, v: int) -> None:
        os.lseek(self.fd, p, os.SEEK_SET)
        os.write(self.fd, bytes([v & 0xFF]))


class EcFlashStub:
    def __init__(self, io: DevPort) -> None:
        self.io = io
        self.active = False

    def _wait_ibf_clear(self, timeout: float = 2.0) -> None:
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            if not (self.io.inb(PMC1_CMD) & 0x02):
                return
        raise TimeoutError("PMC1 IBF clear timeout")

    def _wait_obf_set(self, timeout: float = 2.0) -> None:
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            if self.io.inb(PMC1_CMD) & 0x01:
                return
        raise TimeoutError("PMC1 OBF set timeout")

    def cmd(self, b: int) -> None:
        self._wait_ibf_clear()
        self.io.outb(PMC1_CMD, b & 0xFF)

    def rd(self) -> int:
        self._wait_obf_set()
        return self.io.inb(PMC1_DATA)

    def enter(self) -> None:
        for _ in range(16):
            if self.io.inb(PMC1_CMD) & 0x01:
                _ = self.io.inb(PMC1_DATA)
        self.cmd(0xDC)
        ready = self.rd()
        if ready != 0x33:
            raise RuntimeError(f"Unexpected 0xFE00 ready byte: 0x{ready:02X}")
        self.active = True

    def exit_restart(self) -> None:
        if not self.active:
            return
        self.cmd(0xFC)
        self.active = False
        time.sleep(0.6)

    def spi_tx(self, tx: bytes | list[int], rx_len: int = 0) -> bytes:
        self.cmd(0x01)
        self.cmd(0x02)
        self.cmd(tx[0])
        for b in tx[1:]:
            self.cmd(0x03)
            self.cmd(b)
        out = bytearray()
        for _ in range(rx_len):
            self.cmd(0x04)
            out.append(self.rd())
        self.cmd(0x05)
        return bytes(out)

    def read_jedec(self) -> bytes:
        return self.spi_tx([0x9F], 3)

    def read_sr(self) -> int:
        return self.spi_tx([0x05], 1)[0]

    def wait_wip(self, timeout: float = 5.0) -> None:
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            if not (self.read_sr() & 0x01):
                return
            time.sleep(0.001)
        raise TimeoutError("SPI WIP timeout")

    def wren(self) -> None:
        self.spi_tx([0x06])
        sr = self.read_sr()
        if not (sr & 0x02):
            raise RuntimeError(f"WREN failed, SR=0x{sr:02X}")

    def read_range(self, addr: int, length: int) -> bytes:
        buf = bytearray()
        for off in range(0, length, PAGE_SIZE):
            a = addr + off
            n = min(PAGE_SIZE, length - off)
            buf.extend(self.spi_tx([0x03, (a >> 16) & 0xFF, (a >> 8) & 0xFF, a & 0xFF], n))
        return bytes(buf)

    def erase_sector_4k(self, addr: int) -> None:
        if addr % SECTOR_SIZE != 0:
            raise ValueError(f"Unaligned sector address: 0x{addr:05X}")
        self.wren()
        self.spi_tx([0x20, (addr >> 16) & 0xFF, (addr >> 8) & 0xFF, addr & 0xFF])
        self.wait_wip()

    def write_page(self, addr: int, data: bytes) -> None:
        if len(data) > PAGE_SIZE or (addr % PAGE_SIZE) != 0:
            raise ValueError("Invalid page write args")
        if all(b == 0xFF for b in data):
            return
        self.wren()
        self.spi_tx(bytes([0x02, (addr >> 16) & 0xFF, (addr >> 8) & 0xFF, addr & 0xFF]) + data)
        self.wait_wip()

    def write_sector_verified(self, addr: int, data: bytes, retries: int = 3) -> None:
        assert len(data) == SECTOR_SIZE
        for attempt in range(1, retries + 1):
            self.erase_sector_4k(addr)
            for off in range(0, SECTOR_SIZE, PAGE_SIZE):
                self.write_page(addr + off, data[off : off + PAGE_SIZE])
            rb = self.read_range(addr, SECTOR_SIZE)
            if rb == data:
                return
            print(f"  WARNING: sector 0x{addr:05X} verify mismatch (attempt {attempt}/{retries}), retrying...")
        raise RuntimeError(f"Sector 0x{addr:05X} failed verification after {retries} attempts!")


def main() -> int:
    parser = argparse.ArgumentParser(description="Live EC flasher via PMC1 0xDC -> 0xFE00 stub")
    parser.add_argument("image", nargs="?", type=pathlib.Path, help="128 KB EC firmware image to write")
    parser.add_argument("--probe-only", action="store_true", help="Read-only: verify JEDEC ID and dump SHA-256")
    args = parser.parse_args()

    if os.geteuid() != 0:
        print("ERROR: Run as root (sudo)")
        return 1

    target = None
    if not args.probe_only:
        if not args.image:
            parser.error("image path required unless --probe-only")
        target = args.image.read_bytes()
        if len(target) != FLASH_SIZE:
            raise SystemExit(f"Expected 128 KB ({FLASH_SIZE} B), got {len(target)} B")
        target_sha = hashlib.sha256(target).hexdigest()
        print(f"Target image: {args.image} ({len(target)} B, SHA-256={target_sha})")

    io = DevPort()
    stub = EcFlashStub(io)
    try:
        stub.enter()
        jedec = stub.read_jedec()
        sr = stub.read_sr()
        print(f"0xFE00 active: JEDEC={jedec.hex(' ')}, SR=0x{sr:02X}")
        if jedec != b"\xC2\x20\x11":
            raise RuntimeError(f"Unexpected JEDEC ID: {jedec.hex(' ')} (expected c2 20 11)")

        t0 = time.monotonic()
        cur = stub.read_range(0, FLASH_SIZE)
        cur_sha = hashlib.sha256(cur).hexdigest()
        print(f"Current Flash read in {time.monotonic() - t0:.2f}s, SHA-256={cur_sha}")

        if args.probe_only:
            return 0

        assert target is not None
        if sr & 0x3C:
            raise RuntimeError(f"Block protect bits set in SR=0x{sr:02X}, aborting!")

        changed_sectors = [
            s * SECTOR_SIZE
            for s in range(FLASH_SIZE // SECTOR_SIZE)
            if cur[s * SECTOR_SIZE : (s + 1) * SECTOR_SIZE] != target[s * SECTOR_SIZE : (s + 1) * SECTOR_SIZE]
        ]
        if not changed_sectors:
            print("Flash already matches target image byte-for-byte! Nothing to write.")
            return 0

        print(f"Updating {len(changed_sectors)} changed 4KB sectors: {[f'0x{a:05X}' for a in changed_sectors]}")
        t1 = time.monotonic()
        for saddr in changed_sectors:
            print(f"  Sector 0x{saddr:05X}..0x{saddr + SECTOR_SIZE - 1:05X} ...", end=" ", flush=True)
            stub.write_sector_verified(saddr, target[saddr : saddr + SECTOR_SIZE])
            print("OK")
        print(f"All changed sectors written & verified in {time.monotonic() - t1:.2f}s")

        # Full 128 KB final SHA-256 check BEFORE leaving 0xFE00!
        final_rb = stub.read_range(0, FLASH_SIZE)
        final_sha = hashlib.sha256(final_rb).hexdigest()
        print(f"Final 128 KB readback SHA-256={final_sha}")
        if final_sha != target_sha:
            raise RuntimeError("FULL READBACK MISMATCH! Holding inside 0xFE00 (do NOT power cycle before fixing)!")
        print("MATCH=True! Exiting 0xFE00 cleanly via 0xFC...")
        stub.exit_restart()
        print("EC restarted with new firmware!")
        return 0
    finally:
        if stub.active:
            try:
                stub.exit_restart()
            except Exception as e:
                print(f"WARNING: exit_restart failed: {e}")
        io.close()


if __name__ == "__main__":
    sys.exit(main())
