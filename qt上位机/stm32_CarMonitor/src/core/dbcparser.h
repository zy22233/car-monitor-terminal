#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>
#include <QtGlobal>

/**
 * @brief DBC 里的一个信号
 *
 * 只保留本工程用得到的字段：
 *   起始位、长度、字节序、有无符号、factor / offset、单位。
 * 本项目 DBC 全部是 Intel（@1），Motorola 信号会被跳过。
 */
struct DbcSignal
{
    QString name;
    int     startBit = 0;
    int     length = 0;
    bool    littleEndian = true;   ///< true = Intel（@1）
    bool    isSigned = false;
    double  factor = 1.0;
    double  offset = 0.0;
    double  minimum = 0.0;
    double  maximum = 0.0;
    QString unit;
};

/// DBC 里的一帧报文
struct DbcMessage
{
    quint32 id = 0;            ///< 完整 29 位 ID（十进制解析）
    QString name;
    int     dlc = 8;
    QVector<DbcSignal> signalList;   // 不能叫 signals：会和 Qt 的 signals 宏冲突
};

/**
 * @brief 极简 DBC 解析器（只依赖 QtCore）
 *
 * 支持的语法：
 *   BO_ <十进制ID> <名字>: <DLC> <发送节点>
 *   SG_ <信号名> : <起始位>|<长度>@1+/- (<factor>,<offset>) [min|max] "单位" <接收节点>
 *
 * 不解析 CM_ / VAL_ / BA_ 等行；遇到就跳过。
 * 这样既能读本项目 docs/vehicle.dbc，也不会因为复杂语法把程序搞崩。
 */
class DbcParser
{
public:
    /// 从文件加载（支持 Qt 资源路径，如 :/res/vehicle.dbc）
    bool loadFromFile(const QString &path, QString *error = nullptr);

    /// 从文本加载，便于单元测试
    bool loadFromText(const QString &text, QString *error = nullptr);

    bool isEmpty() const { return m_messages.isEmpty(); }
    int  messageCount() const { return m_messages.size(); }
    int  signalCount() const;

    /// 按完整 29 位 ID 查报文；找不到返回 nullptr
    const DbcMessage *message(quint32 id) const;

    /**
     * @brief 把一帧数据解成一行文字，例如「WheelSpeed=68.0 km/h」
     *
     * 优先显示带单位的信号，最多显示 maxSignals 个，方便直接放进表格。
     * 没有匹配的报文或数据太短时返回空字符串。
     */
    QString decodeSummary(quint32 id, const QByteArray &data, int maxSignals = 4) const;

private:
    QHash<quint32, DbcMessage> m_messages;
};
