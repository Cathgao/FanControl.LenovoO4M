# UEFI ⇄ EC 协议、8051 补丁与在线软刷说明

本文档描述主 BIOS [O4MKT2EA](O4MF_BIOS.md) 与 EC `O4MCT1DA`（兼容参考包 `O4MCT1FA`）之间的 `O4MF` 通信协议、EC 补丁布局、验证方法以及 Linux 在线软刷通道。

---

## 1. EC 镜像校验与存储布局

### 1.1 `0x127FF` 占位标记

对 `0x10000..0x127FF`（40 个 256 字节槽位，Slot `0x00..0x27`）逐槽比对确认：
- **11 个活跃热管理表槽位**：`0x01, 0x02, 0x07, 0x0B..0x12`（除 `0x07` 末字节为 `0xBE` 外，其余 `+0xFF` 为 `0x00`）；
- **2 个全 `0xFF` 空白槽位**：`0x14`、`0x1E`（`+0xFF = 0x20`）；
- **27 个模板槽位**：前 255 字节与 `Slot 0x00` 完全一致，末字节 `+0xFF` 为 BCD/十进制槽位编号，**`0x127FF = 0x39` 仅为 Slot `0x27`（十进制 39）的占位标记，不是校验和**。
- EC 代码中无任何读取 `0x127FF` 或跨槽校验逻辑；`SMFI` 读取入口仅按单槽拷入 `XDATA 0x9700..0x97FF`。

### 1.2 `0xFFF8..0xFFFF` 镜像校验和

| 字段 | 范围 | 含义 |
|---|---|---|
| 次版本号 | `0xFFF8` | `O4MCT1DA`: `0x1D`；`O4MCT1FA`: `0x1F` |
| 标识字符串 | `0xFFF9..0xFFFD` | `"AO4MC"` |
| 16 位校验和 | `0xFFFE..0xFFFF` | 覆盖 `0x00000..0x127FF` 的大端字节累加和（计算时先把 `0xFFFE..0xFFFF` 视为 `0xFF, 0xFF`） |

原始校验和：`O4MCT1DA` = `0x02F7`，`O4MCT1FA` = `0x4258`。EC 运行期不读取该区域，但补丁工具 [tools/o4mf_ec_patch.py](../tools/o4mf_ec_patch.py) 会在生成镜像时自动重算并写回 `0xFFFE..0xFFFF`。

---

## 2. XDATA 空间与 `PMC2` 邮箱窗口

### 2.1 `PMC2`（`XDATA 0x9500..0x95FF`）无过滤直通

`PMC2`（主机端口 `0x03F0 / 0x03F2`）命令分发：
- `Cmd 0x80`（读）：直接读取 `XDATA[0x9500 + offset]`（`0x00..0xFF` 全范围无过滤）；
- `Cmd 0x81`（写）：直接写入 `XDATA[0x9500 + offset]`（`0x00..0xFF` 全范围无写保护）；
- `Cmd 0x82 / 0x83`：ACPI Burst Enable / Disable；
- `Cmd 0x84..0x8F`：空 `RET`。

### 2.2 `PMC2` 静态占用图

合并直接 `MOV DPTR`、`INC DPTR` 与间接数组循环后的占用情况（`#` = 已占用，`.` = 静态空闲）：

```text
      0 1 2 3 4 5 6 7 8 9 A B C D E F
  0x: # # # # # # # . . # # # # # # #
  1x: # # # # # # # # # # # # # . . .
  2x: . # # # # . . . . # # # # # # #
  3x: # # # # # # . . . # # # # # . .
  4x: . # # # # # # # # # # . . . . .
  5x: . # # # # # # # # # # . . . . .
  6x: . # # # # # # # # # # # # # # #
  7x: # # # # # . . . . . . . . . . .
  8x: . # # # # # . . . # # # # # . .
  9x: . . . . . . . . . # # # # # # #
  Ax: # # # # # # # # # # # # # # # #
  Bx: # # # # # # # # # # # # # # # #
  Cx: # # # # # # # # # # # # # # # #
  Dx: # # . . . . . . . . . # # # # #
  Ex: # # # # # # # # # # . . . . . .
  Fx: . . . . # # # # # # # # # # # #
```

`PMC2` 最大连续空闲段为 **`0x75..0x80`（12 B）**，实机只读探测全 `0x00` 且稳定，因此用作 `O4MF` 间接邮箱窗口（主机侧同样可经 PawnIO 访问，而 `PMC1` `0x0062/0x0066` 在 Windows 下被 PawnIO 拒绝）。

### 2.3 EC 私有状态与双缓冲（`XDATA 0x9660..0x96FF`）

`PMC1` 尾部 `0x9621..0x96FF` 全固件零引用，补丁固定使用其中的 `0x9660..0x96FF`：

| XDATA 范围 | 大小 | 用途 |
|---|---|---|
| `0x9660..0x9663` | 4 B | 初始化哨兵 `"O4MI"` |
| `0x9664..0x967F` | 28 B | 邮箱状态、序号、错误码、EMA 定点数、降温滞后锁存、当前占空比与临时变量 |
| `0x9680..0x96BF` | 64 B | `Active` 活动曲线缓冲区 |
| `0x96C0..0x96FF` | 64 B | `Staging` 待提交曲线缓冲区 |

---

## 3. `O4MF` 协议规范

配套定义：[uefi/o4mf_protocol.h](../uefi/o4mf_protocol.h)、[tools/fan_curve_proto.py](../tools/fan_curve_proto.py)。

### 3.1 12 字节邮箱寄存器（`PMC2[0x75..0x80]`）

| `PMC2` 偏移 | 名称 | 方向 | 说明 |
|---|---|---|---|
| `0x75` | `MB_CMD` | H→E | 命令码（`0x00` = 空闲；写完参数后最后写入） |
| `0x76` | `MB_SEQ` | H→E | 滚动序号 `1..255`（跳过 `0`）；EC 在 `MB_CMD != 0 && MB_SEQ != MB_ACK_SEQ` 时执行 |
| `0x77` | `MB_ADDR` | H→E | 64 B 缓冲偏移（`0x00..0x3F`）或 `GET_INFO` 子项 |
| `0x78` | `MB_LEN` | H→E | 分块读写长度（`1..4`） |
| `0x79..0x7C` | `MB_DATA0..3` | H⇄E | 4 B 数据窗口（`READ_CHUNK` 时 `DATA0`：`0`=Active，`1`=Staging） |
| `0x7D` | `MB_STATUS` | E→H | `bit0`: Active 有效；`bit1`: Staging 打开；`bit2`: 上条命令成功；`bit3`: 温度有效；`bit4`: 高温强制兜底中；`bit5`: 回退原厂；`bit6..7`: 保留 `0` |
| `0x7E` | `MB_ACK_SEQ` | E→H | EC 上次处理完成的 `MB_SEQ`（初始 `0`） |
| `0x7F` | `MB_ERR` | E→H | 错误码 |
| `0x80` | `MB_FILT_TEMP` | E→H | 滤波后温度 `°C`（`0xFF` = 暂无有效采样） |

#### 命令码（`MB_CMD`）

| 值 | 名称 | 参数 | 行为 |
|---|---|---|---|
| `0x00` | `NOP` | — | 空闲 |
| `0x01` | `GET_INFO` | `MB_ADDR = 0/1/2` | `0`: `[1, 3, 6, 64]`（协议/通道数/折点数/配置长度）；`1`: `[active_seq, active_crc8, ch_enable, flags]`；`2`: `[duty0, duty1, duty2, raw_temp4]` |
| `0x02` | `BEGIN_WRITE` | — | 清零 64 B `Staging`，置 `ST_STAGING=1`（不影响 `Active`） |
| `0x03` | `WRITE_CHUNK` | `ADDR`, `LEN(1..4)`, `DATA` | 写入 `Staging`（需 `ST_STAGING=1` 且 `ADDR+LEN<=64`） |
| `0x04` | `READ_CHUNK` | `ADDR`, `LEN(1..4)`, `DATA0` | 回读 `Active` (`0`) 或 `Staging` (`1`) |
| `0x05` | `COMMIT` | — | 校验 `Staging` 的 Magic / Version / CRC-8 / 范围 / 单调性；通过则原子拷入 `Active` 并置 `ST_ACTIVE_VALID=1`，失败保留旧 `Active` |
| `0x06` | `ABORT` | — | 丢弃 `Staging`，保持 `Active` 不变 |
| `0x07` | `DISABLE` | — | 清 `ST_ACTIVE_VALID=0`，平滑交回原厂曲线（不改 `PMC2[0x30]`） |
| `0x08` | `PING` | `DATA[0..3]` | 将 `DATA[0..3]` 按位取反写回，用于安全探测 EC 是否支持 `O4MF` |

#### 错误码（`MB_ERR`）

`0x00` `OK`、`0x01` `BAD_CMD`、`0x02` `BAD_STATE`、`0x03` `BAD_RANGE`、`0x04` `BAD_HEADER`、`0x05` `CRC_MISMATCH`、`0x06` `INVALID_CURVE`。

### 3.2 64 字节曲线配置块（Little-Endian, Packed）

| 偏移 | 大小 | 字段 | 约束 / 说明 |
|---|---|---|---|
| `0x00` | 4 | `magic` | `"O4MF"` (`4F 34 4D 46`) |
| `0x04` | 1 | `version` | `0x01` |
| `0x05` | 1 | `seq` | 配置序号 `0..255` |
| `0x06` | 1 | `flags` | `bit0`: 全局启用；`bit1`: 毛刺时保持上次占空比（`0`=回退原厂）；`bit2`: 线性插值（`0`=阶梯）；`bit3..7`: `0` |
| `0x07` | 1 | `ch_enable` | `bit0`=FAN1(CPU)，`bit1`=FAN2(Rear)，`bit2`=FAN3(Top+Front)；高 5 位 `0` |
| `0x08` | 1 | `temp_source` | `0x01`=`PMC2[0x01]`(`Temp 4`, 推荐)，`0x02`=`PMC2[0x03]`(`Temp 1`)，`0x03`=`PMC2[0x04]`(`Temp 2`)，`0x04`=`PMC2[0x06]`(`Temp 3`) |
| `0x09` | 1 | `ema_shift` | 整数 EMA 右移 `k∈0..4`：`avg += (sample - avg) >> k` |
| `0x0A` | 1 | `hyst_down_c` | 降温滞后 `0..15 °C` |
| `0x0B` | 1 | `ramp_up_pct` | 每 tick 最大升速步进 `1..100 %` |
| `0x0C` | 1 | `ramp_down_pct` | 每 tick 最大降速步进 `1..100 %` |
| `0x0D` | 1 | `crit_temp_c` | 强制高温保护阈值 `60..105 °C`（运行时与有效的 `PMC2[0x00]` 取较小值） |
| `0x0E` | 1 | `crit_duty_pct` | 高温保护占空比 `80..100 %` |
| `0x0F` | 1 | `min_valid_temp_c` | 毛刺过滤下限 `5..40 °C` |
| `0x10` | 1 | `max_valid_temp_c` | 毛刺过滤上限 `80..126 °C` |
| `0x11` | 3 | `point_count[3]` | 各通道折点数（启用 `2..6`，未启用 `0`） |
| `0x14` | 12 | `ch0_points[6]` | FAN1：`6 × (temp_c: u8, duty_pct: u8)` |
| `0x20` | 12 | `ch1_points[6]` | FAN2：`6 × (temp_c: u8, duty_pct: u8)` |
| `0x2C` | 12 | `ch2_points[6]` | FAN3：`6 × (temp_c: u8, duty_pct: u8)` |
| `0x38` | 7 | `reserved[7]` | 必须全 `0x00` |
| `0x3F` | 1 | `crc8` | CRC-8/SMBUS（`poly=0x07, init=0x00, xorout=0x00`），覆盖 `0x00..0x3E` |

`COMMIT` 校验：header/CRC/保留位合法；`min_valid_temp_c < crit_temp_c < max_valid_temp_c`；启用通道 `2 <= point_count <= 6`、`temp_c` 严格递增（`0..125`）、`duty_pct` 单调不减（`0..100`），多余点全 `0`。

### 3.3 8051 运行期状态机

1. **有效性检查**：若 `!ST_ACTIVE_VALID` 或 `!(flags & 0x01)`，置 `ST_FALLBACK=1`，直接尾跳原厂输出函数。
2. **温度采样与防毛刺**：读取 `temp_source` 对应 `PMC2` 寄存器；超出 `[min_valid_temp_c, max_valid_temp_c]` 时按 `flags.bit1` 保持或回退。
3. **EMA 平滑**：定点数 `ema_q8 += ((sample << 8) - ema_q8) >> ema_shift`。
4. **高温保护兜底**：有效温度 `>= min(crit_temp_c, valid(PMC2[0x00]))` 时，3 路全部强制设为 `crit_duty_pct`（置 `ST_CRIT_ACTIVE=1`）。
5. **逐通道计算**：
   - 若 `PMC2[0x30] & (1 << ch)` 为 `1`：跳过该通道，保留 Windows 手动接管最高优先级；
   - 若 `ch_enable & (1 << ch)` 为 `0`：保留原厂 `0x9077 + ch`；
   - 否则执行降温滞后 → 分段线性插值（或阶梯查表）→ 斜率限幅 → 写入 `0x9077 + ch`。
6. **尾跳原厂 PWM 输出函数**：100% 复用原厂风扇 LUT、`PMC1[0x20]` 机箱路由与 `PMC2[0x30]` 优先级。

### 3.4 UEFI 持久化

DXE 驱动将配置保存在 `LenovoO4MFanCurve` 变量中；`EndOfDxe` 时校验并下发 EC，必要时在 `ReadyToBoot` 重试。交互流程见 [智能散热](O4MF_BIOS.md#智能散热)。

---

## 4. EC 8051 补丁实现

构建脚本：[tools/o4mf_ec_patch.py](../tools/o4mf_ec_patch.py)（默认 `--target 1da`，兼容 `--target 1fa`）。

- **`O4MCT1DA`（实机基线，128 KB）**：
  - 补丁体积：`2,326 B` @ `0xDC00..0xE515`（`0xD9A6..0xFDFF` 空闲区剩余 `6,378 B`）；
  - **双挂钩**：
    1. `0x5822: LCALL 0x4244 → LCALL 0xDC00`（`~520 ms` 风扇输出周期，执行 `ensure_init` → `anti_windup_manual` → `eval_fan_curve` → `process_mailbox` → `sync_status_regs` → `LJMP 0x4244`）；
    2. `0x05C6: LCALL 0xB050 → LCALL 0xE4D6`（`~5 ms` 主循环，执行 `ensure_init` → `process_mailbox` → `sync_status_regs` → `LJMP 0xB050`，降低邮箱响应延迟）。
  - **手动模式 `anti_windup_manual`**：无论 `O4MF` 曲线是否启用，当 `PMC2[0x30]` 某通道处于手动接管且未触发高温保护（`40 <= PMC2[0x00] <= 115` 且 `PMC2[0x00] <= Temp 4 <= 115`）时，将 `0x9077 + ch` 与 `cur_duty[ch]` 同步为 `PMC2[0x19 + ch]`（忽略 `>100%` 异常值），彻底消除退出 FanControl / 刷新 / 关机时的风扇飙满。
  - **尾部完整保留**：保留 `0x12800..0x1FFFF` 全 `0x00`（凑满 `128 KB`）并自动重算 `0xFFFE..0xFFFF` 校验和。
- **`O4MCT1FA`（参考基线，74 KB）**：补丁 `2,262 B` @ `0xDC00..0xE4D5`（余 `6,442 B`），单挂钩 `0x597A → 0xDC00`（尾跳 `0x439C`）。

### 4.1 `O4MCT1DA` 与 `O4MCT1FA` 关键地址对照

两版在热管理表（`0x10000..0x127FF`）、启动签名（`0x0040..0x004F`）、Flash 更新 stub（`0x0FE00..0x0FEFF`）、3 张风扇 LUT 及 `PMC1/PMC2` 协议上逻辑完全一致；`1FA` 的代码主段整体后移 `+0x158`（仅多出冷启动外设初始化、刷写后看门狗硬复位以及状态机标志 `0x226A` / `0x0465` 守卫）。

| 关键位置 | `O4MCT1DA`（实机） | `O4MCT1FA.BIN`（参考包） |
|---|---|---|
| 大小 | `131,072 B` (`0x20000`) | `75,776 B` (`0x12800`) |
| 唯一风扇输出挂钩 | `0x5822: LCALL 0x4244` | `0x597A: LCALL 0x439C` |
| 主循环快速邮箱挂钩 | `0x05C6: LCALL 0xB050` | — |
| 原厂 RPM 闭环函数 | `0x40D4` | `0x422C` |
| 风扇输出函数 | `0x4244` | `0x439C` |
| 3 张风扇 LUT（各 `101 B`） | `0xCC63 / 0xCCC8 / 0xCD2D` | `0xCE50 / 0xCEB5 / 0xCF1A` |
| Bank 0 连续 `0xFF` 空闲区 | `0xD9A6..0xFDFF`（`9,306 B`） | `0xDBB1..0xFDFF`（`8,783 B`） |
| `0xFFF8..0xFFFF` | `1D 41 4F 34 4D 43 02 F7` | `1F 41 4F 34 4D 43 42 58` |

---

## 5. Linux 在线软刷通道（`PMC1 0xDC → 0xFE00`）

联想原厂 EC 内置 SPI 透传更新通道：
- 向 `PMC1` 命令口（`0x66`）写入 `0xDC` 后，EC 将 `0xFE00..0xFEFF` 映射至 Scratch SRAM（`SCAR0 0x1040..0x1042`），关中断进入透传循环并经 `0x62` 返回就绪字节 `0x33`。
- 透传指令（写 `0x66`，读数据走 `0x62`）：`0x01` 初始化 SMFI Follow Mode、`0x02 <op>` 拉低 CS# 发首字节、`0x03 <byte>` 续发字节、`0x04` 读 1 字节、`0x05` 拉高 CS#、`0xFC` 置 `0x3B=0xAA` 软跳 `0x0200`、`0xFE` 看门狗硬复位。
- 配套工具：[tools/ec_softflash_linux.py](../tools/ec_softflash_linux.py)。脚本仅擦写有差异的 `4 KB` 扇区，逐扇区校验并在退出前对完整 `128 KB` 回读执行 SHA-256 核验；不匹配时保持停留在 `0xFE00` 不退出。

> **注意**：`O4MCT1DA` 使用 `0xFC` 软重启会跳过冷启动初始化，导致 `0x5822` 周期任务暂停；在线软刷完成后请**彻底断电冷启 EC 一次**。

---

## 6. 测试与实机验证

- **离线测试**：
  - `python tools/fan_curve_proto.py --test`：8 项协议与参考模拟器测试全部通过。
  - `python tools/o4mf_ec_patch.py --target 1da --test` / `--target 1fa --test`：各 7 项 8051 真实字节码仿真测试全部通过（含插值、EMA、滞后、斜率限幅、毛刺过滤、高温保护、防积分饱和、CRC 错误拒绝、`128 KB` 完整性与栈平衡）。
- **Linux 实机验证**（[tools/verify_o4mf_linux.py](../tools/verify_o4mf_linux.py)）：
  - `PING`、`GET_INFO(0/1/2)`、`BEGIN_WRITE` / `WRITE_CHUNK` / `READ_CHUNK` / `COMMIT` / `DISABLE`、错误 CRC 拒绝及手动模式防积分饱和均已在实机冷启动环境下通过验证。
