#include "dbcparser.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace {

void setError(QString *error, const QString &text)
{
    if (error != nullptr) *error = text;
}

/**
 * 表格摘要只显示这些信号：
 *   - 所有带单位的物理量（车速、温度、湿度、姿态……）
 *   - 少量没有单位但用户关心的状态：告警级、在线位、请求 PGN
 *
 * Cruise/Brake/Clutch、PTO、SensorStage、FaultCode 等标准占位或诊断位
 * 仍然保留在 DBC 里（第三方工具可查），只是不在我们的报文表里刷屏。
 */
bool isSummarySignal(const DbcSignal &sig)
{
    if (!sig.unit.isEmpty()) return true;

    static const QSet<QString> extra = {
        QStringLiteral("AlarmLevel"),
        QStringLiteral("DataValid"),
        QStringLiteral("ImuOnline"),
        QStringLiteral("DhtOnline"),
        QStringLiteral("CanOnline"),
        QStringLiteral("MqttOnline"),
        QStringLiteral("EspAtOk"),
        QStringLiteral("RequestedPGN"),
    };
    return extra.contains(sig.name);
}

/**
 * 从 8 字节数据里取一个 Intel 信号，返回格式化后的文字。
 * 取不到（越界 / Motorola / 长度非法）时返回空字符串。
 */
QString decodeSignal(const DbcSignal &sig, const QByteArray &data)
{
    if (!sig.littleEndian) return QString();          // 本项目 DBC 只有 Intel
    if (sig.length <= 0 || sig.length > 32) return QString();
    if ((sig.startBit + sig.length) > (data.size() * 8)) return QString();

    quint64 raw = 0;
    for (int i = 0; i < sig.length; ++i) {
        const int bit = sig.startBit + i;
        if ((quint8(data.at(bit / 8)) & (1u << (bit % 8))) != 0) {
            raw |= (quint64(1) << i);
        }
    }

    // 契约约定：单字节 0xFF、双字节 0xFFFF 表示不可用
    if ((sig.length == 8 && raw == 0xFFu) ||
        (sig.length == 16 && raw == 0xFFFFu)) {
        return QStringLiteral("--");
    }

    qint64 valueRaw = qint64(raw);
    if (sig.isSigned) {
        const quint64 signBit = (quint64(1) << (sig.length - 1));
        if ((raw & signBit) != 0) {
            valueRaw = qint64(raw | ~((quint64(1) << sig.length) - 1u));
        }
    }

    const double value = double(valueRaw) * sig.factor + sig.offset;
    const int decimals = (sig.factor >= 1.0) ? 0 : 1;

    QString text = QString::number(value, 'f', decimals);
    if (!sig.unit.isEmpty()) {
        text += QLatin1Char(' ');
        text += sig.unit;
    }
    return text;
}

} // namespace

bool DbcParser::loadFromFile(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QStringLiteral("打不开 DBC 文件：%1").arg(path));
        return false;
    }

    const QByteArray raw = file.readAll();
    file.close();

    return loadFromText(QString::fromUtf8(raw), error);
}

bool DbcParser::loadFromText(const QString &text, QString *error)
{
    m_messages.clear();

    // BO_ 419360384 ET1: 8 TERM
    static const QRegularExpression boRe(
        QStringLiteral("^BO_\\s+(\\d+)\\s+(\\w+)\\s*:\\s*(\\d+)\\s+(\\w+)"));

    // SG_ WheelSpeed : 0|16@1+ (0.00390625,0) [0|250.996] "km/h" Vector__XXX
    static const QRegularExpression sgRe(
        QStringLiteral("^\\s*SG_\\s+(\\w+)\\s*:\\s*(\\d+)\\|(\\d+)@([01])([+-])"
                       "\\s*\\(([^,]+),([^)]+)\\)\\s*"
                       "\\[([^|]+)\\|([^\\]]+)\\]\\s*\"([^\"]*)\""));

    const QStringList lines = text.split(QLatin1Char('\n'));
    quint32 currentId = 0;
    bool hasMessage = false;

    for (QString line : lines) {
        line.remove(QLatin1Char('\r'));

        const QRegularExpressionMatch bo = boRe.match(line);
        if (bo.hasMatch()) {
            DbcMessage msg;
            msg.id   = bo.captured(1).toUInt();
            msg.name = bo.captured(2);
            msg.dlc  = bo.captured(3).toInt();
            m_messages.insert(msg.id, msg);
            currentId = msg.id;
            hasMessage = true;
            continue;
        }

        const QRegularExpressionMatch sg = sgRe.match(line);
        if (sg.hasMatch() && hasMessage) {
            DbcSignal sig;
            sig.name         = sg.captured(1);
            sig.startBit     = sg.captured(2).toInt();
            sig.length       = sg.captured(3).toInt();
            sig.littleEndian = (sg.captured(4) == QLatin1String("1"));
            sig.isSigned     = (sg.captured(5) == QLatin1String("-"));
            sig.factor       = sg.captured(6).trimmed().toDouble();
            sig.offset       = sg.captured(7).trimmed().toDouble();
            sig.minimum      = sg.captured(8).trimmed().toDouble();
            sig.maximum      = sg.captured(9).trimmed().toDouble();
            sig.unit         = sg.captured(10);

            m_messages[currentId].signalList.append(sig);
        }
    }

    if (!hasMessage) {
        setError(error, QStringLiteral("DBC 里没有找到 BO_ 报文定义"));
        return false;
    }

    return true;
}

int DbcParser::signalCount() const
{
    int total = 0;
    for (const DbcMessage &msg : m_messages) {
        total += msg.signalList.size();
    }
    return total;
}

const DbcMessage *DbcParser::message(quint32 id) const
{
    const auto it = m_messages.constFind(id);
    if (it == m_messages.constEnd()) return nullptr;
    return &it.value();
}

QString DbcParser::decodeSummary(quint32 id, const QByteArray &data, int maxSignals) const
{
    const DbcMessage *msg = message(id);
    if (msg == nullptr || data.isEmpty() || maxSignals <= 0) return QString();

    // 先显示带单位的物理量，再显示告警/在线状态，避免诊断位把关键值挤掉
    QVector<const DbcSignal *> ordered;
    for (const DbcSignal &sig : msg->signalList) {
        if (!sig.unit.isEmpty()) ordered.append(&sig);
    }
    for (const DbcSignal &sig : msg->signalList) {
        if (sig.unit.isEmpty() && isSummarySignal(sig)) ordered.append(&sig);
    }

    QStringList parts;
    for (const DbcSignal *sig : ordered) {
        if (parts.size() >= maxSignals) break;

        const QString value = decodeSignal(*sig, data);
        if (value.isEmpty()) continue;

        parts << QStringLiteral("%1=%2").arg(sig->name, value);
    }

    return parts.join(QStringLiteral(" · "));
}
