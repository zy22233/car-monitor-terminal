#pragma once

#include "icanbus.h"

#include <QByteArray>

class QTimer;

/**
 * @brief 虚拟 ECU：按 J1939 契约 v1.0 造 4 路报文
 *
 * 没有硬件时用来开发/答辩演示。报文格式与下位机完全一致：
 *   PGN 65262 ET1   1 s     冷却液温度
 *   PGN 65265 VS    100 ms  车速 + 光照（B7 由 PF7 光敏填入）
 *   PGN 65269 AMB   1 s     环境温度 + 湿度
 *   PGN 65280 PROP  200 ms  姿态 + 状态位图
 */
class SimCanBus : public ICANBus
{
    Q_OBJECT
public:
    explicit SimCanBus(QObject *parent = nullptr);
    ~SimCanBus() override;

    bool open(const QString &iface) override;
    void close() override;
    bool isOpen() const override;
    bool sendFrame(quint32 id, const QByteArray &data) override;

    /// 故障注入：只有虚拟 ECU 能造故障，所以不放进 ICANBus 接口
    void injectFault(int faultType);

    /// 故障类型，与上层的注入按钮对应
    enum Fault {
        NoFault      = 0,
        SpeedSpike   = 1,   ///< 车速跳变到 200 km/h，触发超速告警
        SensorLost   = 2,   ///< 温湿度变 0xFF（不可用）
        BusSilent    = 3    ///< 停止发所有周期报文，模拟断线
    };

private slots:
    void onTick();

private:
    void emitFrame(uint32_t pgn, uint8_t prio, const uint8_t *payload, int len);
    void packEt1();
    void packVs();
    void packAmb();
    void packProp();

    QTimer  *m_timer = nullptr;
    int      m_tick  = 0;         ///< 100 ms 计数
    int      m_fault = NoFault;
    bool     m_open  = false;
    double   m_phase = 0.0;
    double   m_speedKmh = 0.0;   ///< 本拍车速，packProp 用它算告警级
};
