"""Read-only diagnostic probe for Lenovo Legion T5-26AMR5 (3716 / ITE IT8638E) via PawnIO.

Run from an Administrator terminal:
    python tools/probe_it8638e.py

Optionally pass a custom path to LpcIO.bin as the first argument; otherwise it is
loaded directly from FanControl's bundled LibreHardwareMonitorLib.dll via PowerShell
or from ./LpcIO.bin / ./libs/LpcIO.bin.
"""

import ctypes
from ctypes import wintypes
import pathlib
import subprocess
import sys

PAWNIO_DLL = r"C:\Program Files\PawnIO\PawnIOLib.dll"
FANCONTROL_LHM = r"C:\Program Files (x86)\FanControl\LibreHardwareMonitorLib.dll"


def load_lpcio_blob() -> bytes:
    candidates = []
    if len(sys.argv) > 1:
        candidates.append(pathlib.Path(sys.argv[1]))
    here = pathlib.Path(__file__).resolve().parent.parent
    candidates.extend([here / "libs" / "LpcIO.bin", here / "LpcIO.bin"])
    for p in candidates:
        if p.exists():
            return p.read_bytes()

    if pathlib.Path(FANCONTROL_LHM).exists():
        tmp = here / "libs" / "LpcIO.bin"
        tmp.parent.mkdir(parents=True, exist_ok=True)
        ps = (
            f"$asm=[System.Reflection.Assembly]::LoadFile('{FANCONTROL_LHM}');"
            "$s=$asm.GetManifestResourceStream('LibreHardwareMonitor.Resources.PawnIo.LpcIO.bin');"
            f"$f=[System.IO.File]::Create('{tmp}');$s.CopyTo($f);$f.Close();$s.Close()"
        )
        subprocess.run(["pwsh", "-NoProfile", "-Command", ps], check=True)
        return tmp.read_bytes()

    raise FileNotFoundError("Could not find signed LpcIO.bin. Pass its path as an argument.")


def calc_rpm(lo: int, hi: int) -> int:
    cnt = lo | (hi << 8)
    if cnt == 0 or cnt == 0xFFFF:
        return 0
    return int(round(1350000.0 / (cnt * 2.0)))


def main():
    lib = ctypes.WinDLL(PAWNIO_DLL)
    lib.pawnio_open.argtypes = [ctypes.POINTER(wintypes.HANDLE)]
    lib.pawnio_load.argtypes = [wintypes.HANDLE, ctypes.c_char_p, ctypes.c_size_t]
    lib.pawnio_execute.argtypes = [
        wintypes.HANDLE,
        ctypes.c_char_p,
        ctypes.POINTER(ctypes.c_uint64),
        ctypes.c_size_t,
        ctypes.POINTER(ctypes.c_uint64),
        ctypes.c_size_t,
        ctypes.POINTER(ctypes.c_size_t),
    ]
    lib.pawnio_close.argtypes = [wintypes.HANDLE]

    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateMutexW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR]
    k32.CreateMutexW.restype = wintypes.HANDLE
    k32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    k32.ReleaseMutex.argtypes = [wintypes.HANDLE]
    k32.CloseHandle.argtypes = [wintypes.HANDLE]

    def exec_io(h, name, ins, out_count=0):
        in_arr = (ctypes.c_uint64 * max(1, len(ins)))(*ins) if ins else None
        out_arr = (ctypes.c_uint64 * max(1, out_count))() if out_count else None
        ret = ctypes.c_size_t(0)
        hr = lib.pawnio_execute(
            h, name.encode(), in_arr, len(ins), out_arr, out_count, ctypes.byref(ret)
        )
        if hr < 0:
            raise RuntimeError(f"{name}({ins}) failed: 0x{hr & 0xFFFFFFFF:08X}")
        return [out_arr[i] for i in range(ret.value)] if out_count else []

    blob = load_lpcio_blob()
    mtx = k32.CreateMutexW(None, False, r"Global\Access_ISABUS.HTP.Method")
    if k32.WaitForSingleObject(mtx, 5000) not in (0, 0x80):
        raise RuntimeError("Could not acquire Access_ISABUS.HTP.Method mutex.")

    h = wintypes.HANDLE()
    hr = lib.pawnio_open(ctypes.byref(h))
    if hr < 0:
        k32.ReleaseMutex(mtx)
        k32.CloseHandle(mtx)
        raise RuntimeError(
            f"pawnio_open failed: 0x{hr & 0xFFFFFFFF:08X} (run as Administrator with PawnIO installed)."
        )

    try:
        hr = lib.pawnio_load(h, blob, len(blob))
        if hr < 0:
            raise RuntimeError(f"pawnio_load failed: 0x{hr & 0xFFFFFFFF:08X}")

        exec_io(h, "ioctl_select_slot", [0])  # 0x2E / 0x2F
        for b in (0x87, 0x01, 0x55, 0x55):
            exec_io(h, "ioctl_superio_inb", [b], 1)

        cid = (exec_io(h, "ioctl_superio_inb", [0x20], 1)[0] << 8) | exec_io(
            h, "ioctl_superio_inb", [0x21], 1
        )[0]
        print(f"Super I/O Chip ID: 0x{cid:04X}")

        orig_ldn = exec_io(h, "ioctl_superio_inb", [0x07], 1)[0]
        bars = {}
        try:
            for ldn in range(0x20):
                exec_io(h, "ioctl_superio_outb", [0x07, ldn])
                en = exec_io(h, "ioctl_superio_inb", [0x30], 1)[0]
                b1 = exec_io(h, "ioctl_superio_inw", [0x60], 1)[0]
                b2 = exec_io(h, "ioctl_superio_inw", [0x62], 1)[0]
                if en or b1 not in (0, 0xFFFF) or b2 not in (0, 0xFFFF):
                    print(f"  LDN 0x{ldn:02X}: en=0x{en:02X}  BAR1=0x{b1:04X}  BAR2=0x{b2:04X}")
                    bars[ldn] = (en, b1, b2)
        finally:
            exec_io(h, "ioctl_superio_outb", [0x07, orig_ldn])

        exec_io(h, "ioctl_find_bars", [])
        exec_io(h, "ioctl_superio_outb", [0x02, 0x02])

        def inb(p):
            return exec_io(h, "ioctl_pio_inb", [p], 1)[0]

        def outb(p, v):
            exec_io(h, "ioctl_pio_outb", [p, v])

        hwm_base = bars.get(0x04, (0, 0x0A20, 0))[1] & 0xFFF8
        idx_p, dat_p = hwm_base + 5, hwm_base + 6

        def hwm_r(r):
            outb(idx_p, r)
            return inb(dat_p)

        print(f"\nHWM1 @ 0x{idx_p:04X}/0x{dat_p:04X}:")
        for label, lo, hi in [
            ("CPU", 0x0D, 0x18),
            ("Rear", 0x0E, 0x19),
            ("Top 1 (TP1)", 0x82, 0x83),
            ("Top 2 (TP2)", 0xA9, 0xAA),
            ("Front 1 (FRN)", 0xAD, 0xAE),
            ("Front 2", 0xB1, 0xB2),
        ]:
            print(f"  {label:14s}: {calc_rpm(hwm_r(lo), hwm_r(hi)):4d} RPM")

        for i in range(4):
            raw = hwm_r(0x29 + i)
            t = raw - 256 if raw >= 128 else raw
            print(f"  Temp {i + 1} (0x{0x29 + i:02X}): {t} C")

        _, pmc2_dat, pmc2_cmd = bars[0x12]
        print(f"\nPMC2 @ 0x{pmc2_dat:04X}/0x{pmc2_cmd:04X}:")

        def pmc2_r(off):
            for _ in range(10000):
                if (inb(pmc2_cmd) & 0x02) == 0:
                    break
            else:
                return None
            outb(pmc2_cmd, 0x80)
            for _ in range(10000):
                if (inb(pmc2_cmd) & 0x02) == 0:
                    break
            else:
                return None
            outb(pmc2_dat, off)
            for _ in range(10000):
                if (inb(pmc2_cmd) & 0x01) != 0:
                    break
            else:
                return None
            return inb(pmc2_dat)

        for off, nm in [
            (0x30, "Manual Mask"),
            (0x19, "FAN1 Duty"),
            (0x1A, "FAN2 Duty"),
            (0x1B, "FAN3 Duty"),
            (0x1C, "FAN4 Duty"),
        ]:
            val = pmc2_r(off)
            print(f"  PMC2[0x{off:02X}] ({nm:11s}): 0x{val:02X} ({val})" if val is not None else f"  PMC2[0x{off:02X}]: timeout")
    finally:
        lib.pawnio_close(h)
        k32.ReleaseMutex(mtx)
        k32.CloseHandle(mtx)


if __name__ == "__main__":
    main()
