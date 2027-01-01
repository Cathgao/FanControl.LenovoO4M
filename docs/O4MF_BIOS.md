# Legion T5-26AMR5 主 BIOS 使用指南

适用于 3716 主板、Ryzen 7 5800 与定制版 `O4MKT2EA` 主 BIOS。风扇曲线功能需要配合支持 [O4MF 协议](UEFI_EC_PROTOCOL.md) 的 EC 补丁使用；更新主 BIOS 不会同步更新 EC。

## 智能散热

按 `F1` 进入联想 BIOS，打开 **电源菜单 → 智能散热**：

- 页面上方保留原厂 **性能模式** 下拉框，原位展开切换。
- 单击下方 **自定义风扇曲线**，或选中后按 `Enter`，即可打开独立透明 RGBA 图形编辑器；按 `Esc` 关闭窗口并返回智能散热页。

**保存和恢复立即生效。** 退出 BIOS 时选择放弃更改，无法撤销编辑器内已执行的 `S` 或 `R` 操作。

- **`S` 保存应用**：将 64 字节曲线配置写入非易失性 UEFI 变量 `LenovoO4MFanCurve`，读回校验后再提交给 EC。提示 **“已保存并下发 EC 生效”** 表示两步均成功。仅按 `Esc` 退出不会自动保存未提交的修改。
- **完全断电冷启动**：上电初期由 EC 原厂逻辑控温。DXE 驱动在 `EndOfDxe` 读取并校验 `LenovoO4MFanCurve`（长度、属性、启用位、参数范围与 CRC-8）及 EC 协议，通过后自动下发曲线；若首次未成功（如 `PMC2` 尚未就绪），会在 `ReadyToBoot` 重试一次。全过程静默执行，不依赖 Windows。
- **`R` 恢复默认**：重置编辑模板、删除已保存的 `LenovoO4MFanCurve` 变量，并向 EC 发送 `DISABLE` 交回原厂逻辑。清除包含该变量的 NVRAM 也会取消下次开机自动下发。
- **优先级**：Windows 端 [FanControl 插件](../README.md) 通过 `PMC2[0x30]` 进行的手动接管始终高于 UEFI/EC 曲线。

## 电源高级设置

按 `F1` 进入 **电源菜单 → 电源高级设置**：

- **SB 时钟调制 (SSC)**：可选关闭、打开或自动；关闭时自动隐藏调制百分比。六档调制范围为 `−0.362%` 至 `−0.475%`，控制 `CG1_PLL`（CPU 基准时钟的实际变化需另行测量）。
- **AMD 超频**：完整简体中文菜单。请先阅读风险提示；实际可用项取决于处理器与运行状态。
- **自动加速超频 (PBO)**：在 **PBO 功耗与电流限制** 中可查看/配置 PPT、TDC 与 EDC。实际功耗需在相同负载下核对处理器遥测。
- **手动 CPU 超频**：频率或电压为 `0` 时，固件跳过对应的手动覆盖。显示内容为配置值而非实时传感器读数。
- **主板电压信息**：仅以只读方式显示 VDDIO 与 VTT（`1200 mV` / `600 mV` 可能来自默认值），隐藏了电压开关与输入框，不清除原有已保存字段。详见 [VDDIO 供电调查](O4M_VDDIO.md)。

## 内存时序

在 **AMD 超频 → 内存时序与总线频率 (FCLK) → DDR 频率与时序 → 内存时序设置** 中，所有时序下拉框与数值框均使用**十进制**显示与输入。`1800 MHz` 对应 `DDR4-3600`。

| 参数 | 配置示例（周期） |
| --- | ---: |
| `tCL` | `20` |
| `tRCDRD`、`tRCDWR`、`tRP` | `21` |
| `tRAS` | `47` |
| `tRC` | `68` |

例如目标为 68 个周期时，直接输入 `68`。F10 保存重启后请在系统内核实实际训练结果。

## 固件区域与恢复

- 主 BIOS 目标区域范围：`0xB60000–0xEEFFFF`（长度 `0x390000`）。
- 目标区域 SHA-256：`0c47fc2fb476e7031a025b9cb42e35d1c3385e4a8a155cd66708638a70fa4825`。
- **严禁**将 `0x390000` 区域文件从 `0x0` 地址整片写入，或写入 EC 芯片。仓库不含任何固件镜像或本机备份。

在仓库根目录打开 PowerShell，准备两份独立读取且内容一致的 `16 MiB` 主 BIOS 备份，以及通过校验的目标区域文件。输出路径须尚不存在：

```powershell
$first = Read-Host "第一次整片读取的文件路径"
$second = Read-Host "第二次整片读取的文件路径"
$region = Read-Host "目标区域文件路径"
$output = Read-Host "合并后的整片输出路径"
python tools/o4mf_merge_dump.py v9 $first $second $output --region $region
```

> 注：命令行中的 `v9` 为 `tools/o4mf_merge_dump.py` 内置的目标区域校验标识，仅用于锁定上述 SHA-256。

该命令只生成本地合并文件，不会访问硬件。写入后、上电前，请独立读回整片并与合并文件逐字节核对。如需回退，请刷回本机写入前确认一致的整片备份（会一并恢复备份时的 NVRAM 变量）。

## 开发验证

Windows 构建需要 GNU Make 4.3+、MinGW-w64 GCC、Python 3、Pillow 及中文字体；打包 ROM 另需 GCC 同目录的 `liblzma-5.dll`（liblzma 5.4+）。

在仓库根目录执行（每步通过后再继续）：

```powershell
$base = Read-Host "基线整片备份路径"
$region = Read-Host "新区域文件输出路径"
python tools/o4mf_aod_zh.py $base $region
python tools/o4mf_aod_zh.py $base $region --verify
mingw32-make -C uefi PYTHON=python test-inline
python tools/test_o4mf_aod_zh.py $base --region $region
```

验证覆盖两套 AMD AOD 驱动（共 639 个 FFS 文件中仅两套驱动与字体变更，636 个保持不变）、中英双语各 472 个字符串位置、244 处 IFR 引用、十进制数值格式、电压只读/隐藏条件、`16 / 24 / 40 px` 字形栅格化，以及风扇曲线编辑器在多种分辨率下的离线模拟回归。数值格式与只读标志定义参见 [EDK II IFR 规范](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/Uefi/UefiInternalFormRepresentation.h)。

## 实机核对清单

1. 按 `F1` 直接进入联想 BIOS；进入 **电源菜单 → 智能散热** 时不应自动弹窗。
2. 确认性能模式在原位展开；切换模式后打开曲线编辑器，按 `Esc` 返回时确认模式选择保持不变。
3. 分别用鼠标单击与键盘 `Enter` 打开曲线编辑器，每次仅弹出一个窗口；关闭后仍停留在智能散热页。
4. 保存曲线后，在 Linux 下运行 `sudo python3 tools/verify_o4mf_linux.py --expect custom` 记录 EC 活动配置 SHA-256；完全断电后直接启动 Linux（避免其他风扇控制程序介入）再次读取并比对哈希。恢复默认后使用 `--expect stock` 确认已交回原厂控制。
5. F10 保存后的内存训练、PBO 与 SSC 实际效果需在系统内结合硬件遥测核对。
