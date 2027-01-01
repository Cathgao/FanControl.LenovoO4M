# Legion T5-26AMR5 维护说明

本机主 BIOS 为 O4MKT2EA V9，EC 为 O4MCT1DA 加 O4MF v2 补丁。两颗芯片分别更新。EC 使用 O4MF v1 通信协议，协议版本与补丁版本独立。

- [主 BIOS 使用指南](docs/O4MF_BIOS.md) 包含智能散热、电源高级设置、中文 AMD 超频、十进制内存时序、固件恢复及测试。
- [电压分析](docs/O4M_VDDIO.md) 说明 VDDIO 和 VTT 只读值的局限。
- [EC 协议](docs/UEFI_EC_PROTOCOL.md) 和 [风扇控制原理](docs/REVERSE_ENGINEERING.md) 说明邮箱、曲线配置和 Windows 手动接管。

## 本机硬件

- **机型**：Lenovo Legion T5-26AMR5（拯救者 刃7000P-26AMR，MTM `90RC00BLCP`，主板 `3716`，AMD B550，`ITE IT8638E`）
- 主 BIOS 为 O4MKT2EA，实机 EC 为 O4MCT1DA。官方包另含 O4MCT1FA，更新主 BIOS 不会同步更新 EC。

| 位号 | 照片 | 型号 | 容量 | 工作电压 | 封装 | JEDEC ID (`9Fh`) | `Pin 1`（照片视角） |
|---|---|---|---|---|---|---|---|
| **`ECROM1`** (EC) | [ECROM.jpg](ECROM.jpg) | **`MX25V1006F M1I`** | `1 Mbit` (`128 KB`) | **`2.3–3.6V`**（用 **`3.3V`**，禁 5V） | `8-SOP (150mil)` **窄体** | **`C2 20 11`** | **左下角凹坑**（紧邻丝印框左下圆圈；右侧亮白点**不是** Pin 1） |
| **`SPI_ROM1`** (BIOS) | [BIOSROM.jpg](BIOSROM.jpg) | **`MX25U12872F M2I02`** | `128 Mbit` (`16 MB`) | **`1.65–2.0V`**（**⚠️ 必须 `1.8V` 转接板！严禁直连 `3.3V`！**） | `8-SOP (200mil)` **宽体** | **`C2 25 38`** | **左下角凹坑**（`QE=1` 永久固定开启） |

## 文件与恢复

分别保管主 BIOS 和 EC 的原始读片、写入前备份和校验记录。整片读片可能含设备专属信息，请勿上传或分发。

## 离线验证

主 BIOS 构建与测试见[开发验证](docs/O4MF_BIOS.md#开发验证)。在仓库根目录运行以下命令可检查 EC 协议和补丁。

```powershell
python tools/fan_curve_proto.py --test
python tools/o4mf_ec_patch.py --target 1da --test
```
