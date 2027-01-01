# Legion T5-26AMR5 硬件与维护速查

本机主 BIOS 运行定制版 `O4MKT2EA`，EC 运行打过 `O4MF` 补丁的 `O4MCT1DA`。两颗闪存芯片彼此独立，更新主 BIOS 不会同步更新 EC。

- [主 BIOS 使用指南](docs/O4MF_BIOS.md)：智能散热、电源高级设置、中文 AMD 超频、十进制内存时序、区域合并与开发验证。
- [UEFI ⇄ EC 协议与补丁说明](docs/UEFI_EC_PROTOCOL.md)：`O4MF` 邮箱规范、64 B 曲线格式、8051 补丁布局与 Linux 在线软刷。
- [风扇控制与逆向原理](docs/REVERSE_ENGINEERING.md)：`IT8638E` 寄存器映射、通道定义及积分饱和分析。
- [电压分析](docs/O4M_VDDIO.md)：VDDIO 与 VTT 只读显示的原因及供电调查。

## 本机硬件

- **机型**：Lenovo Legion T5-26AMR5（拯救者 刃7000P-26AMR，MTM `90RC00BLCP`，主板 `3716`，AMD B550，`ITE IT8638E`）
- **固件基线**：主 BIOS 为 `O4MKT2EA`，实机 EC 为 `O4MCT1DA`（官方更新包内另含 `O4MCT1FA`，刷写脚本不会更新 EC）。

| 位号 | 照片 | 型号 | 容量 | 工作电压 | 封装 | JEDEC ID (`9Fh`) | `Pin 1`（照片视角） |
|---|---|---|---|---|---|---|---|
| **`ECROM1`** (EC) | [ECROM.jpg](ECROM.jpg) | **`MX25V1006F M1I`** | `1 Mbit` (`128 KB`) | **`2.3–3.6V`**（用 **`3.3V`**，禁 5V） | `8-SOP (150mil)` **窄体** | **`C2 20 11`** | **左下角凹坑**（紧邻丝印框左下圆圈；右侧亮白点**不是** Pin 1） |
| **`SPI_ROM1`** (BIOS) | [BIOSROM.jpg](BIOSROM.jpg) | **`MX25U12872F M2I02`** | `128 Mbit` (`16 MB`) | **`1.65–2.0V`**（**必须 `1.8V` 转接板！严禁直连 `3.3V`！**） | `8-SOP (200mil)` **宽体** | **`C2 25 38`** | **左下角凹坑**（`QE=1` 永久固定开启） |

## 备份与恢复

- 分别保管主 BIOS（`16 MB`）与 EC（`128 KB`）的原始读片、写入前备份及 SHA-256 校验记录。
- 整片读片可能包含设备专属序列号与 NVRAM 数据，请勿上传或分发。
- 编程器写入或在线软刷后、正常使用前，应独立读回整片并与目标镜像逐字节核对。

## 离线验证命令

主 BIOS 的构建与回归测试见 [开发验证](docs/O4MF_BIOS.md#开发验证)。在仓库根目录运行以下命令验证 EC 协议参考模型与补丁仿真：

```powershell
python tools/fan_curve_proto.py --test
python tools/o4mf_ec_patch.py --target 1da --test
```

Linux 下检查当前 EC 状态与活动风扇策略：

```bash
sudo python3 tools/verify_o4mf_linux.py
sudo python3 tools/verify_o4mf_linux.py --expect custom
sudo python3 tools/verify_o4mf_linux.py --expect stock
```
