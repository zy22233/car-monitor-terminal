#include "alarmlogpage.h"

#include "uihelpers.h"

#include "core/alarmlog.h"

#include <QComboBox>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStringConverter>
#include <QStringList>
#include <QTableWidget>
#include <QTextStream>
#include <QVBoxLayout>

namespace {

enum Column {
    ColTime = 0,
    ColLevel,
    ColEvent,
    ColDetail
};

QString levelName(int level)
{
    switch (level) {
    case 1:  return QStringLiteral("注意");
    case 2:  return QStringLiteral("警告");
    case 3:  return QStringLiteral("严重");
    default: return QStringLiteral("正常");
    }
}

QColor levelColor(int level)
{
    switch (level) {
    case 1:  return QColor(QStringLiteral("#e3b341"));   // 黄
    case 2:
    case 3:  return QColor(QStringLiteral("#f85149"));   // 红
    default: return QColor(QStringLiteral("#3fb950"));   // 绿（告警解除）
    }
}

/// 整行淡淡的底色，扫一眼就知道哪几条是警告
QColor rowTint(int level)
{
    if (level >= 2) return QColor(248, 81, 73, 32);
    if (level == 1) return QColor(227, 179, 65, 26);
    return QColor(0, 0, 0, 0);
}

} // namespace

AlarmLogPage::AlarmLogPage(AlarmLog *log, QWidget *parent)
    : QWidget(parent)
    , m_log(log)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);

    // ---------------- 工具条 ----------------
    auto *bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("pageCard"));

    auto *barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(16, 12, 16, 12);
    barLayout->setSpacing(10);

    auto *filterLabel = new QLabel(QStringLiteral("显示"), bar);
    filterLabel->setObjectName(QStringLiteral("paramName"));

    m_filter = new QComboBox(bar);
    m_filter->addItem(QStringLiteral("全部记录"), 0);
    m_filter->addItem(QStringLiteral("只看告警变化"), 1);
    m_filter->addItem(QStringLiteral("只看连接事件"), 2);
    m_filter->setFixedWidth(140);

    m_summary = new QLabel(bar);
    m_summary->setObjectName(QStringLiteral("cardHint"));

    auto *exportButton = new QPushButton(QStringLiteral("导出 CSV"), bar);
    exportButton->setObjectName(QStringLiteral("primaryButton"));
    exportButton->setCursor(Qt::PointingHandCursor);

    auto *clearButton = new QPushButton(QStringLiteral("清空"), bar);
    clearButton->setObjectName(QStringLiteral("primaryButton"));
    clearButton->setCursor(Qt::PointingHandCursor);

    barLayout->addWidget(filterLabel);
    barLayout->addWidget(m_filter);
    barLayout->addWidget(m_summary, 1);
    barLayout->addWidget(exportButton);
    barLayout->addWidget(clearButton);

    // ---------------- 表格 ----------------
    m_table = new QTableWidget(0, 4, this);
    m_table->setObjectName(QStringLiteral("alarmTable"));
    m_table->setHorizontalHeaderLabels({QStringLiteral("时间"),
                                        QStringLiteral("等级"),
                                        QStringLiteral("事件"),
                                        QStringLiteral("现场数据")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setTextElideMode(Qt::ElideRight);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setSectionResizeMode(ColTime, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(ColLevel, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(ColEvent, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(ColDetail, QHeaderView::Stretch);
    m_table->setColumnWidth(ColTime, 100);
    m_table->setColumnWidth(ColLevel, 84);
    m_table->setColumnWidth(ColEvent, 260);

    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("cardHint"));

    root->addWidget(bar);
    root->addWidget(m_table, 1);
    root->addWidget(m_hint);

    setHint(QStringLiteral("只记变化：等级升降、告警解除、设备上下线；最多保留 %1 条，"
                           "已自动保存到 exe 同目录的 alarm_log.csv，重启后自动加载。")
                .arg(AlarmLog::kMaxEntries));

    // 构造时先铺已有记录：AlarmLog 可能刚从 alarm_log.csv 加载了上次运行的日志
    if (m_log) {
        const auto &entries = m_log->entries();
        for (int i = 0; i < entries.size(); ++i) {
            m_table->insertRow(i);
            fillRow(i, entries.at(i));
        }
        connect(m_log, &AlarmLog::entryAdded, this, &AlarmLogPage::onEntryAdded);
        connect(m_log, &AlarmLog::cleared, this, &AlarmLogPage::onCleared);
    }

    connect(m_filter, &QComboBox::currentIndexChanged, this, &AlarmLogPage::onFilterChanged);
    connect(exportButton, &QPushButton::clicked, this, &AlarmLogPage::onExportClicked);
    connect(clearButton, &QPushButton::clicked, this, [this] {
        if (m_log) m_log->clear();
    });

    refreshSummary();
    applyFilter();
}

void AlarmLogPage::onEntryAdded(const AlarmLogEntry &entry)
{
    m_table->insertRow(0);
    fillRow(0, entry);

    // 和 AlarmLog 里的上限保持一致，超出的从最旧（最下面）删
    while (m_table->rowCount() > AlarmLog::kMaxEntries) {
        m_table->removeRow(m_table->rowCount() - 1);
    }

    applyFilter();
    refreshSummary();
}

void AlarmLogPage::onCleared()
{
    m_table->setRowCount(0);
    refreshSummary();
    setHint(QStringLiteral("已清空。"));
}

void AlarmLogPage::onFilterChanged(int index)
{
    Q_UNUSED(index)
    applyFilter();
}

void AlarmLogPage::fillRow(int row, const AlarmLogEntry &entry)
{
    const bool connection = (entry.kind == AlarmLogEntry::Connection);

    auto *timeItem = new QTableWidgetItem(entry.time.toString(QStringLiteral("HH:mm:ss")));
    timeItem->setToolTip(entry.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    timeItem->setData(Qt::UserRole, int(entry.kind));                       // 过滤器用
    timeItem->setData(Qt::UserRole + 1, entry.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    timeItem->setForeground(QColor(QStringLiteral("#8b98a5")));

    auto *levelItem = new QTableWidgetItem(connection ? QStringLiteral("系统")
                                                      : levelName(entry.level));
    levelItem->setTextAlignment(Qt::AlignCenter);
    levelItem->setForeground(connection ? QColor(QStringLiteral("#7a8794"))
                                        : levelColor(entry.level));
    QFont levelFont = levelItem->font();
    levelFont.setBold(!connection);
    levelItem->setFont(levelFont);

    auto *eventItem = new QTableWidgetItem(entry.event);

    auto *detailItem = new QTableWidgetItem(entry.detail);
    detailItem->setForeground(QColor(QStringLiteral("#8b98a5")));
    detailItem->setToolTip(entry.detail);

    QTableWidgetItem *items[] = {timeItem, levelItem, eventItem, detailItem};

    const QColor tint = connection ? QColor(0, 0, 0, 0) : rowTint(entry.level);
    for (int col = 0; col < 4; ++col) {
        if (tint.alpha() > 0) items[col]->setBackground(tint);
        m_table->setItem(row, col, items[col]);
    }
}

void AlarmLogPage::applyFilter()
{
    const int wanted = m_filter->currentData().toInt();   // 0 全部 / 1 告警 / 2 连接

    for (int row = 0; row < m_table->rowCount(); ++row) {
        const QTableWidgetItem *timeItem = m_table->item(row, ColTime);
        if (timeItem == nullptr) continue;

        const int kind = timeItem->data(Qt::UserRole).toInt();

        bool show = true;
        if (wanted == 1)      show = (kind == AlarmLogEntry::LevelChange);
        else if (wanted == 2) show = (kind == AlarmLogEntry::Connection);

        m_table->setRowHidden(row, !show);
    }
}

void AlarmLogPage::refreshSummary()
{
    if (m_log == nullptr) {
        m_summary->clear();
        return;
    }

    const int level = m_log->currentLevel();
    const QString color = level >= 2 ? QStringLiteral("#f85149")
                                     : (level == 1 ? QStringLiteral("#e3b341")
                                                   : QStringLiteral("#3fb950"));

    m_summary->setText(QStringLiteral("累计告警 <b style='color:#f85149'>%1</b> 次"
                                      "　·　当前 <b style='color:%2'>%3</b>"
                                      "　·　记录 %4 条")
                           .arg(QString::number(m_log->alarmCount()),
                                color,
                                levelName(level),
                                QString::number(m_log->entries().size())));
}

void AlarmLogPage::setHint(const QString &text)
{
    m_hint->setText(text);
}

void AlarmLogPage::onExportClicked()
{
    if (m_table->rowCount() == 0) {
        setHint(QStringLiteral("当前没有可导出的记录。"));
        return;
    }

    const QString name = QStringLiteral("alarm_log_%1.csv")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出告警日志"),
                                                      name, QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        return;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        setHint(QStringLiteral("导出失败：无法写入 %1").arg(path));
        return;
    }

    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);
    stream.setGenerateByteOrderMark(true);      // 不加 BOM，Excel 会把中文当 GBK

    stream << QStringLiteral("时间,等级,事件,现场数据\n");

    int rows = 0;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        if (m_table->isRowHidden(row)) continue;   // 导出的是当前过滤后的视图

        QStringList cells;
        for (int col = 0; col < m_table->columnCount(); ++col) {
            const QTableWidgetItem *item = m_table->item(row, col);
            QString text = (item != nullptr) ? item->text() : QString();

            // 表格里只显示时分秒，导出用带日期的完整时间
            if (col == ColTime && item != nullptr) {
                const QVariant full = item->data(Qt::UserRole + 1);
                if (full.isValid()) text = full.toString();
            }
            cells << UiHelpers::csvEscape(text);
        }
        stream << cells.join(QLatin1Char(',')) << '\n';
        ++rows;
    }

    stream.flush();
    file.close();

    setHint(QStringLiteral("已导出 %1 条到 %2").arg(rows).arg(path));
}
