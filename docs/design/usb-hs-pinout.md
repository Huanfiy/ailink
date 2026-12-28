c# 下一版产品板引脚分配：同板选焊 USB FS / HS、SPI3 Flash

**硬件已有双页原理图候选；尚无新版 PCB、可用的新版 boot/app 或真板验证。** STM32F446RET6（LQFP64）使用同一个 `OTG_HS` 控制器和 USB-C 插座；同一块裸板通过两种互斥装配分别使用片内 FS PHY 或外置 ULPI HS PHY，不靠飞线或下次改板。v0.4 的实际接线仍以[现行 USB 设计](usb-bridge.md)为准。

| 装配 | 插座 D−/D+ 经公共 ESD 后的去向 | 配料 |
| --- | --- | --- |
| FS（12 Mbit/s） | `FS_DN` / `FS_DP` → PB14/PB15 | JP1、JP2 各贴 0 Ω 于 1–2；PHY 及其专用外围不装 |
| HS（480 Mbit/s） | `HS_DN` / `HS_DP` → 外置 PHY 的 DM/DP；PHY 通过 ULPI 接 U1 | JP1、JP2 各贴 0 Ω 于 2–3，装 PHY 及其外围；PB14/PB15 与插座断开 |

两个三焊盘位的中间端分别接 USB D−、D+；必须同向选焊。公共侧与两条支路使用不同网名。USB 保护和选择点宜在原理图首页交代；共用的 Y1 放在首页，USB3300、其供电去耦、偏置、复位和 VBUS 检测在第二张电气子页。ULPI 须实际布通，不是留测试点或标 NC。两种装配分别出 BOM 并验证；HS 还须核对供电预算、保护器件和测试点对高速路径的影响。

应用保留两路目标 UART 和 CMSIS-DAP，第三路 CDC 作为 GPIO 管理口，不占硬件 UART。W25Q64 在两种装配上都用 SPI3。

## 两种装配共用的 29 个 I/O，另加 FS 专用 2 个

同一行内的信号与引脚按顺序一一对应。逻辑 GPIO 编号不变；J3（上边）1–4 对应 G4–G7，J4（下边）1–4 对应 G0–G3。

| 信号（顺序） | 新版 MCU 引脚 | 相对 v0.4 的改动 |
| --- | --- | --- |
| 片内 PHY D− / D+（仅 FS 装配接到插座） | PB14 / PB15 | 从 PA11 / PA12 迁入；OTG_HS 片内 FS PHY，AF12 |
| W25Q64 SCK / MISO / MOSI / CS# | PB3 / PB4 / PC12 / PD2 | 前三脚 AF6；CS# 为 GPIO，使能 GPIOD 时钟，保留 10 kΩ 上拉 |
| 工厂控制台 TX / RX | PC10 / PC11 | USART3（AF7）；J6.4 为板端 TX、J6.6 为板端 RX，J6.2 共地；boot 日志与 app 共用此口 |
| 目标 TX1 / RX1 | PC6 / PC7 | CDC0，USART6；J2.7 / J2.9 |
| 目标 TX2 / RX2 | PA9 / PA10 | CDC1，USART1；J2.1 / J2.3 |
| 对外 SWCLK / SWDIO / nRESET | PA4 / PA7 / PA6 | 仅目标 SWDIO 从 PA5 迁到 PA7，三线仍同属 GPIOA |
| 用户 GPIO0 / 1 / 2 / 3 | PB6 / PB7 / PB8 / PA0 | G0/G1 保留 I²C1 SCL/SDA；G3 预留 ADC123_IN0 |
| 用户 GPIO4 / 5 / 6 / 7 | PC4 / PC5 / PA12 / PA11 | G4/G5 预留 ADC12_IN14/IN15，不接 ADC3；G6/G7 不得初始化为 OTG_FS_DP/DM |
| RGB STATUS 数据 | PC1，SPI2_MOSI（AF7） | 单颗 WS2812B-2020-V6，仅 MOSI，空闲低；USB 已配置且未挂起时显示绿，初始化及挂起时显式发送黑帧。不要再用 GPIO 拉低点亮 |
| 通信灯 TX1 / RX1 / TX2 / RX2 | PA1 / PA2 / PC9 / PC8 | 四路低有效；PC9 不再控制目标供电，boot 不得向 PA2 输出串口日志 |
| 目标供电 | 无使能脚 | J2 电源随板上电，挂起时不能断电；固件只控制目标信号高阻 |
| MCU 自身 SWDIO / SWCLK | PA13 / PA14 | J6.5 为 SWDIO、J6.3 为 SWCLK；与对外目标 SWD 不同 |
| 24 MHz 有源 HSE 参考 | PH0 / OSC_IN；PH1 / OSC_OUT 悬空 | 替代 16 MHz 无源晶体；FS 与 HS 均装 Y1，OUT 同时接 PH0 和 USB3300 XI 焊盘；USB3300 XO 悬空 |

## 本版实际连接到 HS PHY 焊盘的 12 个 I/O

以下均为 `OTG_HS_ULPI`（AF10）。两种装配共用这组铜线；FS 装配不焊 PHY、不启用 ULPI。HS 装配由 PHY 向 MCU 提供 60 MHz ULPI_CLK。引脚复用依据见 [STM32F446 数据手册](../refs/doc/f446-datasheet.pdf)表 11。

| ULPI 信号（顺序） | MCU 引脚 |
| --- | --- |
| CLK | PA5 |
| D0 / D1 / D2 / D3 | PA3 / PB0 / PB1 / PB10 |
| D4 / D5 / D6 / D7 | PB2 / PB12 / PB13 / PB5 |
| STP / DIR / NXT | PC0 / PC2 / PC3 |

PB2 同时是 BOOT1：`U1.PB2`、10 kΩ 下拉和 `USB3300.DATA4` 是同一网络。HS 装配须实测冷启动和 MCU 复位时的采样状态。J6 不引出 BOOT0 或本机 NRST；工厂应验证不依赖硬件复位线的 SWD 烧录与恢复。

## 空脚与恢复边界

- **PA8 / PA15、PB9、PC13 / PC14 / PC15 和 PH1 均为 NC**。不分配 MCU 控 PHY 复位脚；USB3300 的高有效 RESET 接地，使用内部 POR。全板分工为 29 个共用 + 2 个片内 FS PHY + 12 个 ULPI（含 BOOT1）+ 7 个 NC = 50 个 I/O，不含电源、专用 BOOT0、NRST。
- 候选 app 时钟配置由 SCons `clock_profile=xo24` 显式选择：全局 `HSE_VALUE=24000000U`、`RCC_HSE_BYPASS`、主 PLL 和 PLLSAI 的 M 都为 12，保持 SYSCLK 180 MHz 和 CK48 48 MHz。未指定时仍为 v0.4 晶体配置。该选项仅用于编译核对时钟，**不迁移旧版 GPIO 初始化，不是可给新版板烧录的镜像**。现有产品 boot 只用复位默认 HSI，不因更换 Y1 改动；后续 UF2 boot 若使用 HSE，须使用同一 bypass 配置。
- **同口升级不再走原厂 ROM DFU。** PA11/PA12 未连接到插座。独立 boot 与 app 均须匹配装配：FS 走 PB14/PB15，HS 走外置 PHY/ULPI。即便 boot 只以全速枚举，HS 装配上也不能退回片内 PHY。两种装配都要求从同一插座恢复 UF2，工厂自身 SWD 保留。现有[容量与中断恢复验证](../notes/usb-hs-uf2-probe.md)只针对片内 FS PHY 方案，非两种装配的真板验证。
- 迁移固件时同步更新 SPI、USART、USB、目标信号高阻掩码与 boot/app 灯态；旧 GPIO 或灯初始化不得驱动 ULPI 总线。
