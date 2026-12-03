# DNESP32S31 帧率与显示吞吐优化方案

**状态：** 分析与实施计划  
**更新日期：** 2026-12-03  
**适用目标：** DNESP32S31、ATK-MD0240、320×240 SPI LCD（ST7789），ESP-IDF v6.1.1

## 1. 目标与结论

本方案分别测量并优化模拟器运行速度、画面生成速度和 LCD 像素传输速度。代码目前共用“FPS”名称，但统计口径不同，不能用模拟器 tick FPS 代替屏幕实际更新率。

目标板配置为 SPI2 单线 SPI、RGB565、40 MHz。满屏 RGB565 每帧需传输 153,600 字节；纯像素发送就需要 30.72 ms，因此理论上限约为 **32.6 次满屏更新/秒**。这还没有计入 LCD 命令、事务设置、画面缩放和调度时间。若目标是 60 次完整满屏更新/秒，纯像素带宽至少需要 73.728 Mbit/s；当前 40 MHz 配置无法达到。

**连接设备的实测帧率目前未知。** 当前主机上的 IDF Monitor 运行在 /dev/tty.usbmodemSN234567892，VS Code 的 ESP-IDF 状态栏选择的是 /dev/tty.usbmodem11201，现有 Monitor 窗口没有设备运行 FPS 日志。因此本文只列代码分析和理论上限，不把估算当作实测结果。

## 2. 当前代码与硬件路径

### 2.1 显示链路

DNESP32S31 目标定义了 320×240 分辨率、40 MHz SPI、RGB565，并启用行级局部更新：[目标配置](../components/retro-go/targets/dnesp32s31/config.h#L21-L49)。

显示代码将画面处理为全宽扫描行，每次处理 4 行。ILI9341/ST7789 驱动以 DMA 异步提交像素事务，使用 5 个 DMA 缓冲区及 10 个 SPI 事务描述符：[分块逻辑](../components/retro-go/rg_display.c#L138-L193)、[DMA 队列与缓冲池](../components/retro-go/drivers/display/ili9341.h#L12-L135)。

局部更新会逐行转换并计算哈希，然后跳过没有变化的行。它减少 LCD 收到的像素数据，但仍要遍历和处理画面行；对于大面积运动画面，多数行仍会发送。当前统计把更新行数超过视口 80% 记为 full frame，否则记为 partial frame，这不是 LCD 完成帧的计数：[行哈希与传输](../components/retro-go/rg_display.c#L193-L293)。

### 2.2 FPS 统计口径

FPS 角标从 rg_system_get_counters() 取得 totalFPS 和 busyPercent。totalFPS 主要按模拟器 tick 计算，系统统计使用 tick 数与显示提交数的较大者；它不等于 SPI 传输完成率：[角标](../components/retro-go/rg_display.c#L54-L100)、[统计计算](../components/retro-go/rg_system.c#L199-L237)。

rg_display_sync(false) 只检查长度为 1 的显示任务消息队列。显示任务处理完画面后移除消息，但像素事务可能仍在 SPI DMA 队列中；当前 SPI LCD 的 lcd_sync() 为空。因此现有同步状态不能说明 LCD 已完成整帧像素传输：[显示任务](../components/retro-go/rg_display.c#L391-L429)、[显示同步](../components/retro-go/rg_display.c#L573-L584)、[SPI 同步实现](../components/retro-go/drivers/display/ili9341.h#L195-L206)。

模拟器 frameskip 也会影响画面提交率。SNES 主循环将 app->frameskip 初始设为 3，系统之后会根据负载调整；其他核心也有各自的帧跳过逻辑：[SNES 帧循环](../retro-core/main/main_snes.c#L412-L495)、[系统自适应帧跳过](../components/retro-go/rg_system.c#L297-L312)。

### 2.3 两个需要优先处理的安全问题

1. **FPS 角标会越过当前 DMA 缓冲区边界。** 例如 “60 FPS B:35%” 是 12 个字符，角标尺寸为 148×18，即 2,664 个像素。当前 LCD_BUFFER_LENGTH 是 320×4 = 1,280 个像素；lcd_get_buffer(length) 忽略传入长度，仍返回固定大小的池缓冲区。角标绘制会写到缓冲区之外，然后尝试发送 5,328 字节。SPI bus 未设置 max_transfer_sz，ESP-IDF DMA 默认上限是 4,092 字节；事务被拒绝时当前代码会触发 RG_PANIC。[角标尺寸与写入](../components/retro-go/rg_display.c#L63-L100)、[固定缓冲区分配](../components/retro-go/rg_display.c#L7)、[忽略请求长度](../components/retro-go/drivers/display/ili9341.h#L189-L200)、[ESP-IDF S31 SPI 文档](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s31/api-reference/peripherals/spi_master.html)

2. **GBA 输出源缓冲区只有一个。** gbsp/main/main.c 只创建 updates[0]，双缓冲代码被注释掉；显示提交是异步的。需要确认模拟器下一帧不会在显示任务完成读取前覆盖同一缓冲区。扩展队列或尝试零拷贝之前，必须明确帧缓冲区的所有权与释放时机：[GBA 帧缓冲区和提交](../gbsp/main/main.c#L182-L188)、[GBA 主循环](../gbsp/main/main.c#L239-L260)。

### 2.4 理论带宽上限

以下均假设该区域每帧所有像素都变化，并仅计算 RGB565 像素数据，不含命令、CPU 画面处理、事务间隔、DMA 等待及面板扫描同步。

| SPI 时钟 | 320×240 字节数 | 纯数据发送时间 | 理论上限 |
|---:|---:|---:|---:|
| 40 MHz（当前配置） | 153,600 B | 30.72 ms | 32.6 次/秒 |
| 48 MHz（调优测试点） | 153,600 B | 25.60 ms | 39.1 次/秒 |
| 60 MHz（板厂示例配置） | 153,600 B | 20.48 ms | 48.8 次/秒 |
| 80 MHz（仅理论值，面板与板级稳定性未确认） | 153,600 B | 15.36 ms | 65.1 次/秒 |

默认 FIT 缩放会让不同模拟器的有效视口大小不同。举例：GBA 240×160 画面会适配到约 320×212，40 MHz 下纯数据上限约 36.8 次/秒；GB 160×144 画面会适配到约 266×240，上限约 39.2 次/秒。实际游戏中局部更新可能少于这些像素；满屏动态画面则接近满传输负载。

## 3. 优化原则

1. 分开报告 **模拟器 tick FPS、显示提交 FPS、LCD 像素传输完成 FPS** 和每秒传输字节数。
2. 先修复缓冲区越界与源缓冲区生命周期，再测量和调整流水线。
3. DMA 分块主要减少事务和调度开销；它不能突破 SPI 原始像素带宽上限。
4. 将 SPI 时钟提升到目标芯片和面板均验证过的范围。板厂 10_spilcd 示例把 ST7789 设为 60 MHz、事务队列深度 7，可作为测试参考，不代表当前整机固件在该频率下一定稳定：[板厂 10_spilcd 示例](<./【正点原子】ESP32S31开发板资料（A盘）/4，程序源码/1，基础例程-IDF版本/10_spilcd/components/BSP/LCD/spilcd.c#L52-L60>)。
5. 保持模拟器时钟与音频节奏正确；如果 LCD 追不上，只调整画面提交/frameskip，不让显示等待误改模拟器时间。

## 4. 分阶段实施计划

### 阶段 0：建立可复现的设备基线

**范围：** 只读确认烧录版本和串口，再做固定场景采样。

- 将 IDF Monitor 端口与实际板子统一。确认当前固件对应的构建目录和 ELF，不依据当前无日志的会话推断设备 FPS。
- FPS 角标先保持关闭，避免触发上面的越界问题。确认串口可见启动版本、目标、构建标识和系统统计。
- 固定 ESP-IDF v6.1.1、目标配置、CPU 频率、音量、蓝牙连接状态和模拟器设置；同一 ROM 与场景每组采样至少 60 秒，重复 3 次。
- 使用三类负载：
  - 静态菜单或少量像素变化，用于验证局部更新收益。
  - 规律的全屏滚动/动画，用于模拟高脏区比例。
  - 同一款实际游戏的固定操作场景，用于端到端体验和音频稳定性。
- 建议记录：模拟器 ticks/s、生成帧数/s、提交帧数/s、完成像素传输的帧数/s、传输 bytes/s、每帧事务数、SPI 队列等待时间、画面转换时间、最大 DMA 缓冲等待、音频欠载次数和最大帧延迟。以 1 秒或 5 秒汇总打印，避免逐事务日志扰动性能。
- 通过 spi_device_get_actual_freq() 记录驱动计算的 SPI 时钟；用逻辑分析仪确认 SCK 实际频率和波形。若要判断是否撕裂，还需要观察画面或测量面板 TE 信号；当前目标配置没有定义 TE 输入，SPI 传输完成不等于面板已经完成一次物理扫描。

**阶段产物：** 基线记录表，列出工具链、固件标识、游戏场景、显示设置和上述计数器。没有有效串口日志时，标为“未测”，不要填理论估算。

### 阶段 1：修复测量路径与帧缓冲区安全

**建议修改位置：** rg_display.c、ili9341.h、rg_system.c、gbsp/main/main.c。

- 在 lcd_get_buffer(length) 检查请求长度；请求超过单个 DMA 缓冲容量时，要么拒绝并记录错误，要么拆分成多次发送，不能返回小缓冲区后继续写。
- 将 FPS 角标按安全行块绘制和发送，或把角标合成到已有画面行缓冲区。为 SPI bus 显式设定与最大分块匹配的 max_transfer_sz；角标开关开启时验证连续运行、屏幕边缘裁剪和队列释放。
- 为像素事务标记所属显示帧；在 spi_task 取到该帧最后一笔游戏像素事务的完成结果后，更新 LCD 完成计数和时间戳。角标流量独立计量，不混入游戏画面帧率。
- 将显示同步分成“源帧已被显示任务读完”和“SPI 队列已清空”两个语义。正常绘制继续异步；应用切换、关闭屏幕和测量时使用明确的 flush/wait。
- 为 GBA 源表面增加受控的缓冲区所有权：模拟器开始写某个 surface 前确认显示任务已读完该 surface。不要仅仅增加显示消息队列长度，因为这会延长源指针被使用的时间。
- 统计中至少区分：新生成但画面未变化的帧、提交帧、发生像素传输的帧、已完成传输的帧，以及显示角标事务。

**验收：** 角标开启不会写出 DMA 缓冲区边界；SPI 事务无尺寸错误或 panic；GBA 快速连续运行时无混帧；模拟器 FPS 与 LCD flush FPS 在日志中明确分栏。

### 阶段 2：调优 DMA 分块和事务队列

**当前值：** 每笔 4 行，即 320×4×2 = 2,560 字节；满屏理论上约 60 笔像素事务。现有 bus 配置没有填写 max_transfer_sz，ESP-IDF DMA 默认值为 4,092 字节。

按以下顺序 A/B 测试：

1. 4 行：基线。
2. 6 行：3,840 字节，仍低于默认 4,092 字节上限。
3. 8 行：5,120 字节，需显式增大 max_transfer_sz。
4. 在 DMA 内存和帧延迟允许时，再测试 12 或 16 行。

每个分块值测试 2、5、7、10 的设备事务队列深度时，须记录 DMA 缓冲池大小、最大在途事务、缓冲等待时间和帧延迟；避免队列扩大后画面越来越旧。板厂示例使用 7，ESP-IDF SPI LCD 示例说明可以配置较大的 transfer size 与事务队列，并提示更深的队列会占用更多内存：[ESP-IDF SPI LCD 指南](https://docs.espressif.com/projects/esp-idf/en/release-v6.1/esp32s31/api-reference/peripherals/lcd/spi_lcd.html)。

**选择标准：** 选择总帧延迟和 DMA 等待较低的设置，不以事务数量最少作为唯一标准。若从 4 行增大到 8 行只减少事务数、实测 FPS 却几乎不变，瓶颈是 SPI 线速而非事务开销。

### 阶段 3：调优 SPI 时钟

1. 保持当前 40 MHz 作为基准。
2. 在板厂示例基础上测试 48 MHz 和 60 MHz，并使用 API 和逻辑分析仪记录实际频率。
3. 每个频率验证颜色正确性、稳定传输、面板温升、音频欠载、蓝牙输入和 SD 卡读写。
4. 80 MHz 仅在面板规格、走线和时序裕量确认后作为实验项。即使达到 80 MHz，满屏理论上限也只有约 65 次/秒，留给命令与其他开销的余量很小。

**验收：** 选定频率在至少 10 分钟动态画面下没有颜色错乱、DMA 错误、复位或音频欠载。最终频率写入目标配置并附带实测吞吐与稳定性结果。

### 阶段 4：分别处理画面生成与模拟器 CPU 瓶颈

- 仓库根 sdkconfig 当前设置 CONFIG_COMPILER_OPTIMIZATION_DEBUG=y。用独立构建目录建立性能优化配置，在相同工具链、游戏和显示参数下与 Debug 配置对比；不要把切换构建优化和 SPI 频率测试混在同一组结果中：[sdkconfig](../sdkconfig#L1291-L1303)。
- DNESP32S31 目标 sdkconfig 已配置 CPU 320 MHz 和 PSRAM 250 MHz。先记录本次固件实际生效的配置；若已使用 320 MHz，继续提高 CPU 频率不应作为首要优化方向：[目标 sdkconfig](../components/retro-go/targets/dnesp32s31/sdkconfig#L5-L10)。
- 当前默认显示滤镜为 BOTH。分别比较 Filter OFF、HORIZ、VERT、BOTH，并记录转换耗时、传输字节和画质取舍：[显示默认设置](../components/retro-go/rg_display.c#L690-L702)。
- 如果静态场景显示有效、但动态场景字节数仍接近满屏，评估从逐行哈希升级到 tile/脏矩形；必须连同哈希 CPU 耗时一起测，不预设更细差异必然更快。
- 如果模拟器 ticks/s 已低于游戏目标而 SPI 带宽还有余量，使用核心级 profile 找模拟器 CPU 热点；如果模拟器 tick 足、LCD flush 落后，则优先处理显示路径。
- 自适应 frameskip 应结合真实 LCD flush 与积压/延迟指标；模拟器 tick 和音频时钟仍按游戏逻辑运行。按模拟器核心分别验证，尤其注意 SNES 的初始 frameskip=3 和系统自动调整行为。

**验收：** 固定游戏下持续 60 秒，记录模拟器 FPS、LCD flush FPS、音频欠载和帧延迟；滤镜或编译优化带来的变化能与 SPI 时钟带来的变化分开归因。

### 阶段 5：评估直接 PSRAM DMA 与硬件上限

ESP32-S31 的 SPI Master 支持以 SPI_TRANS_DMA_USE_PSRAM 直接 DMA PSRAM 数据，并说明该路径会与 MSPI 共用带宽，需检查传输失败标记：[S31 SPI Master 文档](https://docs.espressif.com/projects/esp-idf/en/release-v6.1/esp32s31/api-reference/peripherals/spi_master.html)。

只有源 surface 位于 PSRAM、像素格式与面板字节序一致，且不需要缩放、滤镜、调色板展开或逐像素转换时，才值得测试该路径。当前 rg_display.c 普遍会做映射和格式转换，直接 DMA 不能自动替代这一步。先用内存拷贝/带宽基准确认收益，再进行目标 ROM 验证。

若最终要求是稳定 60 次完整满屏更新/秒，SPI 单线方案应视作硬件带宽约束；评估可用的 I80/RGB 并行接口、引脚可用性与更换面板。单纯增大 DMA 队列或加 CPU 频率不能突破 SPI 的像素线速。

## 5. 量化验收与交付

每次优化对比同一 ROM、相同场景、相同缩放/滤镜、相同 CPU 配置，并保存 3 次 60 秒采样结果。

至少提交以下数据：

| 指标 | 记录内容 |
|---|---|
| 编译与设备 | ESP-IDF 版本、target、构建配置、固件标识、面板型号 |
| 时钟与传输 | 配置 SPI 时钟、API 实际时钟、逻辑分析仪 SCK、bytes/s、每帧事务数 |
| 帧率 | 模拟器 ticks/s、生成帧/s、提交帧/s、LCD flush 完成帧/s |
| 延迟与队列 | 画面转换时间、SPI 队列等待、DMA 缓冲等待、提交到 flush 的延迟 |
| 稳定性 | DMA 错误/超时、内存最低余量、音频欠载、画面撕裂观察、运行时长 |

通过标准：

- FPS 角标开启/关闭都无越界写、panic 或 DMA 事务长度错误。
- 显示任务不会读取已被模拟器覆盖的源帧缓冲区。
- 日志能区分模拟器速度和 LCD 完成传输速度；统计开启后不逐事务打印。
- 选定配置在重复测试中结果稳定，音频无欠载，设备无传输错误或复位。
- 满屏动态画面的实测 FPS 不超过对应 SPI 理论上限；局部更新结果同时报告像素 bytes/s，避免将静止画面的高 FPS 误认为满屏吞吐提升。

## 6. 开源参考

- [ESP-IDF v6.1 ESP32-S31 SPI Interfaced LCD](https://docs.espressif.com/projects/esp-idf/en/release-v6.1/esp32s31/api-reference/peripherals/lcd/spi_lcd.html)：DMA、最大 transfer size、事务队列深度的配置方式。
- [ESP-IDF v6.1 SPI LCD + LVGL 示例](https://github.com/espressif/esp-idf/blob/release/v6.1/examples/peripherals/lcd/spi_lcd_touch/main/spi_lcd_touch_example_main.c)：DMA draw buffer 与 on_color_trans_done 完成回调的用法。
- [ESP-IDF esp_lcd_panel_io API](https://github.com/espressif/esp-idf/blob/release/v6.1/components/esp_lcd/include/esp_lcd_panel_io.h)：颜色事务后台 DMA 发送，buffer 应在完成回调后回收。
- [LovyanGFX](https://github.com/lovyan03/LovyanGFX)：开源 SPI LCD 图形库，可参考异步 DMA 传输期间并行执行其他工作的设计。当前固件是 C 代码与自有显示接口，建议先吸收这些流水线和完成通知方法，不把替换整个图形库当成首选性能改动。
- 板载资料中的 10_spilcd 示例使用 ST7789、60 MHz 和队列深度 7，供同板时钟调优参考：[本地示例源码](<./【正点原子】ESP32S31开发板资料（A盘）/4，程序源码/1，基础例程-IDF版本/10_spilcd/components/BSP/LCD/spilcd.c#L50-L79>)。

