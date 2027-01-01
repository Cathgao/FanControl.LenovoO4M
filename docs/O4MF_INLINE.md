# 26AMR5 · UEFI 自定义风扇曲线

按 F1 进入联想 BIOS，打开 **电源菜单 → 智能散热**。页面上方保留原厂“性能模式”下拉框。单击下方的 **自定义风扇曲线**，或选中后按 Enter，即可打开独立编辑器。按 Esc 关闭窗口并返回“智能散热”页。

实测平台为 Legion T5-26AMR5、主板 3716、BIOS `O4MKT2EA`、支持 [O4MF 协议](UEFI_EC_PROTOCOL.md) 的 `O4MCT1DA` 补丁版 EC。安装主 BIOS 驱动不会更新 EC。

## 保存与断电恢复

- **S 保存应用** 将曲线写入非易失性 UEFI 变量 `LenovoO4MFanCurve`，读回校验后再提交给 EC。看到“已保存并下发 EC 生效”表示两步都成功。Esc 关闭窗口时不会自动保存新调整。
- **完全断电后开机** 初期由 EC 原厂逻辑控制。驱动在 EndOfDxe 检查配置长度、属性、启用状态、参数和 CRC，验证 EC 协议后重新下发。若首次未成功，会在 ReadyToBoot 再尝试一次。这个过程不弹窗，也不需要启动 Windows。若两次都失败，冷启动时仍由原厂逻辑控制。
- **R 恢复默认** 删除已保存的变量并通知 EC 恢复原厂控制。清除包含该变量的 NVRAM 也会使下次开机无法恢复曲线。Windows 端的手动接管仍有优先权。

## 构建与离线验证

Windows 构建需要 GNU Make 4.3 或更新版本、MinGW-w64 GCC、Python 3、Pillow 和中文字体。生成 ROM 还需要 GCC 同目录的 `liblzma-5.dll`（liblzma 5.4 或更新版本）。在仓库根目录运行以下命令可构建并测试 UEFI 驱动，无需连接编程器。

```powershell
mingw32-make -C uefi PYTHON=python test-inline
```

驱动输出到 `uefi/build/O4MFInlineDxe.efi`。生成主 BIOS 镜像时，请将 `$stock` 指向目标机器的 16 MiB 原厂备份。构建工具会核对原厂固件卷哈希并拒绝覆盖已有输出。

```powershell
New-Item -ItemType Directory -Force build | Out-Null
$stock = "origin_backup/SPI_ROM1_read1.bin"
$candidate = "build/O4MKT2EA-O4MF-inline.bin"
python tools/o4mf_rom.py --inline $stock $candidate
python tools/o4mf_rom.py --inline $stock $candidate --verify
python tools/test_o4mf_inline.py $candidate
```

ROM 校验会检查所有原厂固件文件、字体和菜单结构。去掉新增的操作项后，原厂表单字节码完全一致。集成测试从候选镜像提取实际表单，模拟事件、键鼠、显卡和 EC，在四种分辨率下验证预加载、单次弹窗、拖动、保存、Esc 和重新打开。

最后一项测试要求候选镜像的修改区与实测镜像的 SHA-256 一致。编译器、字体或压缩库变化可能产生不同的镜像。备份、机器专属数据和固件文件均不随源码提供。刷写时应保留目标机器当前的变量和设备信息，避免用过期备份或其他机器的镜像覆盖整片芯片。

## 验证结果

- **实机** 已确认 BIOS 菜单和编辑器工作正常。CH347F 整片读回与预期镜像逐字节一致。实测镜像中 `0xB60000–0xEEFFFF` 区域的 SHA-256 为 `277b287e0cf54e35834557a32d3222402d12730555eeeeed20448ae08246fcd8`。
- **模拟断电** 测试保留已保存的变量并清空 EC 运行状态，覆盖正常恢复、EC 延迟就绪和 CRC 错误三种情况。尚未独立验证实机完全断电后的恢复行为。

## 复测清单

1. 按 F1 直接进入联想 BIOS。进入电源菜单的“智能散热”后不应自动弹窗。
2. 确认性能模式在原位展开，选择模式后打开曲线窗口，Esc 返回时检查模式选择是否保留。
3. 分别用鼠标单击和键盘 Enter 打开曲线，每次只出现一个独立窗口。关闭后应仍停在智能散热页。
4. 保存曲线后，可在 Linux 下用 `sudo python3 tools/verify_o4mf_linux.py --expect custom` 记录 EC 的活动配置哈希。完全断电后直接启动 Linux，避免启动其他风扇控制程序，再次读取并比对哈希。恢复默认后可用 `--expect stock` 确认原厂控制。
