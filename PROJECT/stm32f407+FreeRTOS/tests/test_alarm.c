/* ============================================================
 * app_alarm 的电脑端测试（不上板子也能验证规则）
 *
 * 这个文件在 PC 上编译，把 app_alarm.c 当成普通 C 代码跑，
 * 用一串"人造数据"喂进去，看等级和文字对不对。
 * 好处：改阈值、加规则时，先跑它，几秒钟就知道有没有改坏。
 *
 * 编译（在 tests 目录下）：
 *   gcc -I../APP -finput-charset=GBK test_alarm.c ../APP/app_alarm.c -o test_alarm.exe
 * 运行：
 *   ./test_alarm.exe
 * ============================================================ */
#include <stdio.h>
#include "app_alarm.h"

static int g_fail = 0;

/* 喂一帧数据，打印结果，并检查等级是否符合预期 */
static void step(const char *what, int16_t speed, int16_t coolant,
                 int16_t roll, uint8_t mpu_ok, uint8_t env_ok, uint8_t want_level)
{
    app_alarm_input_t in;

    in.speed_kmh = speed;
    in.coolant_c = coolant;
    in.roll_d10  = roll;
    in.mpu_ok    = mpu_ok;
    in.env_ok    = env_ok;

    app_alarm_update(&in);

    printf("%-22s speed=%3d roll=%4d -> level=%u  %s\n",
           what, speed, roll, app_alarm_level(), app_alarm_text());

    if (app_alarm_level() != want_level)
    {
        printf("    [FAIL] 期望 level=%u\n", want_level);
        g_fail++;
    }
}

int main(void)
{
    app_alarm_init();

    printf("---- 1. 超速：90 提示、110 警告、85 以下恢复 ----\n");
    step("起步 0 km/h",        0,  64,   0, 1, 1, ALARM_NONE);
    step("95 km/h",           95,  64,   0, 1, 1, ALARM_NOTICE);
    step("回落到 88（回差）",  88,  64,   0, 1, 1, ALARM_NOTICE);
    step("84（恢复）",         84,  64,   0, 1, 1, ALARM_NONE);
    step("115 km/h",          115,  64,   0, 1, 1, ALARM_WARN);
    step("100（降一级）",     100,  64,   0, 1, 1, ALARM_NOTICE);

    printf("---- 2. 侧倾：30 度报，25 度以内恢复 ----\n");
    step("侧倾 31.0 度",        0,  64, 310, 1, 1, ALARM_NOTICE);
    step("回到 26.0 度",        0,  64, 260, 1, 1, ALARM_NOTICE);
    step("回到 24.0 度",        0,  64, 240, 1, 1, ALARM_NONE);

    printf("---- 3. 水温：95 度报 ----\n");
    step("水温 96 度",          0,  96,   0, 1, 1, ALARM_NOTICE);
    step("水温 88 度",          0,  88,   0, 1, 1, ALARM_NONE);

    printf("---- 4. 传感器掉线（优先级最高）----\n");
    step("IMU 掉线",            0,  64,   0, 0, 1, ALARM_WARN);
    step("IMU 正常+温湿度掉线",  0,  64,   0, 1, 0, ALARM_NOTICE);
    step("全部正常",            0,  64,   0, 1, 1, ALARM_NONE);

    printf("---- 5. 组合：超速 + 侧倾，取最高的那条 ----\n");
    step("120 km/h + 侧倾 35", 120,  64, 350, 1, 1, ALARM_WARN);

    printf("\n结果：%s\n", (g_fail == 0) ? "全部通过" : "有失败");
    return (g_fail == 0) ? 0 : 1;
}
