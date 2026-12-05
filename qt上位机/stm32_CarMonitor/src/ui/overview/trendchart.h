#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

/**
 * @brief 双条 60 秒滚动趋势图（QPainter 自绘，随夜间主题）
 *
 * 为什么不用 QCharts：要的就是"两条随时间往左滚的折线"，自绘 60 行
 * 就够了，还省掉图表控件的坐标轴/图例适配和深浅主题联调。
 *
 * 采样节奏由外部控制（总览页每 200 ms 推一次），推入 NaN 表示该时刻
 * 没有有效数据 —— 曲线在此处断开，传感器掉线一眼可见。
 *
 * 环形行为：超过 kCapacity 个点就从最旧的一端丢弃，曲线整体左移。
 */
class TrendChart : public QWidget
{
    Q_OBJECT
public:
    explicit TrendChart(QWidget *parent = nullptr);

    /// index 只能是 0 / 1。notice/warn 阈值 < 0 表示该曲线不画阈值线
    void setSeries(int index, const QString &name, const QString &unit,
                   double maxValue, const QColor &color,
                   double noticeThreshold, double warnThreshold);

    /// 推入一个采样点；qQNaN() 表示该时刻数据无效
    void push(int index, double value);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    struct Series {
        QString         name;
        QString         unit;
        double          maxValue  = 100.0;
        QColor          color;
        double          notice    = -1.0;
        double          warn      = -1.0;
        QVector<double> points;               // 最旧在前，超过容量从头删
    };

    static constexpr int kCapacity = 300;     // 300 × 200 ms = 60 s

    int     stripTop(int index, int height) const;
    void    drawStrip(QPainter &painter, const Series &s,
                      const QRectF &rect, const QColor &text,
                      const QColor &grid, const QColor &warnColor) const;

    Series m_series[2];
};
