#include "alarmlog.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStringConverter>
#include <QStringList>
#include <QTextStream>
#include <QtMath>

namespace {

/// 等级 → 中文，和总览页告警卡片保持同一套说法
QString levelName(int level)
{
    switch (level) {
    case 1:  return QStringLiteral("注意");
    case 2:  return QStringLiteral("警告");
    case 3:  return QStringLiteral("严重");
    default: return QStringLiteral("正常");
    }
}

/// 秒数 → 「12 秒」/「1 分 05 秒」，日志里看持续时间更直观
QString durationText(qint64 ms)
{
    const qint64 seconds = qMax<qint64>(0, (ms + 500) / 1000);   // 四舍五入，和表格时间戳对得上
    if (seconds < 60) return QStringLiteral("%1 秒").arg(seconds);
    return QStringLiteral("%1 分 %2 秒")
        .arg(seconds / 60)
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

/// 把当时的关键物理量拼成一行；NaN 的项直接跳过（外接踏板没接就不显示）
QString detailOf(const VehicleSnapshot &s)
{
    QStringList parts;

    if (!qIsNaN(s.speedKmh))    parts << QStringLiteral("车速 %1 km/h").arg(s.speedKmh, 0, 'f', 0);
    if (!qIsNaN(s.coolantC))    parts << QStringLiteral("水温 %1 ℃").arg(s.coolantC, 0, 'f', 0);
    if (!qIsNaN(s.rollDeg))     parts << QStringLiteral("侧倾 %1°").arg(s.rollDeg, 0, 'f', 1);
    if (!qIsNaN(s.humidityPct)) parts << QStringLiteral("湿度 %1 %").arg(s.humidityPct, 0, 'f', 0);

    return parts.join(QStringLiteral(" · "));
}

/// 日志文件固定放在 exe 同目录，和 config.ini 在一起
QString storagePath()
{
    return QDir(QCoreApplication::applicationDirPath())
        .filePath(QStringLiteral("alarm_log.csv"));
}

/// CSV 转义：含逗号、引号、换行的字段用双引号包起来，内部引号翻倍
QString csvField(QString text)
{
    if (text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"'))
        || text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'))) {
        text.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(text);
    }
    return text;
}

/// 解析一行 CSV，支持双引号包裹和内部两个引号的写法
QStringList parseCsvLine(const QString &line)
{
    QStringList fields;
    QString     field;
    bool        quoted = false;

    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);

        if (quoted) {
            if (c == QLatin1Char('"')) {
                if ((i + 1) < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    field += QLatin1Char('"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field += c;
            }
        } else if (c == QLatin1Char('"')) {
            quoted = true;
        } else if (c == QLatin1Char(',')) {
            fields << field;
            field.clear();
        } else {
            field += c;
        }
    }

    fields << field;
    return fields;
}

} // namespace

AlarmLog::AlarmLog(QObject *parent, bool persist)
    : QObject(parent)
    , m_persist(persist)
{
    if (m_persist) {
        loadFromDisk();
    }
}

void AlarmLog::loadFromDisk()
{
    QFile file(storagePath());
    if (!file.exists() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;                         // 第一次运行：没有文件就是空日志
    }

    QTextStream in(&file);
    in.setEncoding(QStringConverter::Utf8);

    QVector<AlarmLogEntry> loaded;

    while (!in.atEnd() && loaded.size() < kMaxEntries) {
        const QString line = in.readLine();
        if (line.trimmed().isEmpty()) continue;
        if (line.startsWith(QStringLiteral("time,"))) continue;   // 表头

        const QStringList fields = parseCsvLine(line);
        if (fields.size() < 5) continue;                          // 坏行直接跳过

        const QDateTime time = QDateTime::fromString(fields.at(0),
                                                     QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        if (!time.isValid()) continue;

        AlarmLogEntry entry;
        entry.time   = time;
        entry.kind   = (fields.at(1).toInt() == int(AlarmLogEntry::Connection))
                           ? AlarmLogEntry::Connection
                           : AlarmLogEntry::LevelChange;
        entry.level  = qBound(0, fields.at(2).toInt(), 3);
        entry.event  = fields.at(3);
        entry.detail = fields.at(4);

        loaded << entry;                 // 文件里就是最新在上，保持原顺序
    }

    file.close();

    m_entries = loaded;
    rebuildAlarmCount();
}

void AlarmLog::saveToDisk() const
{
    if (!m_persist) return;

    QFile file(storagePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        return;                         // 写不了就算了，不能影响主功能
    }

    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out.setGenerateByteOrderMark(true); // Excel 打开中文不乱码

    out << QStringLiteral("time,kind,level,event,detail\n");

    for (const AlarmLogEntry &entry : m_entries) {
        out << csvField(entry.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))) << ','
            << int(entry.kind) << ','
            << entry.level << ','
            << csvField(entry.event) << ','
            << csvField(entry.detail) << '\n';
    }

    out.flush();
    file.close();
}

void AlarmLog::rebuildAlarmCount()
{
    // entries() 是最新在上；倒着走才是时间顺序。
    // 只统计 LevelChange 的 0 -> 非 0 次数。
    m_alarmCount = 0;
    int lastLevel = 0;

    for (int i = m_entries.size() - 1; i >= 0; --i) {
        const AlarmLogEntry &entry = m_entries.at(i);
        if (entry.kind != AlarmLogEntry::LevelChange) continue;

        if (lastLevel == 0 && entry.level > 0) {
            ++m_alarmCount;
        }
        lastLevel = entry.level;
    }
}

void AlarmLog::onSnapshot(const VehicleSnapshot &snapshot)
{
    if (!snapshot.valid) {
        return;
    }

    const int level = qBound(0, snapshot.alarmLevel, 3);
    if (level == m_level) {
        return;                     // 等级没变：不记流水，只记变化
    }

    AlarmLogEntry entry;
    entry.time   = QDateTime::currentDateTime();
    entry.kind   = AlarmLogEntry::LevelChange;
    entry.level  = level;
    entry.detail = detailOf(snapshot);

    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    if (m_level == 0 && level > 0) {
        ++m_alarmCount;
        m_alarmStartMs = now;
        entry.event = QStringLiteral("告警产生（%1）").arg(levelName(level));
    } else if (level == 0) {
        entry.event = QStringLiteral("告警解除，持续 %1")
                          .arg(durationText(now - m_alarmStartMs));
    } else if (level > m_level) {
        entry.event = QStringLiteral("等级升高：%1").arg(levelName(level));
    } else {
        entry.event = QStringLiteral("等级降低：%1").arg(levelName(level));
    }

    m_level = level;
    append(entry);
}

void AlarmLog::setOnline(bool online)
{
    const int state = online ? 1 : 0;
    if (state == m_lastOnline) {
        return;
    }

    const bool first = (m_lastOnline < 0);
    m_lastOnline = state;

    // 程序刚启动、设备本来就没插：不记"设备离线"这条噪音
    if (first && !online) {
        return;
    }

    AlarmLogEntry entry;
    entry.time   = QDateTime::currentDateTime();
    entry.kind   = AlarmLogEntry::Connection;
    entry.level  = 0;
    entry.event  = online ? QStringLiteral("设备上线") : QStringLiteral("设备离线");
    entry.detail = online ? QStringLiteral("收到 SA=0x80 的报文")
                          : QStringLiteral("串口已断开，或 2 秒内没有收到报文");
    append(entry);
}

void AlarmLog::clear()
{
    m_entries.clear();
    m_alarmCount = 0;

    // 正处在告警中时，把计时起点挪到现在：清空后算的持续时间不含清空前
    if (m_level != 0) m_alarmStartMs = QDateTime::currentMSecsSinceEpoch();

    if (m_persist) {
        QFile::remove(storagePath());   // 清空也要清掉本地文件，重启后不再出现
    }

    emit cleared();
}

void AlarmLog::append(const AlarmLogEntry &entry)
{
    m_entries.prepend(entry);       // 最新的在最上面

    while (m_entries.size() > kMaxEntries) {
        m_entries.removeLast();
    }

    saveToDisk();                   // 日志变化不频繁，整体重写最简单
    emit entryAdded(entry);
}
