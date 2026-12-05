#include "settingspage.h"

#include "core/j1939command.h"
#include "hal/icanbus.h"
#include "hal/realcanbus.h"
#include "hal/simcanbus.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSerialPortInfo>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {

/// 下拉里的端口提示：只保留一眼能认出来的关键词，避免"蓝牙链接上的标准串行"这种长名字
QString shortPortHint(const QSerialPortInfo &info)
{
    QString d = info.description().trimmed();
    if (d.isEmpty()) d = info.manufacturer().trimmed();
    if (d.isEmpty()) return QStringLiteral("串口");

    if (d.contains(QStringLiteral("蓝牙")) || d.contains(QLatin1String("Bluetooth"), Qt::CaseInsensitive))
        return QStringLiteral("蓝牙");
    if (d.contains(QLatin1String("CH340"), Qt::CaseInsensitive)) return QStringLiteral("CH340");
    if (d.contains(QLatin1String("CP210"), Qt::CaseInsensitive)) return QStringLiteral("CP210x");
    if (d.contains(QLatin1String("FT232"), Qt::CaseInsensitive)
        || d.contains(QLatin1String("FTDI"), Qt::CaseInsensitive)) return QStringLiteral("FTDI");
    if (d.contains(QLatin1String("CANable"), Qt::CaseInsensitive)) return QStringLiteral("CANable");

    return (d.size() > 10) ? d.left(10) + QStringLiteral("…") : d;
}

QString configPath()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("config.ini"));
}

/// 115200 8-N-1 这种写法，工程上用来一眼确认帧格式
QString serialText(int baud, int dataBits, int parity, int stopBits)
{
    const char p = (parity == 1) ? 'E' : (parity == 2 ? 'O' : 'N');
    return QStringLiteral("%1 %2-%3-%4").arg(baud).arg(dataBits).arg(QChar(p)).arg(stopBits);
}

} // namespace

SettingsPage::SettingsPage(QWidget *parent)
    : QWidget(parent)
{
    // 上面一行放"连接"和"阈值"两块，下面一行放运行信息；
    // 阈值下发要跟着 CAN 连接走，所以放在同一屏，改完就能发。
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(16);

    auto *topRow = new QHBoxLayout;
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(16);
    topRow->addWidget(buildCanPanel(), 3);
    topRow->addWidget(buildThresholdPanel(), 2);

    root->addLayout(topRow);
    root->addWidget(buildInfoPanel());
    root->addStretch(1);   // 面板按内容高度排，不拉满整页
}

QWidget *SettingsPage::buildCanPanel()
{
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("pageCard"));
    panel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(20, 18, 20, 20);
    layout->setSpacing(14);

    auto *title = new QLabel(QStringLiteral("CAN 适配器"), panel);
    title->setObjectName(QStringLiteral("panelTitle"));

    auto *form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(10);

    m_portBox = new QComboBox(panel);
    m_portBox->setMinimumWidth(180);

    m_baudBox = new QComboBox(panel);
    m_baudBox->addItem(QStringLiteral("250 kbit/s（本项目）"), 250000);
    m_baudBox->addItem(QStringLiteral("500 kbit/s"), 500000);
    m_baudBox->addItem(QStringLiteral("125 kbit/s"), 125000);
    m_baudBox->addItem(QStringLiteral("1 Mbit/s"), 1000000);

    // ---- 串口链路参数（高级）----
    // 默认不勾：用协议默认值 115200 8-N-1，操作员改不到；
    // 换非 CDC 的 SLCAN 适配器时才勾开，属于工程级设置。
    m_advCheck = new QCheckBox(QStringLiteral("串口链路参数（高级）"), panel);
    m_advCheck->setCursor(Qt::PointingHandCursor);
    m_advCheck->setToolTip(QStringLiteral(
        "默认 115200 8-N-1，与固件 USART1 一致。\n"
        "CANable 2.0 是 USB CDC，这些参数对它无效；\n"
        "CH340 / CP210x 类 SLCAN 适配器才需要改。"));

    auto *restoreButton = new QPushButton(QStringLiteral("默认"), panel);
    restoreButton->setCursor(Qt::PointingHandCursor);
    restoreButton->setFixedWidth(56);
    restoreButton->setToolTip(QStringLiteral("恢复 115200 / 8 位 / 无校验 / 1 停止位"));

    auto *advHead = new QWidget(panel);
    auto *advHeadLayout = new QHBoxLayout(advHead);
    advHeadLayout->setContentsMargins(0, 0, 0, 0);
    advHeadLayout->setSpacing(8);
    advHeadLayout->addWidget(m_advCheck, 1);
    advHeadLayout->addWidget(restoreButton);

    m_advBody = new QWidget(panel);
    auto *advGrid = new QGridLayout(m_advBody);
    advGrid->setContentsMargins(0, 0, 0, 0);
    advGrid->setHorizontalSpacing(10);
    advGrid->setVerticalSpacing(8);

    m_serialBaudBox = new QComboBox(m_advBody);
    for (int b : {9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600})
        m_serialBaudBox->addItem(QString::number(b), b);

    m_serialDataBox = new QComboBox(m_advBody);
    for (int d = 8; d >= 5; --d) m_serialDataBox->addItem(QString::number(d), d);

    m_serialParityBox = new QComboBox(m_advBody);
    m_serialParityBox->addItem(QStringLiteral("无校验"), 0);
    m_serialParityBox->addItem(QStringLiteral("偶校验"), 1);
    m_serialParityBox->addItem(QStringLiteral("奇校验"), 2);

    m_serialStopBox = new QComboBox(m_advBody);
    m_serialStopBox->addItem(QStringLiteral("1"), 1);
    m_serialStopBox->addItem(QStringLiteral("2"), 2);

    advGrid->addWidget(new QLabel(QStringLiteral("波特率"), m_advBody), 0, 0);
    advGrid->addWidget(m_serialBaudBox, 0, 1);
    advGrid->addWidget(new QLabel(QStringLiteral("数据位"), m_advBody), 0, 2);
    advGrid->addWidget(m_serialDataBox, 0, 3);
    advGrid->addWidget(new QLabel(QStringLiteral("校验位"), m_advBody), 1, 0);
    advGrid->addWidget(m_serialParityBox, 1, 1);
    advGrid->addWidget(new QLabel(QStringLiteral("停止位"), m_advBody), 1, 2);
    advGrid->addWidget(m_serialStopBox, 1, 3);
    advGrid->setColumnStretch(1, 1);
    advGrid->setColumnStretch(3, 1);

    m_serialHint = new QLabel(m_advBody);
    m_serialHint->setObjectName(QStringLiteral("cardHint"));
    m_serialHint->setWordWrap(true);
    advGrid->addWidget(m_serialHint, 2, 0, 1, 4);

    auto *portRow = new QWidget(panel);
    auto *portLayout = new QHBoxLayout(portRow);
    portLayout->setContentsMargins(0, 0, 0, 0);
    portLayout->setSpacing(8);

    auto *refreshButton = new QPushButton(QStringLiteral("刷新"), portRow);
    refreshButton->setCursor(Qt::PointingHandCursor);
    portLayout->addWidget(m_portBox, 1);
    portLayout->addWidget(refreshButton);

    m_connectButton = new QPushButton(QStringLiteral("连接"), panel);
    m_connectButton->setObjectName(QStringLiteral("primaryButton"));
    m_connectButton->setCursor(Qt::PointingHandCursor);

    m_stateLabel = new QLabel(panel);
    m_stateLabel->setObjectName(QStringLiteral("cardHint"));
    m_stateLabel->setWordWrap(true);

    form->addRow(QStringLiteral("串口"), portRow);
    form->addRow(QStringLiteral("CAN 速率"), m_baudBox);
    form->addRow(QString(), advHead);
    form->addRow(QString(), m_advBody);
    form->addRow(QString(), m_connectButton);
    form->addRow(QString(), m_stateLabel);

    layout->addWidget(title);
    layout->addLayout(form);

    int cfgBaud = 115200, cfgData = 8, cfgParity = 0, cfgStop = 1;
    {
        QSettings settings(configPath(), QSettings::IniFormat);
        cfgBaud   = settings.value(QStringLiteral("serial/baud"), 115200).toInt();
        cfgData   = settings.value(QStringLiteral("serial/dataBits"), 8).toInt();
        cfgParity = settings.value(QStringLiteral("serial/parity"), 0).toInt();
        cfgStop   = settings.value(QStringLiteral("serial/stopBits"), 1).toInt();
        applySerialToUi(cfgBaud, cfgData, cfgParity, cfgStop);
    }

    m_advBody->setVisible(false);
    // 上次保存的是非默认值时自动展开，避免"配置被改了但界面看不到"
    const bool custom = !(cfgBaud == 115200 && cfgData == 8 && cfgParity == 0 && cfgStop == 1);
    if (custom) m_advCheck->setChecked(true);

    auto *hint = new QLabel(
        QStringLiteral("CANable 2.0 出厂固件是 slcan，插上即为虚拟串口，无需驱动。\n"
                       "若列表里没有目标串口，先确认设备管理器中的 COM 号，或点「刷新」。"),
        panel);
    hint->setObjectName(QStringLiteral("hintLabel"));
    hint->setWordWrap(true);

    layout->addWidget(hint);

    connect(refreshButton, &QPushButton::clicked, this, &SettingsPage::onRefreshPorts);
    connect(m_connectButton, &QPushButton::clicked, this, &SettingsPage::onConnectClicked);
    connect(m_advCheck, &QCheckBox::toggled, this, &SettingsPage::onAdvancedToggled);
    connect(restoreButton, &QPushButton::clicked, this, &SettingsPage::onRestoreSerialDefaults);

    // 信号接好后再同步一次展开状态（setChecked 在连接之前，不会自动触发槽）
    onAdvancedToggled(m_advCheck->isChecked());

    onRefreshPorts();
    return panel;
}

QWidget *SettingsPage::buildThresholdPanel()
{
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("pageCard"));
    panel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(20, 18, 20, 20);
    layout->setSpacing(14);

    auto *title = new QLabel(QStringLiteral("告警阈值（CAN 下发）"), panel);
    title->setObjectName(QStringLiteral("panelTitle"));

    auto *form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(10);

    // 初值取固件默认值；下发只改终端内存，掉电后回到这一组
    m_speedNoticeSpin = new QSpinBox(panel);
    m_speedNoticeSpin->setRange(5, 220);
    m_speedNoticeSpin->setValue(J1939Command::kDefaultSpeedNoticeKmh);
    m_speedNoticeSpin->setSuffix(QStringLiteral(" km/h"));
    m_speedNoticeSpin->setToolTip(QStringLiteral("达到这个车速报 1 级「注意」"));

    m_speedWarnSpin = new QSpinBox(panel);
    m_speedWarnSpin->setRange(10, 240);
    m_speedWarnSpin->setValue(J1939Command::kDefaultSpeedWarnKmh);
    m_speedWarnSpin->setSuffix(QStringLiteral(" km/h"));
    m_speedWarnSpin->setToolTip(QStringLiteral("达到这个车速报 2 级「警告」，必须大于注意阈值"));

    m_coolantSpin = new QSpinBox(panel);
    m_coolantSpin->setRange(20, 150);
    m_coolantSpin->setValue(J1939Command::kDefaultCoolantWarnC);
    m_coolantSpin->setSuffix(QStringLiteral(" ℃"));
    m_coolantSpin->setToolTip(QStringLiteral("冷却液温度达到这个值报「注意」"));

    m_rollSpin = new QSpinBox(panel);
    m_rollSpin->setRange(5, 80);
    m_rollSpin->setValue(J1939Command::kDefaultRollWarnDeg);
    m_rollSpin->setSuffix(QStringLiteral(" °"));
    m_rollSpin->setToolTip(QStringLiteral("侧倾角绝对值达到这个值报「注意」"));

    // 上次下发过的阈值记在 config.ini 里，软件重启后仍显示同一组数值
    {
        QSettings settings(configPath(), QSettings::IniFormat);
        m_speedNoticeSpin->setValue(settings.value(QStringLiteral("alarm/speedNotice"),
                                                   J1939Command::kDefaultSpeedNoticeKmh).toInt());
        m_speedWarnSpin->setValue(settings.value(QStringLiteral("alarm/speedWarn"),
                                                 J1939Command::kDefaultSpeedWarnKmh).toInt());
        m_coolantSpin->setValue(settings.value(QStringLiteral("alarm/coolantWarn"),
                                               J1939Command::kDefaultCoolantWarnC).toInt());
        m_rollSpin->setValue(settings.value(QStringLiteral("alarm/rollWarn"),
                                            J1939Command::kDefaultRollWarnDeg).toInt());
    }

    m_sendThresholdButton = new QPushButton(QStringLiteral("下发到终端"), panel);
    m_sendThresholdButton->setObjectName(QStringLiteral("primaryButton"));
    m_sendThresholdButton->setCursor(Qt::PointingHandCursor);

    m_thresholdState = new QLabel(QStringLiteral("尚未下发"), panel);
    m_thresholdState->setObjectName(QStringLiteral("cardHint"));
    m_thresholdState->setWordWrap(true);

    form->addRow(QStringLiteral("超速注意"), m_speedNoticeSpin);
    form->addRow(QStringLiteral("超速警告"), m_speedWarnSpin);
    form->addRow(QStringLiteral("水温警告"), m_coolantSpin);
    form->addRow(QStringLiteral("侧倾警告"), m_rollSpin);

    layout->addWidget(title);
    layout->addLayout(form);
    layout->addWidget(m_sendThresholdButton);
    layout->addWidget(m_thresholdState);

    auto *hint = new QLabel(
        QStringLiteral("发送一帧 PGN 65281（8 字节）。终端收到后立即按新阈值判断，\n"
                       "并写入内部 Flash，掉电后仍保留；重新烧录固件后恢复默认值。"),
        panel);
    hint->setObjectName(QStringLiteral("hintLabel"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    connect(m_sendThresholdButton, &QPushButton::clicked, this, &SettingsPage::onSendThresholds);
    return panel;
}

QWidget *SettingsPage::buildInfoPanel()
{
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("pageCard"));
    panel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(20, 18, 20, 20);
    layout->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("运行信息"), panel);
    title->setObjectName(QStringLiteral("panelTitle"));

    m_modeLabel = new QLabel(panel);
    m_modeLabel->setObjectName(QStringLiteral("cardHint"));
    m_modeLabel->setWordWrap(true);

    auto *contract = new QLabel(
        QStringLiteral("协议契约：J1939 v1.6（docs/J1939-PGN契约.md）\n"
                       "· 65262 冷却液温度      1 s\n"
                       "· 65265 车速 / 踏板     100 ms\n"
                       "· 65269 环境温湿度      1 s\n"
                       "· 65280 姿态 / 告警     200 ms\n"
                       "· 65281 告警阈值下发    事件\n"
                       "· 59904 请求应答        事件"),
        panel);
    contract->setObjectName(QStringLiteral("hintLabel"));
    contract->setWordWrap(true);

    auto *switchHint = new QLabel(
        QStringLiteral("串口链路默认 115200 8-N-1（无流控），可在左侧「高级」中修改。\n"
                       "数据只从真实串口来（板载 CH340 或 CANable）：\n"
                       "· 临时换口：启动时加 --can COMx\n"
                       "· 固定：改 exe 同目录 config.ini 的 [can] port\n"
                       "打不开时界面显示「未连接」，不会用假数据顶替。\n"
                       "详见 docs/串口镜像联调.md。"),
        panel);
    switchHint->setObjectName(QStringLiteral("hintLabel"));
    switchHint->setWordWrap(true);

    layout->addWidget(title);
    layout->addWidget(m_modeLabel);
    layout->addSpacing(6);
    layout->addWidget(contract);
    layout->addSpacing(6);
    layout->addWidget(switchHint);

    return panel;
}

void SettingsPage::bindBus(ICANBus *bus)
{
    m_bus = bus;

    if (auto *can = dynamic_cast<RealCanBus *>(bus)) {
        const RealCanBus::SerialConfig cfg = can->serialConfig();
        applySerialToUi(cfg.baud, cfg.dataBits, cfg.parity, cfg.stopBits);
    }
    refreshState();
}

void SettingsPage::applySerialToUi(int baud, int dataBits, int parity, int stopBits)
{
    const struct { QComboBox *box; int value; } items[] = {
        {m_serialBaudBox, baud},
        {m_serialDataBox, dataBits},
        {m_serialParityBox, parity},
        {m_serialStopBox, stopBits},
    };

    for (const auto &it : items) {
        const int index = it.box->findData(it.value);
        if (index >= 0) it.box->setCurrentIndex(index);
    }

    m_serialHint->setText(serialText(m_serialBaudBox->currentData().toInt(),
                                     m_serialDataBox->currentData().toInt(),
                                     m_serialParityBox->currentData().toInt(),
                                     m_serialStopBox->currentData().toInt())
                          + QStringLiteral("　（必须与适配器一致）"));
}

void SettingsPage::onAdvancedToggled(bool on)
{
    m_advBody->setVisible(on);

    if (!on) {
        // 不勾「高级」= 用协议默认值，界面也回到默认，保证"看到的就是生效的"
        applySerialToUi(115200, 8, 0, 1);
        m_serialHint->setText(QStringLiteral("使用协议默认 115200 8-N-1（与固件一致）"));
    } else {
        applySerialToUi(m_serialBaudBox->currentData().toInt(),
                        m_serialDataBox->currentData().toInt(),
                        m_serialParityBox->currentData().toInt(),
                        m_serialStopBox->currentData().toInt());
    }
}

void SettingsPage::onRestoreSerialDefaults()
{
    applySerialToUi(115200, 8, 0, 1);
    if (!m_advCheck->isChecked()) m_advCheck->setChecked(true);
}

void SettingsPage::refreshState()
{
    if (m_bus == nullptr) {
        m_stateLabel->setText(QStringLiteral("未创建总线"));
        m_modeLabel->setText(QStringLiteral("模式：未知"));
        return;
    }

    const bool real = dynamic_cast<RealCanBus *>(m_bus) != nullptr;
    if (real) {
        auto *can = static_cast<RealCanBus *>(m_bus);
        m_modeLabel->setText(QStringLiteral("模式：真实总线（SLCAN 串口）"));
        const RealCanBus::SerialConfig cfg = can->serialConfig();
        m_stateLabel->setText(can->isOpen()
                                  ? QStringLiteral("当前状态：已连接，CAN %1 kbit/s，串口 %2")
                                        .arg(can->bitrate() / 1000)
                                        .arg(serialText(cfg.baud, cfg.dataBits, cfg.parity, cfg.stopBits))
                                  : QStringLiteral("当前状态：未连接 —— 选好串口后点「连接」"));
        m_connectButton->setEnabled(true);
    } else {
        m_modeLabel->setText(QStringLiteral("模式：内置虚拟 ECU（仅 config.ini 显式设为 simulation 时）"));
        m_stateLabel->setText(QStringLiteral("模拟模式下手动重连无效，请把 mode 改回 real"));
        m_connectButton->setEnabled(false);
    }
}

void SettingsPage::onSendThresholds()
{
    // 没连总线就没有发送通道，先把原因说清楚，不弹窗打断操作
    if ((m_bus == nullptr) || !m_bus->isOpen()) {
        m_thresholdState->setStyleSheet(QStringLiteral("color:#f85149;"));
        m_thresholdState->setText(QStringLiteral("未连接 CAN：请先在左侧选好串口并点「连接」"));
        return;
    }

    // 固件保证注意阈值低于警告阈值，界面先拦一次，避免下发后才被自动改
    const int notice = m_speedNoticeSpin->value();
    const int warn   = m_speedWarnSpin->value();
    if (notice >= warn) {
        m_thresholdState->setStyleSheet(QStringLiteral("color:#f85149;"));
        m_thresholdState->setText(QStringLiteral("超速注意阈值必须小于警告阈值"));
        return;
    }

    const QByteArray payload = J1939Command::thresholdPayload(
        notice, warn, m_coolantSpin->value(), m_rollSpin->value());

    if (!m_bus->sendFrame(J1939Command::kThresholdId, payload)) {
        m_thresholdState->setStyleSheet(QStringLiteral("color:#f85149;"));
        m_thresholdState->setText(QStringLiteral("发送失败：串口可能已断开"));
        return;
    }

    // 下发成功才保存，保证界面记住的就是终端实际生效的那一组
    {
        QSettings settings(configPath(), QSettings::IniFormat);
        settings.setValue(QStringLiteral("alarm/speedNotice"), notice);
        settings.setValue(QStringLiteral("alarm/speedWarn"), warn);
        settings.setValue(QStringLiteral("alarm/coolantWarn"), m_coolantSpin->value());
        settings.setValue(QStringLiteral("alarm/rollWarn"), m_rollSpin->value());
    }

    m_thresholdState->setStyleSheet(QString());
    m_thresholdState->setText(
        QStringLiteral("已下发 %1：超速 %2 / %3 km/h，水温 %4 ℃，侧倾 %5°")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")))
            .arg(notice)
            .arg(warn)
            .arg(m_coolantSpin->value())
            .arg(m_rollSpin->value()));
}

void SettingsPage::onRefreshPorts()
{
    // 记住当前选中的端口名（列表里的文字带描述，所以取 userData）
    QString want = m_portBox->currentData().toString();
    if (want.isEmpty()) {
        QSettings settings(configPath(), QSettings::IniFormat);
        want = settings.value(QStringLiteral("can/port")).toString().trimmed();
    }

    m_portBox->clear();

    const auto infos = QSerialPortInfo::availablePorts();
    if (infos.isEmpty()) {
        m_portBox->addItem(QStringLiteral("（未发现串口）"), QString());
        return;
    }

    for (const QSerialPortInfo &info : infos) {
        // 显示 "COM15 · CH340"，userData 才是真正的端口名
        m_portBox->addItem(QStringLiteral("%1 · %2").arg(info.portName(), shortPortHint(info)),
                           info.portName());
    }

    const int index = want.isEmpty() ? -1 : m_portBox->findData(want);
    if (index >= 0) m_portBox->setCurrentIndex(index);
}

void SettingsPage::onConnectClicked()
{
    if (m_bus == nullptr) return;

    auto *can = dynamic_cast<RealCanBus *>(m_bus);
    if (can == nullptr) return;

    const QString port = m_portBox->currentData().toString();
    if (port.isEmpty()) {
        m_stateLabel->setText(QStringLiteral("没有可用串口"));
        return;
    }

    const int baud = m_baudBox->currentData().toInt();
    can->setBitrate(baud);

    // 串口链路参数：不勾「高级」就用协议默认 115200 8-N-1
    RealCanBus::SerialConfig serial;
    if (m_advCheck->isChecked()) {
        serial.baud     = m_serialBaudBox->currentData().toInt();
        serial.dataBits = m_serialDataBox->currentData().toInt();
        serial.parity   = m_serialParityBox->currentData().toInt();
        serial.stopBits = m_serialStopBox->currentData().toInt();
    }
    can->setSerialConfig(serial);

    can->close();
    if (!can->open(port)) {
        m_stateLabel->setText(QStringLiteral("连接失败：%1 打不开，详见控制台输出").arg(port));
        refreshState();
        return;
    }

    // 记住这次的选择，下次打开程序默认就选它（但不会自动连接）
    QSettings settings(configPath(), QSettings::IniFormat);
    settings.setValue(QStringLiteral("can/port"), port);
    settings.setValue(QStringLiteral("can/bitrate"), baud);
    settings.setValue(QStringLiteral("global/mode"), QStringLiteral("real"));
    settings.setValue(QStringLiteral("serial/baud"), serial.baud);
    settings.setValue(QStringLiteral("serial/dataBits"), serial.dataBits);
    settings.setValue(QStringLiteral("serial/parity"), serial.parity);
    settings.setValue(QStringLiteral("serial/stopBits"), serial.stopBits);

    refreshState();
}
