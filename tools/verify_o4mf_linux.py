#!/usr/bin/env python3
"""
Standalone Ubuntu 22.04 Live USB verifier for patched O4MCT1DA EC (O4MF v1 + anti-windup).
Zero third-party dependencies — uses Linux /dev/port directly (requires sudo & Secure Boot OFF).

Usage:
  sudo python3 verify_o4mf_linux.py                  # Safe: PING + GET_INFO + live status only
  sudo python3 verify_o4mf_linux.py --test-antiwindup # Tests FAN3 manual hold (20% for 6s) then release
  sudo python3 verify_o4mf_linux.py --test-curve      # Uploads a safe test curve, verifies, waits 5s, disables
"""

from __future__ import annotations

import argparse
import hashlib
import os
import sys
import time
from typing import Tuple

# O4MF v1 mailbox offsets inside PMC2 (0x9575..0x9580)
MB_CMD = 0x75
MB_SEQ = 0x76
MB_ADDR = 0x77
MB_LEN = 0x78
MB_DATA0 = 0x79
MB_STATUS = 0x7D
MB_ACK_SEQ = 0x7E
MB_ERR = 0x7F
MB_FILT_TEMP = 0x80

CMD_GET_INFO = 0x01
CMD_BEGIN_WRITE = 0x02
CMD_WRITE_CHUNK = 0x03
CMD_READ_CHUNK = 0x04
CMD_COMMIT = 0x05
CMD_ABORT = 0x06
CMD_DISABLE = 0x07
CMD_PING = 0x08

PMC2_CRIT = 0x00
PMC2_TEMP4 = 0x01
PMC2_TEMP2 = 0x04
PMC2_MANUAL_BASE = 0x19
PMC2_MANUAL_MASK = 0x30


class DevPort:
    def __init__(self) -> None:
        self.fd = os.open("/dev/port", os.O_RDWR | os.O_SYNC)

    def close(self) -> None:
        os.close(self.fd)

    def inb(self, port: int) -> int:
        os.lseek(self.fd, port, os.SEEK_SET)
        return os.read(self.fd, 1)[0]

    def outb(self, port: int, val: int) -> None:
        os.lseek(self.fd, port, os.SEEK_SET)
        os.write(self.fd, bytes([val & 0xFF]))


def discover_it8638(io: DevPort) -> Tuple[int, int, int, int]:
    def sio_rd(reg: int) -> int:
        io.outb(0x2E, reg)
        return io.inb(0x2F)

    def sio_wr(reg: int, val: int) -> None:
        io.outb(0x2E, reg)
        io.outb(0x2F, val)

    # Enter ITE IT8638E MB PnP mode
    for b in (0x87, 0x01, 0x55, 0x55):
        io.outb(0x2E, b)
    cid = (sio_rd(0x20) << 8) | sio_rd(0x21)
    if cid != 0x8638:
        sio_wr(0x02, 0x02)
        raise RuntimeError(f"Expected IT8638E (0x8638), got 0x{cid:04X}")

    orig_ldn = sio_rd(0x07)
    try:
        # LDN 0x04 = HWM1
        sio_wr(0x07, 0x04)
        hwm_base = (sio_rd(0x60) << 8) | sio_rd(0x61)
        # LDN 0x12 = PMC2
        sio_wr(0x07, 0x12)
        en = sio_rd(0x30)
        pmc2_data = (sio_rd(0x60) << 8) | sio_rd(0x61)
        pmc2_cmd = (sio_rd(0x62) << 8) | sio_rd(0x63)
        if not (en & 1) or not pmc2_data or not pmc2_cmd:
            raise RuntimeError(f"PMC2 not enabled (en=0x{en:02X}, data=0x{pmc2_data:04X}, cmd=0x{pmc2_cmd:04X})")
        return hwm_base + 5, hwm_base + 6, pmc2_data, pmc2_cmd
    finally:
        sio_wr(0x07, orig_ldn)
        sio_wr(0x02, 0x02)


class EcClient:
    def __init__(self, io: DevPort, hwm_idx: int, hwm_dat: int, data_port: int, cmd_port: int) -> None:
        self.io = io
        self.hwm_idx = hwm_idx
        self.hwm_dat = hwm_dat
        self.data_port = data_port
        self.cmd_port = cmd_port
        self.seq = 0

    def _wait_ibf(self) -> None:
        for _ in range(20000):
            if not (self.io.inb(self.cmd_port) & 0x02):
                return
            time.sleep(0.00001)
        raise TimeoutError("PMC2 IBF timeout")

    def _wait_obf(self) -> None:
        for _ in range(20000):
            if self.io.inb(self.cmd_port) & 0x01:
                return
            time.sleep(0.00001)
        raise TimeoutError("PMC2 OBF timeout")

    def pmc2_rd(self, off: int) -> int:
        self._wait_ibf()
        self.io.outb(self.cmd_port, 0x80)
        self._wait_ibf()
        self.io.outb(self.data_port, off & 0xFF)
        self._wait_obf()
        return self.io.inb(self.data_port)

    def pmc2_wr(self, off: int, val: int) -> None:
        self._wait_ibf()
        self.io.outb(self.cmd_port, 0x81)
        self._wait_ibf()
        self.io.outb(self.data_port, off & 0xFF)
        self._wait_ibf()
        self.io.outb(self.data_port, val & 0xFF)

    def hwm_rd(self, reg: int) -> int:
        self.io.outb(self.hwm_idx, reg & 0xFF)
        return self.io.inb(self.hwm_dat)

    def read_rpm(self, lo_reg: int, hi_reg: int) -> int:
        lo = self.hwm_rd(lo_reg)
        hi = self.hwm_rd(hi_reg)
        cnt = (hi << 8) | lo
        if cnt in (0, 0xFFFF):
            return 0
        return int(1350000 / (cnt * 2))

    def read_all_rpms(self) -> dict[str, int]:
        return {
            "CPU": self.read_rpm(0x0D, 0x18),
            "Rear": self.read_rpm(0x0E, 0x19),
            "Top1": self.read_rpm(0x82, 0x83),
            "Top2": self.read_rpm(0xA9, 0xAA),
            "Front1": self.read_rpm(0xAD, 0xAE),
            "Front2": self.read_rpm(0xB1, 0xB2),
        }

    def send_cmd(self, cmd: int, addr: int = 0, length: int = 0, data: bytes = b"", timeout_s: float = 2.0) -> Tuple[bool, int, int, bytes]:
        self.seq = 1 if self.seq >= 255 else self.seq + 1
        self.pmc2_wr(MB_ADDR, addr)
        self.pmc2_wr(MB_LEN, length)
        for i in range(4):
            self.pmc2_wr(MB_DATA0 + i, data[i] if i < len(data) else 0)
        self.pmc2_wr(MB_SEQ, self.seq)
        self.pmc2_wr(MB_CMD, cmd)

        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            if self.pmc2_rd(MB_ACK_SEQ) == self.seq and self.pmc2_rd(MB_CMD) == 0:
                resp = bytes(self.pmc2_rd(MB_DATA0 + i) for i in range(4))
                return True, self.pmc2_rd(MB_ERR), self.pmc2_rd(MB_STATUS), resp
            time.sleep(0.005)
        return False, self.pmc2_rd(MB_ERR), self.pmc2_rd(MB_STATUS), b""


def crc8_smbus(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if (crc & 0x80) else (crc << 1) & 0xFF
    return crc


def make_test_curve(seq: int = 1) -> bytes:
    buf = bytearray(64)
    buf[0:4] = b"O4MF"
    buf[0x04] = 1      # version
    buf[0x05] = seq    # seq
    buf[0x06] = 0x07   # enable | hold_on_glitch | linear_interp
    buf[0x07] = 0x07   # ch0 | ch1 | ch2
    buf[0x08] = 0x01   # source = Temp 4 (PMC2[0x01])
    buf[0x09] = 0x02   # ema_shift = 2
    buf[0x0A] = 0x03   # hyst_down_c = 3
    buf[0x0B] = 10     # ramp_up_pct
    buf[0x0C] = 5      # ramp_down_pct
    buf[0x0D] = 85     # crit_temp_c
    buf[0x0E] = 100    # crit_duty_pct
    buf[0x0F] = 10     # min_valid_temp_c
    buf[0x10] = 115    # max_valid_temp_c
    pts = [
        [(25, 30), (45, 50), (65, 75), (80, 100)],
        [(25, 30), (45, 50), (65, 75), (80, 100)],
        [(25, 35), (45, 55), (65, 80), (80, 100)],
    ]
    for ch, plist in enumerate(pts):
        buf[0x11 + ch] = len(plist)
        base = 0x14 + ch * 12
        for i, (t, d) in enumerate(plist):
            buf[base + i * 2] = t
            buf[base + i * 2 + 1] = d
    buf[0x3F] = crc8_smbus(bytes(buf[:0x3F]))
    return bytes(buf)


def check_policy(ec: EcClient, expected: str) -> bool:
    """Inspect active RAM only. Never issue BEGIN_WRITE, COMMIT or DISABLE."""
    ok, err, status, info = ec.send_cmd(CMD_GET_INFO, addr=1)
    if not ok or err or ec.pmc2_rd(PMC2_MANUAL_MASK) & 7:
        print("Cannot verify policy: mailbox error or manual fan override.")
        return False
    active = bool(status & 1)
    print("Active policy:", "custom" if active else "stock")
    if not active:
        return expected == "stock" and info == bytes(4)
    raw = bytearray()
    for off in range(0, 64, 4):
        ok, err, status, chunk = ec.send_cmd(CMD_READ_CHUNK, addr=off, length=4, data=b"\x00")
        if not ok or err or not status & 1 or len(chunk) != 4:
            return False
        raw.extend(chunk)
    if (raw[:5] != b"O4MF\x01" or crc8_smbus(raw[:63]) != raw[63] or not raw[6] & 1
            or info != bytes([raw[5], raw[63], raw[7], raw[6]])):
        return False
    print("Active config SHA256:", hashlib.sha256(raw).hexdigest())
    for ch in range(3):
        start = 20 + 12 * ch
        if raw[17+ch] > 6:
            return False
        print(f"FAN{ch+1} (C, %):", [(raw[i], raw[i+1])
              for i in range(start, start + 2*raw[17+ch], 2)])
    return expected == "custom"


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify patched O4MCT1DA EC on Ubuntu 22.04 Live USB")
    parser.add_argument("--test-antiwindup", action="store_true", help="Hold FAN3 at 20%% for 6s then release and watch RPMs")
    parser.add_argument("--test-curve", action="store_true", help="Upload test O4MF curve, verify, hold 5s, then DISABLE")
    parser.add_argument("--expect", choices=["custom", "stock"], help="Verify active EC policy without changing it")
    args = parser.parse_args()
    if args.expect and (args.test_antiwindup or args.test_curve):
        parser.error("--expect cannot be combined with tests that change the fan policy")

    if os.geteuid() != 0:
        print("ERROR: Please run with sudo (sudo python3 verify_o4mf_linux.py)")
        return 1

    io = DevPort()
    try:
        hwm_idx, hwm_dat, pmc2_data, pmc2_cmd = discover_it8638(io)
        print(f"Detected IT8638E: HWM1=0x{hwm_idx:04X}/0x{hwm_dat:04X}, PMC2=0x{pmc2_data:04X}/0x{pmc2_cmd:04X}")
        ec = EcClient(io, hwm_idx, hwm_dat, pmc2_data, pmc2_cmd)
        ec.seq = ec.pmc2_rd(MB_ACK_SEQ)

        print(f"Live PMC2: crit={ec.pmc2_rd(PMC2_CRIT)}C, Temp4={ec.pmc2_rd(PMC2_TEMP4)}C, Temp2={ec.pmc2_rd(PMC2_TEMP2)}C, mask=0x{ec.pmc2_rd(PMC2_MANUAL_MASK):02X}")
        print(f"Live RPMs: {ec.read_all_rpms()}")

        # 1. PING test
        tok = bytes([0x5A, 0xA5, 0x3C, 0xC3])
        exp = bytes((b ^ 0xFF) for b in tok)
        ok, err, st, resp = ec.send_cmd(CMD_PING, data=tok)
        print(f"PING: ok={ok}, err=0x{err:02X}, status=0x{st:02X}, resp={resp.hex()} (expected {exp.hex()})")
        if not ok or err != 0 or resp != exp:
            print("FAIL: Patched EC did not reply to O4MF PING!")
            return 2

        # 2. GET_INFO test
        ok, err, st, info0 = ec.send_cmd(CMD_GET_INFO, addr=0)
        print(f"GET_INFO(0): ok={ok}, err=0x{err:02X}, data={list(info0)} (expected [1, 3, 6, 64])")
        if not ok or err or info0 != bytes([1, 3, 6, 64]):
            return 3
        ok, err, st, info2 = ec.send_cmd(CMD_GET_INFO, addr=2)
        if not ok or err or len(info2) != 4:
            return 3
        print(f"GET_INFO(2): ok={ok}, err=0x{err:02X}, duties={list(info2[:3])}, raw_Temp4={info2[3]}C, filt_Temp={ec.pmc2_rd(MB_FILT_TEMP)}C")
        if args.expect and not check_policy(ec, args.expect):
            print("FAIL: expected policy could not be confirmed.")
            return 4

        # 3. Optional anti-windup test
        if args.test_antiwindup:
            print("\n--- Testing anti-windup (FAN3 manual 20% for 6s, then release) ---")
            orig_mask = ec.pmc2_rd(PMC2_MANUAL_MASK)
            try:
                ec.pmc2_wr(PMC2_MANUAL_BASE + 2, 20)
                ec.pmc2_wr(PMC2_MANUAL_MASK, orig_mask | 0x04)
                for sec in range(6):
                    time.sleep(1.0)
                    _, _, _, inf = ec.send_cmd(CMD_GET_INFO, addr=2)
                    print(f"  hold {sec+1}s: duty={list(inf[:3])}, RPM={ec.read_all_rpms()}")
                print("  Releasing FAN3 back to EC auto (clearing bit 2)...")
                ec.pmc2_wr(PMC2_MANUAL_MASK, orig_mask & ~0x04)
                for sec in range(6):
                    time.sleep(0.5)
                    _, _, _, inf = ec.send_cmd(CMD_GET_INFO, addr=2)
                    print(f"  after {(sec+1)*0.5:.1f}s: duty={list(inf[:3])}, RPM={ec.read_all_rpms()}")
            finally:
                ec.pmc2_wr(PMC2_MANUAL_MASK, orig_mask)

        # 4. Optional O4MF curve commit + readback + disable test
        if args.test_curve:
            print("\n--- Testing O4MF curve upload + readback + COMMIT + DISABLE ---")
            raw = make_test_curve(seq=7)
            ok, err, st, _ = ec.send_cmd(CMD_BEGIN_WRITE)
            assert ok and err == 0, f"BEGIN_WRITE failed: ok={ok} err={err}"
            for off in range(0, 64, 4):
                ok, err, st, _ = ec.send_cmd(CMD_WRITE_CHUNK, addr=off, length=4, data=raw[off : off + 4])
                assert ok and err == 0, f"WRITE_CHUNK@{off} failed"
            rb = bytearray()
            for off in range(0, 64, 4):
                ok, err, st, out = ec.send_cmd(CMD_READ_CHUNK, addr=off, length=4, data=b"\x01")
                assert ok and err == 0, f"READ_CHUNK@{off} failed"
                rb.extend(out)
            assert bytes(rb) == raw, "Readback mismatch!"
            ok, err, st, _ = ec.send_cmd(CMD_COMMIT)
            print(f"COMMIT: ok={ok}, err=0x{err:02X}, status=0x{st:02X}")
            assert ok and err == 0 and (st & 0x01), "COMMIT failed!"
            for sec in range(5):
                time.sleep(1.0)
                _, _, _, inf = ec.send_cmd(CMD_GET_INFO, addr=2)
                print(f"  curve {sec+1}s: duties={list(inf[:3])}, raw_Temp4={inf[3]}C, filt_Temp={ec.pmc2_rd(MB_FILT_TEMP)}C, RPM={ec.read_all_rpms()}")
            ok, err, st, _ = ec.send_cmd(CMD_DISABLE)
            print(f"DISABLE: ok={ok}, err=0x{err:02X}, status=0x{st:02X}")

        print("\nALL CHECKS PASSED!")
        return 0
    finally:
        io.close()


if __name__ == "__main__":
    sys.exit(main())
