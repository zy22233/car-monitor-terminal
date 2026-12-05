/**
 * uihelpers.h - UI 层公共小工具
 * 用途：把多个页面重复的样式、表格初始化、CSV 导出收敛到一处，
 *      避免每个页面各写一份（输入框黑字、导出逻辑曾重复 2~3 份）。
 */
#ifndef UIHELPERS_H
#define UIHELPERS_H

#include <QString>

class QAbstractItemModel;
class QLineEdit;
class QTableView;
class QWidget;

namespace UiHelpers {

/** 白色输入框：文字与占位符统一黑色，保证浅底可读 */
void styleWhiteInput(QLineEdit *edit);

/** CSV 字段转义：含逗号 / 引号 / 换行时加双引号并转义内部引号 */
QString csvEscape(const QString &text);

/** 统一只读表格的通用属性（不可编辑、整行选择、斑马纹、隐藏行号、表头拉伸） */
void setupReadOnlyTable(QTableView *table, QAbstractItemModel *model);

/**
 * 把模型当前内容导出为 CSV（UTF-8 + BOM，Excel 打开中文不乱码）。
 * @param message 成功/失败提示文字（可传 nullptr）
 * @return true=已写文件；false=用户取消或写入失败
 */
bool exportModelToCsv(QWidget *parent, QAbstractItemModel *model,
                      const QString &defaultFileName, QString *message);

} // namespace UiHelpers

#endif // UIHELPERS_H
