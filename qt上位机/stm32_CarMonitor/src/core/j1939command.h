#pragma once

#include <QByteArray>
#include <QtGlobal>

/**
 * @brief J1939 阈值命令（PGN 65281）发送侧的编码
 *
 * 契约 v1.7 第 4.6 节：上位机（SA=0xF9）把四个告警阈值下发给终端（DA=0x80）。
 * 终端收到后立即生效，并写入内部 Flash，掉电后仍保留；重新烧录固件后恢复默认值。
 *
 * 数据域 8 字节：
 *   B1 超速注意阈值 km/h
 *   B2 超速警告阈值 km/h
 *   B3 冷却液警告阈值 ℃
 *   B4 侧倾警告阈值 度
 *   B5 魔数 0xA5（终端只认这个值，普通报文不会误改阈值）
 *   B6~B8 0xFF 保留
 *
 * 编码放在 core 层的原因和 J1939Request 一样：
 *   1. ui.pri 约束"UI 不碰位运算"，拼帧不例外；
 *   2. tests/ 只链 core，这里错了单测直接红。
 */
namespace J1939Command {

/// 命令帧的 29 位 ID：优先级 6，PF=0xFF，PS=0x01（PGN 65281），SA=0xF9
constexpr quint32 kThresholdId = 0x18FF01F9u;

/// 第 5 字节的防误触发魔数，与固件 J1939_CMD_MAGIC 一致
constexpr quint8 kThresholdMagic = 0xA5u;

/// 固件默认阈值，界面上电时先显示这一组（当前协议没有读回命令）
constexpr int kDefaultSpeedNoticeKmh = 90;
constexpr int kDefaultSpeedWarnKmh   = 110;
constexpr int kDefaultCoolantWarnC   = 95;
constexpr int kDefaultRollWarnDeg    = 30;

/// 四个阈值 → 8 字节数据域；超出 0~255 的值按边界截断
inline QByteArray thresholdPayload(int speedNoticeKmh, int speedWarnKmh,
                                   int coolantWarnC, int rollWarnDeg)
{
    const int raw[4] = {speedNoticeKmh, speedWarnKmh, coolantWarnC, rollWarnDeg};

    QByteArray d(8, char(0xFF));
    for (int i = 0; i < 4; ++i) {
        int v = raw[i];
        if (v < 0)   v = 0;
        if (v > 255) v = 255;
        d[i] = char(v);
    }
    d[4] = char(kThresholdMagic);
    return d;
}

} // namespace J1939Command
