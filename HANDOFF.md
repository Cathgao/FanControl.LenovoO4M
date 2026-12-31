# 项目交接与进度总结（HANDOFF）

> **更新时间**：2026-12-31  
> **用途**：本目录将直接复制到另一台电脑继续使用 Agent 推进（**不 commit/push**）。新会话直接阅读本文件即可完整接续，无需重复逆向。  
> **安全边界**：实机 **`ECROM1`（`O4MCT1DA`）已通过 CH347 刷入 v1 并通过联想官方 `PMC1 0xDC → 0xFE00` 在线软刷升级至 EC v2**（冷启动全套验证通过，原厂 `O4MCT1DA` 备份完好留存）；**主 BIOS `SPI_ROM1` 尚未修改或刷写**。

---

## 1. 目标设备与实机芯片（照片 + Datasheet 100% 核实）

- **机型**：Lenovo Legion T5-26AMR5（拯救者 刃7000P-26AMR，MTM `90RC00BLCP`，主板 `3716`，AMD B550，`ITE IT8638E`）
- **实机运行版本**（实拍 [bios_real_page2_main.jpg](docs/refs/bios_real_page2_main.jpg) + `Win32_BIOS` 确认）：
  - **BIOS**：`O4MKT2EA`（`2023-03-01`）
  - **EC**：**`O4MCT1DA`**（`Major=1, Minor=29 = 0x1D`）——**注意不是 `O4MJY2EUSA/O4MCT1FA.BIN`（`0x1F`, `2021-08-18`）！**
  - 官方 `O4MJY2EUSA/` 的 `Flash64.cmd` 只刷 `imageO4M.rom`，**不内嵌也不更新 EC**，所以重刷官方 BIOS 大概率不会升成 `1FA`。
- **物理 Flash 芯片（两颗电压不同，绝对不要混用！）**：

| 位号 | 照片 / Datasheet | 型号 | 容量 | 工作电压 | 封装 | JEDEC ID (`9Fh`) | `Pin 1`（照片视角） |
|---|---|---|---|---|---|---|---|
| **`ECROM1`** (EC) | [ECROM.jpg](ECROM.jpg) / [MX25V1006FM1ITR.PDF](MX25V1006FM1ITR.PDF) | **`MX25V1006F M1I`** | `1 Mbit` (`128 KB`) | **`2.3–3.6V`**（用 **`3.3V`**，禁 5V） | `8-SOP (150mil)` **窄体** | **`C2 20 11`** | **左下角凹坑**（紧邻丝印框左下圆圈；右侧亮白点**不是** Pin 1） |
| **`SPI_ROM1`** (BIOS) | [BIOSROM.jpg](BIOSROM.jpg) / [MX25U12872FM2I02.PDF](MX25U12872FM2I02.PDF) | **`MX25U12872F M2I02`** | `128 Mbit` (`16 MB`) | **`1.65–2.0V`**（**⚠️ 必须 `1.8V` 转接板！严禁直连 `3.3V`！**） | `8-SOP (200mil)` **宽体** | **`C2 25 38`** | **左下角凹坑**（`QE=1` 永久固定开启） |

- **重要结论**：`ECROM1` 是**独立外置 8 脚 SPI Flash**（位于 `ECIO128`/`IT8638E` 与 `CR2032` 之间），**标准 CH347 / CH341A 配窄体 SOIC-8 夹子 + `3.3V` 即可直接完整读取、刷写和救砖**。

---

## 2. 已完成的全部关键工作

### 2.1 文档与逆向结论
- [docs/REVERSE_ENGINEERING.md](docs/REVERSE_ENGINEERING.md)：`IT8638E` Super I/O LDN、`HWM1` 隐藏风扇转速、`PMC2[0x30]` 官方手动接管掩码（现有 Windows 插件已验证零竞争控制全部 6 把风扇）。
- [docs/UEFI_EC_FAN_CURVE_PLAN.md](docs/UEFI_EC_FAN_CURVE_PLAN.md)：UEFI/EC 整体架构与待办清单（含 BIOS 安全机制、AMD PSP 检查、11 套热管理表）。
- [docs/UEFI_EC_PROTOCOL.md](docs/UEFI_EC_PROTOCOL.md)：完整静态逆向与 **`O4MF` v1** 协议规范，已实测确认：
  - **`O4MCT1FA.BIN` `0x127FF = 0x39` 不是校验和**：全 40 个槽位比对证实其为 BCD 槽位编号占位字节（Slot `0x27` = 十进制 `39`），EC `0x5C1F` → `0x2FE5`（SMFI）读取时**无校验**。
  - **🆕 `0xFFFE..0xFFFF` 是 16 位大端字节累加和校验（2026-12-31 修正）**：此前误将 `1FA` 的 `0xFFF9..0xFFFF` 当作字符串 `AO4MCBX`。双版本对比证实 `0xFFF8` 为次版本号（`0x1D`/`0x1F`），`0xFFF9..0xFFFD` 为 `"AO4MC"`，而 `0xFFFE..0xFFFF` 为 `0x00000..0x127FF`（`0xFFFE..0xFFFF` 先置 `0xFF, 0xFF`）的 16 位大端累加和：`1DA = 0x02F7`、`1FA = 0x4258`（巧合 ASCII `"BX"`）。EC 运行期本身不读取该字段，但打补丁时**应同步重算写回**。
  - **🆕 实机 `O4MCT1DA` 已备份并与 `O4MCT1FA.BIN` 完成全量对比（2026-12-31）**：
    - 备份路径：`origin_backup/O4MCT1DA_backup.bin`（`131,072 B`，SHA-256 `0a12740f8abf8a463856ee29d11e739f08b98ecf94d8978a14a0513c69a52b20`），尾部 `0x12800..0x1FFFF` 全为 `0x00`。
    - **`0x10000..0x127FF`（40 槽位/11 套热管理表）0 字节差异**；3 张风扇 LUT、风扇输出与闭环逻辑、`SMFI` 读取、`PMC2` 分发、`Flash stub`（`0xFE00`）全部逻辑一致。
    - `1FA` 多出的 `523 B` 仅包含 4 处改动：冷启动外设初始化（`+344 B`）、刷写后 `0x220F=0xFC` 触发的看门狗硬复位（`+64 B`）、状态机配对标志 `0x226A`、以及防止提前清掉 `0x220F`/`0x2C00..0x2C04` 的 `0x0465` 守卫（5×`+6 B`），**不涉及任何散热/风扇逻辑**。
    - `1DA` 对应关键地址：`0x5822: LCALL 0x4244`（唯一挂钩点）、LUT `0xCC63/0xCCC8/0xCD2D`、空闲区 `0xD9A6..0xFDFF`（`9,306 B`）、`PMC2[0x75..0x80]` 与 `PMC1[0x9621..0x96FF]` 依然静态空闲、`SP = 0xC0`。详见 [docs/UEFI_EC_PROTOCOL.md](docs/UEFI_EC_PROTOCOL.md#5-实机-o4mct1da-与官网-o4mct1fabin-全量对比2026-12-31)。
  - **`PMC2`（`0x9500..0x95FF`）**：`Cmd 0x80/0x81` 全 256 B 无过滤无写保护；合并直接+间接访问后共 **73 B / 12 段**空闲，最大连续 **`0x75..0x80`（12 B）**。
  - **实机管理员 PawnIO 只读探测（2026-12-29）**：确认 `PMC2[0x75..0x80]` **实时全为 `00` 且 1 秒无变化**（备用段 `0x8E..0x98`、`0xD2..0xDA`、`0xEA..0xF3` 同样全 `00` 稳定）；`PMC1` (`0x0062/0x0066`) 被 PawnIO 拒绝访问（`0x80070005`），故主机端协议只走 `PMC2[0x75..0x80]`。
  - **唯一最佳 EC 挂钩点**：`0x597A: LCALL 0x439C`（全固件唯一调用者，位于 `0x5942`，仅由 `0xB223` 调用）；`0xDC00..0xEFFF` 全为 `0xFF`；`SP` 初始化为 `0xC0`（可用栈 63 B）；`0x9660..0x96FF`（160 B）在 `O4MCT1FA.BIN` 中 0 引用。

### 2.2 协议原型与真实 8051 补丁（均已改为相对路径，可移植）
- [tools/fan_curve_proto.py](tools/fan_curve_proto.py)：`O4MF` v1 参考编解码 + 模拟器 + 单测（**8/8 通过**）。
  - 运行：`python tools/fan_curve_proto.py --test`
- [tools/o4mf_ec_patch.py](tools/o4mf_ec_patch.py)：紧凑 MCS-51 汇编器 + 8051 仿真器 + 128 KB 镜像构建器（默认 `--target 1da`，兼容 `--target 1fa`）：
  - EC v2 补丁体积：**`2,326 B`**（`@ 0xDC00..0xE515`，`0xD9A6..0xFDFF` 仍剩 `6,378 B`）
  - 双挂钩：`0x5822: LCALL 0x4244 → LCALL 0xDC00`（`~520 ms` 调速 + anti-windup + 精确 `GET_INFO(2)`）+ `0x05C6: LCALL 0xB050 → LCALL 0xE4D6`（`~5 ms` 邮箱极速轮询）
  - 自动重算 `0xFFFE..0xFFFF` 16 位大端校验和（`0x02F7 → 0x10DB`），严格保留 `0x12800..0x1FFFF` 全 `0x00`
  - 新增 **`anti_windup_manual`**：手动接管期间同步 `0x9077..0x9079` 跟踪 `PMC2[0x19..0x1B]`，实测彻底根治脱管/关机风扇飙满
  - 单测：`1da` **7/7 通过**、`1fa` **7/7 通过**（含 `PING`、`GET_INFO`、CRC-8、EMA、线性/阶梯插值、毛刺保持、降温滞后、斜率限幅、`anti-windup`、高温覆盖、`DISABLE` 回退、校验和与 128 KB 完整性）
  - 构建：`python tools/o4mf_ec_patch.py --target 1da --test --build-image build/O4MCT1DA_o4mf_v2.bin`
- [tools/ec_softflash_linux.py](tools/ec_softflash_linux.py)：基于联想官方 `PMC1 0xDC → 0xFE00`（Scratch SRAM）的 Ubuntu 实时在线 EC 软刷工具（仅擦写变更 4 KB 扇区 + 全片 128 KB SHA-256 校验；实测 4 扇区 `0.59s` 刷完，**软刷后需断电冷启 EC 一次**）。
- [tools/verify_o4mf_linux.py](tools/verify_o4mf_linux.py)：Ubuntu 22.04 Live USB 零依赖实机验证脚本（`PING` / `GET_INFO` / `--test-antiwindup` / `--test-curve`）。
- [tools/dis8051.py](tools/dis8051.py)：定制 8051 反汇编器（相对路径）。

### 2.3 实机验证结论（2026-12-31，Ubuntu 22.04）
- **EC v2 冷启动验证全部通过**（详表见 [docs/UEFI_EC_PROTOCOL.md](docs/UEFI_EC_PROTOCOL.md#6-实机刷写ec-v2-双挂钩优化与在线软刷验证2026-12-31)）：
  - `PING` 延迟 **`14.2~22.3 ms`**（较 v1 `520 ms` 提速 **~35×**）；
  - 64 B 上传 + 回读 + `COMMIT`（34 命令）**`510.5 ms`**（较 v1 `17.7 s` 提速 **~35×**）；
  - `anti-windup` 保持期精确 `[50, 100, 20]`，释放后 `49→44%` / `21→26%` 平滑过渡（**零飙速**）；
  - `O4MF` 曲线实时命中 `[62, 44, 44]`（`raw_T4=24°C`，`CPU 1603→2812 RPM`），`DISABLE` 平滑回退。
- **AMD PSB 实机熔丝核查（`Ryzen 7 5800`）**：
  - 更正旧文档：`O4MKT2EA.ROM` 的 Vermeer 目录（`BHD_3 @ 0x4A9000` / `BL2_3 @ 0xA01000`）**含真实公钥与 512 B RTM 签名**（覆盖 `0x0CEFFE0..0x0FFFFFF`）；
  - **实机 SMN 只读核验**（`00:00.0` 双路 `0x60/0x64`、`0xB8/0xBC`）：`0x03810994 = 0x00001000`（`bit 24 = 0`, `VENDOR_ID = 0x00`），`0x03810998 = 0x5000C07A`（`bit 0 = 0`）→ **确认 CPU 未熔断 AMD PSB**（正式改写 `SPI_ROM1` 前仍需 `1.8V` 转接板 3 份 `16 MB` 备份 + `1 B` 空闲区点亮验证）。

### 2.3 UEFI GOP 图形界面（1:1 复刻两张实拍风格，已过 QEMU/OVMF）
- [uefi/o4mf_protocol.h](uefi/o4mf_protocol.h) + [uefi/test_o4mf_c.c](uefi/test_o4mf_c.c)：C11 协议头文件（`sizeof=64, crc8=0xFC`），WSL2 下 `gcc` / `clang` `-Wall -Wextra -Werror` 双通过。
- [uefi/O4MFanCurveEditor.c](uefi/O4MFanCurveEditor.c) + [uefi/O4MFanCurveEditor.inf](uefi/O4MFanCurveEditor.inf)：EDK2 版骨架。
- [tools/gen_oem_theme.py](tools/gen_oem_theme.py)：只读从 `O4MKT2EA.ROM` 提取原厂壁纸、白/蓝 `LEGION` 标志、4 档散热图标、`CPU/GPU/Info/SN` 图标、7 枚侧栏双态图标、下拉箭头/单选点，并生成微软雅黑（`msyh.ttc`）ASCII + 中文子集字库（`247` 字形）→ `uefi/build/oem_assets.h`。
- [uefi/o4mf_gop_app.c](uefi/o4mf_gop_app.c) + [uefi/Makefile](uefi/Makefile)：零依赖独立 `PE32+` UEFI 应用，已编译为 `uefi/build/BOOTX64.EFI`（`~830 KB`）与 `uefi/build/esp.img`（`40 MB` FAT32），在 **QEMU + OVMF (`1280×800`)** 验证了两页切换与 NVRAM 跨冷重启持久化：
  - 主页（对应 [bios_real_page1_home.jpg](docs/refs/bios_real_page1_home.jpg)）：[uefi/build/ovmf_real_p1_home.png](uefi/build/ovmf_real_p1_home.png)
  - 浅底 `主菜单`（对应 [bios_real_page2_main.jpg](docs/refs/bios_real_page2_main.jpg)）：[uefi/build/ovmf_real_p2_main.png](uefi/build/ovmf_real_p2_main.png)
  - 浅底 `高级菜单 / 自定义风扇曲线`：[uefi/build/ovmf_real_p2_fancurve.png](uefi/build/ovmf_real_p2_fancurve.png)
  - *注*：原厂 `O4MKT2EA.ROM` 无法直接用 QEMU `q35` 启动（实测报错 `combined size of system firmware exceeds 8388608 bytes`，且依赖 AMD PSP/AGESA/`IT8638E`）。

---

## 3. 新电脑上的环境需求（可选）

- **仅做分析/单测**：只需 Python 3。
- **重建 `BOOTX64.EFI` 与 QEMU/OVMF 调试**（WSL2 Debian/Ubuntu）：
  ```bash
  sudo apt update && sudo apt install -y --no-install-recommends \
    sdcc qemu-system-x86 ovmf nasm gcc-mingw-w64-x86-64 gnu-efi dosfstools mtools python3-pil
  cd uefi && make all test-c build/esp.img
  ```
  *提示*：在 Linux/WSL2 下若无 `C:\Windows\Fonts\msyh.ttc`，`gen_oem_theme.py` 会回退到 `DejaVuSans.ttf`（英文正常，中文需安装 CJK 字体如 `fonts-noto-cjk` 或拷贝 `msyh.ttc`）。当前目录已带预生成的 `uefi/build/oem_assets.h` 与 `BOOTX64.EFI`，直接用即可。

---

## 4. 下一步建议（按优先级）

1. **✅ 已完成：EC v2（双挂钩 + `anti-windup` + 在线软刷）实机验证 + AMD PSB 熔丝核查**
   - 备份位于 `origin_backup/O4MCT1DA_backup.bin`（`128 KB`，SHA-256 `0a12740f...a52b20`）。
   - 当前实机已运行 EC v2（`SHA-256: a4c4e8b0...bd5a4f7`），`PING ~14.4 ms`、64 B 上传 `~510 ms`、`anti-windup` 与 `O4MF` 曲线均已冷启验证通过。
2. **下一步可选**：
   - **零刷 BIOS 方案**：将 [uefi/o4mf_gop_app.c](uefi/o4mf_gop_app.c) 的 `o4mf_cmd` 超时调至 `>= 500 ms`（兼容 v1/v2 可设 `2000 ms`），重编 `BOOTX64.EFI` 放入 ESP 分区即可实机调曲线；
   - **改写 `SPI_ROM1`（`MX25U12872F`）**：**必须接 `1.8V` 转接板**（禁 `3.3V`！），确认 JEDEC `C2 25 38`，连读 3 份 `16 MB` 备份 → 先改 `0x0EEFFFF` 1 B 验证点亮 → 再注入 UEFI 模块。
3. **隐私提醒**：本仓库 `.gitignore` 已忽略 `O4MJY2EUSA/`、`origin_backup/`、`build/`、`uefi/build/`、`libs/`、`SNANDer/`、`编程器/`、`docs/refs/` 及 `*.PDF`/`*.jpg`/`*.bin`/`*.rom`/`*.efi`/`*.img`，**请勿强行 `git add -f` 提交任何官方固件、实机备份、个人序列号照片或提取资源**。

---

## 5. 给新电脑 Agent 的一键开场指令（直接复制）

> 请先阅读根目录 `HANDOFF.md`、`docs/UEFI_EC_PROTOCOL.md` 和 `docs/UEFI_EC_FAN_CURVE_PLAN.md`。先帮我跑一下 `python tools/fan_curve_proto.py --test` 和 `python tools/o4mf_ec_patch.py --test` 确认环境正常；然后【此处贴上你用 CH347 读出的 `O4MCT1DA` 备份文件路径，或说明下一步想做什么】。
