# 告警与 LED 指示（初学向）

> 对应代码：`APP/app_alarm.c` / `APP/app_alarm.h`、`User/main.c` 的 LED 任务、`DSP/beep.c`
> 对应报文：J1939 `65280` 的 B7（告警级）、B8（状态位）

---

## 1. 这个模块在系统里的位置

```
sensor 任务（每 20 ms）
   │ 采到 速度 / 水温 / 侧倾 / 两个传感器是否正常
   ▼
app_alarm_update(&in)         ← 纯判断，不碰硬件
   │ 算出 level(0/1/2) + 文字 + 位图
   ├──► RS485 / Modbus     告警级 + 位图写寄存器，副板 LCD 弹告警页
   ├──► LED 任务          按 app_alarm_active() 切换闪烁快慢
   └──► J1939 65280       B7 = app_alarm_level() 发给上位机
```

> 2026-12-06：主板 OLED 与按键已删除（`app_alarm_text()` 暂留但无调用点），
> 告警的**本地呈现**只剩 LED + 蜂鸣器，屏幕呈现由副板 LCD 负责。

`app_alarm.c` 里没有 `GPIO_`、没有 `vTaskDelay`、没有 `#include "stm32f4xx.h"`，
所以它可以直接拿到电脑上编译运行 —— 这就是 `tests/test_alarm.c` 能跑的原因。

---

## 2. 四条规则

| 规则 | 触发 | 恢复 | 等级 |
|---|---|---|---|
| 超速 提示 | ≥ 90 km/h | ≤ 85 km/h | 1 |
| 超速 警告 | ≥ 110 km/h | 回落到 < 90 时降为 1 级 | 2 |
| 水温超限 | ≥ 95 ℃ | ≤ 90 ℃ | 1 |
| 侧倾超限 | \|侧倾\| ≥ 30.0° | ≤ 25.0° | 1 |
| 姿态故障 | IMU 初始化失败 | — | 2 |
| 湿度故障 | DHT11 连续 3 次（约 6 s）读失败 | 读到一次即恢复 | 1 |

**为什么要"回差"**：如果只在 90 一个点上判断，车速在 89.9 / 90.1 之间抖一下，报警灯就会疯狂闪。
所以每条规则都设两个数：一个开始报，一个恢复，中间那段差值就是回差。

**为什么"传感器掉线"放最后判断**：它直接覆盖前面的结果，因为"没有数据"比"数据超标"更严重。

---

## 3. 改阈值 / 加规则

阈值全部集中在 `APP/app_alarm.h`，改数字就行，不用动逻辑：

```c
#define ALARM_SPEED_NOTICE_KMH   90
#define ALARM_SPEED_WARN_KMH    110
#define ALARM_SPEED_CLEAR_KMH    85
```

加一条新规则只要三步：

1. `app_alarm.h` 里加阈值宏和一个新的 `ALARM_BIT_xxx`；
2. `app_alarm_input_t` 里加一个输入字段；
3. `app_alarm.c` 的 `app_alarm_update()` 里照着已有规则抄一段（判断 → 置位图 → 按严重程度设 level/text）。

改完先在电脑上跑一遍：

```bash
cd tests
gcc -I../APP -finput-charset=GBK -fexec-charset=UTF-8 \
    test_alarm.c ../APP/app_alarm.c -o test_alarm.exe
./test_alarm.exe
```

测试会用 15 组人造数据把每条规则和回差都走一遍，几秒钟出结果，不用烧板子。

---

## 4. LED 指示

`User/main.c` 的 `app_led_task` 只做一件事：翻转 PF9，然后按当前状态决定等多久再翻一次。

| 状态 | 闪烁 | 含义 |
|---|---|---|
| 无告警 | 500 ms 翻转一次（约 1 Hz） | 心跳，表示程序在跑 |
| 有告警 | 100 ms 翻转一次（约 5 Hz） | 快闪，表示有报警 |

---

## 5. 蜂鸣器（已启用，短鸣两声）

`DSP/beep.c` 提供三个函数：

```c
void beep_init(void);   /* 初始化 PF8，并且上电先关掉，避免"嘀"一声 */
void beep_on(void);     /* 高电平，响 */
void beep_off(void);    /* 低电平，停 */
```

调用点在 `User/main.c` 的 LED 任务里，**当前已启用**。行为是：

- 告警**刚出现**（0 → 有告警）时短鸣两声：
  `响 40 ms → 停 40 ms → 响 40 ms`，总共约 120 ms，然后保持安静；
- 告警持续存在期间不会长鸣，也不会每个循环重复叫；
- 告警解除后再出现，会重新叫两声。

调整方法：

1. `beep_alarm_twice()` 里三个 `40` 就是发声/间隔时长，嫌短可以适当加长；
2. `app_led_task()` 里的 `was_active` 负责边沿判断，不要去掉。

对应代码：

```c
/* 短鸣两声：每声 40 ms，间隔 40 ms，总共约 120 ms。 */
static void beep_alarm_twice(void)
{
    beep_on();  vTaskDelay(pdMS_TO_TICKS(40));
    beep_off(); vTaskDelay(pdMS_TO_TICKS(40));
    beep_on();  vTaskDelay(pdMS_TO_TICKS(40));
    beep_off();
}

/* LED 任务里用 was_active 做边沿判断 */
if ((alarm_active != 0u) && (was_active == 0u))
{
    beep_alarm_twice();
}
was_active = alarm_active;
```

> **音量说明**：板上有源蜂鸣器由 PF8 开关驱动，软件只能改"响多久、响几次"，不能真正调音量。
> 想更轻，最稳妥是在蜂鸣器回路里串一个 100~470 Ω 电阻（先试 220 Ω），或换低音量蜂鸣器；
> 用 PWM 降占空比可以试，但有源蜂鸣器可能变沙哑，效果需要实测。

---

## 6. 现场怎么验证

1. 上电，LED 慢闪（约 1 Hz），副板 LCD 显示正常
2. 把电位器 RP1 拧到 90 km/h 以上 → LED 变快闪，副板 LCD 跳到告警页显示「超速」，蜂鸣器短鸣两声
3. 拧到 110 以上 → 告警页右上角变成 `!!!`
4. 拧回 85 以下 → LED 恢复慢闪，LCD 回主页面
5. 把板子立起来超过 30° → 「侧倾超限」

上位机同步：`65280` 的第 7 字节（B7）会从 `00` 变成 `01` / `02`。
