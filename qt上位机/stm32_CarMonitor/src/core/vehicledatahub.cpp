#include "vehicledatahub.h"

#include <QDateTime>
#include <QtNumeric>

namespace {

constexpr qint64 kOnlineWindowMs = 2000;

/// 从 29 位 ID 提取 PGN（PDU1 时 PS 是 DA，不计入）
quint32 pgnOf(quint32 id)
{
    const quint32 pf = (id >> 16) & 0xFFu;
    const quint32 ps = (id >> 8) & 0xFFu;
    return (pf < 240u) ? (pf << 8) : ((pf << 8) | ps);
}

quint8 sourceOf(quint32 id)
{
    return quint8(id & 0xFFu);
}

/// 1 ℃/bit、偏移 -40；0xFF = 不可用
double decodeTemp40(quint8 raw)
{
    if (raw == 0xFFu) return qQNaN();
    return double(raw) - 40.0;
}

/// 0.1 分辨率小端有符号 16 位；0xFFFF = 不可用
double decodeI16x10(quint8 lo, quint8 hi)
{
    const quint16 raw = quint16(lo) | (quint16(hi) << 8);
    if (raw == 0xFFFFu) return qQNaN();
    return double(qint16(raw)) / 10.0;
}

quint16 readU16(const QByteArray &d, int idx)
{
    return quint16(quint8(d.at(idx))) | (quint16(quint8(d.at(idx + 1))) << 8);
}

} // namespace

VehicleDataHub::VehicleDataHub(QObject *parent)
    : QObject(parent)
{
}

void VehicleDataHub::onFrame(quint32 id, const QByteArray &data, bool tx)
{
    if (tx) return;                 // 自己发出去的不算数据源
    if (data.size() < 8) return;

    m_lastSeen.insert(sourceOf(id), QDateTime::currentMSecsSinceEpoch());

    parsePgn(pgnOf(id), data);

    m_snapshot.tsMs = QDateTime::currentMSecsSinceEpoch();
    m_snapshot.valid = true;
    emit dataUpdated(m_snapshot);
}

void VehicleDataHub::parsePgn(quint32 pgn, const QByteArray &d)
{
    switch (pgn) {
    case 65265: {   // 车速 + 光照（B7 原为远程加速踏板位置，黄板实填 PF7 光敏值）
        const quint16 raw = readU16(d, 0);
        m_snapshot.speedKmh = (raw == 0xFFFFu) ? qQNaN() : double(raw) / 256.0;

        const quint8 pedal = quint8(d.at(6));
        m_snapshot.pedalPct = (pedal == 0xFFu) ? qQNaN() : double(pedal);
        break;
    }
    case 65262:     // 冷却液温度
        m_snapshot.coolantC = decodeTemp40(quint8(d.at(0)));
        break;

    case 65269:     // 环境温度 + 湿度
        m_snapshot.ambientC = decodeTemp40(quint8(d.at(0)));
        {
            const quint8 h = quint8(d.at(4));
            m_snapshot.humidityPct = (h == 0xFFu) ? qQNaN() : double(h) * 0.4;
        }
        break;

    case 65280:     // 姿态 + 告警级 + 状态位
        m_snapshot.rollDeg  = decodeI16x10(quint8(d.at(0)), quint8(d.at(1)));
        m_snapshot.pitchDeg = decodeI16x10(quint8(d.at(2)), quint8(d.at(3)));
        m_snapshot.yawDps   = decodeI16x10(quint8(d.at(4)), quint8(d.at(5)));
        m_snapshot.alarmLevel = int(quint8(d.at(6)) & 0x03u);
        m_snapshot.statusBits = quint8(d.at(7));
        break;

    default:
        break;
    }
}

bool VehicleDataHub::isSourceOnline(quint8 srcAddr) const
{
    const auto it = m_lastSeen.constFind(srcAddr);
    if (it == m_lastSeen.constEnd()) return false;

    return (QDateTime::currentMSecsSinceEpoch() - it.value()) <= kOnlineWindowMs;
}
