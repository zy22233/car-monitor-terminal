#pragma once

#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QString>
#include <QtNumeric>

/**
 * @brief 物理值快照：报文解码的唯一产物，也是进入 UI 的唯一数据通道
 *
 * 字段严格对应 docs/J1939-PGN契约.md v1.0。
 * 不可用的量用 qQNaN() 表示，UI 遇到 NaN 显示 "--"，**不要显示 0**。
 */
struct VehicleSnapshot
{
    double speedKmh    = qQNaN();  ///< PGN 65265 B1-B2，1/256 km/h
    double pedalPct    = qQNaN();  ///< PGN 65265 B7，% —— 实为 PF7 光敏映射的光照强度（字段名沿用 J1939 语义）
    double coolantC    = qQNaN();  ///< PGN 65262 B1，℃
    double ambientC    = qQNaN();  ///< PGN 65269 B1，℃
    double humidityPct = qQNaN();  ///< PGN 65269 B5，%

    double rollDeg     = qQNaN();  ///< PGN 65280 B1-B2，0.1°
    double pitchDeg    = qQNaN();  ///< PGN 65280 B3-B4，0.1°
    double yawDps      = qQNaN();  ///< PGN 65280 B5-B6，0.1°/s

    int    alarmLevel  = 0;        ///< PGN 65280 B7，0~3
    quint8 statusBits  = 0;        ///< PGN 65280 B8：bit0 IMU / bit1 DHT11 / bit2 CAN / bit5 数据有效 / bit6 MQTT / bit7 ESP AT

    qint64 tsMs        = 0;        ///< 最近一次更新时刻
    bool   valid       = false;    ///< 收到过至少一帧
};

/**
 * @brief 报文 → 物理值聚合层
 *
 * 按 PGN 解析契约定义的 4 路广播报文，输出单一 VehicleSnapshot；
 * 同时用 J1939 源地址做 2 s 窗口的在线判定。
 */
class VehicleDataHub : public QObject
{
    Q_OBJECT
public:
    explicit VehicleDataHub(QObject *parent = nullptr);

    VehicleSnapshot snapshot() const { return m_snapshot; }

    /// 该源地址最近 2s 内是否有报文
    bool isSourceOnline(quint8 srcAddr) const;

    /// 本终端（SA=0x80）是否在线
    bool terminalOnline() const { return isSourceOnline(0x80); }

public slots:
    void onFrame(quint32 id, const QByteArray &data, bool tx);

signals:
    void dataUpdated(const VehicleSnapshot &snapshot);

private:
    void parsePgn(quint32 pgn, const QByteArray &data);

    VehicleSnapshot m_snapshot;
    QMap<quint8, qint64> m_lastSeen; // 源地址 → 最后收帧时间
};
