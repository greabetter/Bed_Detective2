# 病床体征监测终端（Bed_Detective2）

基于 **STM32F407VET6 + FreeRTOS + LVGL 9.5** 的体征监测终端：3.5 寸触摸屏做本地交互，显示血氧、心率、呼吸、体温，超阈值时三级报警。

> 本工程是从 `Bed_Detective` 分出来的**显示与交互验证分支**，主攻 ST7796 + 电容触摸这条链路。

**当前进度**：显示、触摸、界面框架、RTC、页面切换已跑通；传感器（MAX30102 / MLX90614 / HX711）待接入，界面数值暂用模拟数据。

---

## 硬件

| 项目 | 型号 / 参数 |
|---|---|
| 主控 | STM32F407VET6（Cortex-M4F，168 MHz，512 KB Flash / 192 KB RAM） |
| 显示屏 | 3.5" TFT，320×480，**ST7796**，SPI 接口 |
| 触摸 | **FT6336U** 电容触摸，I2C 接口，地址 `0x38` |
| RTC | LSE 32.768 kHz 晶振 |
| 调试串口 | USART1（PA9/PA10），115200 |
| 环境温湿度 | **AHT20**，I2C2，地址 `0x38` |
| 心率血氧 | **MAX30102**，I2C2，地址 `0x57` |
| 体表温度 | **MLX90614**（DCC 版，3V 供电），I2C2，地址 `0x5A` |
| 存储 | Micro SD 卡，SDIO **1 位模式** + DMA |
| 上位通信 | ESP8266 WiFi（待接入） |

### 接线

**显示（SPI1，最高 42 MHz）**

| ST7796 模块 | F407 |
|---|---|
| VCC / GND | 3.3V / GND |
| CS | PA4 |
| RESET | PC4 |
| DC | PA6 |
| SDI(MOSI) | PA7 |
| SCK | PA5 |
| LED | 3.3V |
| SDO(MISO) | 不接（Transmit Only） |

**触摸（I2C1，400 kHz）**

| 模块丝印 | 电容模式 | F407 |
|---|---|---|
| T_SDI | SDA | PB7 |
| T_CLK | SCL | PB6 |
| T_CS | RST | PC5 |
| T_IRQ | INT | 不接（轮询） |
| T_SDO | NC | 不接 |

> 注意：这块模块的 5 个触摸脚在**电阻模式下定义完全不同**，上表是电容模式。

**传感器（I2C2，400 kHz，PB10/PB11 共用）**

| 传感器 | 地址 | SCL | SDA | 供电 |
|---|---|---|---|---|
| AHT20（温湿度） | `0x38` | PB10 | PB11 | 3.3V |
| MAX30102（心率血氧） | `0x57` | PB10 | PB11 | 3.3V |
| MLX90614（红外测温） | `0x5A` | PB10 | PB11 | **3.3V（DCC 版不能接 5V）** |

> 三个器件地址不冲突，且都在同一个任务里串行访问，因此不需要总线互斥。
>
> MAX30102 模块 8 个引脚里只有 `VIN/GND/SCL/SDA` 要接；`INT` 可悬空，`RD/IRD` 是 LED 测试点，不用接。

**SD 卡（SDIO 1 位模式 + DMA）**

| SD 卡座 | F407 |
|---|---|
| CLK | PC12 |
| CMD | PD2 |
| D0 | PC8 |
| D1~D3 | 不接（1 位模式） |
| CD | GND（1 MΩ 下拉，始终认为卡在位） |

---

## 软件架构

### 任务

| 任务 | 优先级 | 栈 | 职责 |
|---|---|---|---|
| `myTask04` | Low | **4 KB** | 传感器采集 + SD 写卡：每 100 ms 读 FIFO，每 2 s 计算心率血氧、读环境温湿度与体表温度 |
| `lv_Timertask` | Low | **6 KB** | LVGL 主循环：`lv_timer_handler()`，5 ms 一轮 |
| `KEY_Task` | Low1 | 512 B | 30 ms 扫描按键，释放二值信号量 |
| `StartDefaultTask` | Normal | 512 B | 预留 |

```
myTask04 ─┬─ ppg_sample()      ──▶ MAX30102 FIFO ◀── I2C2
          ├─ ppg_calc()        ──▶ ui_vitals_set()  → 心率 / 血氧
          ├─ aht20_read_x10()  ──▶ ui_env_set()     → 环境温湿度
          ├─ mlx90614_read_x10()──▶ ui_temp_set()   → 体表温度
          └─ osMessageQueueGet(log_q) ──▶ f_printf ──▶ SDIO ──▶ SD 卡

KEY_Task ──信号量──▶ lv_Timertask ──lv_timer_handler()──▶ disp_flush() ──SPI1+DMA──▶ ST7796
                          │
                          ├── indev_read_cb() ◀── I2C1 ◀── FT6336U
                          ├── vitals_cb()     ◀── 读 s_ppg_hr / s_ppg_spo2 / s_body_t10
                          └── env_cb()        ◀── 读 s_env_t10 / s_env_h10
```

**重要约定：LVGL 的所有 API 只在 `lv_Timertask` 中调用。** 其他任务只写共享变量或投递消息，不碰控件。

### LVGL 关键配置

| 配置 | 值 | 说明 |
|---|---|---|
| `LV_COLOR_DEPTH` | 16 | RGB565 |
| `LV_MEM_SIZE` | **48 KB** | 双缓冲占用了额外 RAM，从 64 KB 下调 |
| `LV_USE_OS` | **`LV_OS_NONE`** | 单任务访问，不需要锁（配 `FREERTOS` 会死锁，见踩坑 5） |
| `LV_DEF_REFR_PERIOD` | 33 ms | ≈30 fps |
| 显示缓冲 | **双缓冲** 2 × (320 × 30 × 2) = 38.4 KB | PARTIAL 局部刷新，DMA 发送时 CPU 渲染另一块 |
| 颜色格式 | `LV_COLOR_FORMAT_RGB565_SWAPPED` | ST7796 走 SPI 需要高字节先发 |
| 编译优化 | **`-Os`** | Debug 用 `-O0` 会 Flash 溢出且渲染慢 3–5 倍 |

---

## 界面

### 主界面

```
┌──────────────────────────┐
│ ● NORMAL        12:30    │  状态条：绿/黄/红 + LED + RTC 时间
├──────────────────────────┤
│   SpO2      97     %     │  28 号字
│   HR        86    bpm    │
├──────────────────────────┤
│   RR        --    /min   │  无传感器时显示 "--"
│   SKIN      33.7   C     │  红外体表温度（MLX90614）
├──────────────────────────┤
│ [DETAIL] [TREND] [ENV]   │  三个按钮，400 ms 防重入
└──────────────────────────┘
```

### 环境页（点 ENV 进入）

```
┌──────────────────────────┐
│ [BACK]                   │
│  ENVIRONMENT (AHT20)     │
│                          │
│   TEMP      24.6   C     │  环境温度
│   HUMI      58.3   %RH   │  环境湿度
└──────────────────────────┘
```

- 文案全英文：Montserrat 只有 ASCII，中文需要单独做子集字体
- 颜色编码遵循医疗报警约定：`#00C853` / `#FFB300` / `#D50000`
- 数据缺失时显示 `--` 而不是 0，避免误触发报警配色
- 切页用 `LV_SCR_LOAD_ANIM_NONE`：SPI 屏上全屏动画太慢，容易堆积触摸事件
- 环境页常驻：返回时用 `auto_del = false`，避免删除后控件指针悬空

---

## 构建

1. 下载 [LVGL 9.5](https://github.com/lvgl/lvgl)，把 `lvgl` 目录放到工程根目录
2. 删除 `lvgl/src/drivers`（PC 平台驱动）和 `lvgl/src/libs` 下依赖外部库的目录（thorvg、libpng、libjpeg_turbo、libwebp、freetype、ffmpeg、rlottie、gltf、svg）
3. `lv_conf.h` 顶部 `#if 0` 改为 `#if 1`
4. STM32CubeIDE 打开工程，确认优化等级为 `-Os`，Build
5. `Debug/Bed_Detective2.elf` 时间戳必须是新的，再下载

> 仓库不含 `lvgl/` 目录：第三方库 400+ 文件、20 MB。

---

## 踩坑记录

每一条都真实卡了一小时以上，记下来免得重犯。

### 1. 改了代码却没有任何变化

CubeIDE 在**编译失败时仍会把上一次成功的 ELF 烧进去**，看起来"下载成功、程序在跑"，其实跑的是旧代码。

**对策**：每次下载前确认 `Debug/*.elf` 的时间戳晚于最后一次修改。

### 2. `file format not recognized`

ELF 文件头变成 `00 00 00 00`（构建被中断）。删掉 ELF → `Project → Clean` → 重新 Build。

### 3. Flash 溢出 41 KB

Debug 配置默认 `-O0`，LVGL 在 `-O0` 下体积接近 `-Os` 的两倍。

**对策**：`Tool Settings → Optimization → -Os`。顺带渲染速度提升 3–5 倍。

### 4. `LVGL ASSERT: obj != NULL`（卡在 `lv_label_set_text_vfmt`）

LVGL 内存池不足，`lv_label_create()` 返回 NULL，后续 `lv_label_set_text_fmt()` 直接断言。

**对策**：`LV_MEM_SIZE` 提到 **64 KB**（32 KB / 48 KB 都不够这个界面）。

### 5. 卡在 `lv_timer_handler()`，RTOS 里任务显示"挂起"

`lv_timer_handler()` 第一件事是 `lv_lock()`。当 `LV_USE_OS = LV_OS_FREERTOS` 时，这个互斥量在移植后进了异常状态，任务永远等锁——**不是死循环，是死锁**。

**对策**：改成 `LV_USE_OS = LV_OS_NONE`，并严格遵守"LVGL 只在 LVGL 任务里调用"。

> 排查线索：任务状态是"挂起"而不是"运行"，说明它在阻塞，不是死循环。

### 6. 触摸假点导致界面自动切页

无手指时 FT6336U 仍偶发上报触摸点，触发 `CLICKED`，配合切页动画产生"自动切换又切回来"。

**对策**：三层防护

```c
/* ① 点数必须为 1~2 */
if (n == 0 || n > 2) return false;
/* ② 坐标必须在屏幕范围内 */
if (tx >= 320 || ty >= 480) return false;
/* ③ 连续 3 次按下才认为有效，连续 2 次松开才释放 */
```

### 7. 屏幕整体反色

蓝色显示成黄色、红色发青 → 面板默认处于反显状态。

**对策**：初始化末尾发 `0x21`（INVON）。不同批次模块可能相反，`0x20` / `0x21` 互换即可。

### 8. `lv_label_set_text_fmt` 里 `%f` 输出成 "f"

LVGL 自带 `lv_snprintf` 不支持浮点（`LV_USE_FLOAT 0`）。

**对策**：温度用整数放大十倍处理，`"%d.%d"` 拼接显示，全程不碰浮点。

---

---

### 9. LVGL 缓冲区未对齐导致任务静默死亡

`static uint8_t draw_buf[...]` 默认只有 **1 字节对齐**，而 LVGL 要求 **4 字节以上**：

```c
LV_ASSERT_FORMAT_MSG(buf1 == lv_draw_buf_align(buf1, cf), "buf1 is not aligned");
```

断言 → `lv_assert_failed()` → LVGL 任务原地死掉。**不报 HardFault、不重启**，现象只是"屏幕停在花屏、`disp_flush` 一次都不被调用"。

**对策**：

```c
static uint8_t draw_buf[W * H * 2] __attribute__((aligned(8)));
```

> PC 模拟器上永远遇不到（x86 分配天然对齐），只有上 MCU 才会踩。

### 10. SPI 方向：2LINES 也能用（易误判）

排查"花屏"时一度怀疑是全双工模式下 MISO 悬空导致 OVR 中断，实际验证：**`SPI_DIRECTION_2LINES` 下阻塞发送和 DMA 发送都正常**，`HAL_SPI_Transmit_DMA` 的完成回调会清 OVR。

真正的元凶是对齐问题（见第 9 条）。**注意不要被"同时改了两处、现象变了"误导归因**——改 1LINE 后仍然花屏，说明方向无关。

当前工程用 `SPI_DIRECTION_1LINE`（屏幕只写不读，更省事），但这不是必须的。

---

## SD 卡数据记录

体征数据以 CSV 格式记录到 SD 卡，用于事后导出分析。

### 硬件与接口

| 项目 | 说明 |
|---|---|
| 卡座 | 板载 SD 卡槽，SDIO 接口（U5） |
| 连线 | CLK=PC12，CMD=PD2，D0=PC8，D1=PC9，D2=PC10，D3=PC11 |
| 工作模式 | **1 位（SD 1 bit）**，24 MHz |
| 文件系统 | FATFS，FAT32，LFN 静态缓冲 |
| 注意 | CubeMX 生成的 `BusWide` 恒为 1B（已知 bug）；若要用 4 位需在 `USER CODE BEGIN SDIO_Init 2` 手动改 4B |

> 4 位模式需要 CMD/DAT0~3 有可靠上拉。本板原理图未画外部上拉，仅靠 MCU 内部约 40 kΩ 时，切 4 位会在 ACMD6 阶段 CRC 出错——此时降到 1 位或降频（ClockDiv=6）即可。

### FATFS 配置

```c
/* USER CODE BEGIN SDIO_Init 2 */
hsd.Init.BusWide  = SDIO_BUS_WIDE_1B;   /* 1 位模式 */
hsd.Init.ClockDiv = 0;                  /* 48 MHz / 2 = 24 MHz */
/* USER CODE END SDIO_Init 2 */
```

- `f_mount(&fs, "", 1)` 会经 `disk_initialize → BSP_SD_Init → HAL_SD_Init` 完成全部初始化，**不要在其他地方重复调用 `HAL_SD_Init`**
- `bsp_driver_sd.c` 里强制切 4 位的 `HAL_SD_ConfigWideBusOperation(..., SDIO_BUS_WIDE_4B)` **必须注释掉**，否则会因切换失败返回 `mount = 3`
- SDIO **必须配 DMA**（SDIO_RX = DMA2 Stream3 Ch4，SDIO_TX = DMA2 Stream6 Ch4），因为 `sd_diskio.c` 的读路径就是 DMA + 消息队列

### 数据流

```
UI 模拟/传感器任务 ──osMessageQueuePut──▶ log_q ──▶ StartTask04（低优先级）
                                                      └─ f_printf + f_sync
```

- `FATFS` / `FIL` 必须声明为 **static**（结构体约 550 字节，放任务栈上会导致栈溢出）
- 写卡任务栈需 ≥ 4 KB
- `f_sync` 每条一次，防掉电丢数据

### 文件格式

`vitals.csv`（追加写入）：

```csv
time,hr,spo2,temp_x10,rr
2026-11-30 05:20:11,75,99,365,14
```

时间来自 RTC（LSE），温度放大 10 倍存整数，全程不碰浮点。

### 踩坑

| 现象 | 原因 | 解决 |
|---|---|---|
| `HAL_SD_Init = 1` | CMD 线无上拉，卡不响应 | GPIO 配 `GPIO_PULLUP` |
| `wide = 1`（4 位切换失败） | 24 MHz + 无外部上拉 | 改 1 位，或降到 6 MHz |
| `mount = 3`（NOT_READY） | `bsp_driver_sd.c` 强制切 4 位失败 | 注释该段 |
| **HardFault，BFAR=0x20020000** | SDIO DMA 未配置，`HAL_DMA_Start_IT(NULL)` | CubeMX 开 SDIO_RX/TX DMA + NVIC |

## 心率血氧算法（MAX30102 + PPG）

### 数据链路

```
MAX30102 ──FIFO(6字节/样本: RED+IR)──▶ ppg_sample()（每 100ms）──▶ 环形缓冲
                                                                    │
                                                       ppg_calc()（每 2s）
                                                                    │
                                          ┌─────────────────────────┴──────────┐
                                          ▼                                    ▼
                                   ui_vitals_set()                    vitals_cb（LVGL）
                                          │                                    │
                                   主界面 HR/SpO2                     SD 卡 CSV 记录
```

### 关键参数

| 参数 | 值 | 说明 |
|---|---|---|
| `SPO2_CONFIG` | `0x27` | ADC 4096nA / 采样 100Hz / 脉宽 411us |
| `FIFO_CONFIG` | `0x5F` | 4 样本平均 + **ROLLOVER 开** + 几乎满 15 |
| 实际 FIFO 输出率 | **25 Hz** | 100 Hz ÷ SMP_AVE(4) |
| 缓冲长度 | 320 样本 | 25 Hz 下约 12.8 秒 |
| 启动门槛 | 150 样本 | 6 秒，保证至少 4 个完整心跳 |

### 处理链

```
原始样本
  → ① 5 点滑动平均（去高频噪声）
  → ② 减去 ±8 点滑动均值（高通，去基线漂移）
  → ③ 自相关求周期（lag 8~43 样本 = 35~187 bpm）
  → ④ 输出平滑（突变时慢跟随）
```

**血氧**用比值法：

```
R    = (rms_RED / DC_RED) / (rms_IR / DC_IR)
SpO2 = 110 - 25 × R        （钳位 70~100，未标定）
```

用 **RMS** 而不是峰峰值，避免一次手指移动就把比值带偏。

### 踩坑

**11. 采样率不是 100 Hz**

`FIFO_CONFIG` 的 `SMP_AVE=4` 会让 FIFO 输出变成 **25 Hz**。按 100 Hz 算，心率会放大近 4 倍（实测显示 113 bpm，真实约 70）。

**12. 高通窗口不能太长**

最初用 ±25 点（2 秒）滑动均值做高通，结果**把周期 0.8 秒的脉搏本身平均掉了**，交流分量从几千掉到 35 个计数。改成 ±8 点（0.68 秒）后恢复正常。

**13. 自相关必须优先取基频**

自相关在真实周期 `T` 和 `2T` 处都会出现峰值。最初取"相关值最大"的那个，噪声一抖就在 `T`/`2T` 之间跳，心率呈现 **88 ↔ 44** 的成倍跳变。

对策：在所有满足 `corr ≥ 0.90 × max` 的**局部极大**中，取**最小的 lag**。

**14. 弱信号下峰值检测不可靠**

`smp_ave` 平滑后，静息状态的脉搏调制深度只有 0.02%~0.1%，峰值检测在噪声里找峰，心率会乱跳。自相关只看"波形是否周期性重复"，不依赖幅度，`corr` 还能直接作为可信度指标（>0.4 可信）。

**15. MAX30102 的 FIFO 必须连续读**

单字节读 `0x07` 不会推进读指针，会反复返回同一个字节（`0x15`，恰好等于 PART_ID），被解析成 70933 这种假数据。必须一次突发读 `n × 6` 字节。

### 调试输出

```c
PPG dbg: n=266 mod=0 rmsIR=100 rmsRED=50 corr=60 lag=17 hr=86
```

| 字段 | 含义 | 正常值 |
|---|---|---|
| `n` | 缓冲样本数 | 150~320 |
| `mod` | 调制深度千分比 | 0~10（弱） |
| `rmsIR` | 红外交流 RMS | 50~4000 |
| `corr` | **自相关可信度** | **> 40** |
| `lag` | 周期（样本数） | 16~20（75~94 bpm） |
| `hr` | 心率 | 60~100 |

**`corr < 25` 时判为无效**，界面显示 `collecting`。

## 进度

- [x] FreeRTOS 任务框架 + 信号量
- [x] LVGL 9.5 移植（SPI 显示、局部刷新）
- [x] ST7796 显示 + 颜色校正
- [x] FT6336U 触摸（含去抖）
- [x] 主页界面（状态条 + 四参数 + 按钮）
- [x] 页面切换（防重入）
- [x] RTC 时间（LSE + 备份寄存器）
- [x] 编译优化与内存调优
- [x] SD 卡数据记录（FATFS + CSV，1 位 SDIO + DMA）
- [x] SPI DMA 刷屏 + 双缓冲
- [x] 传感器接入：AHT20（环境温湿度）
- [x] 心率血氧（MAX30102 + 自相关算法）
- [ ] 体表温度（MLX90614）与体重（HX711）
- [ ] 报警状态机 + 声光报警
- [ ] 趋势页（`lv_chart`）
- [ ] WiFi 上报（ESP8266）

---

## 许可

仅用于学习与毕业设计。第三方库遵循各自许可（LVGL MIT、ST HAL BSD-3-Clause、FreeRTOS MIT）。
