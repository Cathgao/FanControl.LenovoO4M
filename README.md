# FanControl.LenovoO4M

> **非官方声明 / Disclaimer**：本项目为社区开发的非官方项目，与联想（Lenovo）及其关联公司没有任何隶属、授权或背书关系；文中提及的 “Lenovo”、“Legion” 等名称仅用于说明硬件兼容性，商标归各自权利人所有。  
> *Unofficial community project. Not affiliated with, authorized by, or endorsed by Lenovo. Product names and trademarks belong to their respective owners.*

面向 **Lenovo Legion T5-26AMR5**（拯救者 刃7000P-26AMR，MTM `90RC00BLCP`，主板 `3716`，AMD B550，`ITE IT8638E`）的一体化风扇控制与固件定制仓库，涵盖三个相互独立的组成部分：

1. **Windows FanControl 插件**（`src/`）：无需修改固件，通过 **PawnIO** + EC 原生 `PMC2` 手动接管开关，读取全部 6 颗风扇转速与 4 路温度，并对 3 组风扇通道做零拔河自定义曲线控制。
2. **EC 固件补丁**（`tools/o4mf_ec_patch.py`、`tools/ec_softflash_linux.py`、`tools/verify_o4mf_linux.py`）：针对实机 `O4MCT1DA`（兼容 `O4MCT1FA`）的 8051 补丁，提供 `O4MF` 自定义风扇曲线引擎、`PMC2[0x75..0x80]` 间接邮箱、高频轮询双挂钩以及手动接管防积分饱和（anti-windup），并附带 Linux 在线软刷与验证工具。
3. **UEFI / 主 BIOS 集成**（`uefi/`、`tools/o4mf_*.py`）：在 `O4MKT2EA` 主 BIOS 的联想 Setup 中集成：
   - **电源菜单 → 智能散热**：保留原厂性能模式下拉框，内置**自定义风扇曲线**独立透明 RGBA 图形编辑器（鼠标/键盘操作、分段线性插值、NVRAM 持久化、冷启动自动下发、`R` 键恢复原厂逻辑）；
   - **电源菜单 → 电源高级设置**：SB 时钟调制 (SSC)、简体中文 **AMD 超频** 菜单（含 PBO、手动 CPU 超频、十进制内存时序、只读主板电压信息）。

> 只使用 Windows 插件**无需**修改 BIOS 或 EC 固件；UEFI 风扇曲线编辑器需要配合已打补丁、支持 `O4MF` 协议的 EC 使用。

---

## 文档导航

| 文档 | 内容 |
|---|---|
| [HANDOFF.md](HANDOFF.md) | 硬件芯片规格、引脚位置、备份与离线验证速查 |
| [docs/O4MF_BIOS.md](docs/O4MF_BIOS.md) | 主 BIOS 使用指南（智能散热、电源高级设置、内存时序、区域合并与构建验证） |
| [docs/UEFI_EC_PROTOCOL.md](docs/UEFI_EC_PROTOCOL.md) | `O4MF` 邮箱与曲线协议规范、EC 8051 补丁布局及 Linux 在线软刷说明 |
| [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md) | `IT8638E` 寄存器映射、风扇通道逆向与闭环积分器饱和分析（英文） |
| [docs/O4M_VDDIO.md](docs/O4M_VDDIO.md) | 3716 主板 VDDIO / VTT 读数局限与硬件供电调查 |

---

## 硬件概览

| 位号 | 照片 | 芯片型号 | 容量 | 工作电压 | 封装 | JEDEC ID (`9Fh`) | 固件基线 |
|---|---|---|---|---|---|---|---|
| `ECROM1` (EC) | [ECROM.jpg](ECROM.jpg) | `MX25V1006F M1I` | `128 KB` | **`3.3V`**（2.3–3.6V，禁 5V） | `8-SOP (150mil)` 窄体 | `C2 20 11` | `O4MCT1DA`（兼容 `O4MCT1FA`） |
| `SPI_ROM1` (BIOS) | [BIOSROM.jpg](BIOSROM.jpg) | `MX25U12872F M2I02` | `16 MB` | **`1.8V`**（1.65–2.0V，禁直连 3.3V） | `8-SOP (200mil)` 宽体 | `C2 25 38` | `O4MKT2EA` |

### 实测风扇通道映射

| FanControl 控制卡片 | `PMC2` 占空比 | `PMC2[0x30]` 位 | 控制的物理风扇 | `HWM1` 转速寄存器 |
|---|---|---|---|---|
| `EC CPU Fan` | `0x19` (`0..100`) | `bit 0` (`0x01`) | CPU | `0x0D / 0x18` |
| `EC Rear Fan` | `0x1A` (`0..100`) | `bit 1` (`0x02`) | Rear 机箱 | `0x0E / 0x19` |
| `EC Top + Front Fans` | `0x1B` (`0..100`) | `bit 2` (`0x04`) | Top 1 / Top 2 / Front 1 / Front 2（EC 固件合为一组） | `0x82/0x83`, `0xA9/0xAA`, `0xAD/0xAE`, `0xB1/0xB2` |

插件同时暴露 `IT8638E Temp 1..4`（`HWM1 0x29..0x2C`）。占空比经 EC 内部查找表（`1DA`: `0xCC63`/`0xCCC8`/`0xCD2D`，`1FA`: `0xCE50`/`0xCEB5`/`0xCF1A`）映射为硬件 PWM 输出。

---

## 1. Windows FanControl 插件

### 运行前提

1. **Windows 10/11 x64**（以管理员权限运行 FanControl）
2. **[FanControl](https://github.com/Rem0o/FanControl.Releases)**
3. **[PawnIO](https://pawnio.eu/)**（v2.x，新版 FanControl 通常已配套安装）
4. 构建/运行时自动从本机 FanControl 自带的 `LibreHardwareMonitorLib.dll` 读取官方签名的 `LpcIO.bin`（也支持放在插件同目录 `libs/LpcIO.bin` 或编译时内嵌）。

### 编译与安装

使用 PowerShell 一键编译（优先调用 Windows 自带 `csc.exe`，也兼容 `dotnet build`）：

```powershell
# 编译（运行期自动读取 FanControl 目录的 LibreHardwareMonitorLib.dll 中的 LpcIO.bin）
.\build.ps1

# 编译时内嵌本机提取的 LpcIO.bin，并安装到 FanControl\Plugins\
.\build.ps1 -EmbedLpcIo -Install

# 指定非默认 FanControl 目录
.\build.ps1 -FanControlDir (Read-Host "FanControl 安装目录") -EmbedLpcIo -Install
```

安装后：
1. 重启 **FanControl**；
2. 保持 FanControl 自带的老 `Fan #1` / `Fan #2` 卡片关闭；
3. 启用 **`EC CPU Fan`**、**`EC Rear Fan`**、**`EC Top + Front Fans`**，完成速度传感器配对；
4. 绑定温度曲线并保存配置。

### 安全与防飙速机制

- **芯片与端口校验**：核验 `IT8638E` ID (`0x8638`) 并通过 `0x2E/0x2F` 动态发现 `LDN 0x04` (`HWM1`) 与 `LDN 0x12` (`PMC2`) 的 BAR。
- **总线互斥锁**：所有硬件访问均持有 `Global\Access_ISABUS.HTP.Method`。
- **先写占空比、再置手动位**：避免先置位导致瞬间跌到 0 档。
- **唤醒自动重申**：睡眠/唤醒导致 EC 清零 `PMC2[0x30]` 时，下次 `Update()` 会自动恢复当前手动档位。
- **退出与关机保护**：
  - 正常退出/刷新时，`CPU` 与 `Rear` 交回 EC 自动控温；`Top + Front` 保持 `10%~15%` 静音档，防止未打补丁的原厂 EC 因闭环积分器饱和而瞬间拉满 `PWM3`。
  - 系统关机/重启（`SM_SHUTTINGDOWN`）时，3 路均保持 `10%` 静音直到断电复位。
  - 若 EC 已刷入本仓库的 8051 补丁，手动模式下 `0x9077..0x9079` 积分器会自动同步目标占空比，从根源消除退出飙速。详见 [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md)。

### 只读诊断脚本

```powershell
python tools/probe_it8638e.py
```

---

## 2. EC 固件补丁与在线软刷

补丁位于 `O4MCT1DA` 的连续空闲区 `0xDC00..0xE515`（`2,326 B`，`0xFE00` 前仍余 `6,378 B`），同时挂载 `0x5822`（主风扇输出周期）和 `0x05C6`（约 `5 ms` 主循环邮箱轮询）双挂钩，自动重算 `0xFFFE..0xFFFF` 16 位大端校验和并保留完整 `128 KB` 镜像。协议与实现细节见 [docs/UEFI_EC_PROTOCOL.md](docs/UEFI_EC_PROTOCOL.md)。

```powershell
# 离线协议与 8051 字节码仿真测试
python tools/fan_curve_proto.py --test
python tools/o4mf_ec_patch.py --target 1da --test   # 需要本机 origin_backup/O4MCT1DA_backup.bin
python tools/o4mf_ec_patch.py --target 1fa --test   # 可用本机 O4MJY2EUSA/O4MCT1FA.BIN

# 生成打补丁后的 128 KB EC 镜像（拒绝覆盖原始备份）
python tools/o4mf_ec_patch.py --target 1da --build-image out/O4MCT1DA_patched.bin
```

Linux（需 `sudo` 且关闭 Secure Boot）下支持在线探测、差分软刷与功能校验：

```bash
# 只读探测与校验当前活动策略
sudo python3 tools/verify_o4mf_linux.py
sudo python3 tools/verify_o4mf_linux.py --expect custom
sudo python3 tools/verify_o4mf_linux.py --expect stock

# 可选主动测试（防积分饱和 / 上传并回读测试曲线后恢复原厂）
sudo python3 tools/verify_o4mf_linux.py --test-antiwindup
sudo python3 tools/verify_o4mf_linux.py --test-curve

# 通过 PMC1 0xDC -> 0xFE00 通道差分刷写（仅擦写变更的 4 KB 扇区，刷完需断电冷启 EC 一次）
sudo python3 tools/ec_softflash_linux.py --probe-only
sudo python3 tools/ec_softflash_linux.py out/O4MCT1DA_patched.bin
```

---

## 3. UEFI / 主 BIOS 集成

基于 `O4MKT2EA`（区域 `0xB60000–0xEEFFFF`，长度 `0x390000`），通过 `uefi/` 中的透明 RGBA 图形编辑器与 `tools/o4mf_*.py` 脚本构建并合入主 BIOS DXE 卷：

- **智能散热**：保留原厂性能模式下拉框，点击或按 Enter 打开独立风扇曲线编辑器；`S` 保存到 `LenovoO4MFanCurve` NVRAM 并下发 EC，断电冷启动时在 `EndOfDxe`/`ReadyToBoot` 自动重放；`R` 删除变量并下发 `DISABLE` 恢复原厂控制。
- **电源高级设置**：移动并中文化 SB 时钟调制 (SSC)，接入完整简体中文 **AMD 超频** 菜单（PBO、手动 CPU 超频、十进制内存时序、只读主板电压信息）。

完整的操作说明、区域合并命令、开发环境依赖及测试流程见 [docs/O4MF_BIOS.md](docs/O4MF_BIOS.md)。

---

## 仓库结构

```text
FanControl.LenovoO4M/
├── src/
│   ├── AssemblyInfo.cs
│   ├── PawnIONative.cs          # PawnIOLib.dll P/Invoke 绑定
│   ├── IT8638EHardware.cs       # IT8638E Super I/O、HWM1 与 PMC2 驱动
│   └── LenovoO4MPlugin.cs       # FanControl IPlugin2 / IPluginControlSensor2 插件
├── uefi/
│   ├── o4mf_protocol.h          # O4MF 协议 C 头文件
│   ├── o4mf_gop_app.c           # 透明 RGBA GOP 风扇曲线编辑器
│   ├── o4mf_dxe.h / o4mf_native.h / o4mf_pane.h / o4mf_popup.h
│   ├── O4MFanCurveEditor.c / .inf
│   ├── test_o4mf_*.c / .h       # UEFI 离线模拟回归测试
│   └── Makefile
├── tools/
│   ├── probe_it8638e.py         # Windows 只读硬件探测（PawnIO）
│   ├── dis8051.py               # IT8638E 8051 反汇编辅助脚本
│   ├── fan_curve_proto.py       # O4MF 协议参考实现与单元测试
│   ├── o4mf_ec_patch.py         # 8051 EC 补丁汇编器、仿真器与镜像构建器
│   ├── ec_softflash_linux.py    # Linux PMC1 0xDC -> 0xFE00 差分软刷工具
│   ├── verify_o4mf_linux.py     # Linux 实机协议与策略验证脚本
│   ├── o4mf_hii.py / o4mf_rom.py / o4mf_font.py / gen_ui_font.py
│   ├── o4mf_advanced.py / o4mf_aod_zh.py / o4mf_aod_zh.txt / o4mf_aod_font.py
│   ├── o4mf_merge_dump.py       # 将校验后的主 BIOS 区域合并进双份整片读片
│   ├── test_o4mf_*.py           # HII、菜单、编辑器与汉化回归测试
│   └── gen_oem_theme.py         # OEM 资源提取辅助（仅离线分析）
├── docs/
│   ├── O4MF_BIOS.md             # 主 BIOS 使用与构建指南
│   ├── UEFI_EC_PROTOCOL.md      # O4MF 协议、EC 补丁与软刷说明
│   ├── REVERSE_ENGINEERING.md   # IT8638E 逆向与风扇控制原理
│   └── O4M_VDDIO.md             # VDDIO / VTT 电压读数调查
├── HANDOFF.md                   # 硬件芯片与维护速查
├── BIOSROM.jpg / ECROM.jpg      # 主板 SPI_ROM1 与 ECROM1 实拍图
├── build.ps1                    # Windows 插件一键编译/安装脚本
├── FanControl.LenovoO4M.csproj  # 可选 SDK 风格工程（netstandard2.0）
├── LICENSE                      # MIT License
└── .gitignore
```

> 专有固件镜像、本机整片备份、提取出的 `LpcIO.bin` 及构建产物（`O4MJY2EUSA/`、`origin_backup/`、`libs/`、`dist/`、`uefi/build/`、`编程器/`）均已通过 `.gitignore` 排除，请勿上传或分发。

## 许可与声明

- 本仓库自有源码采用 [MIT License](LICENSE) 开源。
- `FanControl.Plugins.dll` 归属 [FanControl](https://github.com/Rem0o/FanControl.Releases)。
- `PawnIO` 与 `LpcIO.bin` 归属 [namazso/PawnIO](https://github.com/namazso/PawnIO.Modules)（`LGPL-2.1-or-later`），本仓库不予再分发。
- 修改硬件风扇策略及刷写 EC / UEFI 固件存在风险，请务必做好双份整片备份并在满载下核对温度。
