# 车载监测终端（STM32F407 + FreeRTOS + Qt 6）

车载 CAN 总线监测与告警系统，由下位机固件和 Qt 上位机两部分组成。

下位机采集车辆姿态、车速和温湿度，按 J1939 契约广播到 CAN 总线并在本地声光告警，同时经 ESP8266 上报云端，用板载 W25Q128 记录断电不丢的黑匣子事件；上位机通过 SLCAN 适配器（CANable）或板载串口镜像做实时监视、请求应答、趋势曲线与告警日志。

> 报文布局、周期与取值规则以 [`docs/J1939-PGN契约.md`](docs/J1939-PGN契约.md)（v1.6）为唯一依据。

## 系统架构

```
                 ┌──────────────► 板载 OLED + LED + 蜂鸣器（本地）
传感器 ─► 告警判断 ┤
                 └──► J1939 广播 ──► CAN 总线 ──► CANable / 板载 CH340 ──► Qt 上位机
                                              │
                                              └──► ESP8266 ──► 巴法云（MQTT）──► 手机 / 网页

上位机 ──► PGN 65281（告警阈值）──► CAN 总线 ──► 终端
云端   ──► car1cmd（告警阈值） ──► ESP8266  ──► 终端
```

本地告警完全不依赖通信：任何一条通信链路断开，都不影响采集、判级和声光提示。

## 功能

### 下位机（STM32F407ZET6 + FreeRTOS 11.3）

| 功能 | 说明 |
|---|---|
| 多传感器采集 | MPU6050 姿态（互补滤波）、DHT11 温湿度、电位器 → 车速、第二路 ADC → 踏板 |
| 多任务 | `led` / `sensor` / `j1939` / `can` / `oled_ui` / `cloud` / `blackbox` / `sysmon` 共 8 个任务；I2C 与 USART1 各一把互斥锁，其余共享数据用短临界区 |
| CAN + J1939 | 250 kbit/s，4 路周期广播、59904 请求应答、65281 阈值下发（写入 Flash，掉电保留） |
| 本地人机 | SSD1306 OLED 三个页面 + 告警页，按键翻页 / 消音 / 回主页 |
| 分级告警 | 超速、水温、侧倾、传感器掉线；LED 快闪、蜂鸣器短鸣、OLED 强制切告警页 |
| 可靠性 | IWDG 2 s + 任务心跳监控、栈溢出 / 堆失败钩子、上电 CAN 回环自检、复位原因可读 |
| 上云 | ESP8266 AT → WiFi → MQTT → 巴法云，每秒一条 JSON 遥测，支持云端下发阈值，断线自动重连 |
| 黑匣子 | W25Q128 扇区环形记录 BOOT / ALARM / THRESH 事件，带 CRC16，串口输入 `$BB` 导出 |

### 上位机（Qt 6 Widgets）

| 页面 | 内容 |
|---|---|
| 整车总览 | 车速表、踏板表、KPI 卡、车身姿态、节点状态灯、近 60 秒趋势曲线 |
| CAN 总线 | 报文表、按 ID 过滤、任意帧发送、J1939 请求（PGN 59904）、DBC 加载、CSV 导出 |
| 告警日志 | 只记录等级变化和设备上下线，按类型过滤、导出 CSV，自动落盘 |
| 系统设置 | 串口选择与连接、CAN 速率、告警阈值下发（PGN 65281） |

- 分层：`ui → core → hal` 单向依赖。UI 不碰帧字节，core 只依赖 QtCore，换总线硬件只需新增一个 `ICANBus` 实现。
- 数据源只有一条真实串口（SLCAN）；`SimCanBus` 虚拟 ECU 仅在 `config.ini` 写 `mode=simulation` 时启用。
- 不可用值（`0xFF` / `0xFFFF`）显示为 `--`，不用 0 冒充。

## 目录结构

```
.
├── docs/                             项目文档（契约、架构、联调、调试案例）
├── PROJECT/stm32f407+FreeRTOS/       下位机固件（Keil MDK 工程）
│   ├── rtos 11.3.uvprojx
│   ├── User/                         启动编排、任务创建
│   ├── APP/                          业务层：采集 / 告警 / J1939 / CAN / 上云 / 黑匣子 / 心跳监控
│   ├── BSP/                          外设驱动：CAN、USART、I2C、ADC、MPU6050、DHT11、ESP8266、W25Q128、IWDG
│   ├── DSP/                          LED、蜂鸣器、按键、延时
│   ├── OLED/                         SSD1306 驱动、字库、页面
│   ├── FreeRTOS/                     内核源码（heap_4，RVDS / ARM_CM4F 端口）
│   ├── RTE/                          启动文件与系统文件
│   └── tests/                        告警规则的 PC 侧测试
└── qt上位机/stm32_CarMonitor/        上位机（Qt 6 / qmake）
    ├── MyCarMonitor.pro
    ├── src/core/                     帧 → 物理值（只依赖 QtCore）
    ├── src/hal/                      ICANBus 抽象：SLCAN 真实总线 / 虚拟 ECU
    ├── src/ui/                       整车总览 / CAN 总线 / 告警日志 / 系统设置
    └── tests/                        协议层无界面单测
```

## 硬件

| 部件 | 型号 / 接口 | 引脚 |
|---|---|---|
| 主控 | STM32F407ZET6 | — |
| CAN 收发器 | TJA1050，CAN1，250 kbit/s | PD0 / PD1 |
| 姿态传感器 | MPU6050，软件 I2C | PB8 / PB9 |
| 温湿度 | DHT11，单总线 | PG9 |
| 车速 / 踏板 | 电位器 / ADC | PA5 / PF6 |
| 显示 | SSD1306 0.96" OLED，软件 I2C（与 MPU6050 共用总线） | PB8 / PB9 |
| 指示 | LED / 有源蜂鸣器 | PF9 / PF8 |
| WiFi | ESP8266（AT 固件），USART3 | PB10 / PB11 |
| 黑匣子 | W25Q128 SPI Flash，SPI1 | PB3 / PB4 / PB5，CS = PB14 |
| USB 串口 | CH340，USART1 115200 8-N-1（串口镜像） | PA9 / PA10 |

接线图、端口分配与供电约束见 [`docs/交接摘要.md`](docs/交接摘要.md)。

> 板载 TFT LCD 与 CAN1 复用 PD0/PD1，二者只能选其一，本项目选 CAN + I2C OLED。

## 通信契约（摘要）

终端地址 `SA = 0x80`，29 位扩展帧，每帧固定 8 字节，多字节量小端。

| PGN | 周期 | CAN ID | 方向 | 内容 |
|---|---|---|---|---|
| 65265 | 100 ms | `0x0CFEF180` | 终端 → 总线 | 车速（1/256 km/h）、踏板（%） |
| 65280 | 200 ms | `0x18FF0080` | 终端 → 总线 | 侧倾 / 俯仰 / 横摆（0.1°）、告警级、状态位、诊断位 |
| 65262 | 1 s | `0x18FEEE80` | 终端 → 总线 | 冷却液温度（1 ℃/bit，偏移 −40） |
| 65269 | 1 s | `0x18FEF580` | 终端 → 总线 | 环境温度、湿度（×0.4） |
| 59904 | 事件 | `0x18EA80F9` | 上位机 → 终端 | 请求某个 PGN，终端立即补发一次 |
| 65281 | 事件 | `0x18FF01F9` | 上位机 → 终端 | 下发 4 个告警阈值（B5 魔数 `0xA5`） |

串口镜像（USART1 / CH340，115200 8-N-1）把终端发出的帧转成 SLCAN 文本帧：`T` + 8 位十六进制 ID + DLC + 数据 + `\r`。上位机的 `RealCanBus` 对 CANable 和串口镜像用同一套解析。

## 构建

### 下位机

环境：Keil MDK 5、ARM Compiler 5（ARMCC V5.06，工程按 C90 编写）、CMSIS 5.0.1、Keil STM32F4xx_DFP 1.0.8。

1. 配置云端凭据：把 `PROJECT/stm32f407+FreeRTOS/APP/cloud_config.example.h` 复制为同目录下的 `cloud_config.h`，填入 WiFi 和巴法云私钥。留空表示未配置，固件不会联网，其余功能不受影响。
2. 用 Keil 打开 `PROJECT/stm32f407+FreeRTOS/rtos 11.3.uvprojx` 编译，产物在 `Objects/Template.axf`。命令行方式：

   ```bat
   "<Keil 安装目录>\UV4\UV4.exe" -b "rtos 11.3.uvprojx" -j0 -o build.log
   ```

3. 烧录后上电 20 s 内 OLED 正常显示、CAN 总线有帧。

告警规则的 PC 侧测试见 `PROJECT/stm32f407+FreeRTOS/tests/test_alarm.c`，编译方法在该文件头部注释里。

### 上位机

环境：Qt 6（mingw_64）+ MinGW，需要模块 Core、Gui、Widgets、Sql、Network、SerialPort、Charts。

```bash
cd "qt上位机/stm32_CarMonitor"
qmake MyCarMonitor.pro && mingw32-make -j8      # 产物：bin/stm32carmonitor.exe

cd tests && qmake test_protocol.pro && mingw32-make -j8 && ./bin/test_protocol.exe   # 协议层单测，无界面
```

首次运行会在 exe 同目录释放 `config.ini`。在「系统设置」页选择串口并点「连接」，状态栏显示 `● 在线` 即链路正常。

## 关键验收动作

| 验收项 | 操作 | 期望结果 |
|---|---|---|
| J1939 广播 | 任意 CAN 工具挂总线 | 65265 每 100 ms、65280 每 200 ms、65262 与 65269 每 1 s |
| 请求应答 | 发送 `T18EA80F98EEFE000000000000\r` | 100 ms 内收到 `0x18FEEE80` 应答 |
| 分级告警 | 电位器拧过 90 / 110 | 告警级 1 / 2，OLED 弹告警页，回落到 85 以下清零 |
| 上云 | MQTTX 订阅 `car1` | 每秒一条 JSON |
| 云端改阈值 | 向 `car1cmd` 发布 `{"spd_warn":70}` | 遥测 `sw` 变 70，车速 ≥ 70 即 2 级告警 |
| 看门狗 | 人为卡死某个任务 | 2 s 内 IWDG 复位，复位原因可从 65280 读出 |

## 文档

| 文档 | 内容 |
|---|---|
| [`任务目标与范围.md`](docs/任务目标与范围.md) | 验收基线，明确做了什么、不做什么 |
| [`总体架构思路.md`](docs/总体架构思路.md) | 分层、任务模型、数据流、关键取舍 |
| [`J1939-PGN契约.md`](docs/J1939-PGN契约.md) | 报文布局、周期、取值规则（v1.6） |
| [`代码阅读顺序.md`](docs/代码阅读顺序.md) | 按文件给出的阅读路线 |
| [`交接摘要.md`](docs/交接摘要.md) | 硬件接线、引脚分配、端口、环境与已知约束 |
| [`上云联调.md`](docs/上云联调.md) | 巴法云配置、MQTTX 验收、下行指令 |
| [`串口镜像联调.md`](docs/串口镜像联调.md) | 板载 CH340 通道联调 |
| [`CANable接入说明.md`](docs/CANable接入说明.md) | SLCAN 适配器接线与配置 |
| [`告警与LED指示.md`](docs/告警与LED指示.md) | 告警规则、回差与指示方式 |
| [`调试案例集.md`](docs/调试案例集.md) | 现象 → 排查 → 根因 → 修复 → 教训 |
| [`vehicle.dbc`](docs/vehicle.dbc) | 按契约编写的 DBC，供上位机加载 |

上位机的分层约束、命令行模式和已知限制见 [`qt上位机/stm32_CarMonitor/README.md`](qt上位机/stm32_CarMonitor/README.md)。

## 范围说明

- 原始大纲中的 LVGL + 板载 LCD + 触摸被硬件否决（与 CAN1 抢 PD0/PD1），改为 I2C OLED + 按键。
- 明确不做：UDS、Modbus、SQLite、上位机 MQTT 客户端、登录权限、历史回放。
- 当前为单节点终端，固定 `SA = 0x80`，未实现地址声明（PGN 60928）、传输协议（TP）和 DM1。
