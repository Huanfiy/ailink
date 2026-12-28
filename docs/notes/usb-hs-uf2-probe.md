# F446 片内 FS PHY：三 CDC 与 UF2 恢复盘可行性实测

**结论范围：描述符静态检查、目标交叉链接、主机 Flash 模拟。未连接改线板，未测试 USB 枚举、主机拖放或物理断电。** 未变更产品 app / boot；本记录不是可刷固件说明。

| 检查项 | 验证对象与结果 |
| --- | --- |
| app 端点预算 | 按项目 CherryUSB 宏生成并遍历实验配置描述符。保留 DAP 接口 4 和原端点，第三 CDC 使用 `06/86` 数据及 `87` 通知，MSC 使用 `08/88`；253 B，8 个接口，8 IN + 5 OUT（不含 EP0），端点地址无冲突。现有 `board/ports/usbd_fs_port.c` 没给 EP6–EP8 分配 TX FIFO，不能直接沿用。 |
| boot 容量 | ailink `8a18d4f`；TinyUF2 `5684ecf`、TinyUSB `2e6b311`；GCC 13.3.1，`-Os`、LTO。实验板配置 STM32F446xx、16 MHz HSE、PB14/PB15 AF12、端口 1 强制 FS；链接实际 MSC/BOT、虚拟 FAT、UF2、内部 Flash 写入和 ailink 的 `app_validate()` / CRC。Flash **16,596 B**（text 15,892 + data 704），链接器计入 RAM 8,568 B（含预留堆栈，不是峰值测量）。从 ELF 提取 USB 配置确认只有 MSC：`01/81`、Bulk、64 B。这是独立 boot，不与 app 争用端点。 |
| 中断恢复模型 | 输入为现有 `build/ailink.bin`（125,732 B，SHA-256 `dd5fec17eba47e5072c1568abd019715a6cc2c0ba75da6cece5d3e898fe24e86`）。UF2 共 492 个 256 B 数据块。用真实 TinyUF2 块解析与 ailink 启动校验，Flash 替换为主机内存模型。空槽顺序写入时检查 0..491 个块的每个前缀，均被拒绝启动；全部写入后通过。对已有有效 app 注入部分擦除、擦除后、头部与正文写入中途四种中断；丢弃会话状态并倒序重传（含重复块），四种均恢复。另测 CRC 损坏、错 family、非对齐及超 app 地址拒绝。boot 区在模型中只读。 |

实验禁用自动更改 option bytes。上述结果不等于真板 WRP 保护、USB 时序或断电时 Flash 行为已验证。上板前需解决 PB14/PB15 与 SPI2 Flash 的复用冲突。验收时应从同一插座完成：app 管理口请求更新 → MSC 挂载 → 拖放 → app 重新枚举；在内部 Flash 擦除和写入时分别硬断电，确认原线重插可重刷，且 boot 扇区内容不变。另验 CRC 通过但 app 无法工作的强制恢复入口。
