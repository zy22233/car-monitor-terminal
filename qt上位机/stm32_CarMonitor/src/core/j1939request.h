#pragma once

#include <QByteArray>
#include <QtGlobal>

/**
 * @brief J1939 Request（PGN 59904）发送侧的编码
 *
 * 契约 v1.1 第 5 节：上位机（源地址 0xF9）请求下位机（目标地址 0x80）
 * 立即发送某个 PGN。数据域是被请求的 PGN 号，24 位小端 3 字节。
 *
 * 编码放在 core 层有两个原因：
 *   1. ui.pri 约束"UI 不碰位运算"，拼帧不例外；
 *   2. tests/ 只链 core，这里错了单测直接红。
 */
namespace J1939Request {

/// 请求帧的 29 位 ID：优先级 6，PF=0xEA（PDU1，PS=目标地址 0x80），SA=0xF9
constexpr quint32 kRequestId = 0x18EA80F9u;

/// 被请求的 PGN → 3 字节小端数据域（如 65262 = 0x00FEEE → EE FE 00）
inline QByteArray payloadFor(quint32 pgn)
{
    QByteArray d(3, '\0');
    d[0] = char(pgn & 0xFFu);
    d[1] = char((pgn >> 8) & 0xFFu);
    d[2] = char((pgn >> 16) & 0xFFu);
    return d;
}

} // namespace J1939Request
