#include "simcanbus.h"

#include <QTimer>

#include <cmath>

namespace {

const quint32 SA = 0x80;

/// 与下位机 j1939_make_id() 完全一致
quint32 makeId(quint8 prio, quint32 pgn)
{
    const quint32 pf = (pgn >> 8) & 0xFFu;
    const quint32 ps = (pf < 240u) ? SA : (pgn & 0xFFu);
    return (quint32(prio) << 26) | (pf << 16) | (ps << 8) | SA;
}

inline void putI16(uint8_t *b, int idx, qint16 v)
{
    b[idx]     = uint8_t(quint16(v) & 0xFFu);
    b[idx + 1] = uint8_t(quint16(v) >> 8);
}

/// 1 ℃/bit、偏移 -40，限幅到 0..250
inline uint8_t encTemp(double c)
{
    int v = int(std::lround(c)) + 40;
    if (v < 0)   v = 0;
    if (v > 250) v = 250;
    return uint8_t(v);
}

} // namespace

SimCanBus::SimCanBus(QObject *parent)
    : ICANBus(parent)
{
}

SimCanBus::~SimCanBus()
{
    close();
}

bool SimCanBus::open(const QString &iface)
{
    Q_UNUSED(iface)

    if (m_timer == nullptr) {
        m_timer = new QTimer(this);
        m_timer->setInterval(100);
        connect(m_timer, &QTimer::timeout, this, &SimCanBus::onTick);
    }

    m_tick = 0;
    m_phase = 0.0;
    m_open = true;
    m_timer->start();
    return true;
}

void SimCanBus::close()
{
    if (m_timer != nullptr) m_timer->stop();
    m_open = false;
}

bool SimCanBus::isOpen() const
{
    return m_open;
}

void SimCanBus::injectFault(int faultType)
{
    m_fault = faultType;
}

bool SimCanBus::sendFrame(quint32 id, const QByteArray &data)
{
    if (!m_open) return false;

    // 手动发送的帧回显给上层，便于在报文表里看到 TX
    emit frameReceived(id, data.left(8), true);
    return true;
}

void SimCanBus::emitFrame(uint32_t pgn, uint8_t prio, const uint8_t *payload, int len)
{
    QByteArray data(len, '\0');
    for (int i = 0; i < len; ++i) data[i] = char(payload[i]);
    emit frameReceived(makeId(prio, quint32(pgn)), data, false);
}

void SimCanBus::packVs()
{
    uint8_t b[8];

    double kmh = 60.0 + 40.0 * std::sin(m_phase);
    if (m_fault == SpeedSpike) kmh = 200.0;
    m_speedKmh = kmh;

    const quint16 raw = quint16(kmh * 256.0);
    b[0] = uint8_t(raw & 0xFFu);
    b[1] = uint8_t(raw >> 8);
    b[2] = 0x3Cu;    // 巡航关闭，制动/离合不可用（同固件）
    b[3] = 0xFFu;    // 固件 B4 是 sensor 阶段码，模拟器不提供
    b[4] = 0xFFu;    // 固件 B5 是心跳低字节，模拟器不提供
    b[5] = 0xFFu;    // PTO 不可用
    // B7 = 第二路模拟量：固件在黄板上填 PF7 光敏（BOARD_PEDAL_SRC=1），
    // 反向映射后 0 = 全遮、100 = 强光。模拟器跟着给一条连续变化的光照曲线。
    int light = int(50.0 + 45.0 * std::sin(m_phase * 0.4));
    b[6] = uint8_t(qBound(0, light, 100));
    b[7] = 0xFFu;    // 固件 B8 是 monitor 诊断字节，模拟器不提供

    emitFrame(65265, 3, b, 8);
}

void SimCanBus::packEt1()
{
    uint8_t b[8];
    for (int i = 0; i < 8; ++i) b[i] = 0xFFu;

    if (m_fault != SensorLost) {
        b[0] = encTemp(88.0 + 4.0 * std::sin(m_phase * 0.3));
    }
    emitFrame(65262, 6, b, 8);
}

void SimCanBus::packAmb()
{
    uint8_t b[8];
    for (int i = 0; i < 8; ++i) b[i] = 0xFFu;

    if (m_fault != SensorLost) {
        b[0] = encTemp(26.0 + 2.0 * std::sin(m_phase * 0.2));
        int humi = int(55.0 + 10.0 * std::sin(m_phase * 0.25));
        humi = qBound(0, humi, 100);
        b[4] = uint8_t(humi * 5 / 2);
    }
    emitFrame(65269, 6, b, 8);
}

void SimCanBus::packProp()
{
    uint8_t b[8];

    const qint16 roll  = qint16(120.0 * std::sin(m_phase));         // 0.1 deg -> ±12.0
    const qint16 pitch = qint16(60.0 * std::sin(m_phase * 0.7));    // ±6.0
    const qint16 yaw   = qint16(15.0 * std::cos(m_phase * 1.3));

    putI16(b, 0, roll);
    putI16(b, 2, pitch);
    putI16(b, 4, yaw);

    // 告警级与固件 app_alarm 的规则保持一致（90 注意 / 110 警告），
    // 这样没有硬件时也能演示"告警产生 → 日志 → 解除"的完整过程。
    int level = 0;
    if (m_speedKmh >= 110.0)     level = 2;
    else if (m_speedKmh >= 90.0) level = 1;
    if (std::fabs(double(roll)) > 300.0) level = 2;

    b[6] = uint8_t(level);

    uint8_t status = 0x20u;              // 数据有效
    if (m_fault != SensorLost) status |= 0x02u;
    status |= 0x01u;                     // 模拟 IMU 在线
    status |= 0x04u;                     // 模拟 CAN 在线
    status |= 0x40u;                     // 模拟 MQTT 已连接
    status |= 0x80u;                     // 模拟 ESP 已应答 AT
    b[7] = status;

    emitFrame(65280, 6, b, 8);
}

void SimCanBus::onTick()
{
    if (m_fault == BusSilent) return;

    ++m_tick;
    m_phase += 0.08;

    packVs();
    if ((m_tick % 2) == 0)  packProp();
    if ((m_tick % 10) == 0) {
        packEt1();
        packAmb();
    }
}
