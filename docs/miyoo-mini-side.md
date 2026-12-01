# Miyoo Mini 侧研究与复现指南

本文档记录老版 **Miyoo Mini（非 Plus，SSD202D + OnionOS）** 在串口联网方案中的硬件引脚、系统摸底结果、内核模块编译与串口独占方法。

---

## 1. 硬件拆机与 UART 引脚

图片来源：Steward Fu — [拆機(v4)](https://steward-fu.github.io/website/handheld/miyoo_mini_teardown_v4.htm) 与 [焊接UART腳位](https://steward-fu.github.io/website/handheld/miyoo_mini_uart.htm)（已归档至 `docs/images/miyoo-v4/`）。

### 1.1 主板与电池仓内部结构

| 电池仓空间                                 | 主板装机位置                                 |
| ------------------------------------------ | -------------------------------------------- |
| ![电池仓](images/miyoo-v4/battery-bay.jpg) | ![主板装机](images/miyoo-v4/pcb-in-case.jpg) |

| PCB 正面                                  | PCB 背面                                 |
| ----------------------------------------- | ---------------------------------------- |
| ![PCB正面](images/miyoo-v4/pcb-front.jpg) | ![PCB背面](images/miyoo-v4/pcb-back.jpg) |

### 1.2 核心芯片与 UART 4 孔焊盘位置

主板上 SSD202D、SPI NOR Flash (`T25S128`) 与右侧 4 孔 UART 通孔焊盘：

![SSD202D 与 UART 焊盘位置](images/miyoo-v4/pcb-uart-annotated.jpg)

UART 4 孔引脚定义（从上到下，3 个圆孔 + 最下方 1 个方孔）：

![UART 引脚标注](images/miyoo-v4/uart-pinout.jpg)

| 焊盘位置（上→下） | 形状 | 实测信号（V4 蓝板） | 与 ESP32-C3 接线建议           |
| ----------------- | ---- | ------------------- | ------------------------------ |
| Pin 1             | 圆孔 | `GND`               | 接 ESP32-C3 `GND`（必须共地）  |
| Pin 2             | 圆孔 | `TX`                | 接 ESP32-C3 `UART1 RX (GPIO4)` |
| Pin 3             | 圆孔 | `RX`                | 接 ESP32-C3 `UART1 TX (GPIO3)` |
| Pin 4             | 方孔 | `VCC` (`2.75V`)     | **悬空不接！**                 |

> **版本差异提示**：Steward Fu 早期 V1 绿板标注为 `GND / RXD / TXD / 2.75V`，但 **V4 蓝板实测为 `GND / TX / RX / VCC`**（Pin 2 和 Pin 3 互换）。如果连接后 ESP32 OLED 上 `R:` 始终为 `0B`，对调 `GPIO3` 和 `GPIO4` 即可。

> **关键硬件注意事项**
>
> 1. **绝对不要接 Pin 4 (`2.75V`)**：Steward Fu 实测外接该脚会导致启动卡死在 `Starting kernel ...`，且 2.75V 无法驱动 Wi-Fi 发射峰值 300~350mA 的 ESP32-C3。ESP32-C3 需由 USB-C 或电池端（VBAT 经板载 `ME6211C33` LDO）独立供电。
> 2. **ESP32-C3 侧避开 `TXD0 (GPIO21)`**：ESP32-C3 上电瞬间 ROM Bootloader 会向 `GPIO21` 输出少量日志，可能打断 Miyoo Mini 的 U-Boot。将 ESP32-C3 的 PPP 串口改为 **`UART1` 映射到 `GPIO3/GPIO4`**，上电完全静默。

---

## 2. 实机系统摸底结果

使用 [miyoo/NetProbe](miyoo/NetProbe/launch.sh) 在实机采集的完整报告见 [miyoo_probe_report.txt](../miyoo_probe_report.txt)。

关键结论：

| 项目           | 实测值                                                                | 影响                                                                  |
| -------------- | --------------------------------------------------------------------- | --------------------------------------------------------------------- |
| OnionOS 版本   | `v4.3.1-1`                                                            | —                                                                     |
| 内核版本       | `4.9.84 #847 SMP PREEMPT`                                             | 需使用 SigmaStar SSD202D 4.9.84 内核源码                              |
| 编译器         | `gcc 8.2.1 20180802 (arm-rel-8.23)`                                   | 与 Steward 提供的 `toolchain.tar.gz` 一致                             |
| **`vermagic`** | `4.9.84 SMP preempt mod_unload ARMv7 thumb2 p2v8 `                    | **未开启 `modversions`**，只要 `vermagic` 字符串一致即可直接 `insmod` |
| 串口设备       | `/dev/ttyS0` ~ `/dev/ttyS3`（`ms_uart` 驱动）                         | 主板调试口为 `ttyS0` (`console=ttyS0,115200`)                         |
| 串口占用       | `/etc/inittab` 存在 `::respawn:-/bin/sh` 绑定 `ttyS0`                 | 拨号前需暂停该 shell 并关闭 `printk`                                  |
| 已有网络工具   | `/sbin/slattach`, `ip`, `ifconfig`, `route`, `stty`, `wget`, `insmod` | 自带 `slattach`（支持 SLIP）；缺少 `pppd`（需静态交叉编译）           |
| 已有内核模块   | 无 `ppp*.ko` / `slip.ko` / `tun.ko`                                   | 需自行交叉编译 `.ko` 放至 SD 卡动态加载                               |

---

## 3. 内核模块与 `pppd` 复现编译步骤

> 下方步骤待本次编译实测验证后，将补充精确的 `defconfig` 名称、`.config` 差异项与验证日志。

### 3.1 解压工具链与内核源码

```bash
mkdir -p miyoo-build/opt miyoo-build/src
tar -xf miyoo-build/downloads/toolchain.tar.gz -C miyoo-build/opt
tar -xf miyoo-build/downloads/src_kernel-4.9.84.tar.gz -C miyoo-build/src
tar -xf miyoo-build/downloads/ppp-2.4.9.tar.gz -C miyoo-build/src
```

### 3.2 编译内核模块（目标产生物）

目标生成的 `.ko` 模块（全部校验 `vermagic` 匹配 `4.9.84 SMP preempt mod_unload ARMv7 thumb2 p2v8 `）：

- **PPP 栈**：`slhc.ko`、`ppp_generic.ko`、`ppp_async.ko`（可选 `ppp_deflate.ko`、`bsd_comp.ko`）
- **SLIP 栈（备选）**：`slip.ko`
- **TUN（备用）**：`tun.ko`

### 3.3 静态交叉编译 `pppd`

使用同一套 `arm-linux-gnueabihf-gcc`（8.2.1）编译 `ppp-2.4.9/pppd`，关闭 PAM/CBCP/Shadow 等掌机不需要的依赖，产出可直接放进 SD 卡执行的静态 ARM `pppd` 二进制。

---

## 4. `ttyS0` 串口独占策略

如果使用主板默认 4 孔焊盘（`/dev/ttyS0`），由于 `/etc/inittab` 中存在 `::respawn:-/bin/sh` 监听串口输入且内核 `printk` 默认输出到 `ttyS0`，拨号脚本需要做三件事：

1. **抑制内核日志输出到串口**：
   ```sh
   dmesg -n 1
   ```
2. **暂停占用 `ttyS0` 的控制台 shell**（不能直接 `kill -9`，否则 `init` 会立刻 `respawn`）：
   ```sh
   # 找到由 init (PID 1) 启动的 -/bin/sh 并发送 SIGSTOP
   kill -STOP <console_sh_pid>
   ```
3. **启动 `pppd`（或 `slattach`）接管 `/dev/ttyS0`**：
   断开联网后再执行 `kill -CONT <console_sh_pid>` 恢复串口调试终端。
