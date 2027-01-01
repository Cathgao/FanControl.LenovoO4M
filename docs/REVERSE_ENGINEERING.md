# Reverse Engineering Notes (Lenovo Legion T5-26AMR5 / 3716 / IT8638E)

This document summarizes the hardware and firmware behavior verified on a **Lenovo Legion T5-26AMR5** (model `90RC00BLCP`, motherboard `3716`, AMD B550, BIOS `O4MKT2EA`, live EC `O4MCT1DA`, official update package reference EC `O4MCT1FA`). No proprietary firmware binaries are included in the repository.

## Why Standard Fan Control Tools Fight the EC

1. During initialization (`O4MCT1FA.BIN @ 0x0A75..0x0A8E`), the `IT8638E` 8051 firmware configures hardware PWM control registers (`0x2A15 = 0x00`, `0x2A16 = 0x00`) for direct duty-cycle mode rather than hardware SmartGuardian.
2. The EC main loop continuously rewrites the hardware PWM duty registers (`0x2A63` / `0x2A6B` / `0x2A73`) from its internal thermal logic.
3. Tools like `LibreHardwareMonitor` / `FanControl` write directly to `HWM1` (`0x0A25/0x0A26`), so even with **Force apply** enabled they race against the EC loop (observed as `! 94%` / `! 70%` override indicators).

## Native EC Manual Override (`PMC2`)

Disassembly shows that before writing hardware PWM values, the EC checks an internal manual-control mask in `XDATA 0x9500..0x95FF` (`O4MCT1FA.BIN @ 0x43F8..0x44C3` and `0x69BC..0x6A75`; identical logic in `O4MCT1DA` shifted by `-0x158`).

### Super I/O LDN Layout (`0x2E / 0x2F`, Chip ID `0x8638`)

| LDN | Function | Typical BAR1 / BAR2 | Notes |
|---|---|---|---|
| `0x04` | `HWM1` (Environment Controller) | `0x0A20` / `0x0A10` | Index/Data at `0x0A25 / 0x0A26` |
| `0x0F` | SMFI | `0x0A30` | — |
| `0x10` | BRAM (`ECSP`) | `0x0A40` / `0x0A42` | Referenced in ACPI DSDT |
| `0x11` | `PMC1` (`IOEC`) | `0x0062` / `0x0066` | Cmd `0x80`/`0x81` → `XDATA 0x9600..0x96FF` |
| `0x12` | `PMC2` | `0x03F0` / `0x03F2` | Cmd `0x80`/`0x81` → `XDATA 0x9500..0x95FF` |

> Always discover `LDN 0x04` and `LDN 0x12` BARs dynamically at runtime via `0x2E / 0x2F` rather than assuming fixed port addresses.

### `PMC2` Fan Control Registers (`XDATA 0x9500..0x95FF`)

Standard 8042/ACPI-style mailbox on `BAR1` (Data) and `BAR2` (Cmd/Status):
- **Read**: wait `IBF == 0`, send `0x80` to Cmd, wait `IBF == 0`, write `offset` to Data, wait `OBF == 1`, read Data.
- **Write**: wait `IBF == 0`, send `0x81` to Cmd, wait `IBF == 0`, write `offset` to Data, wait `IBF == 0`, write `value` to Data.

| Offset | Meaning | Values |
|---|---|---|
| `0x30` | Manual override bitmask | `bit 0` (`0x01`) = FAN1 (CPU), `bit 1` (`0x02`) = FAN2 (Rear), `bit 2` (`0x04`) = FAN3 (Top + Front) |
| `0x19` | FAN1 (CPU) duty target | `0..100` (mapped via EC LUT → `55..255` on `0x2A63`) |
| `0x1A` | FAN2 (Rear) duty target | `0..100` → `0x2A6B` |
| `0x1B` | FAN3 (Top + Front) duty target | `0..100` → `0x2A73`, `0x1813/0x1810` (and `0x180D/0x180A` when `PMC1[0x20] == 1`) |
| `0x1C` | Auxiliary / branch channel | Did not affect the 6 tested case/CPU fans under `PMC1[0x20] == 1` |

When the corresponding bit in `PMC2[0x30]` is `1` and the duty register is in `0..100`, the EC writes the LUT-mapped value to hardware PWM itself — zero fighting. The helper clearing `0x9530` is only invoked during initialization and power-state transitions.

## Extended Fan Tachometers in `HWM1` (`0x0A25 / 0x0A26`)

Standard monitoring tools read only `Tach1..3` and miss the extended Lenovo DSDT offsets (`SYSL/SYSM`, `TP1L/TP1M`, `TP2L/TP2M`, `FRNL/FRNM`):

| Sensor | Low / High Reg | Formula |
|---|---|---|
| CPU (`Tach1`) | `0x0D` / `0x18` | `1350000 / (count * 2)` |
| Rear (`Tach2`) | `0x0E` / `0x19` | `1350000 / (count * 2)` |
| Top 1 (`TP1`) | `0x82` / `0x83` | `1350000 / (count * 2)` |
| Top 2 (`TP2`) | `0xA9` / `0xAA` | `1350000 / (count * 2)` |
| Front 1 (`FRN`) | `0xAD` / `0xAE` | `1350000 / (count * 2)` |
| Front 2 | `0xB1` / `0xB2` | `1350000 / (count * 2)` |

### Verified Channel Mapping

| `PMC2` Channel | Duty Reg | Mask Bit | Controlled Physical Fans | Tested Result |
|---|---|---|---|---|
| `FAN1` | `0x19` | `0x01` | CPU | `683` → `3,552 RPM` at `80%` (`PWM1=215/255`) |
| `FAN2` | `0x1A` | `0x02` | Rear | `667` → `2,732 RPM` at `60%` (`PWM2=176/255`) |
| `FAN3` | `0x1B` | `0x04` | Top 1, Top 2, Front 1, Front 2 | Top `~720` → `~1,335 RPM`; Front `~1,145` → `~2,605 RPM` at `60%` (`PWM3=176/255`) |

## EC Closed-Loop RPM Integrator Windup (`0x9077` / `0x9078` / `0x9079`)

The stock EC runs a closed-loop RPM integrator (`O4MCT1FA.BIN @ 0x4267..0x435A`, `O4MCT1DA` shifted by `-0x158`):

- `0x9077` = `FAN1` (CPU) auto duty accumulator (`0..100`)
- `0x9078` = `FAN2` (Rear) auto duty accumulator (`0..100`)
- `0x9079` = `FAN3` (Top + Front) auto duty accumulator (`0..100`)

On each loop tick, if `actual_rpm < target_rpm` the accumulator increments by `+1` up to `100`; otherwise it decrements by `-1` down to `0`.

### Why Stock EC Spikes on Release / Shutdown

1. While `PMC2[0x30]` holds fans quieter than the EC's internal target RPM, the background integrator keeps running and winds `0x9077..0x9079` toward `80~100%`.
2. In `FanControl`, **Refresh**, GUI/service handoff, service stop, and OS shutdown invoke `Reset()` before `Close()`.
3. Clearing `PMC2[0x30]` on stock EC exposes the saturated accumulator immediately — e.g. `FAN3` (`PWM3`, `0x73`) jumps from `79/255` (`~978 RPM`) to `194~225/255` (`~2,436~2,884 RPM`) within 1–2 seconds and only unwinds at `-1` per tick.

### Dual-Layer Mitigation

- **Windows Plugin (works on stock EC)**:
  - During OS shutdown/reboot (`Environment.HasShutdownStarted || GetSystemMetrics(SM_SHUTTINGDOWN) != 0`), all 3 channels are held at `10%` (`mask = 0x07`) until power cuts/resets.
  - On normal refresh, service↔GUI handoff, or exit, `CPU` (`bit 0`) and `Rear` (`bit 1`) return to EC AUTO while `FAN3` (`bit 2`) stays clamped at a quiet `10%~15%` manual hold.
- **Patched EC Firmware (`anti_windup_manual`)**:
  - Neither `PMC1` nor `PMC2` exposes `0x9077..0x9079` directly on stock EC, so the 8051 patch in `tools/o4mf_ec_patch.py` tracks `0x9077 + ch` to `PMC2[0x19 + ch]` whenever `PMC2[0x30]` manual override is active (unless real critical overheat protection is triggered), eliminating the spike at its root cause even when exiting or releasing control.

> Tip: `FanControl.Service` may reload plugins during shutdown if `ADLX` fails while tearing down GPU controls; disabling unused `AMD ADLX` in FanControl settings avoids unnecessary shutdown reloads.

## Custom EC & UEFI Integration

Beyond runtime Windows `PMC2` control, this repository also implements:
- **EC 8051 patch & `O4MF` mailbox protocol**: pre-OS custom fan curves, anti-windup, and Linux in-band flashing via Lenovo's `PMC1 0xDC → 0xFE00` stub. See [UEFI_EC_PROTOCOL.md](UEFI_EC_PROTOCOL.md).
- **Main BIOS (`O4MKT2EA`) UEFI integration**: transparent RGBA fan curve editor inside **Intelligent Cooling**, SB Spread Spectrum, localized Simplified Chinese AMD Overclocking menu, and decimal memory timings. See [O4MF_BIOS.md](O4MF_BIOS.md).
