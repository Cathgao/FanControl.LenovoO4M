# Legion T5-26AMR5 主 BIOS 使用指南

适用于 3716 主板、Ryzen 7 5800 和 O4MKT2EA V9。已通过整片读回校验，实机确认可用。风扇控制需要支持 [O4MF 协议](UEFI_EC_PROTOCOL.md) 的 O4MCT1DA EC v2。更新主 BIOS 不会更新 EC。

## 智能散热

按 F1 进入联想 BIOS，打开 **电源菜单 → 智能散热**。页面上方保留原厂“性能模式”下拉框。单击下方的 **自定义风扇曲线**，或选中后按 Enter，即可打开独立编辑器。按 Esc 关闭窗口并返回“智能散热”页。

**保存和恢复立即生效。** 退出 BIOS 时选择放弃更改，无法撤销编辑器里的 S 或 R 操作。

- **S 保存应用** 将曲线写入非易失性 UEFI 变量 `LenovoO4MFanCurve`，读回校验后再提交给 EC。看到“已保存并下发 EC 生效”表示两步都成功。Esc 关闭窗口时不会自动保存新调整。
- **完全断电后开机** 初期由 EC 原厂逻辑控制。驱动在 EndOfDxe 检查配置长度、属性、启用状态、参数和 CRC，验证 EC 协议后重新下发。若首次未成功，会在 ReadyToBoot 再尝试一次。这个过程不弹窗，也不需要启动 Windows。若两次都失败，冷启动时仍由原厂逻辑控制。
- **R 恢复默认** 删除已保存的变量并通知 EC 恢复原厂控制。清除包含该变量的 NVRAM 也会使下次开机无法恢复曲线。Windows 端的手动接管仍有优先权。

## 电源高级设置

按 F1 进入 **电源菜单 → 电源高级设置**。

- **SB 时钟调制 (SSC)** 可选关闭、打开或自动。关闭时隐藏调制百分比。六档调制范围为 −0.362% 至 −0.475%，控制 CG1_PLL。CPU 基准时钟的变化需另行测量。
- **AMD 超频** 使用简体中文菜单。请先阅读风险提示。选项取决于处理器和运行状态。
- **自动加速超频 (PBO)** 中的 **PBO 功耗与电流限制** 可查看 PPT、TDC 和 EDC。实际功耗需在相同负载下核对处理器遥测。
- **手动 CPU 超频** 的频率或电压为 0 时，固件跳过对应的手动覆盖。这里显示的是设置值，无需填入实时读数。
- **主板电压信息** 只显示 VDDIO 和 VTT。1200 mV 和 600 mV 可能来自默认值。隐藏调节入口不会清除已保存的配置。详见[供电分析](O4M_VDDIO.md)。

## 内存时序

在 **AMD 超频 → 内存时序与总线频率 (FCLK) → DDR 频率与时序 → 内存时序设置** 中，时序下拉框和数值框均使用十进制。1800 MHz 对应 DDR4-3600。

| 参数 | 本机配置示例（周期） |
| --- | ---: |
| tCL | 20 |
| tRCDRD、tRCDWR、tRP | 21 |
| tRAS | 47 |
| tRC | 68 |

例如，目标为 68 个周期时，直接输入 68。请在系统内单独核实内存训练后的实际值。

## 固件区域与恢复

主 BIOS 区域长度为 `0x390000`，范围为 `0xB60000–0xEEFFFF`。**禁止将区域文件从零地址整片写入或写入 EC。** 仓库不含固件或设备备份。

区域 SHA-256 为 `0c47fc2fb476e7031a025b9cb42e35d1c3385e4a8a155cd66708638a70fa4825`。

在仓库根目录打开 PowerShell。准备两份独立读取、内容一致的 16 MiB 主 BIOS 备份和通过校验的目标区域文件。输入实际路径，输出文件须尚不存在。若已运行 V9，无需再次合并。工具只接受匹配的升级基线。

```powershell
$first = Read-Host "第一次整片读取的文件路径"
$second = Read-Host "第二次整片读取的文件路径"
$region = Read-Host "目标区域文件路径"
$output = Read-Host "合并后的整片输出路径"
python tools/o4mf_merge_dump.py v9 $first $second $output --region $region
```

命令仅生成文件。写入后、上电前，独立读回整片并与合并目标逐字节核对。如需恢复，使用这台设备写入前确认一致的整片备份。整片恢复也会恢复备份时的变量。

## 开发验证

Windows 构建需要 GNU Make 4.3 或更新版本、MinGW-w64 GCC、Python 3、Pillow 和中文字体。生成 ROM 还需要 GCC 同目录的 `liblzma-5.dll`（liblzma 5.4 或更新版本）。在仓库根目录运行，输入工具支持的 16 MiB 基线和未占用的区域输出路径。每步成功后再继续。

```powershell
$base = Read-Host "基线整片备份路径"
$region = Read-Host "新区域文件输出路径"
python tools/o4mf_aod_zh.py $base $region
python tools/o4mf_aod_zh.py $base $region --verify
mingw32-make -C uefi PYTHON=python test-inline
python tools/test_o4mf_aod_zh.py $base --region $region
```

已检查两套驱动的 27 个表单、两种语言各 472 个字符串位置、461 个时序选项、12 个手动数值框、只读条件和原有程序逻辑。已检查字形栅格化、写入前后区域离线合并与还原、风扇编辑器四种分辨率的模拟回归。数字格式和只读标志参见 [EDK II 的 IFR 定义](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/Uefi/UefiInternalFormRepresentation.h)。

## 复测清单

1. 按 F1 直接进入联想 BIOS。进入电源菜单的“智能散热”后不应自动弹窗。
2. 确认性能模式在原位展开，选择模式后打开曲线窗口，Esc 返回时检查模式选择是否保留。
3. 分别用鼠标单击和键盘 Enter 打开曲线，每次只出现一个独立窗口。关闭后应仍停在智能散热页。
4. 保存曲线后，可在 Linux 下用 `sudo python3 tools/verify_o4mf_linux.py --expect custom` 记录 EC 的活动配置哈希。完全断电后直接启动 Linux，避免启动其他风扇控制程序，再次读取并比对哈希。恢复默认后可用 `--expect stock` 确认原厂控制。

F10 保存后的内存训练、PBO 和 SSC 的实际效果，以及完全断电后风扇曲线的自动恢复，仍需分别验证。
