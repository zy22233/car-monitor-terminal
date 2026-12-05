#pragma once

#include <QAbstractTableModel>
#include <QByteArray>
#include <QSortFilterProxyModel>
#include <QVector>

/// 一行报文记录
struct FrameRecord
{
    qint64 tsMs = 0;         // 相对启动的毫秒
    quint32 id = 0;
    bool extended = false;
    bool tx = false;
    QByteArray data;
    int periodMs = 0;        // 同 ID 上一帧时间差
    QString signalText;      // DBC 解码出的信号摘要，例如「WheelSpeed=68.0 km/h」
};

/**
 * @brief 报文流表格模型
 *
 * 设计目标：10Hz × 多节点下不卡 UI。
 * 收包只入缓冲，50ms 定时器统一 beginInsertRows / endInsertRows 批量插入；
 * 超过 5000 行先裁最旧行再插入。
 */
class CanFrameModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColTime = 0,
        ColId,
        ColDir,
        ColDlc,
        ColD0,
        ColD1,
        ColD2,
        ColD3,
        ColD4,
        ColD5,
        ColD6,
        ColD7,
        ColPeriod,
        ColSignal,
        ColumnCount
    };

    explicit CanFrameModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    /// 收包缓冲（线程内调用，不触发视图刷新）
    void appendRecord(const FrameRecord &record);

    /// 50ms 定时器调用：把缓冲合并成一次插入
    void flushBuffer();

    void clear();

signals:
    void rowsFlushed();

private:
    QVector<FrameRecord> m_rows;
    QVector<FrameRecord> m_pending;
    static constexpr int kMaxRows = 5000;
};

/// 过滤代理：只按 ID 文本 / 方向判断，invalidateFilter() 即时生效
class CanFrameFilterProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    explicit CanFrameFilterProxyModel(QObject *parent = nullptr);

    void setIdFilter(const QString &text);
    void setDirectionFilter(int dir); // 0 全部 / 1 只看 Rx / 2 只看 Tx

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    QString m_idFilter;
    int m_dirFilter = 0;
};
