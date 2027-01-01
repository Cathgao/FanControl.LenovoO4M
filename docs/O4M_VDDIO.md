# 3716 · O4MKT2EA 内存电压调查

## 当前结论

[定制版主 BIOS](O4MF_BIOS.md) 仅以只读方式保留 VDDIO 与 VTT 数值显示，并隐藏了对应的电压开关与输入框；原有 NVRAM 设置及启动时的 SMBus 代码保持不变。

这台机器的 Ryzen Master 显示 VDDIO 为 `0`，当前只能将其视为无效读数。UEFI 中虽然存在调压控件和 SMBus 访问逻辑，但没有证据表明 3716 主板上的内存供电控制器能够响应这些命令。**不能用 BIOS 显示的 `1200 mV` 或 VTT `600 mV` 证明硬件通信成功。**

以下分析依据 `O4MKT2EA` 的 `AodPei` 代码，未对运行中的主板执行 SMBus 试写或调压实验。

## 两条读数路径

- 在 `AOD_SETUP` 的两条 NVAR 记录链末端，`0x13D` 均为 `1`（允许显示 Onboard Voltage Controls）。VDDIO 控制与幅度（`0xC2`、`0xC3`）均为 `0`，`0xC7` 保存 `1200 mV`；VTT 控制与数值（`0xD4`、`0xD5`）均为 `0`，`0xD9` 保存 `600 mV`。这些均为留存字段，不能替代实测。
- `AodSetupDxe` 通过固件 PCD 协议读取两个 16 位值（`0x187` 与 `0x27A`）并填充上述显示字段。参考 [EDK II PCD 协议定义](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/Protocol/Pcd.h)。
- 系统侧 AMD AOD SSDT 包含独立的 `VDIO` 与 `VMTT` 数据字段，AML 将其复制到返回缓冲区。未跟踪 Ryzen Master 的具体取值流程前，不能断定 `0` 出现在驱动、固件还是应用层。AMD 亦说明 Ryzen Master 内存超频支持依赖主板 BIOS，参见 [AMD Ryzen Master 指南第 34 页](https://download.amd.com/documents/ryzen-master-quick-reference-guide.pdf#page=34)。

## 为何 1200 / 600 不能证明调压有效

主 BIOS `0xEF2100` 处为 zlib 数据流，解压后 `0x20` 起是 PEI 固件卷。以下偏移均相对 `AodPei` 的 **FFS 文件起点**（非芯片地址），该文件 SHA-256 为 `fc1c165f6f2ba7930dd6290d3b61d4296a9373e93b56d0230af678c5b655391b`。

1. `0x151` 入口读取配置后，在 `0x1A5` 与 `0x1B2` 依次调用 VDDIO、VTT 处理函数；`0xE03` 与 `0xE55` 使用 SMBus2 PPI 实例 1 的单字节操作。接口与操作号参考 [EDK II SMBus2](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/Ppi/Smbus2.h) 及 [SMBus 操作枚举](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/IndustryStandard/SmBus.h)。
2. `0xEA7` 的 VDDIO 路径访问 7 位地址 `0x30`、命令 `0xF8`。最终读回字节在 `0xF25` 清零，`0xF30` 调用读取后按符号和幅度以 `1200 mV` 为基准、每档 `3 mV` 换算，`0xF57` 写入配置副本并更新 PCD `0x187`。由于计算前未校验读取是否成功，若读取失败且缓冲区仍为零，结果仍会是 `1200 mV`。
3. `0xF79` 的 VTT 路径访问 7 位地址 `0x2C`、命令 `0`。读取结果为零时改用 `128`，按 `VDDIO × 系数 ÷ 256` 计算并更新 PCD `0x27A`。因此上一步得到 `1200 mV` 时，这里会自然算出 `600 mV`。
4. 以上地址仅用于代码识别与被动分析，不能据此推断板上器件型号或 OS 总线编号；切勿盲扫或试写。

## 实机照片与供电控制器

主板照片中 DIMM 旁 `U10` 丝印为 `J7 8A` 与 `E46`，封装与标记与 **Richtek RT8207MZQW** 高度吻合。该芯片通过 FB 反馈分压设定 DDR4 输出，引脚无 SMBus 接口，参见 [Richtek 数据手册第 2 页丝印与引脚](https://www.richtek.com/content/dam/richtek/data/en/resources/product-specifications/rt82/rt8207l-rt8207m/product-data-sheets/pdf/DS8207LM-08.pdf#page=2) 与 [图 3 反馈网络](https://www.richtek.com/content/dam/richtek/data/en/resources/product-specifications/rt82/rt8207l-rt8207m/product-data-sheets/pdf/DS8207LM-08.pdf#page=5)。

因此 AMD 的 SMBus 调压命令无法直接控制该芯片。仅凭照片无法排除板上另有可编程反馈器件，但在核对反馈网络并确认存在外部控制器前，建议保持调压入口隐藏、不尝试软件改压。
