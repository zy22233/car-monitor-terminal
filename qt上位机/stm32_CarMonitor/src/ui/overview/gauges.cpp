/**
 * gauges.cpp - UI 层自绘仪表实现
 * 负责自绘制仪表盘的绘制
 */
#include "ui/overview/gauges.h"

#include <QApplication>
#include <QEasingCurve>
#include <QFont>
#include <QPainter>
#include <QPolygonF>
#include <QRadialGradient>
#include <QtMath>

namespace {
constexpr double kStartAngle = 135.0; // 量程起点：屏幕 135°（左下）
constexpr double kSweepAngle = 270.0; // 顺时针扫过 270°，开口朝下

/* 仪表配色分深浅两套：黑色仪表盘只适合深色主题，浅色主题下会显得突兀，
   因此把颜色抽成一份主题表，绘制时按 QApplication 上的 nightTheme 选取。 */
struct GaugeTheme
{
    QColor canvas;    // 表盘底
    QColor dial;      // 中心圆底
    QColor border;    // 外框与圆环描边
    QColor text;      // 主读数
    QColor subText;   // 单位与刻度文字
    QColor tick;      // 次刻度
    QColor majorTick; // 主刻度
    QColor redZone;   // 红区
    QColor needle;    // 指针
    QColor cap;       // 指针轴心
};

const GaugeTheme kNightTheme{
    QColor(0x13, 0x1b, 0x25), QColor(0x1a, 0x24, 0x31), QColor(0x2f, 0x3b, 0x48),
    QColor(0xf5, 0xf9, 0xfd), QColor(0x7a, 0x87, 0x94), QColor(0x7a, 0x87, 0x94),
    QColor(0xd5, 0xe0, 0xeb), QColor(0xf8, 0x51, 0x49), QColor(0xff, 0xb6, 0x48),
    QColor(0x38, 0xbd, 0xf8)
};

const GaugeTheme kDayTheme{
    QColor(0xf7, 0xfa, 0xfd), QColor(0xea, 0xf1, 0xf8), QColor(0xd3, 0xdc, 0xe6),
    QColor(0x0f, 0x17, 0x2a), QColor(0x6b, 0x77, 0x84), QColor(0xa8, 0xb3, 0xbf),
    QColor(0x4b, 0x55, 0x63), QColor(0xd1, 0x24, 0x2f), QColor(0xe8, 0x89, 0x0c),
    QColor(0x1f, 0x6f, 0xb2)
};

// 当前主题：MainWindow::applyTheme 会把 nightTheme 写到 QApplication 上
const GaugeTheme &gaugeTheme()
{
    return qApp->property("nightTheme").toBool() ? kNightTheme : kDayTheme;
}
} // namespace

// 函数作用：初始化仪表基础控件与指针动画
GaugeBase::GaugeBase(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(200, 200);//设置仪表盘大小
    //设置可伸缩 挤占多余空间
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    //创建一个动画对象  获取转动的角度
    m_animation = new QPropertyAnimation(this, "needleAngle", this);
    m_animation->setDuration(400);//设置转动时间
    m_animation->setEasingCurve(QEasingCurve::OutCubic);//设置指针转动先快后慢
}

// 函数作用：返回指针当前角度
qreal GaugeBase::needleAngle() const
{
    return m_needleAngle;
}

// 函数作用：设置指针角度并触发重绘
void GaugeBase::setNeedleAngle(qreal angle)
{
    m_needleAngle = angle;
    update();
}

// 函数作用：返回仪表当前数值
double GaugeBase::value() const
{
    return m_value;
}

// 函数作用：无数据状态，读数 "--"、指针回起点
void GaugeBase::setNoData(bool on)
{
    if (m_noData == on) return;

    m_noData = on;

    if (on) {
        // 指针压回起点；不停在旧位置，否则会让人误以为还有读数
        m_animation->stop();
        m_animation->setStartValue(m_needleAngle);
        m_animation->setEndValue(kStartAngle);
        m_animation->start();
    }
    update();
}

bool GaugeBase::noData() const
{
    return m_noData;
}

// 函数作用：限制数值范围并动画转动指针
void GaugeBase::setValue(double value)
{
    //设置一个区间  m_value只能在这之间
    m_value = qBound(m_minValue, value, m_maxValue);

    // 算法：角度 = 135° + 270° × 归一化比例。135° 在屏幕坐标系（y 轴向下）里
    // 指向左下，顺时针扫过 270° 后 0 在左下、满量程在右下，正好留出下方开口。
    const double span = m_maxValue - m_minValue;//算出表盘的量程
    //量程大于0 正常 获取当前位置占量程的多少    小于0 不算了
    const double ratio = (span > 0.0) ? (m_value - m_minValue) / span : 0.0;
    //根据占据量程的多少换算成角度
    const qreal target = static_cast<qreal>(kStartAngle + kSweepAngle * ratio);

    // 从当前动画角度继续，避免回跳
    // Qt：QPropertyAnimation 按 "needleAngle" 找到 setter 逐帧生成补间值；
    // 起点取 m_needleAngle 而非固定 135°，30Hz 连续采样时指针才会从当前位置续走。
    // 400ms + OutCubic 缓动表示起步快、收尾慢，接近真实机械表针的阻尼感。
    m_animation->stop();
    m_animation->setStartValue(m_needleAngle);
    m_animation->setEndValue(target);
    m_animation->start();
    update();
}

// 函数作用：设置量程、刻度步长、红区与标题单位
void GaugeBase::setRange(double minValue, double maxValue, double majorStep,
                         double redFrom, const QString &title, const QString &unit,
                         int decimals)
{
    m_minValue = minValue;
    m_maxValue = maxValue;
    m_majorStep = majorStep;
    m_redFrom = redFrom;
    m_title = title;
    m_unit = unit;
    m_decimals = decimals;
    update();
}

// 函数作用：按顺序绘制表盘、刻度、指针与读数
void GaugeBase::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    // Qt：Antialiasing 让线条与圆弧边缘按亚像素混合，关闭时会出现锯齿台阶；
    // 仪表大量依赖细线、圆与多边形，通常必须开启。
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QPointF center(width() / 2.0, height() / 2.0);
    const double radius = qMin(width(), height()) / 2.0 - 10.0;
    if (radius <= 20.0) {
        return;
    }

    initCanvas(painter);
    drawCenterCircle(painter, center, radius);
    drawTicks(painter, center, radius);
    drawTickLabels(painter, center, radius);
    drawNeedle(painter, center, radius);
    drawReadout(painter, center, radius);
}

// 函数作用：绘制圆角矩形仪表背景
void GaugeBase::initCanvas(QPainter &painter)
{
    const GaugeTheme &theme = gaugeTheme();
    painter.setPen(QPen(theme.border, 1.0));
    painter.setBrush(theme.canvas);
    painter.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 10.0, 10.0);
}

// 函数作用：绘制外圈装饰环与径向渐变圆底
void GaugeBase::drawCenterCircle(QPainter &painter, const QPointF &center, double radius)
{
    const GaugeTheme &theme = gaugeTheme();
    // 外圈装饰环
    painter.setPen(QPen(theme.border, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(center, radius * 0.94, radius * 0.94);

    // 中间圆底
    QRadialGradient gradient(center, radius * 0.62);
    gradient.setColorAt(0.0, theme.dial);
    gradient.setColorAt(1.0, theme.canvas);
    painter.setPen(Qt::NoPen);
    painter.setBrush(gradient);
    painter.drawEllipse(center, radius * 0.62, radius * 0.62);
}

// 函数作用：按量程绘制主次刻度线并标出红区
void GaugeBase::drawTicks(QPainter &painter, const QPointF &center, double radius)
{
    const double span = m_maxValue - m_minValue;
    if (span <= 0.0 || m_majorStep <= 0.0) {
        return;
    }

    const int majorCount = qMax(1, qRound(span / m_majorStep));
    const int minorPerMajor = 5;
    const int totalTicks = majorCount * minorPerMajor;
    const GaugeTheme &theme = gaugeTheme();

    // 算法：总格数 = 主刻度数 × 5，t∈[0,1] 被线性映射到 135°~405°；
    // 是否红区只看该格代表的数值是否 ≥ m_redFrom，与屏幕角度无关。
    for (int i = 0; i <= totalTicks; ++i) {
        const double t = static_cast<double>(i) / totalTicks;
        const double tickValue = m_minValue + span * t;
        const bool isMajor = (i % minorPerMajor == 0);
        const bool inRedZone = tickValue >= m_redFrom;

        // Qt：translate 把原点移到圆心，rotate 旋转局部坐标系，之后画的
        // (inner,0)→(outer,0) 就是沿半径方向的刻度线；save/restore 成对出现，
        // 保证旋转不累积到下一格。
        painter.save();
        painter.translate(center);
        painter.rotate(kStartAngle + kSweepAngle * t); // 屏幕顺时针角度

        QColor color = isMajor ? theme.majorTick : theme.tick;
        if (inRedZone) {
            color = theme.redZone;
        }
        painter.setPen(QPen(color, isMajor ? 2.0 : 1.0));

        const double outer = radius * 0.90;
        const double inner = radius * (isMajor ? 0.78 : 0.85);
        painter.drawLine(QPointF(inner, 0.0), QPointF(outer, 0.0));
        painter.restore();
    }
}

// 函数作用：在刻度位置绘制数值标签，左半圈翻转
void GaugeBase::drawTickLabels(QPainter &painter, const QPointF &center, double radius)
{
    const double span = m_maxValue - m_minValue;
    if (span <= 0.0 || m_majorStep <= 0.0) {
        return;
    }

    const int majorCount = qMax(1, qRound(span / m_majorStep));
    const GaugeTheme &theme = gaugeTheme();

    QFont labelFont = font();
    labelFont.setPointSizeF(qMax(7.0, radius * 0.075));
    painter.setFont(labelFont);

    for (int i = 0; i <= majorCount; ++i) {
        const double t = static_cast<double>(i) / majorCount;
        const double tickValue = m_minValue + span * t;
        const double angle = kStartAngle + kSweepAngle * t;

        // Qt：drawText(rect, AlignCenter, text) 以矩形中心排版；这里矩形 52×20，
        // 先旋转坐标系再横排文字，文字基线就始终垂直于半径、沿切线方向展开。
        painter.save();
        painter.translate(center);
        painter.rotate(angle);

        // 左半圈文字翻转 180°，保证正向可读
        // 算法：角度落在 90°~270° 时文字会上下颠倒；再转 180° 并把 textX 取负，
        // 等价于把标签镜像到圆心对侧，字头仍朝上。
        const bool flip = (angle > 90.0 && angle < 270.0);
        double textX = radius * 0.66;
        if (flip) {
            painter.rotate(180.0);
            textX = -textX;
        }

        painter.setPen(tickValue >= m_redFrom ? theme.redZone : theme.subText);
        const QRectF textRect(textX - 26.0, -10.0, 52.0, 20.0);
        painter.drawText(textRect, Qt::AlignCenter,
                         QString::number(tickValue, 'f', 0));
        painter.restore();
    }
}

// 函数作用：绘制指针多边形与中心轴帽
void GaugeBase::drawNeedle(QPainter &painter, const QPointF &center, double radius)
{
    painter.save();
    painter.translate(center);
    painter.rotate(m_needleAngle);

    QPolygonF needle;
    needle << QPointF(-radius * 0.10, -3.0)
           << QPointF(radius * 0.70, 0.0)
           << QPointF(-radius * 0.10, 3.0);

    painter.setPen(Qt::NoPen);
    QColor needleColor = gaugeTheme().needle;
    if (m_noData) needleColor.setAlpha(70);   // 无数据：指针变淡，别抢读数
    painter.setBrush(needleColor);
    painter.drawConvexPolygon(needle);
    painter.restore();

    // 中心轴帽
    painter.setPen(Qt::NoPen);
    painter.setBrush(gaugeTheme().cap);
    painter.drawEllipse(center, radius * 0.055, radius * 0.055);
}

// 函数作用：在表盘中心绘制数值、单位与标题
void GaugeBase::drawReadout(QPainter &painter, const QPointF &center, double radius)
{
    const GaugeTheme &theme = gaugeTheme();
    QFont valueFont = font();
    valueFont.setPointSizeF(qMax(11.0, radius * 0.16));
    valueFont.setBold(true);
    painter.setFont(valueFont);
    painter.setPen(theme.text);
    painter.drawText(QRectF(center.x() - radius * 0.55,
                            center.y() + radius * 0.05,
                            radius * 1.10,
                            radius * 0.30),
                     Qt::AlignCenter,
                     m_noData ? QStringLiteral("--")
                              : QString::number(m_value, 'f', m_decimals));

    QFont unitFont = font();
    unitFont.setPointSizeF(qMax(7.0, radius * 0.075));
    painter.setFont(unitFont);
    painter.setPen(theme.subText);
    painter.drawText(QRectF(center.x() - radius * 0.55,
                            center.y() + radius * 0.34,
                            radius * 1.10,
                            radius * 0.16),
                     Qt::AlignCenter,
                     m_unit);

    // 标题
    painter.drawText(QRectF(center.x() - radius * 0.55,
                            center.y() - radius * 0.42,
                            radius * 1.10,
                            radius * 0.16),
                     Qt::AlignCenter,
                     m_title);
}

// 函数作用：车速表构造，设置 0~240 km/h 量程与红区
SpeedGauge::SpeedGauge(QWidget *parent)
    : GaugeBase(parent)
{
    setRange(0.0, 120.0, 20.0, 100.0, QStringLiteral("车速"), QStringLiteral("km/h"), 0);
}

// 函数作用：光照表构造，0~100% 量程。
// redFrom 传 101（> 量程上限）＝不画红区：光照强度不是告警量，
// 黄板 PF7 光敏经固件反向映射后 100% 表示强光、0% 表示全遮。
PedalGauge::PedalGauge(QWidget *parent)
    : GaugeBase(parent)
{
    setRange(0.0, 100.0, 10.0, 101.0, QStringLiteral("光照"),
             QStringLiteral("%"), 0);
}
