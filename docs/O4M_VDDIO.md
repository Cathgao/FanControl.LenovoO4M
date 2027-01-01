# 3716 · O4MKT2EA 内存电压调查

## 当前结论

[V9](O4MF_BIOS.md) 保留只读值并隐藏两个电压开关和输入框。原有设置及启动时的 SMBus 逻辑保持不变。

这台机器的 Ryzen Master 显示 VDDIO 为 0。当前只能把该数值视为无效读数。UEFI 中有调压控件和对外部总线的访问代码，但没有证据证明 3716 主板的调压器能接收这些命令。**不能用 BIOS 显示的 1200 mV 或 VTT 600 mV 证明硬件通信成功。**

以下分析依据 O4MKT2EA 的 AodPei 代码。未对运行中的主板进行 SMBus 试写或电压实验。

## 两条读数路径

- 在 AOD_SETUP 的两条 NVAR 记录链末端，0x13D 都是 1，允许显示 Onboard Voltage Controls。VDDIO 控制和幅度（0xC2、0xC3）均为 0，0xC7 保存 1200 mV。VTT 控制和数值（0xD4、0xD5）均为 0，0xD9 保存 600 mV。这些是刷写前留存的字段，不能代替新启动的测量。
- AodSetupDxe 通过固件的 PCD 协议读取两个 16 位值（0x187 和 0x27A）并填充上述电压显示字段。参考 [EDK II 的 PCD 接口定义](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/Protocol/Pcd.h)。
- 系统侧的 AMD AOD SSDT 有独立的 VDIO 和 VMTT 数据字段，AML 会将它们复制到返回缓冲区。没有跟踪 Ryzen Master 的具体版本及其实际取值过程，不能断定 0 出现在驱动、固件还是应用层。AMD 说明 Ryzen Master 内存超频支持依赖主板 BIOS。[AMD Ryzen Master 指南第 34 页](https://download.amd.com/documents/ryzen-master-quick-reference-guide.pdf#page=34)

## 为什么 1200 / 600 不能证明调压有效

主 BIOS 的 0xEF2100 处为 zlib 数据流，解压后 0x20 起是 PEI 固件卷。以下定位均相对 AodPei 的 **FFS 文件起点**，不是芯片地址。该文件的 SHA-256 为 `fc1c165f6f2ba7930dd6290d3b61d4296a9373e93b56d0230af678c5b655391b`。

1. 0x151 入口读取配置并处理设置，成功路径在 0x1A5 和 0x1B2 依次调用 VDDIO、VTT 处理函数。0xE03 和 0xE55 使用 SMBus2 PPI 实例 1 的单字节操作。协议和操作号依据 [EDK II SMBus2](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/Ppi/Smbus2.h) 和 [SMBus 操作枚举](https://raw.githubusercontent.com/tianocore/edk2/master/MdePkg/Include/IndustryStandard/SmBus.h) 核对。
2. 0xEA7 的 VDDIO 路径使用 7 位设备地址 0x30、命令 0xF8。用于最终读回的字节在 0xF25 清零，0xF30 调用读取。随后按符号和幅度换算，以 1200 mV 为基准，每档 3 mV。0xF57 写入配置副本，随后更新 PCD 0x187。该计算没有先确认最终读取成功。如果读取失败且缓冲区仍为零，计算结果仍为 1200 mV。
3. 0xF79 的 VTT 路径使用 7 位设备地址 0x2C、命令 0。读取结果为零时改用 128，按 VDDIO × 系数 ÷ 256 计算，再更新 PCD 0x27A。因此上一步得到 1200 mV 时，这里可以自然得到 600 mV。
4. 上述地址只用于识别代码和被动抓包，不能据此认定板上器件型号或操作系统总线编号。不要盲扫或试写。配置里保存了数值、返回了调节码、输出电压实际变化，是三个不同的验证结果。

## 实机照片与供电控制器

主板照片中 DIMM 旁 U10 丝印为 `J7 8A` 和 `E46`，封装和标记与 Richtek RT8207MZQW 高度吻合。该型号以 FB 反馈分压设置 DDR4 输出，芯片引脚中没有 SMBus 接口。参见 [Richtek 数据手册第 2 页的丝印与引脚](https://www.richtek.com/content/dam/richtek/data/en/resources/product-specifications/rt82/rt8207l-rt8207m/product-data-sheets/pdf/DS8207LM-08.pdf#page=2)及[图 3 的反馈网络](https://www.richtek.com/content/dam/richtek/data/en/resources/product-specifications/rt82/rt8207l-rt8207m/product-data-sheets/pdf/DS8207LM-08.pdf#page=5)。

因此 AMD 的 SMBus 调压命令无法直接控制该型号。仅凭照片无法确认板上是否另有可编程器件参与反馈。建议保持调节关闭，后续先核对反馈网络及是否存在外部控制器，再判断固件调压可行性。
