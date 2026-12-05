#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class ICANBus;

/**
 * @brief 系统设置页
 *
 * 只保留本项目真正用得到的三件事：
 *   1. CAN 串口连接（CANable 2.0，SLCAN 协议）
 *   2. 告警阈值下发（PGN 65281，改完立即生效）
 *   3. 当前运行模式与固件契约版本说明
 *
 * 参考工程里的"车联网 / 账户权限"下位机没有对应能力，已裁掉。
 */
class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(QWidget *parent = nullptr);

    void bindBus(ICANBus *bus);

private slots:
    void onRefreshPorts();
    void onConnectClicked();

    /// 勾选「高级」才允许改串口链路参数（等价于工业产品里的工程级权限）
    void onAdvancedToggled(bool on);
    void onRestoreSerialDefaults();

    /// 把四个阈值编码成 PGN 65281 并发送
    void onSendThresholds();

private:
    QWidget *buildCanPanel();
    QWidget *buildThresholdPanel();
    QWidget *buildInfoPanel();

    void refreshState();

    /// 把 SerialConfig 填进四个下拉（找不到的项保持当前值）
    void applySerialToUi(int baud, int dataBits, int parity, int stopBits);

    ICANBus *m_bus = nullptr;
    QComboBox *m_portBox = nullptr;
    QComboBox *m_baudBox = nullptr;
    QPushButton *m_connectButton = nullptr;
    QLabel *m_stateLabel = nullptr;
    QLabel *m_modeLabel = nullptr;

    QCheckBox *m_advCheck = nullptr;
    QWidget   *m_advBody = nullptr;
    QComboBox *m_serialBaudBox = nullptr;
    QComboBox *m_serialDataBox = nullptr;
    QComboBox *m_serialParityBox = nullptr;
    QComboBox *m_serialStopBox = nullptr;
    QLabel    *m_serialHint = nullptr;

    // 告警阈值下发面板（PGN 65281）
    QSpinBox  *m_speedNoticeSpin = nullptr;   ///< 超速注意阈值 km/h
    QSpinBox  *m_speedWarnSpin   = nullptr;   ///< 超速警告阈值 km/h
    QSpinBox  *m_coolantSpin     = nullptr;   ///< 冷却液警告阈值 ℃
    QSpinBox  *m_rollSpin        = nullptr;   ///< 侧倾警告阈值 度
    QPushButton *m_sendThresholdButton = nullptr;
    QLabel    *m_thresholdState = nullptr;    ///< 下发结果提示
};
