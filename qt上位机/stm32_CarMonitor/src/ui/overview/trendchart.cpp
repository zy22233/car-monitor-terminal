#include "trendchart.h"

#include <QApplication>
#include <QPainter>
#include <QtNumeric>

namespace {

constexpr int kLabelHeight  = 18;   // 每条曲线上方的名称/当前值一行
constexpr int kStripGap     = 14;   // 两条曲线之间的间距
constexpr int kSidePad      = 6;    // 绘图区左右留白

} // namespace

TrendChart::TrendChart(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(150);
}

void TrendChart::setSeries(int index, const QString &name, const QString &unit,
                           double maxValue, const QColor &color,
                           double noticeThreshold, double warnThreshold)
{
    if (index < 0 || index > 1) return;

    Series &s    = m_series[index];
    s.name       = name;
    s.unit       = unit;
    s.maxValue   = (maxValue > 0.0) ? maxValue : 100.0;
    s.color      = color;
    s.notice     = noticeThreshold;
    s.warn       = warnThreshold;
    s.points.clear();
}

void TrendChart::push(int index, double value)
{
    if (index < 0 || index > 1) return;

    QVector<double> &points = m_series[index].points;
    points.append(value);
    while (points.size() > kCapacity) {
        points.removeFirst();       // 300 个 double，代价可以忽略
    }
    update();
}

int TrendChart::stripTop(int index, int height) const
{
    const int stripH = (height - kStripGap) / 2;
    return index * (stripH + kStripGap);
}

void TrendChart::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // 颜色跟随夜间/日间主题（mainwindow 在切主题时已通知 update()）
    const bool   night = qApp->property("nightTheme").toBool();
    const QColor text  = night ? QColor(QStringLiteral("#9aa7b4"))
                               : QColor(QStringLiteral("#5f6b78"));
    const QColor grid  = night ? QColor(QStringLiteral("#1e2731"))
                               : QColor(QStringLiteral("#dfe5ec"));
    const QColor warn  = QColor(QStringLiteral("#f85149"));

    const int stripH = (height() - kStripGap) / 2;

    drawStrip(painter, m_series[0], QRectF(0, 0, width(), stripH), text, grid, warn);
    drawStrip(painter, m_series[1], QRectF(0, stripH + kStripGap, width(), stripH),
              text, grid, warn);
}

void TrendChart::drawStrip(QPainter &painter, const Series &s,
                           const QRectF &rect, const QColor &text,
                           const QColor &grid, const QColor &warnColor) const
{
    if (s.name.isEmpty()) return;

    // ---- 标题行：名称 + 单位（左），当前值（右）----
    const QRectF labelRect(rect.left() + kSidePad, rect.top(),
                           rect.width() - 2 * kSidePad, kLabelHeight);
    const double latest = s.points.isEmpty() ? qQNaN() : s.points.last();

    painter.setPen(text);
    painter.drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("%1 (%2)").arg(s.name, s.unit));

    painter.setPen(s.color);
    painter.drawText(labelRect, Qt::AlignRight | Qt::AlignVCenter,
                     qIsNaN(latest) ? QStringLiteral("--")
                                    : QString::number(latest, 'f', 0));

    // ---- 绘图区 ----
    const QRectF plot(labelRect.left(), labelRect.bottom() + 3,
                      labelRect.width(), rect.bottom() - labelRect.bottom() - 3);

    QPen gridPen(grid);
    gridPen.setWidthF(1.0);
    painter.setPen(gridPen);
    for (int i = 0; i <= 2; ++i) {          // 三条横网格：0 / 50 % / 100 %
        const double y = plot.bottom() - plot.height() * i / 2.0;
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
    }

    // ---- 阈值虚线：与下位机 app_alarm 的规则同源 ----
    auto drawThreshold = [&](double value, const QColor &color) {
        if (value < 0.0 || value > s.maxValue) return;
        const double y = plot.bottom() - plot.height() * value / s.maxValue;
        QPen pen(color, 1.0, Qt::DashLine);
        painter.setPen(pen);
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
    };
    drawThreshold(s.notice, QColor(QStringLiteral("#e3b341")));
    drawThreshold(s.warn, warnColor);

    // ---- 折线：最新的点永远贴着右边缘，整体随时间左移 ----
    const int n = s.points.size();
    if (n >= 2) {
        const double step = plot.width() / (kCapacity - 1);
        QPolygonF line;
        line.reserve(n);

        for (int i = 0; i < n; ++i) {
            const double v = s.points.at(i);
            if (qIsNaN(v)) {                // 数据断档：先收笔再重新起笔
                if (line.size() >= 2) painter.drawPolyline(line);
                line.clear();
                continue;
            }
            const double x = plot.right() - (n - 1 - i) * step;
            const double y = plot.bottom() - plot.height() * qBound(0.0, v, s.maxValue) / s.maxValue;
            line.append(QPointF(x, y));
        }
        if (line.size() >= 2) {
            QPen pen(s.color, 1.6);
            painter.setPen(pen);
            painter.drawPolyline(line);
        }
    }
}
