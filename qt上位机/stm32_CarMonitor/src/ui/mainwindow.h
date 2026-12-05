#pragma once

#include <QDateTime>
#include <QList>
#include <QMainWindow>
#include <QTimer>

struct VehicleSnapshot;

class QCheckBox;
class QLabel;
class QMessageBox;
class QPushButton;
class QStackedWidget;
class ICANBus;
class VehicleDataHub;
class AlarmLog;
class OverviewPage;
class CanDebugPage;
class AlarmLogPage;
class SettingsPage;

/**
 * @brief 主窗口：左侧导航栏 + 右侧页头与页面堆栈
 *
 * 设计沿用参考工程的座舱仪表盘布局：
 *   左 220px 导航（品牌区 / 导航按钮 / 夜间模式开关）
 *   右侧页头（标题 / 说明 / 在线状态胶囊 / 时钟）+ 三页堆栈
 *
 * 四页：整车总览、CAN 总线、告警日志、系统设置。
 * 故障诊断与参数控制属于 UDS 范畴，下位机没有对应实现，已裁掉。
 */
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(VehicleDataHub *hub, ICANBus *bus, QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onNavClicked(int index);
    void onThemeToggled(bool night);
    void onClockTick();
    void onDataUpdated(const VehicleSnapshot &snapshot);

    /// CAN 页每秒上报的收发统计，用来刷新底部状态栏
    void onTrafficStats(quint64 total, quint64 rx, quint64 tx, int fps, double load);

private:
    void buildUi();

    /// 底部状态栏：CAN / 云 / 告警 / 运行时长
    void buildStatusBar();

    void applyTheme(bool night);
    void updateHeader(int index);

    /// 2 级告警时弹一个简单提示框；同一等级不重复弹
    void showAlarmPopup(int level, const VehicleSnapshot &snapshot);

    QList<QPushButton *> m_navButtons;
    QStackedWidget *m_pages = nullptr;
    QCheckBox      *m_nightModeCheck = nullptr;

    QLabel *m_pageTitle    = nullptr;
    QLabel *m_pageSubtitle = nullptr;
    QLabel *m_statusPill   = nullptr;
    QLabel *m_clockLabel   = nullptr;

    // 底部状态栏的五个格子
    QLabel *m_statusCan     = nullptr;   ///< CAN: 在线 / 离线 / 未连接 / 模拟
    QLabel *m_statusTraffic = nullptr;   ///< RX / TX / 帧率
    QLabel *m_statusCloud   = nullptr;   ///< 云: 在线 / 未连 / 模拟
    QLabel *m_statusAlarm   = nullptr;   ///< 告警: 正常 / 注意 / 警告 / 严重
    QLabel *m_statusUptime  = nullptr;   ///< 运行时长

    QDateTime m_startedAt;               ///< 程序启动时刻，用来算运行时长

    QMessageBox *m_alarmBox   = nullptr; ///< 当前打开的告警提示框；关闭后置空
    int          m_lastAlarmLevel = 0;   ///< 上一帧的告警等级，用来判断"刚跨入 2 级"

    QTimer m_clockTimer;
    QTimer m_onlineTimer;

    VehicleDataHub *m_hub      = nullptr;
    ICANBus        *m_bus      = nullptr;
    AlarmLog       *m_alarmLog = nullptr;   ///< 告警日志记录器（core 层）
    OverviewPage   *m_overview = nullptr;
    CanDebugPage   *m_canDebug = nullptr;
    AlarmLogPage   *m_alarmLogPage = nullptr;
    SettingsPage   *m_settings = nullptr;

    bool m_night = true;
};
