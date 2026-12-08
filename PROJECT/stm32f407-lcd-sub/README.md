# stm32f407-lcd-sub —— 副板固件（触摸屏 + RS485 从站）

跑在黄色副板（粤嵌 Cortex-M4 开发板，STM32F407ZET6）上的独立 Keil 工程。

副板只做两件事：通过 RS485 从主板（蓝色板）收数据，显示在 2.8 寸 ILI9341
电阻触摸屏上；手指左右滑动翻页。它不采集传感器、不做告警判断，屏幕上的
数值和告警标记全部来自主板写进来的寄存器。

主板上对应的那一半（Modbus 主站）在 `../stm32f407+FreeRTOS/` 里开发，
完成后两板联调。副板现在只显示 RS485 实时数据：主板没上线时数值显示
`--`，状态行提示“主板离线”。

## 目录

| 路径 | 内容 |
|---|---|
| `lcd_sub.uvprojx` | Keil MDK 工程（ARM Compiler 5，FreeRTOS 11.3，SPL） |
| `User/main.c` | 启动编排、LED 指示任务、HardFault 闪灯 |
| `APP/app_rs485.c` | 任务 `modbus`：收帧 → 应答 → 交给界面；`$RS` 命令 |
| `APP/app_modbus.c` | Modbus RTU 从站协议层（纯逻辑，PC 上可测） |
| `APP/app_ui.c` | 任务 `ui`：触摸扫描、四个页面的版面和刷新 |
| `APP/ui_gesture.c` | 纯逻辑：把触摸采样序列判定成“上一页 / 下一页”，不碰硬件，PC 上可测 |
| `APP/mb_regs.h` | 寄存器表。主板、副板各有一份，改动时两边同步 |
| `APP/sysmon.c` `APP/applog.c` | 心跳监控 + 看门狗、日志码（与主板工程同构） |
| `BSP/rs485.c` | USART2（PA2/PA3）+ 方向脚 PG8，中断接收 + 环形缓冲 |
| `BSP/usart1.c` | 调试串口，115200 |
| `LCD/` | `lcd.c` 厂商 ILI9341 驱动、`touch.c` XPT2046、`lcd_text.c` UTF-8 文字、字库 |
| `tools/gen_font_cn.ps1` | 从界面源码重新生成汉字点阵 |
| `tests/test_modbus.c` | Modbus 协议层的 PC 侧测试（**已移出工程，见下**） |
| `tests/test_gesture.c` | 左右滑动判定的 PC 侧测试（**已移出工程，见下**） |

> **2026-12-06 工程清理**：`Objects/`、`Listings/` 内容与各类 `.log`、`*.uvguix.*` 已清除，
> 两个目录保留为空。`tests/` 下两个 PC 侧测试为不参与 Keil 构建的手写测试文件，
> 按清理要求一并移出，现存放于工作区 `.workbuddy/cleanup_backup_2026-12-06/sub/tests/`，
> 需要跑单测时拷回 `tests/` 即可。完整清理范围、删除项与最终目录树见
> `docs/工程清理记录.md`。
>
> 注意：清空 `Objects/` 后 `.axf` 不存在，**烧录前必须先 `UV4 -b` 构建**。

## 接线与跳线

| 连接 | 做法 |
|---|---|
| 屏幕 | 2.8 寸模块的 34 针排针直接插在副板的 TFTLCD 排座上；模块上 J1 保持短接（3.3 V 供电） |
| 调试串口 | 板载 CH340 接 USART1，USB 连电脑，115200 8N1。上电后第一行是 `lcd_sub: LCD ID=0x9341` |
| RS485 | 主板 J9 的跳线帽拨到 RS485 一侧；主板 J16（A / B / GND）接副板 RS485 端子 **2 = A、1 = B**（端子上没有地），地线从副板 P5 排针第 4 脚取 |
| 副板 UART2 | 2×3 跳线排上，跳线帽竖着插在 RS485 一侧（3–5、4–6 两对） |

## 编译与烧录

用 Keil 打开 `lcd_sub.uvprojx`，Build 后直接 Download（ST-Link，SWD）。
工程默认不生成 HEX，和主板工程一致；要用别的烧录工具时，在
Options → Output 里勾上 Create HEX File。

命令行编译：

```
"D:\Keil5 MDK\UV4\UV4.exe" -b lcd_sub.uvprojx -j0 -o build.log
```

## 页面

| 页 | 内容 |
|---|---|
| 整车 | 车速（大字）、踏板进度条、侧倾 / 俯仰 / 横摆 |
| 环境 | 冷却液温、环境温度、湿度，各带进度条；水温 ≥ 95 ℃ 标红 |
| 告警 | 五个告警源各自显示“正常 / 触发”：超速、水温、侧倾、姿态传感器、温湿度传感器 |
| 系统 | 主板链路、收帧 / 校验错计数、IMU / 温湿度 / CAN / 云 四个在线方块、触摸原始坐标、运行时间 |

不可用的值显示 `--`，不用 0 冒充：数据有效位没置位时车速和踏板不可用，
IMU 位没置位时三个姿态角不可用，CAN 位没置位时冷却液温不可用，
温湿度位没置位时环境温度和湿度不可用。

## 调试开关

| 开关 | 位置 | 作用 |
|---|---|---|
| `TOUCH_H_AXIS_Y` | `APP/app_ui.c` | 触摸轴和屏幕左右方向的对应。左右滑不翻页、上下滑反而翻页时改 0 |
| `TOUCH_H_MIRROR` | `APP/app_ui.c` | 手指往右滑却翻到下一页时改 1 |
| `UI_SWIPE_MIN` `UI_SWIPE_RATIO_NUM/DEN` | `APP/ui_gesture.h` | 滑动判定：左右位移至少 250（原始值 0~4095），并且是上下位移的 1.5 倍以上 |
| `RS485_DEBUG_ECHO` | `APP/app_rs485.c` | 1 = 把收发的每一帧以十六进制打到调试串口。联调完改 0 |

调试串口输入 `$RS` 回车：打印链路状态（WAIT / ONLINE / OFFLINE）、收帧统计和整张寄存器表。

触摸方向不知道对不对时，先滑到“系统”页按住屏幕，页面上会显示原始坐标
`x=` `y=`，按住左边和右边各看一次就知道哪个轴是左右、往哪边增大。

## 寄存器表

Modbus RTU 从站，地址 1，19200 8N1，支持功能码 0x03（读）、0x06（写单个）、
0x10（写多个）。主板每 200 ms 用 0x10 把 0x0000–0x0009 整块写进来；
0x0010–0x0013 是副板自己的诊断信息，主板用 0x03 读回。
唯一权威的定义在 `APP/mb_regs.h`，改表先改它。

| 地址 | 含义 | 取值 |
|---|---|---|
| 0x0000 | 车速 | ×256 km/h |
| 0x0001 | 踏板 | %，0xFFFF = 不可用 |
| 0x0002 | 冷却液温 | ℃，int16 |
| 0x0003 | 环境温度 | ℃，int16 |
| 0x0004 | 湿度 | %，0xFFFF = 不可用 |
| 0x0005 | 侧倾角 | ×0.1 °，int16 |
| 0x0006 | 俯仰角 | ×0.1 °，int16 |
| 0x0007 | 横摆角速度 | ×0.1 °/s，int16 |
| 0x0008 | 告警 | 低字节 = 等级（0 正常 / 1 注意 / 2 警告），高字节 = 告警位图 |
| 0x0009 | 状态位 | 见下 |
| 0x0010 | 固件版本 | 0x0100 = v1.0 |
| 0x0011 | 运行时间 | 秒 |
| 0x0012 | 收到的合法帧数 | |
| 0x0013 | 校验错的帧数 | |

告警位图（0x0008 高字节）：bit0 超速、bit1 水温、bit2 侧倾、bit3 姿态传感器、bit4 温湿度传感器。

状态位（0x0009）：bit0 IMU、bit1 DHT11、bit2 CAN、bit5 数据有效、bit6 MQTT 已连接、bit7 ESP 已应答。

## 改界面文字

ARM Compiler 5 在中文 Windows 上按 GBK 读源码，字符串里直接写 UTF-8 中文
会报“缺右引号”。所以界面文字一律写成 `"\xNN"` 转义的宏（`T_xxx`，原文字
放在旁边的注释里）；注释里直接写中文没有问题。

新增或修改汉字后，在工程目录运行：

```
powershell -File tools\gen_font_cn.ps1
```

它从 `APP/app_ui.c` 收集所有汉字，用系统宋体 16 px 取模，重新生成
`LCD/lcd_font_cn.c`，然后重新编译。

## 自测

Modbus 协议层和滑动判定都不依赖硬件，可以在电脑上测：

> 测试源码在 12-06 清理时移出，先拷回来：
> `cp -r ../../.workbuddy/cleanup_backup_2026-12-06/sub/tests .`

```
cd tests
gcc -Wall -Wextra -I../APP test_modbus.c  ../APP/app_modbus.c  -o test_modbus.exe
gcc -Wall -Wextra -I../APP test_gesture.c ../APP/ui_gesture.c -o test_gesture.exe
./test_modbus.exe
./test_gesture.exe
```

- `test_modbus` 共 40 项（从站 26 + 主站组帧/应答校验 14），含 CRC-16/MODBUS 标准校验值、三种功能码、8 种异常应答和不该应答的帧。
- `test_gesture` 共 27 组，覆盖左右滑、贴边、落指乱读、途中断触、斜滑、快速甩和 reset 等情况。

两个程序失败都会返回非 0，方便挂到脚本里。改寄存器表先跑 `test_modbus`，
改滑动判定先跑 `test_gesture`。
