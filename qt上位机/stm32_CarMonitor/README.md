# MyCarMonitor — 车载监测终端上位机

STM32F407 下位机 + Qt 6 上位机。下位机采集姿态/温湿度/车速，按 **J1939** 广播 4 路 PGN，
并支持上位机通过 **PGN 65281** 下发超速 / 水温 / 侧倾告警阈值；
上位机通过 **CAN 分析仪（CANable 2.0，SLCAN 协议）** 或 **板载 CH340 串口镜像** 接收，解成物理值驱动界面。

> **当前状态：可运行（v1.0）** —— 真实串口 → SLCAN → J1939 解码 → 仪表/报文表 全线打通，
> 实板实测车速、温湿度、姿态、状态位均正确刷新。
> 协议契约见 [`../../docs/J1939-PGN契约.md`](../../docs/J1939-PGN契约.md)。

---

## 一、它能做什么

| 页面 | 内容 |
|---|---|
| **整车总览** | 车速表（0~120，红区 100）、踏板表（0~100%）、四张 KPI 卡、车身姿态三条进度条、四路节点状态灯、**近 60 秒趋势**（车速 / 冷却液温度滚动曲线 + 90/110/95 告警阈值虚线） |
| **CAN 总线** | 原始报文表（ID/PGN/DLC/数据/方向/时间）、按 ID 过滤、任意帧发送、**J1939 请求（PGN 59904）一键发送**、**DBC 加载（信号名/物理值）**、暂停、清空、导出 CSV |
| **告警日志** | 只记变化：告警产生 / 等级升降 / 告警解除（带持续时间）、设备上下线；按类型过滤、导出 CSV；自动保存到 exe 同目录的 `alarm_log.csv`，重启后自动加载 |
| **系统设置** | 串口选择（带 `COM15 · CH340` 这类短描述）、CAN 速率、串口链路参数（高级，默认折叠）、连接/断开、**告警阈值下发（PGN 65281，终端 Flash + config.ini 持久化）**、运行信息 |

数据源只有一条：**真实串口**。打不开就显示「未连接」，所有数值显示 `--`，**不会用假数据顶替**。
`SimCanBus`（虚拟 ECU）仍保留在 HAL 里，只有 `config.ini` 显式写 `mode=simulation` 才会用到，用于无硬件时验证解析链路。

---

## 二、分层

```
UI 层    src/ui      MainWindow / OverviewPage / CanDebugPage / AlarmLogPage / SettingsPage
                    只消费 VehicleSnapshot 与 AlarmLogEntry，不碰帧字节
Core 层  src/core    VehicleDataHub   报文 → 物理值（唯一数据出口）
                    AlarmLog         物理值变化 → 告警日志条目
HAL 层   src/hal     ICANBus ── SimCanBus / RealCanBus（SLCAN 串口）
                    DeviceFactory 读 config.ini 创建实现
```

硬约束（也是评审清单）：

1. **单向依赖**：`ui → core → hal(接口)`，HAL 不反向 include core 的任何头文件。
2. **UI 无协议**：`src/ui/` 里不出现位运算、帧编解码。
3. **core 无 Widgets**：core 只依赖 QtCore，`tests/` 用 `QT += core` 编译，谁偷偷引入 Widgets 立刻编不过。
4. **HAL 可替换**：接新硬件只需新增一个 `ICANBus` 实现并在工厂返回，UI 与协议层零改动。

数据流：

```
RealCanBus（SLCAN 文本帧）
   │ frameReceived(id, data, tx)
   ├──────────────► CanDebugPage（缓冲 + 50 ms 批量插入表格）
   └──► VehicleDataHub::onFrame ── 按 PGN 解析 ──► VehicleSnapshot
            └──► dataUpdated ──┬──► OverviewPage（仪表 / KPI / 姿态 / 状态灯）
                               └──► AlarmLog（等级变化才记一条）──► AlarmLogPage
```

---

## 三、目录

```
MyCarMonitor/
├── MyCarMonitor.pro        # 主工程，include 三个 .pri
├── src/
│   ├── main.cpp            # 入口；--can / --can-probe / --shot 三个命令行模式
│   ├── core.pri hal.pri ui.pri
│   ├── core/vehicledatahub.*   # J1939 帧 → VehicleSnapshot
│   ├── core/alarmlog.*         # 等级变化 / 上下线 → 日志条目（纯逻辑，可单测）
│   ├── core/dbcparser.*        # 简易 DBC 加载（BO_ / SG_，Intel）
│   ├── core/j1939command.h     # 阈值命令编码（PGN 65281）
│   ├── hal/
│   │   ├── icanbus.h           # 纯虚接口：open/close/sendFrame/isOpen
│   │   ├── realcanbus.*        # SLCAN（CANable 2.0 / 板载 CH340 镜像）
│   │   ├── simcanbus.*         # 按契约造帧的虚拟 ECU（仅 simulation 模式），自带 injectFault
│   │   └── devicefactory.*     # 读 config.ini 选实现，**不自动打开串口**
│   ├── ui/
│   │   ├── mainwindow.*        # 左侧导航 + 四页堆栈
│   │   ├── overview/           # 页面 + 自绘仪表（QPainter）+ 60 秒趋势图
│   │   ├── candebug/           # 报文表 + 自定义 model
│   │   ├── alarmlog/           # 告警日志表（过滤 / 导出 / 清空）
│   │   └── settings/           # 连接设置
│   └── res/                    # style.qss / style_day.qss / config.ini / logo.qrc
├── tests/test_protocol.*   # 无界面单测（81 项断言：协议解码 + 告警日志 + 请求/阈值命令编码 + DBC 解码）
└── bin/                    # 可执行与运行期文件
```

---

## 四、构建与运行

```powershell
qmake MyCarMonitor.pro
mingw32-make -j8
.\bin\stm32carmonitor.exe
```

首次运行会在 exe 同目录释放 `config.ini`。连接流程：

1. 打开程序 → 右上角显示 `● 未连接`
2. 「系统设置」→ 下拉选端口（`COM15 · CH340` / `CANable`）→ 点「连接」
3. 连上后写回 `config.ini`，下次启动默认选中该端口（**仍然不会自动连**）

命令行（调试用）：

```bat
bin\stm32carmonitor.exe --can COM15                      :: 直连，跳过界面
bin\stm32carmonitor.exe --can sim                        :: 内置虚拟 ECU，无硬件演示
bin\stm32carmonitor.exe --can-probe COM15                :: 只收 5 s，打印帧，返回 0/1/2
bin\stm32carmonitor.exe --shot out.png --shot-page 2 --shot-delay 20000
                                                      :: 自渲染截图，先跑 20 s 攒日志
```

协议单测（无 GUI）：

```bash
cd tests && qmake test_protocol.pro && mingw32-make -j8 && ./bin/test_protocol.exe
```

环境：Qt 6.x（Core / Gui / Widgets / Charts / SerialPort）+ MinGW，C++17。

---

## 五、数据契约（摘要）

完整定义见 `docs/J1939-PGN契约.md v1.1`，源地址 `SA = 0x80`，CAN 250 kbit/s。

| PGN | 周期 | ID | 内容 |
|---|---|---|---|
| 65265 车速/踏板 | 100 ms | `0x0CFEF180` | B1-B2 车速 1/256 km/h；B7 踏板 %（0xFF 不可用） |
| 65262 冷却液 | 1 s | `0x18FEEE80` | B1 `1℃/bit - 40` |
| 65269 环境温湿度 | 1 s | `0x18FEF580` | B1 温度 `1℃/bit - 40`；B5 湿度 ×0.4 |
| 65280 姿态/告警 | 200 ms | `0x18FF0080` | 侧倾/俯仰/横摆 0.1°；B7 告警级；B8 状态位 |
| 59904 请求 | 事件 | `0x18EA80F9` | 上位机请求某 PGN，下位机立即补发一次 |

规则：`0xFF / 0xFFFF` = 不可用，解析成 `qQNaN()`，界面显示 `--`，**不显示 0**。

---

## 六、不在范围内

参考工程里的这些能力**没有实现，相关骨架代码已删除**，不是漏做：

| 能力 | 为什么不做 |
|---|---|
| UDS 诊断（0x10/0x27/0x22/0x2E/0x19/0x14） | 下位机没有诊断服务端，上位机单方面实现只能自问自答 |
| DBC 解析 | **已实现简易加载器**：`docs/vehicle.dbc` 已按契约产出，CAN 页「信号名」列显示物理值；**范围冻结：只支持小端（Intel），Motorola/复用不做** |
| SQLite 持久化 / 天气 / Modbus 充电工装 | 同上，下位机无对应能力；契约里也没有这些数据 |
| 上位机 MQTT 客户端 | 固件上云已实现（发布 `car1/set`、订阅 `car1` / `car1cmd`）；上位机不再重复实现，用 MQTTX 或巴法云页面演示 |

保留 `SimCanBus` 是因为它证明 HAL 可替换（答辩讲分层用），不是"模拟兜底"。

---

## 七、已知限制

1. **板载 LCD 用不了**：FSMC 16 位总线的 D2/D3 固定是 PD0/PD1，与本板 CAN1（TJA1050）复用同一对引脚。
   J7 排针和 LCD1 FPC 两个屏口都挂在这条总线上，所以「屏 or CAN」只能二选一 —— 本项目选 CAN + I2C OLED。
2. **踏板已接入**：PF6 / 排针 33 脚，3.3V 供电；65265 B7 输出 0~100%，初始化前/超范围时为 `0xFF`，界面显示 `--`。
7. **看门狗已在运行**（IWDG 2s）：仿真调试时挂了断点不会误复位（`DBG_IWDG_STOP` 已开）；拔掉调试器后若某任务卡死，2 秒内硬件复位，OLED 系统页会显示复位原因。
5. **串口请求为单向叠加**：PC 经板载 USB 发的 `T` 帧 = 入总线 + 本机协议层各一次（单节点自收不到自己）；
   两节点时请求走总线接收，上位机零改动。
3. **CANable 尚未实测**：单节点无 ACK，OLED 的收发计数会停住，属正常现象；接上分析仪即可。
6. **广播周期偏慢 ~13 %**：串口镜像每帧阻塞发送 ~2.4 ms，使 65265 实际周期 ≈113 ms、65262 ≈1130 ms。
   量级无碍（上位机按数据驱动，不按周期），彻底解法是镜像改 TX 中断缓冲，暂未做。
4. **告警日志已落盘**：上位机自动保存到 `alarm_log.csv`（最多 500 条）并在启动时加载；固件侧 `applog` 仍只保留 8 条内存记录，掉电即失。

> 固件侧另有 **W25Q128 黑匣子**：记录 BOOT / ALARM / THRESH 事件，串口 `$BB` 导出；Qt 不展示这部分数据，详见 `../../docs/总体架构思路.md` §3.9。

---

## 八、文档

| 文档 | 内容 |
|---|---|
| [J1939-PGN契约.md](../../docs/J1939-PGN契约.md) | 报文布局、周期、取值规则（冻结版 v1.6） |
| [总体架构思路.md](../../docs/总体架构思路.md) | 下位机/上位机分层、任务、数据流、黑匣子 |
| [代码阅读顺序.md](../../docs/代码阅读顺序.md) | 按文件给出的阅读路线 |
| [串口镜像联调.md](../../docs/串口镜像联调.md) | 板载 CH340 通道、跳线、串口参数 8-N-1、高级设置 |
| [CANable接入说明.md](../../docs/CANable接入说明.md) | SLCAN 适配器接线与配置 |
