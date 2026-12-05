#include "canframemodel.h"

#include <QStringList>

namespace {

QString formatId(quint32 id, bool extended)
{
    QString text = QString::number(id, 16).toUpper();
    text = extended ? text.rightJustified(8, QLatin1Char('0'))
                    : text.rightJustified(3, QLatin1Char('0'));
    return QStringLiteral("0x") + text;
}

} // namespace

CanFrameModel::CanFrameModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int CanFrameModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int CanFrameModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant CanFrameModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return QVariant();

    const FrameRecord &r = m_rows.at(index.row());

    if (role == Qt::TextAlignmentRole) {
        if (index.column() >= ColD0 && index.column() <= ColD7)
            return int(Qt::AlignCenter);
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }

    if (role == Qt::ToolTipRole && index.column() == ColSignal) {
        return r.signalText;
    }

    if (role != Qt::DisplayRole)
        return QVariant();

    switch (index.column()) {
    case ColTime:
        return QString::number(double(r.tsMs) / 1000.0, 'f', 3);
    case ColId:
        return formatId(r.id, r.extended);
    case ColDir:
        return r.tx ? QStringLiteral("TX") : QStringLiteral("RX");
    case ColDlc:
        return r.data.size();
    case ColD0:
    case ColD1:
    case ColD2:
    case ColD3:
    case ColD4:
    case ColD5:
    case ColD6:
    case ColD7: {
        const int idx = index.column() - ColD0;
        if (idx >= r.data.size()) return QString();
        return QStringLiteral("%1").arg(quint8(r.data.at(idx)), 2, 16, QLatin1Char('0')).toUpper();
    }
    case ColPeriod:
        return r.periodMs > 0 ? QString::number(r.periodMs) : QStringLiteral("-");
    case ColSignal:
        return r.signalText;
    default:
        return QVariant();
    }
}

QVariant CanFrameModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal)
        return QVariant();
    static const QStringList headers = { // 表头文案，顺序与 Column 枚举一致
        "时间(s)", "ID", "方向", "DLC", "D0", "D1", "D2", "D3",
        "D4", "D5", "D6", "D7", "周期", "信号名"
    };
    return headers.value(section);
}

void CanFrameModel::appendRecord(const FrameRecord &record)
{
    m_pending.append(record);

    // 背压：上游来势太猛时先落一批，避免待插入队列无限增长
    if (m_pending.size() >= 3000)
        flushBuffer();
}

void CanFrameModel::flushBuffer()
{
    if (m_pending.isEmpty())
        return;

    const int incoming = m_pending.size();

    // 超上限先裁最旧的行
    const int overflow = m_rows.size() + incoming - kMaxRows;
    if (overflow > 0) {
        beginRemoveRows(QModelIndex(), 0, overflow - 1);
        m_rows.remove(0, overflow);
        endRemoveRows();
    }

    beginInsertRows(QModelIndex(), m_rows.size(), m_rows.size() + incoming - 1);
    m_rows.append(m_pending);
    endInsertRows();

    m_pending.clear();
    emit rowsFlushed();
}

void CanFrameModel::clear()
{
    beginResetModel();
    m_rows.clear();
    m_pending.clear();
    endResetModel();
}

CanFrameFilterProxyModel::CanFrameFilterProxyModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
}

void CanFrameFilterProxyModel::setIdFilter(const QString &text)
{
    m_idFilter = text.trimmed();
    beginFilterChange();
    endFilterChange();
}

void CanFrameFilterProxyModel::setDirectionFilter(int dir)
{
    m_dirFilter = dir;
    beginFilterChange();
    endFilterChange();
}

bool CanFrameFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    const QAbstractItemModel *model = sourceModel();
    if (model == nullptr) return true;

    if (!m_idFilter.isEmpty()) {
        const QString id = model->index(sourceRow, CanFrameModel::ColId, sourceParent)
                               .data(Qt::DisplayRole).toString();
        if (!id.contains(m_idFilter, Qt::CaseInsensitive))
            return false;
    }

    if (m_dirFilter != 0) {
        const QString dir = model->index(sourceRow, CanFrameModel::ColDir, sourceParent)
                                .data(Qt::DisplayRole).toString();
        if (m_dirFilter == 1 && dir != QLatin1String("RX")) return false;
        if (m_dirFilter == 2 && dir != QLatin1String("TX")) return false;
    }

    return true;
}
