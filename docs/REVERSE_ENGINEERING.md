# Reverse Engineering Notes (Lenovo Legion T5-26AMR5 / 3716 / IT8638E)

This document summarizes the hardware and firmware behavior verified on a **Lenovo Legion T5-26AMR5** (system model `90RC`, motherboard `3716`, AMD B550, BIOS `O4MKT2EA`, EC `O4MCT1FA`). No proprietary firmware binaries are included in this repository.

## Why Standard Fan Control Tools Fight the EC

1. During initialization (`O4MCT1FA.BIN @ 0x0A75..0x0A8E`), the `IT8638E` 8051 firmware configures the hardware PWM control registers (`0x2A15 = 0x00`, `0x2A16 = 0x00`) for direct duty-cycle mode rather than hardware SmartGuardian.
2. The EC's 8051 main loop continuously rewrites the hardware PWM duty registers (`0x2A63` / `0x2A6B` / `0x2A73`) from its own internal thermal tables.
3. Tools like `LibreHardwareMonitor` / `FanControl` write directly to `HWM1` (`0x0A25/0x0A26`), so even with **Force apply** enabled, they constantly race against the EC loop (observed as `! 94%` / `! 70%` override indicators in FanControl).

## Native EC Manual Override (`PMC2`)

Disassembly of `O4MCT1FA.BIN` (`0x43F8..0x44C3` and `0x69BC..0x6A75`) shows that before writing hardware PWM values, the EC checks an internal manual-control mask in `XDATA 0x9500..0x95FF`.

### Super I/O LDN Layout (`0x2E / 0x2F`, Chip ID `0x8638`)

| LDN | Function | Typical BAR1 / BAR2 | Notes |
|---|---|---|---|
| `0x04` | `HWM1` (Environment Controller) | `0x0A20` / `0x0A10` | Index/Data at `0x0A25 / 0x0A26` |
| `0x0F` | SMFI | `0x0A30` | — |
| `0x10` | BRAM (`ECSP`) | `0x0A40` / `0x0A42` | Referenced in ACPI DSDT |
| `0x11` | `PMC1` (`IOEC`) | `0x0062` / `0x0066` | Cmd `0x80`/`0x81` → `XDATA 0x9600..0x96FF` |
| `0x12` | `PMC2` | `0x03F0` / `0x03F2` | Cmd `0x80`/`0x81` → `XDATA 0x9500..0x95FF` |

> Always discover `LDN 0x04` and `LDN 0x12` BARs dynamically at runtime via `0x2E / 0x2F` instead of assuming fixed port numbers.

### `PMC2` Fan Control Registers (`XDATA 0x9500..0x95FF`)

Protocol (standard 8042/ACPI-style mailbox on `BAR1`=Data, `BAR2`=Cmd/Status):
- **Read**: wait `IBF == 0`, send `0x80` to Cmd, wait `IBF == 0`, write `offset` to Data, wait `OBF == 1`, read Data.
- **Write**: wait `IBF == 0`, send `0x81` to Cmd, wait `IBF == 0`, write `offset` to Data, wait `IBF == 0`, write `value` to Data.

| Offset | Meaning | Values |
|---|---|---|
| `0x30` | Manual override bitmask | `bit 0` (`0x01`) = FAN1 (CPU), `bit 1` (`0x02`) = FAN2 (Rear), `bit 2` (`0x04`) = FAN3 (Top + Front) |
| `0x19` | FAN1 (CPU) duty target | `0..100` (mapped via EC LUT `0xCE50`/`0xCEB5` → `55..255` on `0x2A63`) |
| `0x1A` | FAN2 (Rear) duty target | `0..100` → `0x2A6B` |
| `0x1B` | FAN3 (Top + Front) duty target | `0..100` → `0x2A73`, `0x1813/0x1810`, (and `0x180D/0x180A` when `PMC1[0x20] == 1`) |
| `0x1C` | Auxiliary / branch channel | Did not affect the 6 case/CPU fans tested under `PMC1[0x20] == 1` |

When the corresponding bit in `PMC2[0x30]` is `1` and the duty register is in `0..100`, the EC itself writes the mapped duty to the hardware PWM registers — zero fighting. The helper clearing `0x9530` (`0x756E`) is only called during initialization / power-state transitions (`0x38AB`, `0x39F3`, `0x641D`).

## Hidden Fan Tachometers in `HWM1` (`0x0A25 / 0x0A26`)

Standard monitoring tools only read `Tach1~3` and miss the extended Lenovo DSDT offsets (`SYSL/SYSM`, `TP1L/TP1M`, `TP2L/TP2M`, `FRNL/FRNM`):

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

## Note on BIOS / UEFI Stage

- Official BIOS `O4MKT2EA` contains hidden `CbsSetupDxeSSP` (`AmdSetup` `0x0182..0x018C`) and `AmdPbsSetupDxe` (`AMD_PBS_SETUP` `0x000E`) fan forms, plus `Setup` `0x0010` (`Intelligent Cooling`).
- Because physical case/CPU fan PWM on this motherboard is managed by the standalone `IT8638E` EC firmware (`O4MCT1FA.BIN`), **reflashing modified BIOS/EC images carries high brick risk** and is intentionally avoided in favor of safe runtime `PMC2` control.
