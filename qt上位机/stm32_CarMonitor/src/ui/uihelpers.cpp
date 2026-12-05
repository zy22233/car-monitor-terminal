/**
 * uihelpers.cpp - UI 层公共小工具实现
 */
#include "ui/uihelpers.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QColor>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QLineEdit>
#include <QPalette>
#include <QStringConverter>
#include <QStringList>
#include <QTableView>
#include <QTextStream>
#include <QWidget>

namespace UiHelpers {

// 函数作用：标记为表单输入框（颜色交给 QSS，随夜间/日间主题自动切换）
void styleWhiteInput(QLineEdit *edit)
{
    if (edit == nullptr) {
        return;
    }
    // 改为属性驱动：QSS 里对 QLineEdit[formInput="true"] 分别给出深/浅两套
    // 颜色。这样切换主题时不需要再逐个控件重设样式，也不会被内联样式锁死。
    edit->setProperty("formInput", true);
    edit->setStyleSheet(QString());
}

// 函数作用：按 CSV 规则转义逗号、引号与换行
QString csvEscape(const QString &text)
{
    if (text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"'))
        || text.contains(QLatin1Char('\n'))) {
        QString escaped = text;
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(escaped);
    }
    return text;
}

// 函数作用：把表格设为只读、整行选择并隐藏行号
void setupReadOnlyTable(QTableView *table, QAbstractItemModel *model)
{
    if (table == nullptr || model == nullptr) {
        return;
    }
    table->setModel(model);
    // Qt：NoEditTriggers 关闭所有编辑入口；SelectRows 让整行一起高亮；
    // AlternatingRowColors 需样式表提供 alternate-background-color 才可见；
    // 隐藏 verticalHeader 去掉行号，stretchLastSection 让末列吃掉剩余宽度。
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setStretchLastSection(true);
}

// 函数作用：把模型数据导出为 CSV 文件并回填提示
bool exportModelToCsv(QWidget *parent, QAbstractItemModel *model,
                      const QString &defaultFileName, QString *message)
{
    if (model == nullptr || model->rowCount() == 0) {
        if (message != nullptr) {
            *message = QStringLiteral("当前没有可导出的数据");
        }
        return false;
    }

    const QString path = QFileDialog::getSaveFileName(
        parent, QStringLiteral("导出 CSV"), defaultFileName,
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (message != nullptr) {
            *message = QStringLiteral("导出失败：无法写入 %1").arg(path);
        }
        return false;
    }

    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);
    // 算法：UTF-8 BOM（EF BB BF）是给 Excel 的编码提示；缺少它时 Excel 会按
    // 本地 GBK 解析，中文表头和数据都会乱码。
    stream.setGenerateByteOrderMark(true); // Excel 识别中文

    // 算法：表头与每个单元格都先经 csvEscape，含逗号/引号/换行的字段会被双引号
    // 包裹且内部引号翻倍；数据走 model->index(row,col).data()，所以代理模型
    // 当前过滤后的结果也能原样导出。
    QStringList headers;
    for (int column = 0; column < model->columnCount(); ++column) {
        headers << csvEscape(model->headerData(column, Qt::Horizontal).toString());
    }
    stream << headers.join(QLatin1Char(',')) << '\n';

    for (int row = 0; row < model->rowCount(); ++row) {
        QStringList cells;
        for (int column = 0; column < model->columnCount(); ++column) {
            cells << csvEscape(model->index(row, column).data().toString());
        }
        stream << cells.join(QLatin1Char(',')) << '\n';
    }
    stream.flush();
    file.close();

    if (message != nullptr) {
        *message = QStringLiteral("已导出 %1 行到 %2").arg(model->rowCount()).arg(path);
    }
    return true;
}

} // namespace UiHelpers
