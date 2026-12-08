/**
 * gauges.h - UI 层自绘仪表（SpeedGauge / PedalGauge）
 * 用途：QPainter 六步绘制（画布/中心圆/刻度/刻度数字/指针/数字读数）的 270° 开口仪表，
 *      指针角度由 QPropertyAnimation 驱动，400ms OutCubic 平滑过渡。
 * 说明：只接收物理值（setValue），不含任何 CAN 字节或协议代码。
 * 入门导读：见 docs/学习导览.md 第四节；屏幕角度 = 135 + 比例 × 270。
 */
#ifndef GAUGES_H
#define GAUGES_H

#include <QWidget>
#include <QPropertyAnimation>

class QPainter;

/**
 * 仪表基类：实现六步绘制与指针动画。
 * 刻度几何（Qt 角度体系：0° 在 3 点钟方向、逆时针为正；屏幕 y 轴向下，
 * QPainter::rotate 的正角度在视觉上为顺时针）：
 *   量程 0%~100% 对应 135°（左下）顺时针扫过 270° 到 45°（右下），开口朝下。
 */
class GaugeBase : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(qreal needleAngle READ needleAngle WRITE setNeedleAngle)

public:
    explicit GaugeBase(QWidget *parent = nullptr);

    /** 当前指针动画角度（屏幕顺时针角度，135°~405°） */
    qreal needleAngle() const;

    /** 设置指针角度（由动画驱动） */
    void setNeedleAngle(qreal angle);

    /** 业务接口：设置物理值，内部换算角度并启动动画 */
    void setValue(double value);

    /**
     * 无数据状态：读数显示 "--"、指针回到起点。
     * 用于该路传感器未接入（如外接电位器还没焊）时占位，
     * 避免把 0 当成真实测量值显示。
     */
    void setNoData(bool on);
    bool noData() const;

    /** 当前物理值 */
    double value() const;

protected:
    /** 配置量程：majorStep 主刻度步长，redFrom 红区起点，decimals 读数小数位 */
    void setRange(double minValue, double maxValue, double majorStep, double redFrom,
                  const QString &title, const QString &unit, int decimals);

    void paintEvent(QPaintEvent *event) override;

private:
    /** 第 1 步：画布与背景 */
    void initCanvas(QPainter &painter);

    /** 第 2 步：中心圆 */
    void drawCenterCircle(QPainter &painter, const QPointF &center, double radius);

    /** 第 3 步：刻度线（长短交替 + 红区着色） */
    void drawTicks(QPainter &painter, const QPointF &center, double radius);

    /** 第 4 步：刻度数字（save / rotate / restore） */
    void drawTickLabels(QPainter &painter, const QPointF &center, double radius);

    /** 第 5 步：指针（rotate + drawConvexPolygon） */
    void drawNeedle(QPainter &painter, const QPointF &center, double radius);

    /** 第 6 步：数字读数 */
    void drawReadout(QPainter &painter, const QPointF &center, double radius);

    double m_minValue = 0.0;
    double m_maxValue = 100.0;
    double m_majorStep = 10.0;
    double m_redFrom = 80.0;
    QString m_title;
    QString m_unit;
    int m_decimals = 0;
    double m_value = 0.0;
    qreal m_needleAngle = 135.0; // 起始角：左下
    bool m_noData = false;       // true：读数显示 "--"，指针压在起点
    QPropertyAnimation *m_animation = nullptr;
};

/** 车速仪表：0~240 km/h，180 起红区 */
class SpeedGauge : public GaugeBase
{
    Q_OBJECT

public:
    explicit SpeedGauge(QWidget *parent = nullptr);
};

/**
 * 光照仪表：0~100 %，无红区。
 * 硬件现状（2026-12-06）：黄板第二路模拟量是 PF7 板载光敏（BOARD_PEDAL_SRC=1），
 * 不再是 PF6 外接踏板电位器。数值经固件反向映射后写入 J1939 65265 B7，
 * 100 % = 强光、0 % = 全遮。光照偏高不是故障，所以不画红区。
 */
class PedalGauge : public GaugeBase
{
    Q_OBJECT

public:
    explicit PedalGauge(QWidget *parent = nullptr);
};

#endif // GAUGES_H
