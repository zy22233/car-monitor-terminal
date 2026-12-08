#pragma once

#include <QTimer>
#include <QWidget>

#include "core/vehicledatahub.h"

class QLabel;
class QFrame;
class QProgressBar;
class SpeedGauge;
class PedalGauge;
class TrendChart;

/**
 * @brief 整车总览页
 *
 * 版面（沿用参考工程的座舱仪表盘布局，按本项目数据裁剪）：
 *   上排：车速仪表 + 光照仪表 + 4 张 KPI 卡（冷却液 / 环境温度 / 湿度 / 告警级）
 *   下排：姿态面板（侧倾 / 俯仰 / 横摆 + 三根指示条） + 系统状态面板（状态位图）
 *   底排：近 60 秒趋势（车速 / 冷却液温度两条滚动曲线 + 告警阈值虚线）
 *
 * 数据只来自 VehicleDataHub 的 VehicleSnapshot；NaN 一律显示 "--"。
 */
class OverviewPage : public QWidget
{
    Q_OBJECT
public:
    explicit OverviewPage(VehicleDataHub *hub, QWidget *parent = nullptr);

private slots:
    void onDataUpdated(const VehicleSnapshot &snapshot);
    void onGaugeTick();

private:
    QFrame *createPanel(const QString &title, QWidget *body);

    /// 仪表 + 下方来源标注（板载/外接电位器、PNG 号）
    QWidget *createGaugeBox(QWidget *gauge, const QString &caption);

    QFrame *createKpiCard(const QString &title, const QString &unit,
                          const QString &accent, QLabel **valueOut, QLabel **hintOut);

    /// 姿态一行：返回容器，同时输出数值标签与指示条
    QWidget *createAttitudeRow(const QString &name, QLabel **valueOut,
                               QProgressBar **barOut);

    /// 系统状态一格：返回容器，同时输出指示灯标签
    QWidget *createStatusCell(const QString &name, QLabel **dotOut);

    void refreshAttitude(const VehicleSnapshot &s);
    void refreshStatus(const VehicleSnapshot &s);
    void refreshKpi(const VehicleSnapshot &s);

    /// NaN → "--"，否则按精度格式化
    static QString fmt(double value, int decimals, const QString &suffix = QString());

    VehicleDataHub *m_hub = nullptr;
    VehicleSnapshot m_snapshot;

    SpeedGauge *m_speedGauge = nullptr;
    PedalGauge *m_pedalGauge = nullptr;
    TrendChart *m_trendChart = nullptr;
    int         m_trendTick  = 0;

    QLabel *m_coolantValue = nullptr;
    QLabel *m_coolantHint  = nullptr;
    QLabel *m_ambientValue = nullptr;
    QLabel *m_ambientHint  = nullptr;
    QLabel *m_humiValue    = nullptr;
    QLabel *m_humiHint     = nullptr;
    QLabel *m_alarmValue   = nullptr;
    QLabel *m_alarmHint    = nullptr;

    QLabel *m_rollValue  = nullptr;
    QLabel *m_pitchValue = nullptr;
    QLabel *m_yawValue   = nullptr;
    QProgressBar *m_rollBar  = nullptr;
    QProgressBar *m_pitchBar = nullptr;
    QProgressBar *m_yawBar   = nullptr;

    QLabel *m_dotImu  = nullptr;
    QLabel *m_dotEnv  = nullptr;
    QLabel *m_dotCan  = nullptr;
    QLabel *m_dotData = nullptr;
    QLabel *m_dotMqtt = nullptr;
    QLabel *m_dotEsp  = nullptr;

    QTimer m_gaugeTimer;
};
