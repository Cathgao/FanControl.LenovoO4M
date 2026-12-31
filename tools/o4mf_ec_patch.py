#!/usr/bin/env python3
"""
O4MF v1 real 8051 EC patch assembler + emulator + end-to-end verifier.

- Reads e:\\FanControl.LenovoO4M\\O4MJY2EUSA\\O4MCT1FA.BIN strictly READ-ONLY.
- Assembles real MCS-51 machine code at 0xDC00 (inside free 0x0DBB1..0x0FDFF).
- Applies the 3-byte hook (0x597A: LCALL 0x439C -> LCALL 0xDC00) IN MEMORY ONLY.
- Executes the ACTUAL assembled 8051 bytecode in a built-in MCS-51 CPU simulator
  against the full O4MF v1 test suite (zero hardware I/O, zero firmware writes).
"""

from __future__ import annotations

import argparse
import pathlib
import sys
import unittest
from typing import Dict, List, Tuple

# Reuse O4MF protocol definitions & reference encoder
SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import fan_curve_proto as proto  # noqa: E402

EC_FULL_SIZE = 0x20000  # 128 KB (MX25V1006F)
EC_BODY_SIZE = 0x12800  # 74 KB covered by image checksum
PATCH_BASE = 0xDC00
PATCH_MAX_END = 0xFE00

TARGETS: Dict[str, Dict[str, object]] = {
    "1da": {
        "path": SCRIPT_DIR.parent / "origin_backup" / "O4MCT1DA_backup.bin",
        "hook_addr": 0x5822,
        "stock_fan_out": 0x4244,
        "stock_hook_bytes": bytes([0x12, 0x42, 0x44]),  # LCALL 0x4244
        "free_start": 0xD9A6,
        # Fast main-loop hook (~5ms / ~200Hz) for instant mailbox response
        "fast_hook_addr": 0x05C6,
        "fast_stock_target": 0xB050,
        "fast_stock_bytes": bytes([0x12, 0xB0, 0x50]),  # LCALL 0xB050
    },
    "1fa": {
        "path": SCRIPT_DIR.parent / "O4MJY2EUSA" / "O4MCT1FA.BIN",
        "hook_addr": 0x597A,
        "stock_fan_out": 0x439C,
        "stock_hook_bytes": bytes([0x12, 0x43, 0x9C]),  # LCALL 0x439C
        "free_start": 0xDBB1,
    },
}

# Defaults kept for backwards compatibility (now real-machine O4MCT1DA)
DEFAULT_TARGET = "1da"
EC_BIN_DEFAULT = TARGETS[DEFAULT_TARGET]["path"]
HOOK_ADDR = int(TARGETS[DEFAULT_TARGET]["hook_addr"])
STOCK_HOOK_BYTES = bytes(TARGETS[DEFAULT_TARGET]["stock_hook_bytes"])
STOCK_FAN_OUT = int(TARGETS[DEFAULT_TARGET]["stock_fan_out"])

# Current active test target (set via CLI --target)
ACTIVE_TARGET = DEFAULT_TARGET


def compute_ec_checksum(data: bytes) -> int:
    """16-bit big-endian sum over 0x00000..0x127FF with 0xFFFE..0xFFFF as 0xFF,0xFF."""
    if len(data) < EC_BODY_SIZE:
        raise ValueError(f"EC image too short for checksum: {len(data)} < {EC_BODY_SIZE}")
    tmp = bytearray(data[:EC_BODY_SIZE])
    tmp[0xFFFE] = 0xFF
    tmp[0xFFFF] = 0xFF
    return sum(tmp) & 0xFFFF


def update_ec_checksum(buf: bytearray) -> Tuple[int, int]:
    """Recalculates and writes 0xFFFE..0xFFFF checksum in-place. Returns (old, new)."""
    old = (buf[0xFFFE] << 8) | buf[0xFFFF]
    new = compute_ec_checksum(buf)
    buf[0xFFFE] = (new >> 8) & 0xFF
    buf[0xFFFF] = new & 0xFF
    return old, new

# Stock EC RAM addresses (verified in O4MCT1FA.BIN)
X_STOCK_DUTY = 0x9077  # FAN1=0x9077, FAN2=0x9078, FAN3=0x9079
X_PMC2 = 0x9500

# XDATA private state + double buffer (inside zero-referenced PMC1 tail 0x9660..0x96FF)
X_SENTINEL = 0x9660     # 4B: "O4MI"
X_STATUS = 0x9664
X_ACK_SEQ = 0x9665
X_LAST_ERR = 0x9666
X_EMA_VALID = 0x9667
X_EMA_LO = 0x9668
X_EMA_HI = 0x9669
X_LATCH = 0x966A        # 3B: latched_temp[0..2]
X_CUR_DUTY = 0x966D     # 3B: cur_duty[0..2]
X_FILT_TEMP = 0x9670
X_SCR_CH = 0x9671
X_SCR_PC = 0x9672
X_SCR_PI = 0x9673
X_SCR_BASE = 0x9674     # low byte of active/staging curve points offset
X_SCR_PREVT = 0x9675
X_SCR_PREVD = 0x9676
X_SCR_T0 = 0x9677
X_SCR_D0 = 0x9678
X_SCR_T1 = 0x9679
X_SCR_D1 = 0x967A
X_SCR_T = 0x967B
X_SCR_LEN = 0x967C
X_SCR_ADDR = 0x967D
X_SCR_SEQ = 0x967E
X_SCR_CRIT = 0x967F

X_ACTIVE = 0x9680       # 64B (0x9680..0x96BF)
X_STAGING = 0x96C0      # 64B (0x96C0..0x96FF)

# Direct IRAM addresses (all SFRs standard 8051)
SFR_DPL = 0x82
SFR_DPH = 0x83
SFR_PSW = 0xD0
SFR_ACC = 0xE0
SFR_B = 0xF0

# ---------------------------------------------------------------------------
# Compact, exact MCS-51 Assembler (supports every instruction used in patch)
# ---------------------------------------------------------------------------

class Asm8051:
    def __init__(self, base: int) -> None:
        self.base = base
        self.code = bytearray()
        self.labels: Dict[str, int] = {}
        self.fixups: List[Tuple[int, str, str]] = []  # (offset, kind, label)

    @property
    def pc(self) -> int:
        return self.base + len(self.code)

    def label(self, name: str) -> None:
        if name in self.labels:
            raise ValueError(f"Duplicate label: {name}")
        self.labels[name] = self.pc

    def emit(self, *bs: int) -> None:
        for b in bs:
            self.code.append(b & 0xFF)

    def _rel(self, lbl: str) -> None:
        self.fixups.append((len(self.code), "rel", lbl))
        self.emit(0x00)

    def _abs16(self, lbl: str) -> None:
        self.fixups.append((len(self.code), "abs16", lbl))
        self.emit(0x00, 0x00)

    def finalize(self) -> bytes:
        for off, kind, lbl in self.fixups:
            if lbl not in self.labels:
                raise KeyError(f"Undefined label: {lbl}")
            tgt = self.labels[lbl]
            if kind == "abs16":
                self.code[off] = (tgt >> 8) & 0xFF
                self.code[off + 1] = tgt & 0xFF
            elif kind == "rel":
                next_pc = self.base + off + 1
                diff = tgt - next_pc
                if not (-128 <= diff <= 127):
                    raise ValueError(f"Relative branch out of range to {lbl}: {diff}")
                self.code[off] = diff & 0xFF
        return bytes(self.code)

    # Control flow
    def nop(self) -> None: self.emit(0x00)
    def ret(self) -> None: self.emit(0x22)
    def ljmp(self, tgt) -> None:
        self.emit(0x02)
        if isinstance(tgt, str): self._abs16(tgt)
        else: self.emit((tgt >> 8) & 0xFF, tgt & 0xFF)
    def lcall(self, tgt) -> None:
        self.emit(0x12)
        if isinstance(tgt, str): self._abs16(tgt)
        else: self.emit((tgt >> 8) & 0xFF, tgt & 0xFF)
    def sjmp(self, lbl: str) -> None: self.emit(0x80); self._rel(lbl)
    def jz(self, lbl: str) -> None: self.emit(0x60); self._rel(lbl)
    def jnz(self, lbl: str) -> None: self.emit(0x70); self._rel(lbl)
    def jc(self, lbl: str) -> None: self.emit(0x40); self._rel(lbl)
    def jnc(self, lbl: str) -> None: self.emit(0x50); self._rel(lbl)
    def jb(self, bit: int, lbl: str) -> None: self.emit(0x20, bit); self._rel(lbl)
    def jnb(self, bit: int, lbl: str) -> None: self.emit(0x30, bit); self._rel(lbl)
    def cjne_a_imm(self, imm: int, lbl: str) -> None: self.emit(0xB4, imm); self._rel(lbl)
    def cjne_a_dir(self, d: int, lbl: str) -> None: self.emit(0xB5, d); self._rel(lbl)
    def cjne_a_rn(self, n: int, lbl: str) -> None:
        self.mov_dir_rn(SFR_B, n)
        self.cjne_a_dir(SFR_B, lbl)
    def cjne_rn_imm(self, n: int, imm: int, lbl: str) -> None: self.emit(0xB8 + n, imm); self._rel(lbl)
    def djnz_rn(self, n: int, lbl: str) -> None: self.emit(0xD8 + n); self._rel(lbl)

    # Data moves
    def mov_dptr(self, val: int) -> None: self.emit(0x90, (val >> 8) & 0xFF, val & 0xFF)
    def inc_dptr(self) -> None: self.emit(0xA3)
    def movx_a_dptr(self) -> None: self.emit(0xE0)
    def movx_dptr_a(self) -> None: self.emit(0xF0)
    def mov_a_imm(self, v: int) -> None: self.emit(0x74, v)
    def mov_a_dir(self, d: int) -> None: self.emit(0xE5, d)
    def mov_a_rn(self, n: int) -> None: self.emit(0xE8 + n)
    def mov_dir_a(self, d: int) -> None: self.emit(0xF5, d)
    def mov_dir_imm(self, d: int, v: int) -> None: self.emit(0x75, d, v)
    def mov_dir_rn(self, d: int, n: int) -> None: self.emit(0x88 + n, d)
    def mov_rn_a(self, n: int) -> None: self.emit(0xF8 + n)
    def mov_rn_imm(self, n: int, v: int) -> None: self.emit(0x78 + n, v)
    def mov_rn_dir(self, n: int, d: int) -> None: self.emit(0xA8 + n, d)
    def push(self, d: int) -> None: self.emit(0xC0, d)
    def pop(self, d: int) -> None: self.emit(0xD0, d)

    # ALU / bits
    def clr_a(self) -> None: self.emit(0xE4)
    def clr_c(self) -> None: self.emit(0xC3)
    def setb_c(self) -> None: self.emit(0xD3)
    def cpl_a(self) -> None: self.emit(0xF4)
    def inc_a(self) -> None: self.emit(0x04)
    def dec_a(self) -> None: self.emit(0x14)
    def inc_rn(self, n: int) -> None: self.emit(0x08 + n)
    def dec_rn(self, n: int) -> None: self.emit(0x18 + n)
    def rlc_a(self) -> None: self.emit(0x33)
    def rrc_a(self) -> None: self.emit(0x13)
    def add_a_imm(self, v: int) -> None: self.emit(0x24, v)
    def add_a_rn(self, n: int) -> None: self.emit(0x28 + n)
    def add_a_dir(self, d: int) -> None: self.emit(0x25, d)
    def addc_a_imm(self, v: int) -> None: self.emit(0x34, v)
    def addc_a_rn(self, n: int) -> None: self.emit(0x38 + n)
    def subb_a_imm(self, v: int) -> None: self.emit(0x94, v)
    def subb_a_rn(self, n: int) -> None: self.emit(0x98 + n)
    def anl_a_imm(self, v: int) -> None: self.emit(0x54, v)
    def anl_a_rn(self, n: int) -> None: self.emit(0x58 + n)
    def orl_a_imm(self, v: int) -> None: self.emit(0x44, v)
    def orl_a_rn(self, n: int) -> None: self.emit(0x48 + n)
    def xrl_a_imm(self, v: int) -> None: self.emit(0x64, v)
    def xrl_a_rn(self, n: int) -> None: self.emit(0x68 + n)
    def mul_ab(self) -> None: self.emit(0xA4)
    def div_ab(self) -> None: self.emit(0x84)
    def db(self, *bs: int) -> None: self.emit(*bs)


def build_o4mf_patch(
    stock_fan_out: int = STOCK_FAN_OUT,
    fast_stock_target: int | None = None,
) -> Tuple[bytes, Dict[str, int]]:
    """Builds the complete O4MF v1 8051 patch machine code at PATCH_BASE."""
    a = Asm8051(PATCH_BASE)

    def rd_x(addr: int) -> None:
        a.mov_dptr(addr)
        a.movx_a_dptr()

    def wr_x(addr: int) -> None:
        a.mov_dptr(addr)
        a.movx_dptr_a()

    def wr_x_imm(addr: int, val: int) -> None:
        a.mov_a_imm(val)
        wr_x(addr)

    def set_status_bit(mask: int) -> None:
        rd_x(X_STATUS)
        a.orl_a_imm(mask)
        wr_x(X_STATUS)

    def clr_status_bit(mask: int) -> None:
        rd_x(X_STATUS)
        a.anl_a_imm((~mask) & 0xFF)
        wr_x(X_STATUS)

    # =========================================================================
    # ENTRY: 0xDC00 (hooked from 0x597A: LCALL 0xDC00, tail-jumps to 0x439C)
    # =========================================================================
    a.label("entry")
    # Save context (13 bytes max on SP=0xC0 stack)
    a.push(SFR_PSW)
    a.push(SFR_ACC)
    a.push(SFR_B)
    a.push(SFR_DPL)
    a.push(SFR_DPH)
    for r in range(8):
        a.push(r)

    a.lcall("ensure_init")
    a.lcall("anti_windup_manual")
    a.lcall("eval_fan_curve")
    a.lcall("process_mailbox")
    a.lcall("sync_status_regs")

    # Restore context
    for r in range(7, -1, -1):
        a.pop(r)
    a.pop(SFR_DPH)
    a.pop(SFR_DPL)
    a.pop(SFR_B)
    a.pop(SFR_ACC)
    a.pop(SFR_PSW)
    a.ljmp(stock_fan_out)

    # =========================================================================
    # ensure_init: 4-byte sentinel "O4MI" @ 0x9660..0x9663
    # =========================================================================
    a.label("ensure_init")
    a.mov_dptr(X_SENTINEL)
    a.movx_a_dptr(); a.cjne_a_imm(0x4F, "do_init")
    a.inc_dptr(); a.movx_a_dptr(); a.cjne_a_imm(0x34, "do_init")
    a.inc_dptr(); a.movx_a_dptr(); a.cjne_a_imm(0x4D, "do_init")
    a.inc_dptr(); a.movx_a_dptr(); a.cjne_a_imm(0x49, "do_init")
    a.ret()

    a.label("do_init")
    # Clear 0x9664..0x96FF (156 bytes)
    a.mov_dptr(X_STATUS)
    a.mov_rn_imm(7, 156)
    a.clr_a()
    a.label("init_clr_loop")
    a.movx_dptr_a()
    a.inc_dptr()
    a.djnz_rn(7, "init_clr_loop")
    wr_x_imm(X_FILT_TEMP, 0xFF)
    wr_x_imm(X_PMC2 + proto.MB_FILT_TEMP, 0xFF)
    wr_x_imm(X_PMC2 + proto.MB_CMD, 0x00)
    # Write sentinel "O4MI"
    a.mov_dptr(X_SENTINEL)
    for b in (0x4F, 0x34, 0x4D, 0x49):
        a.mov_a_imm(b); a.movx_dptr_a(); a.inc_dptr()
    a.ret()

    # =========================================================================
    # sync_status_regs: mirror status/ack/err/filt_temp -> PMC2[0x7D..0x80]
    # =========================================================================
    a.label("sync_status_regs")
    rd_x(X_STATUS); wr_x(X_PMC2 + proto.MB_STATUS)
    rd_x(X_ACK_SEQ); wr_x(X_PMC2 + proto.MB_ACK_SEQ)
    rd_x(X_LAST_ERR); wr_x(X_PMC2 + proto.MB_ERR)
    rd_x(X_FILT_TEMP); wr_x(X_PMC2 + proto.MB_FILT_TEMP)
    a.ret()

    # =========================================================================
    # mb_complete: A = error code
    # =========================================================================
    a.label("mb_complete")
    wr_x(X_LAST_ERR)
    a.jnz("mb_comp_err")
    set_status_bit(proto.ST_LAST_OK)
    a.sjmp("mb_comp_done")
    a.label("mb_comp_err")
    clr_status_bit(proto.ST_LAST_OK)
    a.label("mb_comp_done")
    rd_x(X_SCR_SEQ); wr_x(X_ACK_SEQ)
    wr_x_imm(X_PMC2 + proto.MB_CMD, proto.CMD_NOP)
    a.ljmp("sync_status_regs")

    # =========================================================================
    # process_mailbox: PMC2[0x75..0x80] command handler
    # =========================================================================
    a.label("process_mailbox")
    rd_x(X_PMC2 + proto.MB_CMD)
    a.jnz("mb_have_cmd")
    a.ret()
    a.label("mb_have_cmd")
    a.mov_rn_a(6)  # R6 = cmd
    rd_x(X_PMC2 + proto.MB_SEQ)
    a.mov_rn_a(7)  # R7 = seq
    wr_x(X_SCR_SEQ)
    rd_x(X_ACK_SEQ)
    a.cjne_a_rn(7, "mb_dispatch")
    a.ret()

    a.label("mb_dispatch")
    a.mov_a_rn(6)
    a.cjne_a_imm(proto.CMD_PING, "mb_c_info")
    a.ljmp("cmd_ping")
    a.label("mb_c_info")
    a.cjne_a_imm(proto.CMD_GET_INFO, "mb_c_begin")
    a.ljmp("cmd_get_info")
    a.label("mb_c_begin")
    a.cjne_a_imm(proto.CMD_BEGIN_WRITE, "mb_c_wr")
    a.ljmp("cmd_begin_write")
    a.label("mb_c_wr")
    a.cjne_a_imm(proto.CMD_WRITE_CHUNK, "mb_c_rd")
    a.ljmp("cmd_write_chunk")
    a.label("mb_c_rd")
    a.cjne_a_imm(proto.CMD_READ_CHUNK, "mb_c_commit")
    a.ljmp("cmd_read_chunk")
    a.label("mb_c_commit")
    a.cjne_a_imm(proto.CMD_COMMIT, "mb_c_abort")
    a.ljmp("cmd_commit")
    a.label("mb_c_abort")
    a.cjne_a_imm(proto.CMD_ABORT, "mb_c_dis")
    a.ljmp("cmd_abort")
    a.label("mb_c_dis")
    a.cjne_a_imm(proto.CMD_DISABLE, "mb_c_bad")
    a.ljmp("cmd_disable")
    a.label("mb_c_bad")
    a.mov_a_imm(proto.ERR_BAD_CMD)
    a.ljmp("mb_complete")

    # --- CMD_PING (0x08): invert DATA0..3 ---
    a.label("cmd_ping")
    for i in range(4):
        rd_x(X_PMC2 + proto.MB_DATA0 + i)
        a.cpl_a()
        wr_x(X_PMC2 + proto.MB_DATA0 + i)
    a.clr_a()
    a.ljmp("mb_complete")

    # --- CMD_GET_INFO (0x01) ---
    a.label("cmd_get_info")
    rd_x(X_PMC2 + proto.MB_ADDR)
    a.cjne_a_imm(0, "gi_1")
    wr_x_imm(X_PMC2 + proto.MB_DATA0, proto.PROTO_VERSION)
    wr_x_imm(X_PMC2 + proto.MB_DATA1, proto.MAX_CHANNELS)
    wr_x_imm(X_PMC2 + proto.MB_DATA2, proto.MAX_POINTS)
    wr_x_imm(X_PMC2 + proto.MB_DATA3, proto.CFG_SIZE)
    a.clr_a()
    a.ljmp("mb_complete")

    a.label("gi_1")
    a.cjne_a_imm(1, "gi_2")
    rd_x(X_STATUS)
    a.anl_a_imm(proto.ST_ACTIVE_VALID)
    a.jnz("gi_1_active")
    for i in range(4):
        wr_x_imm(X_PMC2 + proto.MB_DATA0 + i, 0)
    a.clr_a()
    a.ljmp("mb_complete")
    a.label("gi_1_active")
    rd_x(X_ACTIVE + 0x05); wr_x(X_PMC2 + proto.MB_DATA0)  # seq
    rd_x(X_ACTIVE + 0x3F); wr_x(X_PMC2 + proto.MB_DATA1)  # crc8
    rd_x(X_ACTIVE + 0x07); wr_x(X_PMC2 + proto.MB_DATA2)  # ch_enable
    rd_x(X_ACTIVE + 0x06); wr_x(X_PMC2 + proto.MB_DATA3)  # flags
    a.clr_a()
    a.ljmp("mb_complete")

    a.label("gi_2")
    a.cjne_a_imm(2, "gi_bad")
    rd_x(X_STOCK_DUTY + 0); wr_x(X_PMC2 + proto.MB_DATA0)
    rd_x(X_STOCK_DUTY + 1); wr_x(X_PMC2 + proto.MB_DATA1)
    rd_x(X_STOCK_DUTY + 2); wr_x(X_PMC2 + proto.MB_DATA2)
    rd_x(X_PMC2 + proto.PMC2_TEMP4); wr_x(X_PMC2 + proto.MB_DATA3)
    a.clr_a()
    a.ljmp("mb_complete")

    a.label("gi_bad")
    a.mov_a_imm(proto.ERR_BAD_RANGE)
    a.ljmp("mb_complete")

    # --- CMD_BEGIN_WRITE (0x02) ---
    a.label("cmd_begin_write")
    a.mov_dptr(X_STAGING)
    a.mov_rn_imm(7, proto.CFG_SIZE)
    a.clr_a()
    a.label("bw_clr")
    a.movx_dptr_a(); a.inc_dptr(); a.djnz_rn(7, "bw_clr")
    set_status_bit(proto.ST_STAGING)
    a.clr_a()
    a.ljmp("mb_complete")

    # --- CMD_WRITE_CHUNK (0x03) ---
    a.label("cmd_write_chunk")
    rd_x(X_STATUS)
    a.anl_a_imm(proto.ST_STAGING)
    a.jnz("wc_open")
    a.mov_a_imm(proto.ERR_BAD_STATE); a.ljmp("mb_complete")
    a.label("wc_open")
    rd_x(X_PMC2 + proto.MB_LEN)
    a.jz("wc_bad_rng")
    a.mov_rn_a(5)  # R5 = len
    a.clr_c(); a.subb_a_imm(5)  # len < 5 ?
    a.jc("wc_len_ok")
    a.label("wc_bad_rng")
    a.mov_a_imm(proto.ERR_BAD_RANGE); a.ljmp("mb_complete")
    a.label("wc_len_ok")
    rd_x(X_PMC2 + proto.MB_ADDR)
    a.mov_rn_a(4)  # R4 = addr
    a.add_a_rn(5)  # addr + len (<= 255 since len<=4; check carry)
    a.jc("wc_bad_rng")
    a.clr_c(); a.subb_a_imm(proto.CFG_SIZE + 1)
    a.jnc("wc_bad_rng")

    # Copy R5 bytes from PMC2[MB_DATA0 + i] -> X_STAGING + addr + i
    a.mov_rn_imm(3, 0)  # i = 0
    a.label("wc_loop")
    a.mov_a_imm(proto.MB_DATA0); a.add_a_rn(3)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_PMC2 >> 8))
    a.movx_a_dptr(); a.mov_rn_a(2)  # R2 = byte
    a.mov_a_imm(X_STAGING & 0xFF); a.add_a_rn(4); a.add_a_rn(3)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_STAGING >> 8))
    a.mov_a_rn(2); a.movx_dptr_a()
    a.inc_rn(3)
    a.djnz_rn(5, "wc_loop")
    a.clr_a(); a.ljmp("mb_complete")

    # --- CMD_READ_CHUNK (0x04) ---
    a.label("cmd_read_chunk")
    rd_x(X_PMC2 + proto.MB_LEN)
    a.jz("rc_bad_rng")
    a.mov_rn_a(5)  # R5 = len
    a.clr_c(); a.subb_a_imm(5)
    a.jc("rc_len_ok")
    a.label("rc_bad_rng")
    a.mov_a_imm(proto.ERR_BAD_RANGE); a.ljmp("mb_complete")
    a.label("rc_len_ok")
    rd_x(X_PMC2 + proto.MB_ADDR)
    a.mov_rn_a(4)  # R4 = addr
    a.add_a_rn(5)
    a.jc("rc_bad_rng")
    a.clr_c(); a.subb_a_imm(proto.CFG_SIZE + 1)
    a.jnc("rc_bad_rng")

    # Source select: DATA0 == 0 -> Active (0x80), else Staging (0xC0)
    rd_x(X_PMC2 + proto.MB_DATA0)
    a.jz("rc_active")
    a.mov_rn_imm(6, X_STAGING & 0xFF)
    a.sjmp("rc_copy")
    a.label("rc_active")
    a.mov_rn_imm(6, X_ACTIVE & 0xFF)
    a.label("rc_copy")
    a.mov_rn_imm(3, 0)
    a.label("rc_loop")
    a.mov_a_rn(6); a.add_a_rn(4); a.add_a_rn(3)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_ACTIVE >> 8))
    a.movx_a_dptr(); a.mov_rn_a(2)
    a.mov_a_imm(proto.MB_DATA0); a.add_a_rn(3)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_PMC2 >> 8))
    a.mov_a_rn(2); a.movx_dptr_a()
    a.inc_rn(3)
    a.djnz_rn(5, "rc_loop")
    a.clr_a(); a.ljmp("mb_complete")

    # --- CMD_ABORT (0x06) ---
    a.label("cmd_abort")
    clr_status_bit(proto.ST_STAGING)
    a.clr_a(); a.ljmp("mb_complete")

    # --- CMD_DISABLE (0x07) ---
    a.label("cmd_disable")
    clr_status_bit(proto.ST_ACTIVE_VALID | proto.ST_CRIT_ACTIVE)
    set_status_bit(proto.ST_FALLBACK)
    a.clr_a(); a.ljmp("mb_complete")

    # --- CMD_COMMIT (0x05) ---
    a.label("cmd_commit")
    rd_x(X_STATUS)
    a.anl_a_imm(proto.ST_STAGING)
    a.jnz("cm_open")
    a.mov_a_imm(proto.ERR_BAD_STATE); a.ljmp("mb_complete")
    a.label("cm_open")
    a.lcall("validate_staging")
    a.mov_rn_a(7)  # save err
    clr_status_bit(proto.ST_STAGING)
    a.mov_a_rn(7)
    a.jz("cm_ok")
    a.ljmp("mb_complete")
    a.label("cm_ok")
    # Atomic copy X_STAGING -> X_ACTIVE (64B)
    a.mov_rn_imm(7, proto.CFG_SIZE)
    a.mov_rn_imm(6, 0)
    a.label("cm_cp")
    a.mov_a_imm(X_STAGING & 0xFF); a.add_a_rn(6)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_STAGING >> 8))
    a.movx_a_dptr(); a.mov_rn_a(5)
    a.mov_a_imm(X_ACTIVE & 0xFF); a.add_a_rn(6)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_ACTIVE >> 8))
    a.mov_a_rn(5); a.movx_dptr_a()
    a.inc_rn(6)
    a.djnz_rn(7, "cm_cp")
    # Reset EMA / hysteresis / seed cur_duty from stock 0x9077..0x9079
    wr_x_imm(X_EMA_VALID, 0)
    for ch in range(3):
        wr_x_imm(X_LATCH + ch, 0)
        rd_x(X_STOCK_DUTY + ch); wr_x(X_CUR_DUTY + ch)
    set_status_bit(proto.ST_ACTIVE_VALID)
    clr_status_bit(proto.ST_FALLBACK | proto.ST_CRIT_ACTIVE)
    a.clr_a(); a.ljmp("mb_complete")

    # =========================================================================
    # validate_staging -> returns err in A (0 = OK)
    # =========================================================================
    a.label("validate_staging")
    # 1. Magic "O4MF" + version == 1
    a.mov_dptr(X_STAGING)
    a.movx_a_dptr(); a.cjne_a_imm(0x4F, "vs_bad_hdr")
    a.inc_dptr(); a.movx_a_dptr(); a.cjne_a_imm(0x34, "vs_bad_hdr")
    a.inc_dptr(); a.movx_a_dptr(); a.cjne_a_imm(0x4D, "vs_bad_hdr")
    a.inc_dptr(); a.movx_a_dptr(); a.cjne_a_imm(0x46, "vs_bad_hdr")
    a.inc_dptr(); a.movx_a_dptr(); a.cjne_a_imm(proto.PROTO_VERSION, "vs_bad_hdr")

    # 2. reserved[7] @ 0x38..0x3E must be 0
    a.mov_dptr(X_STAGING + 0x38)
    a.mov_rn_imm(7, 7)
    a.label("vs_res_loop")
    a.movx_a_dptr(); a.jnz("vs_bad_hdr")
    a.inc_dptr(); a.djnz_rn(7, "vs_res_loop")
    a.sjmp("vs_crc")
    a.label("vs_bad_hdr")
    a.mov_a_imm(proto.ERR_BAD_HEADER); a.ret()

    # 3. CRC-8/SMBUS (poly=0x07, init=0x00) over 0x00..0x3E
    a.label("vs_crc")
    a.mov_rn_imm(6, 0x00)  # R6 = crc
    a.mov_dptr(X_STAGING)
    a.mov_rn_imm(5, proto.CFG_SIZE - 1)  # 63 bytes
    a.label("vs_crc_byte")
    a.movx_a_dptr()
    a.xrl_a_rn(6)
    a.mov_rn_a(6)
    a.mov_rn_imm(4, 8)
    a.label("vs_crc_bit")
    a.mov_a_rn(6)
    a.clr_c()
    a.rlc_a()
    a.jnc("vs_crc_noxor")
    a.xrl_a_imm(0x07)
    a.label("vs_crc_noxor")
    a.mov_rn_a(6)
    a.djnz_rn(4, "vs_crc_bit")
    a.inc_dptr()
    a.djnz_rn(5, "vs_crc_byte")
    # DPTR now points at X_STAGING + 0x3F
    a.movx_a_dptr()
    a.cjne_a_rn(6, "vs_crc_fail")
    a.sjmp("vs_fields")
    a.label("vs_crc_fail")
    a.mov_a_imm(proto.ERR_CRC_MISMATCH); a.ret()

    # 4. Header field ranges
    a.label("vs_fields")
    a.sjmp("vs_fields_body")
    a.label("vs_bad_cur_j0")
    a.mov_a_imm(proto.ERR_INVALID_CURVE); a.ret()
    a.label("vs_fields_body")
    rd_x(X_STAGING + 0x06); a.anl_a_imm(0xF8); a.jnz("vs_bad_cur_j0")  # flags high bits
    rd_x(X_STAGING + 0x07); a.anl_a_imm(0xF8); a.jnz("vs_bad_cur_j0")  # ch_enable high bits
    # temp_source in 1..4
    rd_x(X_STAGING + 0x08); a.jz("vs_bad_cur_j0")
    a.clr_c(); a.subb_a_imm(5); a.jnc("vs_bad_cur_j0")
    # ema_shift <= 4
    rd_x(X_STAGING + 0x09); a.clr_c(); a.subb_a_imm(5); a.jnc("vs_bad_cur_j0")
    # hyst_down <= 15
    rd_x(X_STAGING + 0x0A); a.clr_c(); a.subb_a_imm(16); a.jnc("vs_bad_cur_j0")
    # ramp_up, ramp_down in 1..100
    rd_x(X_STAGING + 0x0B); a.jz("vs_bad_cur_j0"); a.clr_c(); a.subb_a_imm(101); a.jnc("vs_bad_cur_j0")
    rd_x(X_STAGING + 0x0C); a.jz("vs_bad_cur_j0"); a.clr_c(); a.subb_a_imm(101); a.jnc("vs_bad_cur_j0")
    # crit_temp in 60..105
    rd_x(X_STAGING + 0x0D); a.clr_c(); a.subb_a_imm(60); a.jc("vs_bad_cur_j")
    rd_x(X_STAGING + 0x0D); a.clr_c(); a.subb_a_imm(106); a.jnc("vs_bad_cur_j")
    # crit_duty in 80..100
    rd_x(X_STAGING + 0x0E); a.clr_c(); a.subb_a_imm(80); a.jc("vs_bad_cur_j")
    rd_x(X_STAGING + 0x0E); a.clr_c(); a.subb_a_imm(101); a.jnc("vs_bad_cur_j")
    # min_valid in 5..40, max_valid in 80..126
    rd_x(X_STAGING + 0x0F); a.clr_c(); a.subb_a_imm(5); a.jc("vs_bad_cur_j")
    rd_x(X_STAGING + 0x0F); a.clr_c(); a.subb_a_imm(41); a.jnc("vs_bad_cur_j")
    rd_x(X_STAGING + 0x10); a.clr_c(); a.subb_a_imm(80); a.jc("vs_bad_cur_j")
    rd_x(X_STAGING + 0x10); a.clr_c(); a.subb_a_imm(127); a.jnc("vs_bad_cur_j")
    # min_valid < crit_temp < max_valid
    rd_x(X_STAGING + 0x0D); a.mov_rn_a(2)
    rd_x(X_STAGING + 0x0F); a.clr_c(); a.subb_a_rn(2); a.jnc("vs_bad_cur_j")
    rd_x(X_STAGING + 0x10); a.mov_rn_a(3)
    a.mov_a_rn(2); a.clr_c(); a.subb_a_rn(3); a.jnc("vs_bad_cur_j")
    a.sjmp("vs_channels")
    a.label("vs_bad_cur_j")
    a.mov_a_imm(proto.ERR_INVALID_CURVE); a.ret()

    # 5. Per-channel point validation
    a.label("vs_channels")
    wr_x_imm(X_SCR_CH, 0)
    a.label("vs_ch_loop")
    # Read point_count[ch]
    rd_x(X_SCR_CH); a.add_a_imm((X_STAGING + 0x11) & 0xFF)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_STAGING >> 8))
    a.movx_a_dptr(); wr_x(X_SCR_PC)
    # Compute base low = (X_STAGING + 0x14) + ch * 12
    rd_x(X_SCR_CH); a.mov_dir_imm(SFR_B, 12); a.mul_ab()
    a.add_a_imm((X_STAGING + 0x14) & 0xFF); wr_x(X_SCR_BASE)

    # Check if enabled: (ch_enable >> ch) & 1
    rd_x(X_STAGING + 0x07); a.mov_rn_a(2)
    rd_x(X_SCR_CH); a.jz("vs_mask_ready")
    a.mov_rn_a(3)
    a.label("vs_mask_sh")
    a.mov_a_rn(2); a.clr_c(); a.rrc_a(); a.mov_rn_a(2)
    a.djnz_rn(3, "vs_mask_sh")
    a.label("vs_mask_ready")
    a.mov_a_rn(2); a.anl_a_imm(1)
    a.jnz("vs_ch_enabled")
    # Disabled channel must have point_count == 0
    rd_x(X_SCR_PC); a.jnz("vs_bad_cur_j")
    a.sjmp("vs_ch_tail")

    a.label("vs_ch_enabled")
    # 2 <= pc <= 6
    rd_x(X_SCR_PC); a.clr_c(); a.subb_a_imm(2); a.jc("vs_bad_cur_j")
    rd_x(X_SCR_PC); a.clr_c(); a.subb_a_imm(proto.MAX_POINTS + 1); a.jnc("vs_bad_cur_j")

    # Check monotonicity across 0..pc-1
    wr_x_imm(X_SCR_PI, 0)
    a.label("vs_pt_loop")
    rd_x(X_SCR_PI); a.mov_rn_a(2)
    a.clr_c(); a.rlc_a(); a.mov_rn_a(3)  # pi*2
    rd_x(X_SCR_BASE); a.add_a_rn(3)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_STAGING >> 8))
    a.movx_a_dptr(); a.mov_rn_a(4)  # R4 = temp
    a.inc_dptr(); a.movx_a_dptr(); a.mov_rn_a(5)  # R5 = duty
    # temp <= 125, duty <= 100
    a.mov_a_rn(4); a.clr_c(); a.subb_a_imm(126); a.jnc("vs_bad_cur_j2")
    a.mov_a_rn(5); a.clr_c(); a.subb_a_imm(101); a.jnc("vs_bad_cur_j2")
    # if pi > 0: temp > prev_t and duty >= prev_d
    a.mov_a_rn(2); a.jz("vs_pt_save")
    rd_x(X_SCR_PREVT); a.mov_rn_a(6)  # prev_t
    a.mov_a_rn(4); a.clr_c(); a.subb_a_rn(6)  # temp - prev_t
    a.jc("vs_bad_cur_j2"); a.jz("vs_bad_cur_j2")
    rd_x(X_SCR_PREVD); a.mov_rn_a(6)  # prev_d
    a.mov_a_rn(5); a.clr_c(); a.subb_a_rn(6)  # duty - prev_d
    a.jc("vs_bad_cur_j2")
    a.label("vs_pt_save")
    a.mov_a_rn(4); wr_x(X_SCR_PREVT)
    a.mov_a_rn(5); wr_x(X_SCR_PREVD)
    rd_x(X_SCR_PI); a.inc_a(); wr_x(X_SCR_PI)
    a.mov_rn_a(2)
    rd_x(X_SCR_PC); a.mov_rn_a(3)
    a.mov_a_rn(2); a.cjne_a_rn(3, "vs_pt_loop")
    a.sjmp("vs_ch_tail")
    a.label("vs_bad_cur_j2")
    a.mov_a_imm(proto.ERR_INVALID_CURVE); a.ret()

    # Check unused trailing points pc..5 are zero
    a.label("vs_ch_tail")
    rd_x(X_SCR_PC)
    a.cjne_a_imm(proto.MAX_POINTS, "vs_tail_go")
    a.sjmp("vs_ch_next")
    a.label("vs_tail_go")
    wr_x(X_SCR_PI)
    a.label("vs_tail_loop")
    rd_x(X_SCR_PI); a.clr_c(); a.rlc_a(); a.mov_rn_a(3)
    rd_x(X_SCR_BASE); a.add_a_rn(3)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_STAGING >> 8))
    a.movx_a_dptr(); a.jnz("vs_bad_cur_j2")
    a.inc_dptr(); a.movx_a_dptr(); a.jnz("vs_bad_cur_j2")
    rd_x(X_SCR_PI); a.inc_a(); wr_x(X_SCR_PI)
    a.cjne_a_imm(proto.MAX_POINTS, "vs_tail_loop")

    a.label("vs_ch_next")
    rd_x(X_SCR_CH); a.inc_a(); wr_x(X_SCR_CH)
    a.cjne_a_imm(proto.MAX_CHANNELS, "vs_ch_loop_j")
    a.clr_a()
    a.ret()
    a.label("vs_ch_loop_j")
    a.ljmp("vs_ch_loop")

    # =========================================================================
    # eval_fan_curve: updates X_STOCK_DUTY[0..2] (0x9077..0x9079)
    # =========================================================================
    a.label("eval_fan_curve")
    rd_x(X_STATUS)
    a.anl_a_imm(proto.ST_ACTIVE_VALID)
    a.jz("ef_fallback")
    rd_x(X_ACTIVE + 0x06)  # flags
    a.anl_a_imm(proto.FLAG_ENABLE)
    a.jnz("ef_read_temp")
    a.label("ef_fallback")
    set_status_bit(proto.ST_FALLBACK)
    clr_status_bit(proto.ST_CRIT_ACTIVE)
    a.ret()

    # Select raw temp source from PMC2
    a.label("ef_read_temp")
    rd_x(X_ACTIVE + 0x08)  # temp_source
    a.cjne_a_imm(1, "ef_ts2"); rd_x(X_PMC2 + proto.PMC2_TEMP4); a.sjmp("ef_check_temp")
    a.label("ef_ts2")
    a.cjne_a_imm(2, "ef_ts3"); rd_x(X_PMC2 + proto.PMC2_TEMP1); a.sjmp("ef_check_temp")
    a.label("ef_ts3")
    a.cjne_a_imm(3, "ef_ts4"); rd_x(X_PMC2 + proto.PMC2_TEMP2); a.sjmp("ef_check_temp")
    a.label("ef_ts4")
    rd_x(X_PMC2 + proto.PMC2_TEMP3)

    a.label("ef_check_temp")
    a.mov_rn_a(7)  # R7 = raw_t
    # valid if min_valid <= raw_t <= max_valid
    rd_x(X_ACTIVE + 0x0F); a.mov_rn_a(2)
    a.mov_a_rn(7); a.clr_c(); a.subb_a_rn(2); a.jc("ef_glitch")
    rd_x(X_ACTIVE + 0x10); a.mov_rn_a(2)
    a.mov_a_rn(2); a.clr_c(); a.subb_a_rn(7); a.jc("ef_glitch")

    # Valid sample -> update EMA Q8
    set_status_bit(proto.ST_SENSOR_VALID)
    clr_status_bit(proto.ST_FALLBACK)
    rd_x(X_EMA_VALID); a.jz("ef_ema_seed")
    rd_x(X_ACTIVE + 0x09)  # ema_shift
    a.jz("ef_ema_seed")
    a.mov_rn_a(4)  # R4 = shift k (1..4)
    # diff = (raw_t << 8) - ema_q8  (16-bit signed: R3:R2)
    rd_x(X_EMA_LO); a.mov_rn_a(5)
    rd_x(X_EMA_HI); a.mov_rn_a(6)
    a.clr_a(); a.clr_c(); a.subb_a_rn(5); a.mov_rn_a(2)
    a.mov_a_rn(7); a.subb_a_rn(6); a.mov_rn_a(3)
    # Arithmetic right shift R3:R2 by R4
    a.label("ef_ars_loop")
    a.mov_a_rn(3)
    a.clr_c()
    a.rlc_a()  # C = sign bit of R3
    a.mov_a_rn(3); a.rrc_a(); a.mov_rn_a(3)
    a.mov_a_rn(2); a.rrc_a(); a.mov_rn_a(2)
    a.djnz_rn(4, "ef_ars_loop")
    # ema_q8 += diff
    a.mov_a_rn(5); a.add_a_rn(2); wr_x(X_EMA_LO)
    a.mov_a_rn(6); a.addc_a_rn(3); wr_x(X_EMA_HI)
    a.sjmp("ef_have_filt")

    a.label("ef_ema_seed")
    a.clr_a(); wr_x(X_EMA_LO)
    a.mov_a_rn(7); wr_x(X_EMA_HI)
    wr_x_imm(X_EMA_VALID, 1)
    a.sjmp("ef_have_filt")

    a.label("ef_glitch")
    rd_x(X_EMA_VALID); a.jz("ef_fb2")
    rd_x(X_ACTIVE + 0x06)
    a.anl_a_imm(proto.FLAG_HOLD_ON_GLITCH)
    a.jnz("ef_have_filt")
    a.label("ef_fb2")
    a.ljmp("ef_fallback")

    a.label("ef_have_filt")
    rd_x(X_EMA_HI); wr_x(X_FILT_TEMP); a.mov_rn_a(7)  # R7 = filt_t

    # Compute eff_crit = min(cfg.crit_temp_c, ec_crit if 40<=ec_crit<=115)
    rd_x(X_ACTIVE + 0x0D); wr_x(X_SCR_CRIT)
    rd_x(X_PMC2 + proto.PMC2_CRIT_LIMIT); a.mov_rn_a(2)
    a.clr_c(); a.subb_a_imm(40); a.jc("ef_crit_ready")
    a.mov_a_rn(2); a.clr_c(); a.subb_a_imm(116); a.jnc("ef_crit_ready")
    rd_x(X_SCR_CRIT); a.mov_rn_a(3)
    a.mov_a_rn(2); a.clr_c(); a.subb_a_rn(3); a.jnc("ef_crit_ready")
    a.mov_a_rn(2); wr_x(X_SCR_CRIT)

    a.label("ef_crit_ready")
    rd_x(X_SCR_CRIT); a.mov_rn_a(2)
    a.mov_a_rn(7); a.clr_c(); a.subb_a_rn(2); a.jc("ef_normal")

    # CRITICAL OVER-TEMP: force crit_duty on ALL 3 channels (even manual override!)
    set_status_bit(proto.ST_CRIT_ACTIVE)
    rd_x(X_ACTIVE + 0x0E); a.mov_rn_a(5)  # crit_duty
    for ch in range(3):
        a.mov_a_rn(5); wr_x(X_CUR_DUTY + ch)
        a.mov_a_rn(7); wr_x(X_LATCH + ch)
        a.mov_a_rn(5); wr_x(X_STOCK_DUTY + ch)
        # Also force PMC2 manual duty so stock 0x439C cannot lower it if PMC2[0x30] bit is set!
        a.mov_a_rn(5); wr_x(X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + ch)
    a.ret()

    # Normal per-channel curve evaluation
    a.label("ef_normal")
    clr_status_bit(proto.ST_CRIT_ACTIVE)
    wr_x_imm(X_SCR_CH, 0)
    a.label("ef_ch_loop")
    rd_x(X_SCR_CH); a.mov_rn_a(3)
    # Build bitmask = 1 << ch in R2
    a.mov_rn_imm(2, 1)
    a.mov_a_rn(3); a.jz("ef_bm_done")
    a.mov_rn_a(4)
    a.label("ef_bm_sh")
    a.mov_a_rn(2); a.clr_c(); a.rlc_a(); a.mov_rn_a(2)
    a.djnz_rn(4, "ef_bm_sh")
    a.label("ef_bm_done")

    # Skip if PMC2[0x30] manual override bit is set (FanControl.LenovoO4M wins!)
    rd_x(X_PMC2 + proto.PMC2_MANUAL_MASK); a.anl_a_rn(2); a.jz("ef_chk_en")
    a.ljmp("ef_ch_next")
    a.label("ef_chk_en")
    # Skip if ch_enable bit is 0
    rd_x(X_ACTIVE + 0x07); a.anl_a_rn(2); a.jnz("ef_do_ch")
    a.ljmp("ef_ch_next")

    a.label("ef_do_ch")
    # Hysteresis on falling temp:
    # if filt_t >= latched[ch]: latched[ch] = filt_t
    # elif latched[ch] - filt_t >= hyst_down_c: latched[ch] = filt_t
    rd_x(X_FILT_TEMP); a.mov_rn_a(7)
    rd_x(X_SCR_CH); a.add_a_imm(X_LATCH & 0xFF)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_LATCH >> 8))
    a.movx_a_dptr(); a.mov_rn_a(6)  # R6 = old latched
    a.mov_a_rn(7); a.clr_c(); a.subb_a_rn(6); a.jnc("ef_upd_latch")
    # filt_t < old_latched: check diff >= hyst_down
    rd_x(X_ACTIVE + 0x0A); a.mov_rn_a(5)  # hyst_down
    a.mov_a_rn(6); a.clr_c(); a.subb_a_rn(7)  # old_latched - filt_t
    a.clr_c(); a.subb_a_rn(5); a.jc("ef_use_latch")
    a.label("ef_upd_latch")
    rd_x(X_SCR_CH); a.add_a_imm(X_LATCH & 0xFF)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_LATCH >> 8))
    a.mov_a_rn(7); a.movx_dptr_a()
    a.mov_a_rn(7); a.mov_rn_a(6)
    a.label("ef_use_latch")
    a.mov_a_rn(6); wr_x(X_SCR_T)  # effective temp for curve

    # Point count & base address inside X_ACTIVE
    rd_x(X_SCR_CH); a.add_a_imm((X_ACTIVE + 0x11) & 0xFF)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_ACTIVE >> 8))
    a.movx_a_dptr(); wr_x(X_SCR_PC)
    rd_x(X_SCR_CH); a.mov_dir_imm(SFR_B, 12); a.mul_ab()
    a.add_a_imm((X_ACTIVE + 0x14) & 0xFF); wr_x(X_SCR_BASE)

    # Evaluate curve -> target duty in A
    a.lcall("eval_curve_ch")
    a.mov_rn_a(5)  # R5 = target duty

    # Slew-rate limiter using cur_duty[ch]
    rd_x(X_SCR_CH); a.add_a_imm(X_CUR_DUTY & 0xFF)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_CUR_DUTY >> 8))
    a.movx_a_dptr(); a.mov_rn_a(6)  # R6 = cur
    a.mov_a_rn(5); a.cjne_a_rn(6, "ef_ramp_cmp")
    a.sjmp("ef_store_duty")
    a.label("ef_ramp_cmp")
    a.clr_c(); a.subb_a_rn(6); a.jc("ef_ramp_dn")
    # target > cur: cur = min(target, cur + ramp_up)
    rd_x(X_ACTIVE + 0x0B); a.add_a_rn(6)
    a.jc("ef_use_target")
    a.mov_rn_a(4)  # candidate
    a.clr_c(); a.subb_a_rn(5); a.jnc("ef_use_target")
    a.mov_a_rn(4); a.mov_rn_a(5)
    a.sjmp("ef_use_target")
    a.label("ef_ramp_dn")
    # target < cur: cur = max(target, cur - ramp_down)
    rd_x(X_ACTIVE + 0x0C); a.mov_rn_a(4)
    a.mov_a_rn(6); a.clr_c(); a.subb_a_rn(4); a.jc("ef_use_target")
    a.mov_rn_a(4)  # candidate
    a.clr_c(); a.subb_a_rn(5); a.jc("ef_use_target")
    a.mov_a_rn(4); a.mov_rn_a(5)
    a.label("ef_use_target")
    # Clamp [0, 100]
    a.mov_a_rn(5); a.clr_c(); a.subb_a_imm(101); a.jc("ef_store_duty")
    a.mov_rn_imm(5, 100)
    a.label("ef_store_duty")
    rd_x(X_SCR_CH); a.add_a_imm(X_CUR_DUTY & 0xFF)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_CUR_DUTY >> 8))
    a.mov_a_rn(5); a.movx_dptr_a()
    # Write stock duty output XDATA 0x9077 + ch (picked up by 0x439C!)
    rd_x(X_SCR_CH); a.add_a_imm(X_STOCK_DUTY & 0xFF)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_STOCK_DUTY >> 8))
    a.mov_a_rn(5); a.movx_dptr_a()

    a.label("ef_ch_next")
    rd_x(X_SCR_CH); a.inc_a(); wr_x(X_SCR_CH)
    a.cjne_a_imm(proto.MAX_CHANNELS, "ef_ch_loop_j")
    a.ret()
    a.label("ef_ch_loop_j")
    a.ljmp("ef_ch_loop")

    # =========================================================================
    # eval_curve_ch: uses X_SCR_BASE, X_SCR_PC, X_SCR_T -> returns duty in A
    # =========================================================================
    a.label("eval_curve_ch")
    # Check <= first point
    rd_x(X_SCR_BASE); a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_ACTIVE >> 8))
    a.movx_a_dptr(); a.mov_rn_a(2)  # t_first
    a.inc_dptr(); a.movx_a_dptr(); a.mov_rn_a(3)  # d_first
    rd_x(X_SCR_T); a.mov_rn_a(7)  # t
    a.clr_c(); a.subb_a_rn(2); a.jc("ec_ret_r3"); a.jz("ec_ret_r3")

    # Check >= last point
    rd_x(X_SCR_PC); a.dec_a(); a.clr_c(); a.rlc_a(); a.mov_rn_a(4)
    rd_x(X_SCR_BASE); a.add_a_rn(4)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_ACTIVE >> 8))
    a.movx_a_dptr(); a.mov_rn_a(2)  # t_last
    a.inc_dptr(); a.movx_a_dptr(); a.mov_rn_a(3)  # d_last
    a.mov_a_rn(7); a.clr_c(); a.subb_a_rn(2); a.jnc("ec_ret_r3")

    # Scan segments i = 0..pc-2
    wr_x_imm(X_SCR_PI, 0)
    a.label("ec_seg_loop")
    rd_x(X_SCR_PI); a.clr_c(); a.rlc_a(); a.mov_rn_a(4)
    rd_x(X_SCR_BASE); a.add_a_rn(4)
    a.mov_dir_a(SFR_DPL); a.mov_dir_imm(SFR_DPH, (X_ACTIVE >> 8))
    a.movx_a_dptr(); a.mov_rn_a(2)
    a.inc_dptr(); a.movx_a_dptr(); a.mov_rn_a(3)
    a.inc_dptr(); a.movx_a_dptr(); a.mov_rn_a(4)
    a.inc_dptr(); a.movx_a_dptr(); a.mov_rn_a(5)
    a.mov_a_rn(2); wr_x(X_SCR_T0)
    a.mov_a_rn(3); wr_x(X_SCR_D0)
    a.mov_a_rn(4); wr_x(X_SCR_T1)
    a.mov_a_rn(5); wr_x(X_SCR_D1)

    rd_x(X_SCR_T1); a.mov_rn_a(2)
    rd_x(X_SCR_T); a.clr_c(); a.subb_a_rn(2)
    a.jc("ec_found"); a.jz("ec_found")
    rd_x(X_SCR_PI); a.inc_a(); wr_x(X_SCR_PI)
    a.sjmp("ec_seg_loop")

    a.label("ec_ret_r3")
    a.mov_a_rn(3); a.ret()

    a.label("ec_found")
    # If step mode (flags.bit2 == 0) -> return d0
    rd_x(X_ACTIVE + 0x06); a.anl_a_imm(proto.FLAG_LINEAR_INTERP); a.jz("ec_ret_d0")
    # num = (d1 - d0) * (t - t0)   (16-bit unsigned in R3:R2; max 100*125 = 12500 < 65535!)
    rd_x(X_SCR_D0); a.mov_rn_a(4)
    rd_x(X_SCR_D1); a.clr_c(); a.subb_a_rn(4); a.jz("ec_ret_d0")
    a.mov_dir_a(SFR_B)  # B = d1 - d0
    rd_x(X_SCR_T0); a.mov_rn_a(5)
    rd_x(X_SCR_T); a.clr_c(); a.subb_a_rn(5)  # A = t - t0
    a.mul_ab()  # B:A = num (R3:R2)
    a.mov_rn_a(2); a.mov_rn_dir(3, SFR_B)
    # den = t1 - t0 (8-bit in R4, >= 1)
    rd_x(X_SCR_T1); a.clr_c(); a.subb_a_rn(5); a.mov_rn_a(4)
    # Restoring 16/8 division: q = R3:R2 / R4 (fits in 8 bits since delta_d <= 100)
    a.mov_rn_imm(5, 16)  # loop count
    a.mov_rn_imm(6, 0)   # remainder
    a.mov_rn_imm(7, 0)   # quotient (low byte)
    a.label("ec_div_loop")
    # Shift R6:R3:R2 left by 1
    a.clr_c()
    a.mov_a_rn(2); a.rlc_a(); a.mov_rn_a(2)
    a.mov_a_rn(3); a.rlc_a(); a.mov_rn_a(3)
    a.mov_a_rn(6); a.rlc_a(); a.mov_rn_a(6)
    a.mov_a_rn(7); a.clr_c(); a.rlc_a(); a.mov_rn_a(7)
    a.mov_a_rn(6); a.clr_c(); a.subb_a_rn(4); a.jc("ec_div_nosub")
    a.mov_rn_a(6)
    a.inc_rn(7)
    a.label("ec_div_nosub")
    a.djnz_rn(5, "ec_div_loop")
    rd_x(X_SCR_D0); a.add_a_rn(7)
    a.ret()

    a.label("ec_ret_d0")
    rd_x(X_SCR_D0); a.ret()

    # =========================================================================
    # anti_windup_manual: keep stock integrator (0x9077..0x9079) and cur_duty
    # tracking PMC2[0x19..0x1B] while PMC2[0x30] manual override bit is set,
    # preventing fan spikes on FanControl exit / refresh / shutdown.
    # Runs even when O4MF curve is disabled/inactive. Skipped during real
    # critical over-temp (40 <= ec_crit <= 115 and ec_crit <= temp4 <= 115).
    # =========================================================================
    a.label("anti_windup_manual")
    rd_x(X_PMC2 + proto.PMC2_MANUAL_MASK)
    a.anl_a_imm(0x07)
    a.jnz("aw_chk_temp")
    a.ret()

    a.label("aw_chk_temp")
    # If 40 <= ec_crit <= 115 and ec_crit <= temp4 <= 115, skip (safety!)
    rd_x(X_PMC2 + proto.PMC2_CRIT_LIMIT); a.mov_rn_a(2)
    a.clr_c(); a.subb_a_imm(40); a.jc("aw_do_sync")
    a.mov_a_rn(2); a.clr_c(); a.subb_a_imm(116); a.jnc("aw_do_sync")
    rd_x(X_PMC2 + proto.PMC2_TEMP4); a.mov_rn_a(3)
    a.clr_c(); a.subb_a_imm(116); a.jnc("aw_do_sync")  # ignore >115C glitch
    a.mov_a_rn(3); a.clr_c(); a.subb_a_rn(2); a.jc("aw_do_sync")
    a.ret()  # real over-temp: do not pull down accumulator

    a.label("aw_do_sync")
    rd_x(X_PMC2 + proto.PMC2_MANUAL_MASK); a.mov_rn_a(7)
    for ch in range(3):
        a.mov_a_rn(7)
        a.anl_a_imm(1 << ch)
        a.jz(f"aw_skip_{ch}")
        rd_x(X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + ch)
        a.mov_rn_a(6)
        a.clr_c(); a.subb_a_imm(101); a.jnc(f"aw_skip_{ch}")  # ignore >100%
        a.mov_a_rn(6)
        wr_x(X_STOCK_DUTY + ch)
        wr_x(X_CUR_DUTY + ch)
        a.label(f"aw_skip_{ch}")
    a.ret()

    # =========================================================================
    # fast_mb_entry: optional ~5ms main-loop hook (0x05C6 -> LJMP 0xB050)
    # Handles O4MF mailbox commands immediately without waiting ~520ms.
    # =========================================================================
    if fast_stock_target is not None:
        a.label("fast_mb_entry")
        a.push(SFR_PSW)
        a.push(SFR_ACC)
        a.push(SFR_B)
        a.push(SFR_DPL)
        a.push(SFR_DPH)
        for r in range(8):
            a.push(r)
        a.lcall("ensure_init")
        a.lcall("process_mailbox")
        a.lcall("sync_status_regs")
        for r in range(7, -1, -1):
            a.pop(r)
        a.pop(SFR_DPH)
        a.pop(SFR_DPL)
        a.pop(SFR_B)
        a.pop(SFR_ACC)
        a.pop(SFR_PSW)
        a.ljmp(fast_stock_target)

    blob = a.finalize()
    if PATCH_BASE + len(blob) > PATCH_MAX_END:
        raise RuntimeError(f"Patch overflows free region: {len(blob)} B")
    return blob, a.labels


# ---------------------------------------------------------------------------
# Compact exact MCS-51 Emulator (runs the actual assembled patch bytecode!)
# ---------------------------------------------------------------------------

class Sim8051:
    """Executes real 8051 instructions over ROM + IRAM/SFR + XDATA."""

    def __init__(self, rom: bytes) -> None:
        self.rom = bytearray(rom[:0x10000])
        self.iram = bytearray(256)  # lower IRAM (0x00..0x7F) + upper IDATA stack (0x80..0xFF)
        self.sfr = bytearray(256)   # direct SFRs (0x80..0xFF) — strictly separate on MCS-51!
        self.xdata = bytearray(0x10000)
        self.pc = 0
        self.sp = 0xC0
        self.min_sp = 0xC0
        self.max_sp = 0xC0
        self.steps = 0

    def _r_dir(self, a: int) -> int:
        if a == 0x81: return self.sp
        return self.sfr[a] if a >= 0x80 else self.iram[a]

    def _w_dir(self, a: int, v: int) -> None:
        v &= 0xFF
        if a == 0x81: self.sp = v
        elif a >= 0x80: self.sfr[a] = v
        else: self.iram[a] = v

    @property
    def dptr(self) -> int: return (self.sfr[SFR_DPH] << 8) | self.sfr[SFR_DPL]
    @dptr.setter
    def dptr(self, v: int) -> None:
        self.sfr[SFR_DPL] = v & 0xFF
        self.sfr[SFR_DPH] = (v >> 8) & 0xFF
    @property
    def cy(self) -> int: return (self.sfr[SFR_PSW] >> 7) & 1
    @cy.setter
    def cy(self, v: int) -> None:
        if v: self.sfr[SFR_PSW] |= 0x80
        else: self.sfr[SFR_PSW] &= 0x7F

    def _push(self, v: int) -> None:
        self.sp = (self.sp + 1) & 0xFF
        if self.sp > self.max_sp: self.max_sp = self.sp
        self.iram[self.sp] = v & 0xFF

    def _pop(self) -> int:
        v = self.iram[self.sp]
        self.sp = (self.sp - 1) & 0xFF
        return v

    def _add(self, a: int, b: int, c: int) -> int:
        s = a + b + c
        self.cy = 1 if s > 0xFF else 0
        return s & 0xFF

    def _subb(self, a: int, b: int, c: int) -> int:
        d = a - b - c
        self.cy = 1 if d < 0 else 0
        return d & 0xFF

    def _rel(self, v: int) -> int:
        return v - 256 if v >= 128 else v

    def run_hook(self, entry: int = HOOK_ADDR, stop_at: int = STOCK_FAN_OUT, max_steps: int = 200000) -> int:
        self.pc = entry
        self.sp = 0xC0
        self.max_sp = 0xC0
        self.steps = 0
        while self.pc != stop_at:
            self.steps += 1
            if self.steps > max_steps:
                raise RuntimeError(f"8051 sim runaway at PC=0x{self.pc:04X}")
            op = self.rom[self.pc]
            b1 = self.rom[(self.pc + 1) & 0xFFFF]
            b2 = self.rom[(self.pc + 2) & 0xFFFF]
            if op == 0x00: self.pc += 1
            elif op == 0x02: self.pc = (b1 << 8) | b2  # LJMP
            elif op == 0x12:  # LCALL
                ret_pc = self.pc + 3
                self._push(ret_pc & 0xFF); self._push((ret_pc >> 8) & 0xFF)
                self.pc = (b1 << 8) | b2
            elif op == 0x22:  # RET
                hi = self._pop(); lo = self._pop()
                self.pc = (hi << 8) | lo
            elif op == 0x80: self.pc = self.pc + 2 + self._rel(b1)
            elif op == 0x60: self.pc = self.pc + 2 + (self._rel(b1) if self.sfr[SFR_ACC] == 0 else 0)
            elif op == 0x70: self.pc = self.pc + 2 + (self._rel(b1) if self.sfr[SFR_ACC] != 0 else 0)
            elif op == 0x40: self.pc = self.pc + 2 + (self._rel(b1) if self.cy else 0)
            elif op == 0x50: self.pc = self.pc + 2 + (self._rel(b1) if not self.cy else 0)
            elif op == 0x90: self.dptr = (b1 << 8) | b2; self.pc += 3
            elif op == 0xA3: self.dptr = (self.dptr + 1) & 0xFFFF; self.pc += 1
            elif op == 0xE0: self.sfr[SFR_ACC] = self.xdata[self.dptr]; self.pc += 1
            elif op == 0xF0: self.xdata[self.dptr] = self.sfr[SFR_ACC]; self.pc += 1
            elif op == 0xE4: self.sfr[SFR_ACC] = 0; self.pc += 1
            elif op == 0xC3: self.cy = 0; self.pc += 1
            elif op == 0xD3: self.cy = 1; self.pc += 1
            elif op == 0xF4: self.sfr[SFR_ACC] ^= 0xFF; self.pc += 1
            elif op == 0x04: self.sfr[SFR_ACC] = (self.sfr[SFR_ACC] + 1) & 0xFF; self.pc += 1
            elif op == 0x14: self.sfr[SFR_ACC] = (self.sfr[SFR_ACC] - 1) & 0xFF; self.pc += 1
            elif 0x08 <= op <= 0x0F: r = op & 7; self.iram[r] = (self.iram[r] + 1) & 0xFF; self.pc += 1
            elif 0x18 <= op <= 0x1F: r = op & 7; self.iram[r] = (self.iram[r] - 1) & 0xFF; self.pc += 1
            elif op == 0x74: self.sfr[SFR_ACC] = b1; self.pc += 2
            elif op == 0x75: self._w_dir(b1, b2); self.pc += 3
            elif 0x78 <= op <= 0x7F: self.iram[op & 7] = b1; self.pc += 2
            elif op == 0xE5: self.sfr[SFR_ACC] = self._r_dir(b1); self.pc += 2
            elif op == 0xF5: self._w_dir(b1, self.sfr[SFR_ACC]); self.pc += 2
            elif 0xE8 <= op <= 0xEF: self.sfr[SFR_ACC] = self.iram[op & 7]; self.pc += 1
            elif 0xF8 <= op <= 0xFF: self.iram[op & 7] = self.sfr[SFR_ACC]; self.pc += 1
            elif 0x88 <= op <= 0x8F: self._w_dir(b1, self.iram[op & 7]); self.pc += 2
            elif 0xA8 <= op <= 0xAF: self.iram[op & 7] = self._r_dir(b1); self.pc += 2
            elif op == 0xC0: self._push(self._r_dir(b1)); self.pc += 2
            elif op == 0xD0: self._w_dir(b1, self._pop()); self.pc += 2
            elif op == 0x24: self.sfr[SFR_ACC] = self._add(self.sfr[SFR_ACC], b1, 0); self.pc += 2
            elif op == 0x25: self.sfr[SFR_ACC] = self._add(self.sfr[SFR_ACC], self._r_dir(b1), 0); self.pc += 2
            elif 0x28 <= op <= 0x2F: self.sfr[SFR_ACC] = self._add(self.sfr[SFR_ACC], self.iram[op & 7], 0); self.pc += 1
            elif op == 0x34: self.sfr[SFR_ACC] = self._add(self.sfr[SFR_ACC], b1, self.cy); self.pc += 2
            elif 0x38 <= op <= 0x3F: self.sfr[SFR_ACC] = self._add(self.sfr[SFR_ACC], self.iram[op & 7], self.cy); self.pc += 1
            elif op == 0x94: self.sfr[SFR_ACC] = self._subb(self.sfr[SFR_ACC], b1, self.cy); self.pc += 2
            elif 0x98 <= op <= 0x9F: self.sfr[SFR_ACC] = self._subb(self.sfr[SFR_ACC], self.iram[op & 7], self.cy); self.pc += 1
            elif op == 0x54: self.sfr[SFR_ACC] &= b1; self.pc += 2
            elif 0x58 <= op <= 0x5F: self.sfr[SFR_ACC] &= self.iram[op & 7]; self.pc += 1
            elif op == 0x44: self.sfr[SFR_ACC] |= b1; self.pc += 2
            elif 0x48 <= op <= 0x4F: self.sfr[SFR_ACC] |= self.iram[op & 7]; self.pc += 1
            elif op == 0x64: self.sfr[SFR_ACC] ^= b1; self.pc += 2
            elif 0x68 <= op <= 0x6F: self.sfr[SFR_ACC] ^= self.iram[op & 7]; self.pc += 1
            elif op == 0x33:
                old_c = self.cy
                a_val = self.sfr[SFR_ACC]
                self.cy = (a_val >> 7) & 1
                self.sfr[SFR_ACC] = ((a_val << 1) | old_c) & 0xFF
                self.pc += 1
            elif op == 0x13:
                old_c = self.cy
                a_val = self.sfr[SFR_ACC]
                self.cy = a_val & 1
                self.sfr[SFR_ACC] = ((a_val >> 1) | (old_c << 7)) & 0xFF
                self.pc += 1
            elif op == 0xA4:
                p = self.sfr[SFR_ACC] * self.sfr[SFR_B]
                self.sfr[SFR_ACC] = p & 0xFF
                self.sfr[SFR_B] = (p >> 8) & 0xFF
                self.cy = 0
                self.pc += 1
            elif op == 0xB4:
                a_val = self.sfr[SFR_ACC]
                self.cy = 1 if a_val < b1 else 0
                self.pc = self.pc + 3 + (self._rel(b2) if a_val != b1 else 0)
            elif op == 0xB5:
                a_val = self.sfr[SFR_ACC]
                d_val = self._r_dir(b1)
                self.cy = 1 if a_val < d_val else 0
                self.pc = self.pc + 3 + (self._rel(b2) if a_val != d_val else 0)
            elif 0xB8 <= op <= 0xBF:
                r = op & 7
                v = self.iram[r]
                self.cy = 1 if v < b1 else 0
                self.pc = self.pc + 3 + (self._rel(b2) if v != b1 else 0)
            elif 0xD8 <= op <= 0xDF:
                r = op & 7
                self.iram[r] = (self.iram[r] - 1) & 0xFF
                self.pc = self.pc + 2 + (self._rel(b1) if self.iram[r] != 0 else 0)
            else:
                raise NotImplementedError(f"Unimplemented opcode 0x{op:02X} at PC=0x{self.pc:04X}")
        return self.steps


def build_patched_image(target_name: str = DEFAULT_TARGET) -> Tuple[bytes, bytes, Dict[str, int], int, int]:
    """Builds a full 128 KB patched EC image IN MEMORY (verifies hook, free space, checksum)."""
    if target_name not in TARGETS:
        raise ValueError(f"Unknown target: {target_name}")
    t = TARGETS[target_name]
    ec_path = pathlib.Path(t["path"])
    hook_addr = int(t["hook_addr"])
    stock_hook = bytes(t["stock_hook_bytes"])
    stock_fan_out = int(t["stock_fan_out"])
    free_start = int(t["free_start"])

    raw = ec_path.read_bytes()
    if len(raw) < EC_BODY_SIZE:
        raise RuntimeError(f"Unexpected EC size: {len(raw)} B")
    orig_stored = (raw[0xFFFE] << 8) | raw[0xFFFF]
    orig_calc = compute_ec_checksum(raw)
    if orig_stored != orig_calc:
        raise RuntimeError(f"Original checksum mismatch: stored=0x{orig_stored:04X} calc=0x{orig_calc:04X}")

    ec = bytearray(EC_FULL_SIZE)
    ec[: len(raw)] = raw
    if not all(b == 0x00 for b in ec[EC_BODY_SIZE:EC_FULL_SIZE]):
        raise RuntimeError("Unexpected non-zero bytes in 0x12800..0x1FFFF tail")
    if ec[hook_addr : hook_addr + 3] != stock_hook:
        raise RuntimeError(
            f"Unexpected hook bytes at 0x{hook_addr:04X}: {ec[hook_addr:hook_addr+3].hex()} != {stock_hook.hex()}"
        )
    if PATCH_BASE < free_start:
        raise RuntimeError(f"PATCH_BASE 0x{PATCH_BASE:04X} below free_start 0x{free_start:04X}")

    fast_hook_addr = int(t["fast_hook_addr"]) if "fast_hook_addr" in t else None
    fast_stock_target = int(t["fast_stock_target"]) if "fast_stock_target" in t else None
    fast_stock_bytes = bytes(t["fast_stock_bytes"]) if "fast_stock_bytes" in t else None

    blob, labels = build_o4mf_patch(stock_fan_out=stock_fan_out, fast_stock_target=fast_stock_target)
    if not all(b == 0xFF for b in ec[PATCH_BASE : PATCH_BASE + len(blob)]):
        raise RuntimeError("Target free region not all 0xFF!")

    ec[PATCH_BASE : PATCH_BASE + len(blob)] = blob
    ec[hook_addr : hook_addr + 3] = bytes([0x12, (PATCH_BASE >> 8) & 0xFF, PATCH_BASE & 0xFF])
    if fast_hook_addr is not None and fast_stock_bytes is not None:
        if ec[fast_hook_addr : fast_hook_addr + 3] != fast_stock_bytes:
            raise RuntimeError(
                f"Unexpected fast hook bytes at 0x{fast_hook_addr:04X}: "
                f"{ec[fast_hook_addr:fast_hook_addr+3].hex()} != {fast_stock_bytes.hex()}"
            )
        fe = labels["fast_mb_entry"]
        ec[fast_hook_addr : fast_hook_addr + 3] = bytes([0x12, (fe >> 8) & 0xFF, fe & 0xFF])
    old_ck, new_ck = update_ec_checksum(ec)
    return bytes(ec), blob, labels, old_ck, new_ck


def make_patched_sim(target_name: str = DEFAULT_TARGET) -> Tuple[Sim8051, bytes]:
    t = TARGETS[target_name]
    hook_addr = int(t["hook_addr"])
    stock_fan_out = int(t["stock_fan_out"])
    img, blob, _labels, _old_ck, _new_ck = build_patched_image(target_name)
    sim = Sim8051(img)
    sim._hook_addr = hook_addr  # type: ignore[attr-defined]
    sim._stock_fan_out = stock_fan_out  # type: ignore[attr-defined]
    orig_run_hook = sim.run_hook
    sim.run_hook = lambda entry=hook_addr, stop_at=stock_fan_out, max_steps=200000: orig_run_hook(entry, stop_at, max_steps)  # type: ignore[method-assign]
    sim.xdata[X_PMC2 + proto.PMC2_CRIT_LIMIT] = 95
    sim.xdata[X_PMC2 + proto.PMC2_WARN_LIMIT] = 80
    sim.xdata[X_STOCK_DUTY + 0] = 30
    sim.xdata[X_STOCK_DUTY + 1] = 25
    sim.xdata[X_STOCK_DUTY + 2] = 25
    # Simulate one EC boot tick so ensure_init runs before host UEFI DXE connects
    sim.run_hook()
    return sim, blob


class SimUefiHost:
    def __init__(self, sim: Sim8051) -> None:
        self.sim = sim
        self.seq = 0
        self.max_stack_used = 0

    def send(self, cmd: int, addr: int = 0, length: int = 0, data: bytes = b"") -> Tuple[bool, int, int, bytes]:
        self.seq = 1 if self.seq >= 255 else self.seq + 1
        base = X_PMC2
        self.sim.xdata[base + proto.MB_ADDR] = addr
        self.sim.xdata[base + proto.MB_LEN] = length
        for i in range(4):
            self.sim.xdata[base + proto.MB_DATA0 + i] = data[i] if i < len(data) else 0
        self.sim.xdata[base + proto.MB_SEQ] = self.seq
        self.sim.xdata[base + proto.MB_CMD] = cmd
        self.sim.run_hook()
        self.max_stack_used = max(self.max_stack_used, self.sim.max_sp - 0xC0)
        ok = (self.sim.xdata[base + proto.MB_ACK_SEQ] == self.seq and self.sim.xdata[base + proto.MB_CMD] == 0)
        resp = bytes(self.sim.xdata[base + proto.MB_DATA0 + i] for i in range(4))
        return ok, self.sim.xdata[base + proto.MB_ERR], self.sim.xdata[base + proto.MB_STATUS], resp

    def upload_commit(self, raw: bytes, verify_rb: bool = True) -> Tuple[bool, int]:
        ok, err, _st, _ = self.send(proto.CMD_BEGIN_WRITE)
        if not ok or err != 0: return False, err
        for off in range(0, len(raw), 4):
            ok, err, _st, _ = self.send(proto.CMD_WRITE_CHUNK, addr=off, length=4, data=raw[off:off+4])
            if not ok or err != 0: return False, err
        if verify_rb:
            rb = bytearray()
            for off in range(0, len(raw), 4):
                ok, err, _st, resp = self.send(proto.CMD_READ_CHUNK, addr=off, length=4, data=b"\x01")
                if not ok or err != 0: return False, err
                rb.extend(resp)
            if bytes(rb) != raw:
                return False, proto.ERR_CRC_MISMATCH
        ok, err, st, _ = self.send(proto.CMD_COMMIT)
        return ok and err == 0 and bool(st & proto.ST_ACTIVE_VALID), err


class TestReal8051Patch(unittest.TestCase):
    def test_patch_fits_and_stack_safe(self) -> None:
        sim, blob = make_patched_sim(ACTIVE_TARGET)
        self.assertLess(len(blob), 2560)
        host = SimUefiHost(sim)
        ok, err, _st, resp = host.send(proto.CMD_PING, data=b"\x5A\xA5\x3C\xC3")
        self.assertTrue(ok and err == 0)
        self.assertEqual(resp, b"\xA5\x5A\xC3\x3C")
        self.assertLessEqual(host.max_stack_used, 24)

    def test_full_commit_readback_and_get_info(self) -> None:
        sim, _ = make_patched_sim(ACTIVE_TARGET)
        host = SimUefiHost(sim)
        raw = proto.CurveConfig(seq=42).pack()
        ok, err = host.upload_commit(raw, verify_rb=True)
        self.assertTrue(ok and err == 0)
        ok, err, _st, info0 = host.send(proto.CMD_GET_INFO, addr=0)
        self.assertEqual(list(info0), [1, 3, 6, 64])
        ok, err, _st, info1 = host.send(proto.CMD_GET_INFO, addr=1)
        self.assertEqual(info1[0], 42)
        self.assertEqual(info1[1], raw[-1])

    def test_bad_crc_and_non_monotonic_rejected_by_8051(self) -> None:
        sim, _ = make_patched_sim(ACTIVE_TARGET)
        host = SimUefiHost(sim)
        good = proto.CurveConfig(seq=1).pack()
        self.assertTrue(host.upload_commit(good)[0])

        bad_crc = bytearray(proto.CurveConfig(seq=2).pack())
        bad_crc[0x15] ^= 0x02
        ok, err = host.upload_commit(bytes(bad_crc), verify_rb=False)
        self.assertFalse(ok)
        self.assertEqual(err, proto.ERR_CRC_MISMATCH)
        self.assertEqual(sim.xdata[X_ACTIVE + 0x05], 1)

        bad_mono = proto.CurveConfig(
            seq=3,
            curves=[[(40, 30), (35, 50)], [(30, 20), (60, 80)], [(30, 20), (60, 80)]],
        ).pack()
        ok, err = host.upload_commit(bad_mono, verify_rb=False)
        self.assertFalse(ok)
        self.assertEqual(err, proto.ERR_INVALID_CURVE)
        self.assertEqual(sim.xdata[X_ACTIVE + 0x05], 1)

    def test_8051_curve_interp_glitch_hyst_ramp_manual_crit(self) -> None:
        sim, _ = make_patched_sim(ACTIVE_TARGET)
        host = SimUefiHost(sim)
        cfg = proto.CurveConfig(
            ema_shift=0,
            hyst_down_c=4,
            ramp_up_pct=15,
            ramp_down_pct=5,
            crit_temp_c=88,
            crit_duty_pct=100,
            curves=[
                [(30, 20), (50, 60), (70, 100)],
                [(30, 20), (70, 80)],
                [(30, 25), (70, 85)],
            ],
        )
        ok, err = host.upload_commit(cfg.pack())
        self.assertTrue(ok and err == 0)

        # Warm to 50C -> ch0 target 60%, ramps 30 -> 45 -> 60
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 50
        sim.run_hook(); self.assertEqual(sim.xdata[X_STOCK_DUTY], 45)
        sim.run_hook(); self.assertEqual(sim.xdata[X_STOCK_DUTY], 60)

        # Glitch 0C -> holds 60%
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 0
        sim.run_hook(); self.assertEqual(sim.xdata[X_STOCK_DUTY], 60)

        # Drop 2C (< hyst 4C) -> stays 60%
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 48
        sim.run_hook(); self.assertEqual(sim.xdata[X_STOCK_DUTY], 60)

        # Drop 5C (>= hyst 4C) -> target 50% (interp!), ramp down 5% -> 55%
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 45
        sim.run_hook(); self.assertEqual(sim.xdata[X_STOCK_DUTY], 55)

        # Manual override on CPU (bit 0) -> anti-windup tracks manual duty 77% into 0x9077 & cur_duty
        sim.xdata[X_STOCK_DUTY] = 98
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_MASK] = 0x01
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE] = 77
        sim.run_hook()
        self.assertEqual(sim.xdata[X_STOCK_DUTY], 77)
        self.assertEqual(sim.xdata[X_CUR_DUTY], 77)
        self.assertEqual(sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE], 77)

        # Critical over-temp (90C >= 88C) forces 100% on ALL channels AND manual duty regs
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 90
        sim.run_hook()
        self.assertEqual(list(sim.xdata[X_STOCK_DUTY : X_STOCK_DUTY + 3]), [100, 100, 100])
        self.assertEqual(list(sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE : X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + 3]), [100, 100, 100])

        # Disable returns cleanly without touching stock duty
        ok, err, st, _ = host.send(proto.CMD_DISABLE)
        self.assertTrue(ok and err == 0)
        self.assertFalse(st & proto.ST_ACTIVE_VALID)
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_MASK] = 0x00
        sim.xdata[X_STOCK_DUTY] = 33
        sim.run_hook()
        self.assertEqual(sim.xdata[X_STOCK_DUTY], 33)

    def test_8051_ema_filter_converges(self) -> None:
        sim, _ = make_patched_sim(ACTIVE_TARGET)
        host = SimUefiHost(sim)
        cfg = proto.CurveConfig(ema_shift=2, ramp_up_pct=100, ramp_down_pct=100)
        self.assertTrue(host.upload_commit(cfg.pack())[0])
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 40
        sim.run_hook()
        self.assertEqual(sim.xdata[X_PMC2 + proto.MB_FILT_TEMP], 40)
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 60
        sim.run_hook()
        t1 = sim.xdata[X_PMC2 + proto.MB_FILT_TEMP]
        self.assertEqual(t1, 45)  # 40 + (60 - 40)/4 = 45
        sim.run_hook()
        t2 = sim.xdata[X_PMC2 + proto.MB_FILT_TEMP]
        self.assertEqual(t2, 48)  # 45 + (60 - 45)/4 = 48.75 -> 48

    def test_anti_windup_even_when_o4mf_disabled(self) -> None:
        sim, _ = make_patched_sim(ACTIVE_TARGET)
        # Simulate stock EC closed-loop integrator saturated to 98% while FanControl holds quiet 18%
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 42
        sim.xdata[X_STOCK_DUTY + 0] = 95
        sim.xdata[X_STOCK_DUTY + 1] = 96
        sim.xdata[X_STOCK_DUTY + 2] = 98
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_MASK] = 0x05  # CPU + Top/Front manual
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + 0] = 22
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + 1] = 15
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + 2] = 18
        sim.run_hook()
        self.assertEqual(sim.xdata[X_STOCK_DUTY + 0], 22)
        self.assertEqual(sim.xdata[X_STOCK_DUTY + 1], 96)  # Rear not masked -> untouched
        self.assertEqual(sim.xdata[X_STOCK_DUTY + 2], 18)

        # Invalid manual duty (>100%) must be ignored
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + 2] = 150
        sim.run_hook()
        self.assertEqual(sim.xdata[X_STOCK_DUTY + 2], 18)

        # Glitch temp4=0xFF must NOT disable anti-windup
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 0xFF
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + 2] = 20
        sim.run_hook()
        self.assertEqual(sim.xdata[X_STOCK_DUTY + 2], 20)

        # Real critical over-temp (96C >= 95C) MUST skip anti-windup for thermal safety
        sim.xdata[X_PMC2 + proto.PMC2_TEMP4] = 96
        sim.xdata[X_STOCK_DUTY + 0] = 99
        sim.xdata[X_PMC2 + proto.PMC2_MANUAL_DUTY_BASE + 0] = 10
        sim.run_hook()
        self.assertEqual(sim.xdata[X_STOCK_DUTY + 0], 99)

    def test_checksum_and_128kb_image_integrity(self) -> None:
        img, blob, _labels, old_ck, new_ck = build_patched_image(ACTIVE_TARGET)
        self.assertEqual(len(img), EC_FULL_SIZE)
        self.assertEqual(compute_ec_checksum(img), new_ck)
        self.assertEqual((img[0xFFFE] << 8) | img[0xFFFF], new_ck)
        self.assertNotEqual(old_ck, new_ck)
        self.assertTrue(all(b == 0x00 for b in img[EC_BODY_SIZE:EC_FULL_SIZE]))
        self.assertGreater(len(blob), 0)
        # Verify 0x10000..0x127FF thermal tables untouched
        orig = pathlib.Path(TARGETS[ACTIVE_TARGET]["path"]).read_bytes()
        self.assertEqual(img[0x10000:EC_BODY_SIZE], orig[0x10000:EC_BODY_SIZE])


def main() -> int:
    import hashlib

    global ACTIVE_TARGET
    parser = argparse.ArgumentParser(description="O4MF v1 real 8051 patch assembler, emulator & image builder")
    parser.add_argument("--target", choices=sorted(TARGETS.keys()), default=DEFAULT_TARGET,
                        help="EC firmware baseline (default: 1da = real-machine backup)")
    parser.add_argument("--test", action="store_true", help="Run real 8051 bytecode emulation tests")
    parser.add_argument("--emit-bin", type=pathlib.Path, help="Optional: write raw patch blob (NOT full EC image)")
    parser.add_argument("--build-image", type=pathlib.Path, help="Build full 128 KB patched EC image to PATH")
    args = parser.parse_args()

    ACTIVE_TARGET = args.target
    t = TARGETS[ACTIVE_TARGET]
    src_path = pathlib.Path(t["path"])
    fast_stock_target = int(t["fast_stock_target"]) if "fast_stock_target" in t else None
    blob, labels = build_o4mf_patch(stock_fan_out=int(t["stock_fan_out"]), fast_stock_target=fast_stock_target)

    if args.emit_bin:
        args.emit_bin.write_bytes(blob)
        print(f"Wrote patch blob ({len(blob)} B) to {args.emit_bin}")

    if args.build_image:
        out_path = args.build_image.resolve()
        if out_path == src_path.resolve():
            raise SystemExit(f"Refusing to overwrite original backup: {out_path}")
        img, blob, labels, old_ck, new_ck = build_patched_image(ACTIVE_TARGET)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(img)
        sha = hashlib.sha256(img).hexdigest()
        print(f"Built patched {ACTIVE_TARGET.upper()} image: {out_path}")
        print(f"  Size     : {len(img)} B (0x{len(img):05X})")
        print(f"  Hook     : 0x{int(t['hook_addr']):04X} -> LCALL 0x{PATCH_BASE:04X} (tail LJMP 0x{int(t['stock_fan_out']):04X})")
        print(f"  Patch    : {len(blob)} B @ 0x{PATCH_BASE:04X}..0x{PATCH_BASE + len(blob):04X} ({PATCH_MAX_END - PATCH_BASE - len(blob)} B free remaining)")
        print(f"  Checksum : 0x{old_ck:04X} -> 0x{new_ck:04X} (verified 0x{compute_ec_checksum(img):04X})")
        print(f"  SHA-256  : {sha}")

    if args.test:
        print(f"[{ACTIVE_TARGET.upper()}] Assembled O4MF v1 8051 patch: {len(blob)} bytes @ 0x{PATCH_BASE:04X}..0x{PATCH_BASE + len(blob):04X} "
              f"({PATCH_MAX_END - PATCH_BASE - len(blob)} B free remaining)")
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(TestReal8051Patch)
        res = unittest.TextTestRunner(verbosity=2).run(suite)
        return 0 if res.wasSuccessful() else 1

    if not args.build_image:
        print(f"[{ACTIVE_TARGET.upper()}] O4MF v1 8051 patch size: {len(blob)} bytes / {PATCH_MAX_END - PATCH_BASE} bytes available")
        for name in ("entry", "ensure_init", "process_mailbox", "validate_staging", "anti_windup_manual", "eval_fan_curve", "eval_curve_ch"):
            print(f"  {name:18s}: 0x{labels[name]:04X}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
