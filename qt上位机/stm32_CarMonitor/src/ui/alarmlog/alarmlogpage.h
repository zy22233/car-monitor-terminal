#pragma once

#include <QWidget>

class AlarmLog;
struct AlarmLogEntry;
class QComboBox;
class QLabel;
class QTableWidget;

/**
 * @brief 告警日志页
 *
 * 版面：
 *   顶部工具条：过滤器（全部 / 告警变化 / 连接事件）+ 统计 + 导出 / 清空
 *   主体表格  ：时间 / 等级 / 事件 / 现场数据，最新一条在最上面
 *   底部说明  ：解释"为什么只记变化"
 *
 * 数据来自 core/AlarmLog：页面只负责把 entryAdded() 变成一行，
 * 不做任何等级判断，所以规则改了这里不用动。
 */
class AlarmLogPage : public QWidget
{
    Q_OBJECT
public:
    explicit AlarmLogPage(AlarmLog *log, QWidget *parent = nullptr);

private slots:
    void onEntryAdded(const AlarmLogEntry &entry);
    void onCleared();
    void onExportClicked();
    void onFilterChanged(int index);

private:
    /// 在指定行填一个条目（列顺序与表头一致）
    void fillRow(int row, const AlarmLogEntry &entry);

    /// 按当前过滤器决定每行显示 / 隐藏
    void applyFilter();

    /// 刷新顶部统计文字
    void refreshSummary();

    void setHint(const QString &text);

    AlarmLog     *m_log     = nullptr;
    QTableWidget *m_table   = nullptr;
    QComboBox    *m_filter  = nullptr;
    QLabel       *m_summary = nullptr;
    QLabel       *m_hint    = nullptr;
};
