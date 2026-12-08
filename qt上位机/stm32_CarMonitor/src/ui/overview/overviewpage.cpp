#include "overviewpage.h"

#include "gauges.h"
#include "trendchart.h"

#include <QColor>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QVBoxLayout>
#include <QtNumeric>

namespace {

/// 姿态条把 [-range, +range] 映射到 0~100，中点 50 表示水平
constexpr int kBarMid = 50;

QString alarmText(int level)
{
    switch (level) {
    case 1:  return QStringLiteral("注意");
    case 2:  return QStringLiteral("警告");
    case 3:  return QStringLiteral("严重");
    default: return QStringLiteral("正常");
    }
}

} // namespace

OverviewPage::OverviewPage(VehicleDataHub *hub, QWidget *parent)
    : QWidget(parent)
    , m_hub(hub)
{
    // ---------------- 上排：两个仪表 + 四张 KPI ----------------
    auto *topRow = new QHBoxLayout;
    topRow->setSpacing(16);

    // 仪表是 QPainter 直绘，sizeHint 不可靠：显式给上下限，避免把右侧卡片挤出窗口
    m_speedGauge = new SpeedGauge(this);
    m_speedGauge->setMinimumSize(300, 250);
    m_speedGauge->setMaximumWidth(420);

    m_pedalGauge = new PedalGauge(this);
    m_pedalGauge->setMinimumSize(230, 210);
    m_pedalGauge->setMaximumWidth(320);

    auto *kpiGrid = new QGridLayout;
    kpiGrid->setSpacing(12);
    kpiGrid->addWidget(createKpiCard(QStringLiteral("冷却液温度"), QStringLiteral("℃ · PGN 65262"),
                                     QStringLiteral("rpm"), &m_coolantValue, &m_coolantHint), 0, 0);
    kpiGrid->addWidget(createKpiCard(QStringLiteral("环境温度"), QStringLiteral("℃ · PGN 65269"),
                                     QStringLiteral("speed"), &m_ambientValue, &m_ambientHint), 0, 1);
    kpiGrid->addWidget(createKpiCard(QStringLiteral("湿度"), QStringLiteral("% · PGN 65269"),
                                     QStringLiteral("soc"), &m_humiValue, &m_humiHint), 1, 0);
    kpiGrid->addWidget(createKpiCard(QStringLiteral("告警等级"), QStringLiteral("PGN 65280 B7"),
                                     QStringLiteral("alarm"), &m_alarmValue, &m_alarmHint), 1, 1);

    topRow->addWidget(createGaugeBox(m_speedGauge, QStringLiteral("板载电位器 RP1 · PA5 → PGN 65265")), 3);
    topRow->addWidget(createGaugeBox(m_pedalGauge, QStringLiteral("板载光敏 PF7 · 光照强度 → PGN 65265 B7")), 2);
    topRow->addLayout(kpiGrid, 3);

    // ---------------- 底排：近 60 秒趋势 ----------------
    // 曲线阈值与固件 app_alarm 的规则同源：超速 90 提示 / 110 警告，
    // 水温 95 报警。曲线冲过虚线的时刻就是告警产生的时刻。
    m_trendChart = new TrendChart(this);
    m_trendChart->setSeries(0, QStringLiteral("车速"), QStringLiteral("km/h"), 120.0,
                            QColor(QStringLiteral("#38bdf8")), 90.0, 110.0);
    m_trendChart->setSeries(1, QStringLiteral("冷却液温度"), QStringLiteral("℃"), 120.0,
                            QColor(QStringLiteral("#e3b341")), 95.0, -1.0);

    // ---------------- 下排：姿态 + 节点状态 ----------------
    auto *bottomRow = new QHBoxLayout;
    bottomRow->setSpacing(16);

    auto *attitudeBody = new QWidget(this);
    auto *attitudeLayout = new QVBoxLayout(attitudeBody);
    attitudeLayout->setContentsMargins(0, 0, 0, 0);
    attitudeLayout->setSpacing(10);
    attitudeLayout->addWidget(createAttitudeRow(QStringLiteral("侧倾"), &m_rollValue, &m_rollBar));
    attitudeLayout->addWidget(createAttitudeRow(QStringLiteral("俯仰"), &m_pitchValue, &m_pitchBar));
    attitudeLayout->addWidget(createAttitudeRow(QStringLiteral("横摆"), &m_yawValue, &m_yawBar));
    attitudeLayout->addStretch(1);

    auto *statusBody = new QWidget(this);
    auto *statusLayout = new QGridLayout(statusBody);
    statusLayout->setContentsMargins(0, 0, 0, 0);
    statusLayout->setSpacing(8);
    // 状态位与固件 app_sensors.c 的 status_bits 一一对应：
    // bit0 IMU / bit1 DHT11 / bit2 CAN / bit5 数据有效 / bit6 MQTT / bit7 ESP AT
    statusLayout->addWidget(createStatusCell(QStringLiteral("IMU 六轴"), &m_dotImu), 0, 0);
    statusLayout->addWidget(createStatusCell(QStringLiteral("温湿度"), &m_dotEnv), 0, 1);
    statusLayout->addWidget(createStatusCell(QStringLiteral("CAN 总线"), &m_dotCan), 1, 0);
    statusLayout->addWidget(createStatusCell(QStringLiteral("数据有效"), &m_dotData), 1, 1);
    statusLayout->addWidget(createStatusCell(QStringLiteral("云端 MQTT"), &m_dotMqtt), 2, 0);
    statusLayout->addWidget(createStatusCell(QStringLiteral("ESP AT"), &m_dotEsp), 2, 1);
    statusLayout->setColumnStretch(0, 1);
    statusLayout->setColumnStretch(1, 1);

    bottomRow->addWidget(createPanel(QStringLiteral("车身姿态"), attitudeBody), 3);
    bottomRow->addWidget(createPanel(QStringLiteral("节点状态"), statusBody), 2);

    // ---------------- 总装 ----------------
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(16);
    root->addLayout(topRow, 3);
    root->addLayout(bottomRow, 2);
    root->addWidget(createPanel(QStringLiteral("近 60 秒趋势"), m_trendChart), 1);

    if (m_hub) {
        connect(m_hub, &VehicleDataHub::dataUpdated, this, &OverviewPage::onDataUpdated);
    }

    // 指针独立 100ms 推进，数据来得慢也不会顿
    connect(&m_gaugeTimer, &QTimer::timeout, this, &OverviewPage::onGaugeTick);
    m_gaugeTimer.start(100);

    const VehicleSnapshot empty;
    refreshKpi(empty);
    refreshAttitude(empty);
    refreshStatus(empty);
}

QFrame *OverviewPage::createPanel(const QString &title, QWidget *body)
{
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("panelCard"));

    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(16, 14, 16, 16);
    layout->setSpacing(12);

    auto *titleLabel = new QLabel(title, panel);
    titleLabel->setObjectName(QStringLiteral("panelTitle"));

    layout->addWidget(titleLabel);
    layout->addWidget(body, 1);
    return panel;
}

QWidget *OverviewPage::createGaugeBox(QWidget *gauge, const QString &caption)
{
    auto *box = new QWidget(this);
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    auto *captionLabel = new QLabel(caption, box);
    captionLabel->setObjectName(QStringLiteral("cardHint"));
    captionLabel->setAlignment(Qt::AlignCenter);

    layout->addWidget(gauge, 1);
    layout->addWidget(captionLabel);
    return box;
}

QFrame *OverviewPage::createKpiCard(const QString &title, const QString &unit,
                                    const QString &accent, QLabel **valueOut, QLabel **hintOut)
{
    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("kpiCard"));
    card->setProperty("accent", accent);
    card->setMinimumSize(150, 104);

    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 12, 16, 14);
    layout->setSpacing(2);

    auto *titleLabel = new QLabel(title, card);
    titleLabel->setObjectName(QStringLiteral("kpiTitle"));

    auto *valueLabel = new QLabel(QStringLiteral("--"), card);
    valueLabel->setObjectName(QStringLiteral("kpiValue"));

    auto *hintLabel = new QLabel(unit, card);
    hintLabel->setObjectName(QStringLiteral("cardHint"));

    layout->addWidget(titleLabel);
    layout->addWidget(valueLabel, 1);
    layout->addWidget(hintLabel);

    if (valueOut) *valueOut = valueLabel;
    if (hintOut)  *hintOut  = hintLabel;
    return card;
}

QWidget *OverviewPage::createAttitudeRow(const QString &name, QLabel **valueOut,
                                         QProgressBar **barOut)
{
    auto *row = new QWidget(this);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *nameLabel = new QLabel(name, row);
    nameLabel->setObjectName(QStringLiteral("paramName"));
    nameLabel->setFixedWidth(36);

    auto *bar = new QProgressBar(row);
    bar->setObjectName(QStringLiteral("paramBar"));
    bar->setRange(0, 100);
    bar->setValue(kBarMid);
    bar->setTextVisible(false);

    auto *valueLabel = new QLabel(QStringLiteral("--"), row);
    valueLabel->setObjectName(QStringLiteral("paramValue"));
    valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    valueLabel->setFixedWidth(76);

    layout->addWidget(nameLabel);
    layout->addWidget(bar, 1);
    layout->addWidget(valueLabel);

    if (valueOut) *valueOut = valueLabel;
    if (barOut)   *barOut   = bar;
    return row;
}

QWidget *OverviewPage::createStatusCell(const QString &name, QLabel **dotOut)
{
    auto *label = new QLabel(QStringLiteral("○ %1").arg(name), this);
    label->setObjectName(QStringLiteral("paramName"));
    if (dotOut) *dotOut = label;
    return label;
}

void OverviewPage::onDataUpdated(const VehicleSnapshot &snapshot)
{
    m_snapshot = snapshot;
    refreshKpi(snapshot);
    refreshAttitude(snapshot);
    refreshStatus(snapshot);
}

void OverviewPage::onGaugeTick()
{
    if (qIsNaN(m_snapshot.speedKmh)) {
        m_speedGauge->setNoData(true);
    } else {
        m_speedGauge->setNoData(false);
        m_speedGauge->setValue(m_snapshot.speedKmh);
    }

    // 趋势采样 200 ms 一次（本定时器是 100 ms）；NaN 会让曲线自然断开
    if (++m_trendTick % 2 == 0) {
        m_trendChart->push(0, m_snapshot.speedKmh);
        m_trendChart->push(1, m_snapshot.coolantC);
    }

    // 黄板用 PF7 板载光敏作第二路模拟量（BOARD_PEDAL_SRC=1），已实测有效：
    // 固件反向映射后 100 % = 强光，0 % = 全遮；读不到时按契约写 0xFF → NaN
    if (qIsNaN(m_snapshot.pedalPct)) {
        m_pedalGauge->setNoData(true);
    } else {
        m_pedalGauge->setNoData(false);
        m_pedalGauge->setValue(m_snapshot.pedalPct);
    }
}

void OverviewPage::refreshKpi(const VehicleSnapshot &s)
{
    m_coolantValue->setText(fmt(s.coolantC, 0));
    m_ambientValue->setText(fmt(s.ambientC, 1));
    m_humiValue->setText(fmt(s.humidityPct, 0));

    m_alarmValue->setText(s.valid ? alarmText(s.alarmLevel) : QStringLiteral("--"));
    m_alarmValue->setStyleSheet(s.alarmLevel >= 2 ? QStringLiteral("color:#f85149;")
                                                 : QString());
}

void OverviewPage::refreshAttitude(const VehicleSnapshot &s)
{
    struct Row {
        double     value;
        double     range;
        QLabel    *label;
        QProgressBar *bar;
    };

    const Row rows[] = {
        { s.rollDeg,  30.0, m_rollValue,  m_rollBar  },
        { s.pitchDeg, 30.0, m_pitchValue, m_pitchBar },
        { s.yawDps,   90.0, m_yawValue,   m_yawBar   },
    };

    for (const Row &r : rows) {
        if (qIsNaN(r.value)) {
            r.label->setText(QStringLiteral("--"));
            r.bar->setValue(0);          // 清空填充，别让半条蓝条冒充数据
            continue;
        }
        r.label->setText(QString::number(r.value, 'f', 1) + QStringLiteral("°"));

        double ratio = r.value / r.range;          // -1 .. +1
        if (ratio > 1.0)  ratio = 1.0;
        if (ratio < -1.0) ratio = -1.0;

        const int pos = kBarMid + int(ratio * double(kBarMid));
        r.bar->setValue(qBound(0, pos, 100));
    }
}

void OverviewPage::refreshStatus(const VehicleSnapshot &s)
{
    const bool imu  = (s.statusBits & 0x01u) != 0;
    const bool env  = (s.statusBits & 0x02u) != 0;
    const bool can  = (s.statusBits & 0x04u) != 0;
    // bit5 = 固件"首次采集已完成、整车数据有效"；bit6/bit7 是云端与 ESP 状态。
    // 旧版这里用"收到过任何一帧"，会把只有车速、尚未收到 65280 的情况误判为有效。
    const bool data = (s.statusBits & 0x20u) != 0;
    const bool mqtt = (s.statusBits & 0x40u) != 0;
    const bool esp  = (s.statusBits & 0x80u) != 0;

    const QString on  = QStringLiteral("color:#3fb950;");
    const QString off = QStringLiteral("color:#5f6b78;");

    auto setDot = [&](QLabel *label, bool ok, const QString &name) {
        label->setText((ok ? QStringLiteral("● ") : QStringLiteral("○ ")) + name);
        label->setStyleSheet(ok ? on : off);
    };

    setDot(m_dotImu,  imu,  QStringLiteral("IMU 六轴"));
    setDot(m_dotEnv,  env,  QStringLiteral("温湿度"));
    setDot(m_dotCan,  can,  QStringLiteral("CAN 总线"));
    setDot(m_dotData, data, QStringLiteral("数据有效"));
    setDot(m_dotMqtt, mqtt, QStringLiteral("云端 MQTT"));
    setDot(m_dotEsp,  esp,  QStringLiteral("ESP AT"));
}

QString OverviewPage::fmt(double value, int decimals, const QString &suffix)
{
    if (qIsNaN(value)) return QStringLiteral("--");
    return QString::number(value, 'f', decimals) + suffix;
}
