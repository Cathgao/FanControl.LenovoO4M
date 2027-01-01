# FanControl.LenovoO4M

> **非官方声明 / Disclaimer**：本项目为社区开发的非官方插件，与联想（Lenovo）及其关联公司没有任何隶属、授权或背书关系；文中提及的 “Lenovo”、“Legion” 等名称仅用于说明硬件兼容性，商标归各自权利人所有。  
> *Unofficial community plugin. Not affiliated with, authorized by, or endorsed by Lenovo. Product names and trademarks belong to their respective owners.*

Native **FanControl** plugin for **Lenovo Legion T5-26AMR5** (拯救者 刃7000P-26AMR, model `90RC`, motherboard `3716`, `ITE IT8638E`, BIOS `O4MKT2EA` / EC 实机 `O4MCT1DA`，官方包另含 `O4MCT1FA`).

无需修改 BIOS、无需刷写 EC、无需外接风扇控制器，通过 **PawnIO** + 主板 EC 原生 `PMC2` 手动接管开关，实现**零拔河、零回弹、全机箱 6 颗风扇转速读取 + 3 路独立自定义曲线控制**。

[主 BIOS 使用指南](docs/O4MF_BIOS.md) 介绍 O4MKT2EA V9 的智能散热、SB 时钟调制、中文 AMD 超频菜单和十进制内存时序。风扇编辑器需要支持 O4MF 协议的 EC。只使用 Windows 插件无需修改固件。

---

## Why This Exists / 解决的问题

- 原厂 EC（`IT8638E` / `O4MCT1FA`）风扇策略极其保守，CPU 常常飙到 ~90°C 才明显提速；
- 直接用 FanControl 改写 `HWM1`（`0x0A25/0x0A26`）会被 EC 主循环实时覆盖，即使开启 *Force apply* 也会不断“拔河”（出现 `! 94%` / `! 70%`）；
- HWiNFO / FanControl 默认漏读了顶盖 2 颗（`Top 1/2`）和前面板 2 颗（`Front 1/2`）扩展转速寄存器；
- 本插件调用 `O4MCT1FA` 固件原生的 **`PMC2` 手动接管位（`0x30`）+ 目标占空比寄存器（`0x19 / 0x1A / 0x1B`）**，由 EC 自己按你的目标输出 PWM，**彻底不拔河**。

---

## Supported Hardware & Mapping / 实测通道映射

| 控制卡片 | `PMC2` 占空比 | `PMC2[0x30]` 位 | 控制的物理风扇 | 对应 `HWM1` 转速寄存器 |
|---|---|---|---|---|
| `EC CPU Fan` | `0x19` (`0..100`) | `bit 0` (`0x01`) | CPU | `0x0D / 0x18` |
| `EC Rear Fan` | `0x1A` (`0..100`) | `bit 1` (`0x02`) | Rear 机箱 | `0x0E / 0x19` |
| `EC Top + Front Fans` | `0x1B` (`0..100`) | `bit 2` (`0x04`) | Top 1 / Top 2 / Front 1 / Front 2（EC 固件合为同一组） | `0x82/0x83`, `0xA9/0xAA`, `0xAD/0xAE`, `0xB1/0xB2` |

另外还暴露了 `IT8638E Temp 1..4`（`HWM1 0x29..0x2C`）。

> 占空比经 EC 内部查找表（`0xCE50`/`0xCEB5`）映射到硬件 PWM：`0` → `55~57/255`（≈22%）、`60` → `176/255`（≈69%）、`80` → `215/255`（≈84%）、`100` → `255/255`（100%）。

---

## Requirements / 运行前提

1. **Windows 10/11 x64**（以**管理员权限**运行 FanControl）
2. **[FanControl](https://github.com/Rem0o/FanControl.Releases)**（已在 V291 / .NET 10 上实测）
3. **[PawnIO](https://pawnio.eu/)**（v2.x，FanControl 新版通常已配套安装）
4. 本仓库**不包含**任何第三方二进制或专有固件；构建/运行时会自动从你本机 FanControl 自带的 `LibreHardwareMonitorLib.dll` 读取官方签名的 `LpcIO.bin`（也支持放在插件同目录或编译时嵌入）。

---

## Build & Install / 编译与安装

使用 PowerShell 一键编译并安装（无需额外安装 .NET SDK，直接使用 Windows 自带 `csc.exe`，也兼容 `dotnet build`）：

```powershell
# 编译（运行期自动读取 FanControl 目录内的 LibreHardwareMonitorLib.dll 中的 LpcIO.bin）
.\build.ps1

# 或：编译时把本机提取的 LpcIO.bin 内嵌进 DLL，并直接安装到 FanControl\Plugins\
.\build.ps1 -EmbedLpcIo -Install

# 若 FanControl 不在默认路径：
.\build.ps1 -FanControlDir (Read-Host "FanControl 安装目录") -EmbedLpcIo -Install
```

安装完成后：
1. 重启 **FanControl**；
2. 保持 FanControl 自带的老 `Fan #1` / `Fan #2` 卡片**关闭**（不要开强写）；
3. 启用新的 **`EC CPU Fan`**、**`EC Rear Fan`**、**`EC Top + Front Fans`** 卡片，点「校准 / 配对速度传感器」完成配对；
4. 给 3 张卡片绑定 **`CPU (Tctl/Tdie)`** 温度曲线并保存配置，建议在设置中勾选 **随 Windows 启动**。

---

## Safety & Fail-Safe / 安全机制

- **芯片核验**：初始化时检查 `IT8638E` 芯片 ID 必须为 `0x8638`，并动态读取 `LDN 0x04`（`HWM1`）和 `LDN 0x12`（`PMC2`）的 BAR 地址，不匹配则直接拒绝写入。
- **互斥锁**：所有硬件访问均持有 `Global\Access_ISABUS.HTP.Method` 命名互斥锁，避免与 HWiNFO / LibreHardwareMonitor 冲突。
- **先写占空比、再开手动位**：避免先置位导致瞬间掉到 0 档。
- **唤醒自动恢复**：若睡眠/唤醒后 EC 将 `PMC2[0x30]` 清零，下次 `Update()` 会自动重申当前手动档位。
- **退出与关机防飙速**：
  - 正常退出 / 刷新 / 服务与主面板切换时，`CPU`（`bit 0`）和 `Rear`（`bit 1`）交回原厂 EC 自动控温以保障散热安全；`Top + Front`（`bit 2`）保持在 `10%~15%` 静音档，避免触发 EC 闭环积分器饱和导致的 `PWM3`（~2,800 RPM）瞬间拉满。
  - 系统关机 / 重启时（`SM_SHUTTINGDOWN`），3 路均保持 `10%` 静音直到断电复位（下次开机 EC 会自动恢复 `mask=0x00`）；若想在 Windows 下把 `Top + Front` 也恢复为原厂自动，断电重启一次（不启动 FanControl 服务）即可。
  - 详见 [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md) 中的积分饱和分析。
- **BIOS 阶段说明**：本插件仅在 Windows 启动且 FanControl 运行后生效，不会修改 BIOS 或 EC 固件；如需了解底层细节，请参阅 [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md)。

---

## Diagnostic Tool / 只读探测脚本

如果你不确定自己的 Lenovo O4M 主板 `LDN` 端口是否一致，可以用管理员终端运行只读探测脚本：

```powershell
python tools/probe_it8638e.py
```

---

## Project Structure

```text
FanControl.LenovoO4M/
├── src/
│   ├── AssemblyInfo.cs
│   ├── PawnIONative.cs          # PawnIOLib.dll P/Invoke bindings
│   ├── IT8638EHardware.cs       # IT8638E Super I/O, HWM1 & PMC2 driver
│   └── LenovoO4MPlugin.cs       # FanControl IPlugin2 / IPluginControlSensor2 implementation
├── tools/
│   └── probe_it8638e.py         # Read-only hardware diagnostic script
├── docs/
│   └── REVERSE_ENGINEERING.md   # Register map & firmware findings (no copyrighted blobs)
├── build.ps1                    # One-click build & install script
├── FanControl.LenovoO4M.csproj  # Optional SDK-style project (netstandard2.0)
├── LICENSE                      # MIT License
└── .gitignore
```

## License & Third-Party Notices

- Plugin source code in this repository is licensed under the [MIT License](LICENSE).
- `FanControl.Plugins.dll` belongs to [FanControl](https://github.com/Rem0o/FanControl.Releases).
- `PawnIO` and `LpcIO.bin` belong to [namazso/PawnIO](https://github.com/namazso/PawnIO.Modules) (`LGPL-2.1-or-later`) and are **not** redistributed in this repository.
- Hardware control carries inherent risk; use at your own discretion and always verify temperatures under load.
