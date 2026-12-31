#!/usr/bin/env python3
"""
Risk-free offline reference prototype & unit tests for the O4MF v1
UEFI <-> IT8638E EC custom fan curve protocol (zero hardware I/O).

See docs/UEFI_EC_PROTOCOL.md for the full binary specification.
"""

from __future__ import annotations

import argparse
import dataclasses
import struct
import sys
import unittest
from typing import List, Tuple

MAGIC = b"O4MF"
PROTO_VERSION = 1
MAX_CHANNELS = 3
MAX_POINTS = 6
CFG_SIZE = 64

# PMC2 register layout (XDATA 0x9500..0x95FF)
PMC2_CRIT_LIMIT = 0x00
PMC2_TEMP4 = 0x01
PMC2_TEMP1 = 0x03
PMC2_TEMP2 = 0x04
PMC2_TEMP3 = 0x06
PMC2_MANUAL_DUTY_BASE = 0x19
PMC2_WARN_LIMIT = 0x29
PMC2_MANUAL_MASK = 0x30

# Verified largest contiguous unused PMC2 interval: 0x9575..0x9580 (12 bytes)
MB_CMD = 0x75
MB_SEQ = 0x76
MB_ADDR = 0x77
MB_LEN = 0x78
MB_DATA0 = 0x79
MB_DATA1 = 0x7A
MB_DATA2 = 0x7B
MB_DATA3 = 0x7C
MB_STATUS = 0x7D
MB_ACK_SEQ = 0x7E
MB_ERR = 0x7F
MB_FILT_TEMP = 0x80

# Mailbox commands
CMD_NOP = 0x00
CMD_GET_INFO = 0x01
CMD_BEGIN_WRITE = 0x02
CMD_WRITE_CHUNK = 0x03
CMD_READ_CHUNK = 0x04
CMD_COMMIT = 0x05
CMD_ABORT = 0x06
CMD_DISABLE = 0x07
CMD_PING = 0x08

# Status bits (MB_STATUS)
ST_ACTIVE_VALID = 1 << 0
ST_STAGING = 1 << 1
ST_LAST_OK = 1 << 2
ST_SENSOR_VALID = 1 << 3
ST_CRIT_ACTIVE = 1 << 4
ST_FALLBACK = 1 << 5

# Error codes (MB_ERR)
ERR_OK = 0x00
ERR_BAD_CMD = 0x01
ERR_BAD_STATE = 0x02
ERR_BAD_RANGE = 0x03
ERR_BAD_HEADER = 0x04
ERR_CRC_MISMATCH = 0x05
ERR_INVALID_CURVE = 0x06

# Flags (CurveConfig.flags)
FLAG_ENABLE = 1 << 0
FLAG_HOLD_ON_GLITCH = 1 << 1
FLAG_LINEAR_INTERP = 1 << 2

TEMP_SOURCE_REG = {
    0x01: PMC2_TEMP4,
    0x02: PMC2_TEMP1,
    0x03: PMC2_TEMP2,
    0x04: PMC2_TEMP3,
}


def crc8_smbus(data: bytes) -> int:
    crc = 0x00
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 0x80:
                crc = ((crc << 1) ^ 0x07) & 0xFF
            else:
                crc = (crc << 1) & 0xFF
    return crc


@dataclasses.dataclass
class CurveConfig:
    version: int = PROTO_VERSION
    seq: int = 1
    flags: int = FLAG_ENABLE | FLAG_HOLD_ON_GLITCH | FLAG_LINEAR_INTERP
    ch_enable: int = 0b111
    temp_source: int = 0x01  # PMC2[0x01] = Temp 4
    ema_shift: int = 2       # alpha = 0.25
    hyst_down_c: int = 3
    ramp_up_pct: int = 20
    ramp_down_pct: int = 5
    crit_temp_c: int = 90
    crit_duty_pct: int = 100
    min_valid_temp_c: int = 10
    max_valid_temp_c: int = 115
    curves: List[List[Tuple[int, int]]] = dataclasses.field(
        default_factory=lambda: [
            [(30, 25), (45, 35), (60, 55), (75, 80), (85, 100)],
            [(30, 20), (50, 35), (65, 55), (80, 85), (90, 100)],
            [(30, 25), (50, 40), (65, 60), (80, 85), (90, 100)],
        ]
    )

    def pack(self) -> bytes:
        if len(self.curves) != MAX_CHANNELS:
            raise ValueError(f"Expected {MAX_CHANNELS} channels")
        point_counts = []
        pts_blob = bytearray()
        for ch_pts in self.curves:
            if len(ch_pts) > MAX_POINTS:
                raise ValueError(f"Max {MAX_POINTS} points per channel")
            point_counts.append(len(ch_pts))
            for t, d in ch_pts:
                pts_blob.extend((t & 0xFF, d & 0xFF))
            for _ in range(MAX_POINTS - len(ch_pts)):
                pts_blob.extend((0, 0))

        body = struct.pack(
            "<4sBBBBBBBBBBBBB3B",
            MAGIC,
            self.version,
            self.seq,
            self.flags,
            self.ch_enable,
            self.temp_source,
            self.ema_shift,
            self.hyst_down_c,
            self.ramp_up_pct,
            self.ramp_down_pct,
            self.crit_temp_c,
            self.crit_duty_pct,
            self.min_valid_temp_c,
            self.max_valid_temp_c,
            *point_counts,
        )
        body += bytes(pts_blob)
        body += b"\x00" * 7  # reserved[7]
        assert len(body) == CFG_SIZE - 1
        return body + bytes([crc8_smbus(body)])

    @staticmethod
    def unpack(raw: bytes) -> "CurveConfig":
        err = validate_raw_config(raw)
        if err != ERR_OK:
            raise ValueError(f"Invalid O4MF config: err=0x{err:02X}")
        (
            _magic,
            version,
            seq,
            flags,
            ch_enable,
            temp_source,
            ema_shift,
            hyst_down_c,
            ramp_up_pct,
            ramp_down_pct,
            crit_temp_c,
            crit_duty_pct,
            min_valid_temp_c,
            max_valid_temp_c,
            pc0,
            pc1,
            pc2,
        ) = struct.unpack_from("<4sBBBBBBBBBBBBB3B", raw, 0)
        pcs = [pc0, pc1, pc2]
        curves: List[List[Tuple[int, int]]] = []
        for ch in range(MAX_CHANNELS):
            base = 0x14 + ch * (MAX_POINTS * 2)
            pts = [
                (raw[base + i * 2], raw[base + i * 2 + 1])
                for i in range(pcs[ch])
            ]
            curves.append(pts)
        return CurveConfig(
            version=version,
            seq=seq,
            flags=flags,
            ch_enable=ch_enable,
            temp_source=temp_source,
            ema_shift=ema_shift,
            hyst_down_c=hyst_down_c,
            ramp_up_pct=ramp_up_pct,
            ramp_down_pct=ramp_down_pct,
            crit_temp_c=crit_temp_c,
            crit_duty_pct=crit_duty_pct,
            min_valid_temp_c=min_valid_temp_c,
            max_valid_temp_c=max_valid_temp_c,
            curves=curves,
        )


def validate_raw_config(raw: bytes) -> int:
    if len(raw) != CFG_SIZE:
        return ERR_BAD_RANGE
    if raw[0:4] != MAGIC or raw[4] != PROTO_VERSION:
        return ERR_BAD_HEADER
    if crc8_smbus(raw[:-1]) != raw[-1]:
        return ERR_CRC_MISMATCH
    if any(b != 0 for b in raw[0x38:0x3F]):
        return ERR_BAD_HEADER

    flags = raw[6]
    ch_enable = raw[7]
    temp_source = raw[8]
    ema_shift = raw[9]
    hyst_down_c = raw[10]
    ramp_up_pct = raw[11]
    ramp_down_pct = raw[12]
    crit_temp_c = raw[13]
    crit_duty_pct = raw[14]
    min_valid = raw[15]
    max_valid = raw[16]

    if (flags & ~0x07) != 0 or (ch_enable & ~0x07) != 0:
        return ERR_INVALID_CURVE
    if temp_source not in TEMP_SOURCE_REG:
        return ERR_INVALID_CURVE
    if ema_shift > 4 or hyst_down_c > 15:
        return ERR_INVALID_CURVE
    if not (1 <= ramp_up_pct <= 100 and 1 <= ramp_down_pct <= 100):
        return ERR_INVALID_CURVE
    if not (5 <= min_valid <= 40 and 80 <= max_valid <= 126):
        return ERR_INVALID_CURVE
    if not (60 <= crit_temp_c <= 105 and 80 <= crit_duty_pct <= 100):
        return ERR_INVALID_CURVE
    if not (min_valid < crit_temp_c < max_valid):
        return ERR_INVALID_CURVE

    for ch in range(MAX_CHANNELS):
        pc = raw[0x11 + ch]
        base = 0x14 + ch * (MAX_POINTS * 2)
        enabled = bool(ch_enable & (1 << ch))
        if enabled:
            if not (2 <= pc <= MAX_POINTS):
                return ERR_INVALID_CURVE
            prev_t = -1
            prev_d = -1
            for i in range(pc):
                t = raw[base + i * 2]
                d = raw[base + i * 2 + 1]
                if t > 125 or d > 100 or t <= prev_t or d < prev_d:
                    return ERR_INVALID_CURVE
                prev_t, prev_d = t, d
        else:
            if pc != 0:
                return ERR_INVALID_CURVE
        for i in range(pc, MAX_POINTS):
            if raw[base + i * 2] != 0 or raw[base + i * 2 + 1] != 0:
                return ERR_INVALID_CURVE

    return ERR_OK


def eval_curve_int(points: List[Tuple[int, int]], temp_c: int, linear: bool) -> int:
    """8051-friendly pure-integer curve evaluation."""
    if temp_c <= points[0][0]:
        return points[0][1]
    if temp_c >= points[-1][0]:
        return points[-1][1]
    for i in range(len(points) - 1):
        t0, d0 = points[i]
        t1, d1 = points[i + 1]
        if t0 <= temp_c <= t1:
            if not linear or t1 == t0 or d1 == d0:
                return d0
            return d0 + ((d1 - d0) * (temp_c - t0)) // (t1 - t0)
    return points[-1][1]


class EcMailboxSim:
    """Simulates patched IT8638E EC (PMC2 + mailbox + 0x597A curve engine)."""

    def __init__(self, patched: bool = True) -> None:
        self.patched = patched
        self.pmc2 = bytearray(256)
        self.pmc2[PMC2_CRIT_LIMIT] = 95
        self.pmc2[PMC2_WARN_LIMIT] = 80
        self.pmc2[MB_FILT_TEMP] = 0xFF
        # Stock EC closed-loop output (XDATA 0x9077..0x9079)
        self.stock_duty = [30, 25, 25]
        self.out_duty = list(self.stock_duty)

        self.staging = bytearray(CFG_SIZE)
        self.active = bytearray(CFG_SIZE)
        self.active_cfg: CurveConfig | None = None

        self.status = 0
        self.ack_seq = 0
        self.last_err = ERR_OK
        self.ema_q8: int | None = None
        self.latched_temp = [0, 0, 0]
        self.cur_duty = [0, 0, 0]

    def write_pmc2(self, off: int, val: int) -> None:
        self.pmc2[off & 0xFF] = val & 0xFF

    def read_pmc2(self, off: int) -> int:
        return self.pmc2[off & 0xFF]

    def _sync_regs(self) -> None:
        self.pmc2[MB_STATUS] = self.status
        self.pmc2[MB_ACK_SEQ] = self.ack_seq
        self.pmc2[MB_ERR] = self.last_err

    def _complete(self, seq: int, err: int) -> None:
        self.last_err = err
        if err == ERR_OK:
            self.status |= ST_LAST_OK
        else:
            self.status &= ~ST_LAST_OK
        self.ack_seq = seq
        self.pmc2[MB_CMD] = CMD_NOP
        self._sync_regs()

    def process_mailbox(self) -> None:
        if not self.patched:
            return
        cmd = self.pmc2[MB_CMD]
        seq = self.pmc2[MB_SEQ]
        if cmd == CMD_NOP or seq == self.ack_seq:
            return

        addr = self.pmc2[MB_ADDR]
        length = self.pmc2[MB_LEN]

        if cmd == CMD_PING:
            for i in range(4):
                self.pmc2[MB_DATA0 + i] = (~self.pmc2[MB_DATA0 + i]) & 0xFF
            self._complete(seq, ERR_OK)
        elif cmd == CMD_GET_INFO:
            if addr == 0:
                resp = [PROTO_VERSION, MAX_CHANNELS, MAX_POINTS, CFG_SIZE]
            elif addr == 1:
                if self.active_cfg is not None:
                    resp = [self.active_cfg.seq, self.active[-1], self.active_cfg.ch_enable, self.active_cfg.flags]
                else:
                    resp = [0, 0, 0, 0]
            elif addr == 2:
                resp = [self.out_duty[0], self.out_duty[1], self.out_duty[2], self.pmc2[PMC2_TEMP4]]
            else:
                self._complete(seq, ERR_BAD_RANGE)
                return
            for i in range(4):
                self.pmc2[MB_DATA0 + i] = resp[i]
            self._complete(seq, ERR_OK)
        elif cmd == CMD_BEGIN_WRITE:
            self.staging[:] = b"\x00" * CFG_SIZE
            self.status |= ST_STAGING
            self._complete(seq, ERR_OK)
        elif cmd == CMD_WRITE_CHUNK:
            if not (self.status & ST_STAGING):
                self._complete(seq, ERR_BAD_STATE)
                return
            if not (1 <= length <= 4 and addr + length <= CFG_SIZE):
                self._complete(seq, ERR_BAD_RANGE)
                return
            for i in range(length):
                self.staging[addr + i] = self.pmc2[MB_DATA0 + i]
            self._complete(seq, ERR_OK)
        elif cmd == CMD_READ_CHUNK:
            if not (1 <= length <= 4 and addr + length <= CFG_SIZE):
                self._complete(seq, ERR_BAD_RANGE)
                return
            src = self.active if self.pmc2[MB_DATA0] == 0 else self.staging
            for i in range(length):
                self.pmc2[MB_DATA0 + i] = src[addr + i]
            self._complete(seq, ERR_OK)
        elif cmd == CMD_COMMIT:
            if not (self.status & ST_STAGING):
                self._complete(seq, ERR_BAD_STATE)
                return
            err = validate_raw_config(bytes(self.staging))
            self.status &= ~ST_STAGING
            if err != ERR_OK:
                self._complete(seq, err)
                return
            # Atomic swap
            self.active[:] = self.staging
            self.active_cfg = CurveConfig.unpack(bytes(self.active))
            self.ema_q8 = None
            self.latched_temp = [0, 0, 0]
            self.cur_duty = list(self.stock_duty)
            self.status |= ST_ACTIVE_VALID
            self.status &= ~(ST_FALLBACK | ST_CRIT_ACTIVE)
            self._complete(seq, ERR_OK)
        elif cmd == CMD_ABORT:
            self.status &= ~ST_STAGING
            self._complete(seq, ERR_OK)
        elif cmd == CMD_DISABLE:
            self.active_cfg = None
            self.status &= ~(ST_ACTIVE_VALID | ST_CRIT_ACTIVE)
            self.status |= ST_FALLBACK
            self._complete(seq, ERR_OK)
        else:
            self._complete(seq, ERR_BAD_CMD)

    def tick_fan_hook(self) -> List[int]:
        """Simulates the hook at 0x597A -> LCALL 0xDC00 -> LJMP 0x439C."""
        self.process_mailbox()

        # Always compute base values as stock loop would
        next_duty = list(self.stock_duty)
        manual_mask = self.pmc2[PMC2_MANUAL_MASK]
        cfg = self.active_cfg

        if cfg is None or not (self.status & ST_ACTIVE_VALID) or not (cfg.flags & FLAG_ENABLE):
            self.status |= ST_FALLBACK
            self.status &= ~ST_CRIT_ACTIVE
        else:
            raw_t = self.pmc2[TEMP_SOURCE_REG[cfg.temp_source]]
            valid_sample = cfg.min_valid_temp_c <= raw_t <= cfg.max_valid_temp_c
            if valid_sample:
                sample_q8 = raw_t << 8
                if self.ema_q8 is None or cfg.ema_shift == 0:
                    self.ema_q8 = sample_q8
                else:
                    self.ema_q8 += (sample_q8 - self.ema_q8) >> cfg.ema_shift
                self.status |= ST_SENSOR_VALID
                self.status &= ~ST_FALLBACK
            else:
                if self.ema_q8 is None or not (cfg.flags & FLAG_HOLD_ON_GLITCH):
                    self.status |= ST_FALLBACK
                    self.status &= ~ST_CRIT_ACTIVE
                    for ch in range(MAX_CHANNELS):
                        self.out_duty[ch] = (
                            self.pmc2[PMC2_MANUAL_DUTY_BASE + ch]
                            if (manual_mask & (1 << ch))
                            else next_duty[ch]
                        )
                    self._sync_regs()
                    return list(self.out_duty)

            filt_t = self.ema_q8 >> 8
            self.pmc2[MB_FILT_TEMP] = filt_t

            ec_crit = self.pmc2[PMC2_CRIT_LIMIT]
            eff_crit = min(cfg.crit_temp_c, ec_crit) if 40 <= ec_crit <= 115 else cfg.crit_temp_c

            if filt_t >= eff_crit:
                self.status |= ST_CRIT_ACTIVE
                for ch in range(MAX_CHANNELS):
                    next_duty[ch] = cfg.crit_duty_pct
                    self.cur_duty[ch] = cfg.crit_duty_pct
                    self.latched_temp[ch] = filt_t
                # Safety floor overrides even manual override!
                self.out_duty = next_duty
                self._sync_regs()
                return list(self.out_duty)

            self.status &= ~ST_CRIT_ACTIVE
            linear = bool(cfg.flags & FLAG_LINEAR_INTERP)
            for ch in range(MAX_CHANNELS):
                if manual_mask & (1 << ch):
                    continue
                if not (cfg.ch_enable & (1 << ch)):
                    continue
                if filt_t >= self.latched_temp[ch]:
                    self.latched_temp[ch] = filt_t
                elif self.latched_temp[ch] - filt_t >= cfg.hyst_down_c:
                    self.latched_temp[ch] = filt_t

                target = eval_curve_int(cfg.curves[ch], self.latched_temp[ch], linear)
                cur = self.cur_duty[ch]
                if target > cur:
                    cur = min(target, cur + cfg.ramp_up_pct)
                elif target < cur:
                    cur = max(target, cur - cfg.ramp_down_pct)
                cur = max(0, min(100, cur))
                self.cur_duty[ch] = cur
                next_duty[ch] = cur

        # Tail call 0x439C: PMC2[0x30] manual override always wins below crit temp
        for ch in range(MAX_CHANNELS):
            if manual_mask & (1 << ch):
                self.out_duty[ch] = max(0, min(100, self.pmc2[PMC2_MANUAL_DUTY_BASE + ch]))
            else:
                self.out_duty[ch] = next_duty[ch]

        self._sync_regs()
        return list(self.out_duty)


class UefiClientSim:
    """Simulates UEFI DXE driver talking to EcMailboxSim over PMC2."""

    def __init__(self, ec: EcMailboxSim) -> None:
        self.ec = ec
        self.seq = 0

    def _next_seq(self) -> int:
        self.seq = 1 if self.seq >= 255 else self.seq + 1
        return self.seq

    def send_cmd(
        self,
        cmd: int,
        addr: int = 0,
        length: int = 0,
        data: bytes = b"",
    ) -> Tuple[bool, int, int, bytes]:
        seq = self._next_seq()
        self.ec.write_pmc2(MB_ADDR, addr)
        self.ec.write_pmc2(MB_LEN, length)
        for i in range(4):
            self.ec.write_pmc2(MB_DATA0 + i, data[i] if i < len(data) else 0)
        self.ec.write_pmc2(MB_SEQ, seq)
        # Write CMD last to trigger atomic execution
        self.ec.write_pmc2(MB_CMD, cmd)
        self.ec.process_mailbox()
        ok = (self.ec.read_pmc2(MB_ACK_SEQ) == seq and self.ec.read_pmc2(MB_CMD) == CMD_NOP)
        resp = bytes(self.ec.read_pmc2(MB_DATA0 + i) for i in range(4))
        return ok, self.ec.read_pmc2(MB_ERR), self.ec.read_pmc2(MB_STATUS), resp

    def ping(self, token: bytes = b"\x5A\xA5\x3C\xC3") -> bool:
        ok, err, _st, resp = self.send_cmd(CMD_PING, data=token)
        expected = bytes((~b) & 0xFF for b in token)
        return ok and err == ERR_OK and resp == expected

    def upload_and_commit(self, raw: bytes, verify_readback: bool = True) -> Tuple[bool, int]:
        ok, err, _st, _ = self.send_cmd(CMD_BEGIN_WRITE)
        if not ok or err != ERR_OK:
            return False, err
        for off in range(0, len(raw), 4):
            chunk = raw[off : off + 4]
            ok, err, _st, _ = self.send_cmd(CMD_WRITE_CHUNK, addr=off, length=len(chunk), data=chunk)
            if not ok or err != ERR_OK:
                self.send_cmd(CMD_ABORT)
                return False, err
        if verify_readback:
            rb = bytearray()
            for off in range(0, len(raw), 4):
                ok, err, _st, resp = self.send_cmd(CMD_READ_CHUNK, addr=off, length=4, data=b"\x01")
                if not ok or err != ERR_OK:
                    self.send_cmd(CMD_ABORT)
                    return False, err
                rb.extend(resp)
            if bytes(rb[: len(raw)]) != raw:
                self.send_cmd(CMD_ABORT)
                return False, ERR_CRC_MISMATCH
        ok, err, st, _ = self.send_cmd(CMD_COMMIT)
        return ok and err == ERR_OK and bool(st & ST_ACTIVE_VALID), err


class TestO4MFProtocol(unittest.TestCase):
    def test_pack_unpack_roundtrip(self) -> None:
        cfg = CurveConfig()
        raw = cfg.pack()
        self.assertEqual(len(raw), CFG_SIZE)
        self.assertEqual(raw[0:4], MAGIC)
        self.assertEqual(validate_raw_config(raw), ERR_OK)
        cfg2 = CurveConfig.unpack(raw)
        self.assertEqual(cfg, cfg2)

    def test_detect_unpatched_stock_ec(self) -> None:
        ec = EcMailboxSim(patched=False)
        uefi = UefiClientSim(ec)
        self.assertFalse(uefi.ping())

    def test_upload_readback_commit_and_get_info(self) -> None:
        ec = EcMailboxSim(patched=True)
        uefi = UefiClientSim(ec)
        self.assertTrue(uefi.ping())
        raw = CurveConfig(seq=7).pack()
        ok, err = uefi.upload_and_commit(raw, verify_readback=True)
        self.assertTrue(ok)
        self.assertEqual(err, ERR_OK)

        ok, err, _st, info0 = uefi.send_cmd(CMD_GET_INFO, addr=0)
        self.assertTrue(ok and err == ERR_OK)
        self.assertEqual(list(info0), [1, 3, 6, 64])

        ok, err, _st, info1 = uefi.send_cmd(CMD_GET_INFO, addr=1)
        self.assertTrue(ok and err == ERR_OK)
        self.assertEqual(info1[0], 7)
        self.assertEqual(info1[1], raw[-1])

    def test_bad_crc_preserves_active_curve(self) -> None:
        ec = EcMailboxSim(patched=True)
        uefi = UefiClientSim(ec)
        good = CurveConfig(seq=1).pack()
        ok, err = uefi.upload_and_commit(good)
        self.assertTrue(ok and err == ERR_OK)

        corrupt = bytearray(CurveConfig(seq=2).pack())
        corrupt[0x15] ^= 0x01  # flip duty bit without updating CRC
        ok, err = uefi.upload_and_commit(bytes(corrupt), verify_readback=False)
        self.assertFalse(ok)
        self.assertEqual(err, ERR_CRC_MISMATCH)
        self.assertEqual(ec.active_cfg.seq, 1)
        self.assertTrue(ec.status & ST_ACTIVE_VALID)

    def test_non_monotonic_curve_rejected(self) -> None:
        bad_cfg = CurveConfig(
            curves=[
                [(30, 50), (25, 60)],  # temp decreases!
                [(30, 20), (60, 80)],
                [(30, 20), (60, 80)],
            ]
        )
        self.assertEqual(validate_raw_config(bad_cfg.pack()), ERR_INVALID_CURVE)

    def test_glitch_filter_and_hysteresis_and_ramp(self) -> None:
        ec = EcMailboxSim(patched=True)
        uefi = UefiClientSim(ec)
        cfg = CurveConfig(
            ema_shift=0,  # disable EMA for exact step checks
            hyst_down_c=4,
            ramp_up_pct=15,
            ramp_down_pct=5,
            curves=[
                [(30, 20), (50, 60), (70, 100)],
                [(30, 20), (70, 80)],
                [(30, 20), (70, 80)],
            ],
        )
        ok, err = uefi.upload_and_commit(cfg.pack())
        self.assertTrue(ok and err == ERR_OK)

        # Warm up to 50C (target ch0 = 60%, ramps from stock 30% -> 45% -> 60%)
        ec.write_pmc2(PMC2_TEMP4, 50)
        d1 = ec.tick_fan_hook()
        self.assertEqual(d1[0], 45)
        d2 = ec.tick_fan_hook()
        self.assertEqual(d2[0], 60)

        # Sensor glitch 0C -> holds last valid temp (50C => 60%)
        ec.write_pmc2(PMC2_TEMP4, 0)
        d_glitch = ec.tick_fan_hook()
        self.assertEqual(d_glitch[0], 60)

        # Drop by 2C (< hyst 4C) -> stays latched at 60%
        ec.write_pmc2(PMC2_TEMP4, 48)
        self.assertEqual(ec.tick_fan_hook()[0], 60)

        # Drop by 5C (>= hyst 4C) -> target becomes 50%, ramp down 5%/tick -> 55%
        ec.write_pmc2(PMC2_TEMP4, 45)
        self.assertEqual(ec.tick_fan_hook()[0], 55)

    def test_manual_override_and_critical_safety(self) -> None:
        ec = EcMailboxSim(patched=True)
        uefi = UefiClientSim(ec)
        cfg = CurveConfig(ema_shift=0, crit_temp_c=88, crit_duty_pct=100)
        ok, err = uefi.upload_and_commit(cfg.pack())
        self.assertTrue(ok and err == ERR_OK)

        # Normal temp (45C) + manual override on CPU (bit 0) = 77%
        ec.write_pmc2(PMC2_TEMP4, 45)
        ec.write_pmc2(PMC2_MANUAL_MASK, 0x01)
        ec.write_pmc2(PMC2_MANUAL_DUTY_BASE + 0, 77)
        duty = ec.tick_fan_hook()
        self.assertEqual(duty[0], 77)

        # Critical temp (90C >= 88C) forces 100% even over manual override
        ec.write_pmc2(PMC2_TEMP4, 90)
        duty = ec.tick_fan_hook()
        self.assertEqual(duty, [100, 100, 100])
        self.assertTrue(ec.status & ST_CRIT_ACTIVE)

    def test_disable_falls_back_to_stock(self) -> None:
        ec = EcMailboxSim(patched=True)
        uefi = UefiClientSim(ec)
        ok, _ = uefi.upload_and_commit(CurveConfig(ema_shift=0).pack())
        self.assertTrue(ok)
        ok, err, st, _ = uefi.send_cmd(CMD_DISABLE)
        self.assertTrue(ok and err == ERR_OK)
        self.assertFalse(st & ST_ACTIVE_VALID)
        self.assertEqual(ec.tick_fan_hook(), ec.stock_duty)


def main() -> int:
    parser = argparse.ArgumentParser(description="O4MF v1 UEFI <-> EC protocol prototype")
    parser.add_argument("--test", action="store_true", help="Run offline unit tests")
    args = parser.parse_args()
    if args.test:
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(TestO4MFProtocol)
        res = unittest.TextTestRunner(verbosity=2).run(suite)
        return 0 if res.wasSuccessful() else 1
    cfg = CurveConfig()
    raw = cfg.pack()
    print(f"O4MF v1 default config ({len(raw)} bytes, crc8=0x{raw[-1]:02X}):")
    for off in range(0, len(raw), 16):
        print(f"  0x{off:02X}: {raw[off:off+16].hex(' ')}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
