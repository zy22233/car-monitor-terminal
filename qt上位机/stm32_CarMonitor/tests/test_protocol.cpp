/**
 * 协议层断言测试（无界面）
 *
 * 只测真实存在的那条链路：J1939 29 位 ID → VehicleDataHub → VehicleSnapshot。
 * 期望值全部来自 docs/J1939-PGN契约.md v1.1；其中两组报文是串口镜像在实板上抓到的原始帧，
 * 属于回归锚点 —— 这几帧解错，就说明契约和代码有一边被改坏了。
 *
 * 构建：cd tests && qmake test_protocol.pro && mingw32-make -j8 && ./bin/test_protocol.exe
 * 返回码：0 = 全部通过，1 = 有断言失败
 */
#include <QCoreApplication>
#include <QDebug>
#include <QStringConverter>
#include <QTextStream>
#include <QtNumeric>
#include <cstdio>

#include "alarmlog.h"
#include "dbcparser.h"
#include "j1939command.h"
#include "j1939request.h"
#include "vehicledatahub.h"

// Windows 下 qInfo/qWarning 在没有附加控制台时会被丢掉，测试输出必须可靠，
// 所以统一走 stdout（和 main.cpp 的 --can-probe 一个路子）
static QTextStream &out()
{
    static QTextStream s(stdout);
    static bool once = []() {
        s.setEncoding(QStringConverter::Utf8);
        return true;
    }();
    Q_UNUSED(once);
    return s;
}

static int g_total  = 0;   // 断言总数
static int g_failed = 0;   // 失败断言数

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        ++g_total;                                                            \
        if (!(cond)) {                                                        \
            ++g_failed;                                                       \
            out() << "  [FAIL] " << msg << Qt::endl;                          \
        }                                                                     \
    } while (0)

#define CHECK_NEAR(actual, expect, msg)                                       \
    do {                                                                      \
        ++g_total;                                                            \
        const double a_ = (actual);                                           \
        const double e_ = (expect);                                           \
        if (!(qAbs(a_ - e_) < 1e-6)) {                                        \
            ++g_failed;                                                       \
            out() << "  [FAIL] " << msg << " 期望 " << e_                  \
                  << " 实际 " << a_ << Qt::endl;                              \
        }                                                                     \
    } while (0)

/// 拼一个 8 字节帧
static QByteArray f8(int b0, int b1, int b2, int b3,
                     int b4, int b5, int b6, int b7)
{
    const int v[8] = {b0, b1, b2, b3, b4, b5, b6, b7};
    QByteArray d(8, '\0');
    for (int i = 0; i < 8; ++i) d[i] = char(v[i] & 0xFF);
    return d;
}

/// PDU2（PF >= 240）：PS 属于 PGN
static quint32 pdu2(quint8 prio, quint32 pgn, quint8 sa)
{
    const quint8 pf = quint8((pgn >> 8) & 0xFFu);
    return (quint32(prio) << 26) | (quint32(pf) << 16)
         | (quint32(pgn & 0xFFu) << 8) | sa;
}

/// PDU1：PS 是目标地址，不计入 PGN
static quint32 pdu1(quint8 prio, quint32 pgn, quint8 da, quint8 sa)
{
    const quint8 pf = quint8((pgn >> 8) & 0xFFu);
    return (quint32(prio) << 26) | (quint32(pf) << 16)
         | (quint32(da) << 8) | sa;
}

// 契约第 3 节冻结的五个 ID：代码里拼错一位，后面全白测
static void testIds()
{
    out() << "- 契约里的 5 个 ID" << Qt::endl;
    CHECK(pdu2(3, 65265, 0x80) == 0x0CFEF180u, "65265 车速 = 0x0CFEF180");
    CHECK(pdu2(6, 65262, 0x80) == 0x18FEEE80u, "65262 冷却液 = 0x18FEEE80");
    CHECK(pdu2(6, 65269, 0x80) == 0x18FEF580u, "65269 环境 = 0x18FEF580");
    CHECK(pdu2(6, 65280, 0x80) == 0x18FF0080u, "65280 姿态 = 0x18FF0080");
    CHECK(pdu1(6, 59904, 0x80, 0xF9) == 0x18EA80F9u, "59904 请求 = 0x18EA80F9");
}

static void testSpeedAndPedal()
{
    out() << "- 65265 车速 / 光照" << Qt::endl;
    VehicleDataHub hub;

    CHECK(!hub.snapshot().valid, "没收到帧时 valid 应为 false");
    CHECK(qIsNaN(hub.snapshot().speedKmh), "没收到帧时车速应为 NaN，而不是 0");

    // 实车原始帧：B1=0x00 B2=0x4D → 77 km/h；B7=0xFF 表示光照不可用
    hub.onFrame(pdu2(3, 65265, 0x80),
                f8(0x00, 0x4D, 0x3C, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF), false);
    CHECK_NEAR(hub.snapshot().speedKmh, 77.0, "车速 0x4D00 / 256");
    CHECK(qIsNaN(hub.snapshot().pedalPct), "B7=0xFF 光照应为 NaN");
    CHECK(hub.snapshot().valid, "收到帧后 valid 应为 true");

    hub.onFrame(pdu2(3, 65265, 0x80),
                f8(0x00, 0x4D, 0x00, 0x00, 0x00, 0x00, 0x50, 0x00), false);
    CHECK_NEAR(hub.snapshot().pedalPct, 80.0, "光照 0x50 = 80 %");

    hub.onFrame(pdu2(3, 65265, 0x80),
                f8(0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00), false);
    CHECK(qIsNaN(hub.snapshot().speedKmh), "车速 0xFFFF 应为 NaN");
}

static void testTemperatures()
{
    out() << "- 65262 冷却液 / 65269 环境温湿度" << Qt::endl;
    VehicleDataHub hub;

    hub.onFrame(pdu2(6, 65262, 0x80), f8(0x40, 0, 0, 0, 0, 0, 0, 0), false);
    CHECK_NEAR(hub.snapshot().coolantC, 24.0, "0x40 - 40 = 24 ℃");

    hub.onFrame(pdu2(6, 65262, 0x80), f8(0xFF, 0, 0, 0, 0, 0, 0, 0), false);
    CHECK(qIsNaN(hub.snapshot().coolantC), "0xFF 冷却液应为 NaN");

    hub.onFrame(pdu2(6, 65269, 0x80), f8(0x40, 0, 0, 0, 0x32, 0, 0, 0), false);
    CHECK_NEAR(hub.snapshot().ambientC, 24.0, "环境 0x40 - 40 = 24 ℃");
    CHECK_NEAR(hub.snapshot().humidityPct, 20.0, "湿度 0x32 × 0.4 = 20 %");
}

static void testAttitude()
{
    out() << "- 65280 姿态 / 告警级 / 状态位" << Qt::endl;
    VehicleDataHub hub;

    // 实车原始帧：侧倾 0x001C=28 → 2.8°，俯仰 0x00CD=205 → 20.5°，横摆 0x0009 → 0.9°/s
    hub.onFrame(pdu2(6, 65280, 0x80),
                f8(0x1C, 0x00, 0xCD, 0x00, 0x09, 0x00, 0x00, 0x27), false);
    CHECK_NEAR(hub.snapshot().rollDeg, 2.8, "侧倾 2.8°");
    CHECK_NEAR(hub.snapshot().pitchDeg, 20.5, "俯仰 20.5°");
    CHECK_NEAR(hub.snapshot().yawDps, 0.9, "横摆角速度 0.9°/s");
    CHECK(hub.snapshot().alarmLevel == 0, "告警级 0");
    CHECK(hub.snapshot().statusBits == 0x27, "状态位 0x27");

    // 负值：0xFFF6 = -10 → -1.0°（补码）
    hub.onFrame(pdu2(6, 65280, 0x80), f8(0xF6, 0xFF, 0, 0, 0, 0, 0, 0), false);
    CHECK_NEAR(hub.snapshot().rollDeg, -1.0, "负侧倾 -1.0°");

    // 告警级只取 B7 低两位
    hub.onFrame(pdu2(6, 65280, 0x80), f8(0, 0, 0, 0, 0, 0, 0x07, 0), false);
    CHECK(hub.snapshot().alarmLevel == 3, "B7=0x07 时告警级取低两位 = 3");

    hub.onFrame(pdu2(6, 65280, 0x80),
                f8(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0), false);
    CHECK(qIsNaN(hub.snapshot().rollDeg), "侧倾 0xFFFF 应为 NaN");
    CHECK(qIsNaN(hub.snapshot().yawDps), "横摆 0xFFFF 应为 NaN");
}

static void testGuards()
{
    out() << "- 过滤规则：发送帧 / 短帧 / 未知 PGN" << Qt::endl;
    VehicleDataHub hub;
    hub.onFrame(pdu2(3, 65265, 0x80), f8(0x00, 0x4D, 0, 0, 0, 0, 0, 0), false);
    CHECK_NEAR(hub.snapshot().speedKmh, 77.0, "基准车速 77");

    // tx=true 是本机发出去的回显，不能当数据源
    hub.onFrame(pdu2(3, 65265, 0x80), f8(0x00, 0x10, 0, 0, 0, 0, 0, 0), true);
    CHECK_NEAR(hub.snapshot().speedKmh, 77.0, "tx 帧不应改变车速");

    // DLC < 8 直接丢弃，不越界读
    hub.onFrame(pdu2(3, 65265, 0x80), QByteArray(7, '\0'), false);
    CHECK_NEAR(hub.snapshot().speedKmh, 77.0, "短帧不应改变车速");

    // 59904 请求：只标记发送方在线，不改任何物理量
    hub.onFrame(pdu1(6, 59904, 0x80, 0xF9), f8(0x00, 0xF1, 0xFE, 0, 0, 0, 0, 0), false);
    CHECK_NEAR(hub.snapshot().speedKmh, 77.0, "请求帧不应改变车速");
    CHECK(hub.isSourceOnline(0xF9), "请求方 0xF9 应被标记在线");
}

static void testOnline()
{
    out() << "- 2 s 在线判定" << Qt::endl;
    VehicleDataHub hub;

    CHECK(!hub.terminalOnline(), "没收到帧时应判离线");
    hub.onFrame(pdu2(3, 65265, 0x80), f8(0, 0, 0, 0, 0, 0, 0, 0), false);
    CHECK(hub.terminalOnline(), "收到 SA=0x80 的帧后应在线");
    CHECK(!hub.isSourceOnline(0x81), "没出现过的源地址应判离线");
}

// ---------------- 告警日志 ----------------

/// 造一个"刚收到一帧"的快照，只关心告警级与几个现场值
static VehicleSnapshot alarmSnap(int level, double speed = 0.0)
{
    VehicleSnapshot s;
    s.valid      = true;
    s.alarmLevel = level;
    s.speedKmh   = speed;
    s.coolantC   = 64.0;
    s.rollDeg    = 1.5;
    return s;
}

static void testAlarmLog()
{
    out() << "- 告警日志：只记变化，不记流水" << Qt::endl;

    AlarmLog log(nullptr, false);

    log.onSnapshot(alarmSnap(0));
    CHECK(log.entries().isEmpty(), "等级 0 不产生记录");
    CHECK(log.alarmCount() == 0, "累计告警为 0");

    log.onSnapshot(alarmSnap(1, 95.0));
    CHECK(log.entries().size() == 1, "0 → 1 记一条");
    CHECK(log.entries().first().event.contains(QStringLiteral("告警产生")), "事件是「告警产生」");
    CHECK(log.entries().first().level == 1, "等级记成 1");
    CHECK(log.entries().first().detail.contains(QStringLiteral("车速 95")), "现场数据带车速");
    CHECK(log.alarmCount() == 1, "累计告警 1");

    log.onSnapshot(alarmSnap(1, 96.0));
    CHECK(log.entries().size() == 1, "等级不变不重复记");

    log.onSnapshot(alarmSnap(2, 115.0));
    CHECK(log.entries().size() == 2, "1 → 2 记一条");
    CHECK(log.entries().first().event.contains(QStringLiteral("升高")), "事件是「等级升高」");

    log.onSnapshot(alarmSnap(0));
    CHECK(log.entries().size() == 3, "回到 0 记一条");
    CHECK(log.entries().first().event.contains(QStringLiteral("解除")), "事件是「告警解除」");
    CHECK(log.currentLevel() == 0, "当前等级回到 0");
    CHECK(log.alarmCount() == 1, "解除不增加累计次数");

    // 未收到帧的快照（valid=false）不应参与判断
    VehicleSnapshot invalid;
    invalid.alarmLevel = 2;
    log.onSnapshot(invalid);
    CHECK(log.entries().size() == 3, "无效快照不产生记录");

    // 串口上下线
    AlarmLog link(nullptr, false);
    link.setOnline(false);
    CHECK(link.entries().isEmpty(), "启动时本来离线，不记噪音");
    link.setOnline(true);
    CHECK(link.entries().size() == 1
              && link.entries().first().event.contains(QStringLiteral("上线")),
          "首次上线记一条");
    link.setOnline(true);
    CHECK(link.entries().size() == 1, "状态不变不重复记");
    link.setOnline(false);
    CHECK(link.entries().size() == 2
              && link.entries().first().event.contains(QStringLiteral("离线")),
          "断开记一条");

    // 清空
    log.clear();
    CHECK(log.entries().isEmpty(), "清空后列表为空");
    CHECK(log.alarmCount() == 0, "清空后计数归零");

    // 上限：长时间运行不能无限增长
    AlarmLog big(nullptr, false);
    const int rounds = AlarmLog::kMaxEntries + 20;
    for (int i = 0; i < rounds; ++i) {
        big.onSnapshot(alarmSnap((i % 2) ? 1 : 0));
    }
    CHECK(big.entries().size() == AlarmLog::kMaxEntries, "超过上限后只保留最近的 500 条");
}


// ---------------- 59904 请求编码 ----------------

static void testRequestEncoding()
{
    out() << "- 59904 请求帧编码" << Qt::endl;

    CHECK(J1939Request::kRequestId == 0x18EA80F9u, "请求帧 ID = 0x18EA80F9");

    const QByteArray et1 = J1939Request::payloadFor(65262);   // 0x00FEEE
    CHECK(et1.size() == 3, "数据域固定 3 字节");
    CHECK(quint8(et1.at(0)) == 0xEEu && quint8(et1.at(1)) == 0xFEu && quint8(et1.at(2)) == 0x00u,
          "65262 小端 = EE FE 00");

    const QByteArray vs = J1939Request::payloadFor(65265);    // 0x00FEF1
    CHECK(quint8(vs.at(0)) == 0xF1u && quint8(vs.at(1)) == 0xFEu && quint8(vs.at(2)) == 0x00u,
          "65265 小端 = F1 FE 00");

    const QByteArray propb = J1939Request::payloadFor(65280); // 0x00FF00
    CHECK(quint8(propb.at(0)) == 0x00u && quint8(propb.at(1)) == 0xFFu && quint8(propb.at(2)) == 0x00u,
          "65280 小端 = 00 FF 00");
}

// ---------------- 65281 阈值命令编码 ----------------

static void testThresholdCommand()
{
    out() << "- 65281 阈值命令编码" << Qt::endl;

    CHECK(J1939Command::kThresholdId == 0x18FF01F9u, "命令帧 ID = 0x18FF01F9");

    const QByteArray d = J1939Command::thresholdPayload(80, 100, 90, 25);
    CHECK(d.size() == 8, "数据域固定 8 字节");
    CHECK(quint8(d.at(0)) == 80u, "B1 超速注意 = 80");
    CHECK(quint8(d.at(1)) == 100u, "B2 超速警告 = 100");
    CHECK(quint8(d.at(2)) == 90u, "B3 水温 = 90");
    CHECK(quint8(d.at(3)) == 25u, "B4 侧倾 = 25");
    CHECK(quint8(d.at(4)) == J1939Command::kThresholdMagic, "B5 魔数 = 0xA5");
    CHECK(quint8(d.at(5)) == 0xFFu && quint8(d.at(6)) == 0xFFu && quint8(d.at(7)) == 0xFFu,
          "B6~B8 保留为 0xFF");

    // 界面已经限定了范围，这里再确认编码层不会把越界值写坏
    const QByteArray clamp = J1939Command::thresholdPayload(-5, 300, 95, 30);
    CHECK(quint8(clamp.at(0)) == 0u, "负值截断到 0");
    CHECK(quint8(clamp.at(1)) == 255u, "超过 255 截断到 255");

    CHECK(J1939Command::kDefaultSpeedNoticeKmh == 90, "默认超速注意 90");
    CHECK(J1939Command::kDefaultSpeedWarnKmh == 110, "默认超速警告 110");
    CHECK(J1939Command::kDefaultCoolantWarnC == 95, "默认水温 95");
    CHECK(J1939Command::kDefaultRollWarnDeg == 30, "默认侧倾 30");
}

// ---------------- DBC 解析 ----------------

static void testDbcParser()
{
    out() << "- DBC 解析：BO_ / SG_ / 信号解码" << Qt::endl;

    const QString text = QStringLiteral(
        "BO_ 218034560 VS: 8 TERM\n"
        " SG_ WheelSpeed : 0|16@1+ (0.00390625,0) [0|250.996] \"km/h\" Vector__XXX\n"
        " SG_ AccelPedal : 48|8@1+ (1,0) [0|250] \"%\" Vector__XXX\n"
        " SG_ SignedTest : 16|16@1- (0.1,0) [-3276.8|3276.7] \"deg\" Vector__XXX\n");

    DbcParser dbc;
    QString error;
    CHECK(dbc.loadFromText(text, &error), "DBC 文本加载成功");
    CHECK(dbc.messageCount() == 1, "解析到 1 帧");
    CHECK(dbc.signalCount() == 3, "解析到 3 个信号");

    QByteArray data;
    data.append(char(0x00));
    data.append(char(0x44));   // WheelSpeed 0x4400 = 68.0 km/h
    data.append(char(0xF6));
    data.append(char(0xFF));   // SignedTest 0xFFF6 = -10 -> -1.0 deg
    data.append(char(0xFF));
    data.append(char(0xFF));
    data.append(char(0x32));   // AccelPedal = 50 %
    data.append(char(0xFF));

    const QString summary = dbc.decodeSummary(218034560u, data);
    CHECK(summary.contains(QStringLiteral("WheelSpeed=68.0 km/h")), "车速解码正确");
    CHECK(summary.contains(QStringLiteral("AccelPedal=50 %")), "光照（AccelPedal 字段）解码正确");
    CHECK(summary.contains(QStringLiteral("SignedTest=-1.0 deg")), "有符号信号解码正确");

    const QString unknown = dbc.decodeSummary(0x12345678u, data);
    CHECK(unknown.isEmpty(), "未知 ID 不产生信号文字");
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);   // 无界面实例，只用到 QtCore

    testIds();
    testSpeedAndPedal();
    testTemperatures();
    testAttitude();
    testGuards();
    testOnline();
    testAlarmLog();
    testRequestEncoding();
    testThresholdCommand();
    testDbcParser();

    out() << QString("结果：%1 项断言，失败 %2 项").arg(g_total).arg(g_failed) << Qt::endl;
    return g_failed == 0 ? 0 : 1;
}
