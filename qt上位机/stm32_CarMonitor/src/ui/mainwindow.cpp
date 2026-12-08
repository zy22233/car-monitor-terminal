#include "mainwindow.h"

#include "alarmlog/alarmlogpage.h"
#include "candebug/candebugpage.h"
#include "overview/overviewpage.h"
#include "settings/settingspage.h"

#include "core/alarmlog.h"
#include "core/vehicledatahub.h"
#include "hal/icanbus.h"
#include "hal/realcanbus.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QDateTime>
#include <QFile>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStringList>
#include <QVBoxLayout>
#include <QtNumeric>

namespace {

constexpr int kPageCount = 4;

const char *const kPageTitles[kPageCount] = {
    "整车总览",
    "CAN 总线",
    "告警日志",
    "系统设置"
};

const char *const kPageSubtitles[kPageCount] = {
    "车速 / 光照 / 温度 / 姿态，全部来自 J1939 实时报文",
    "原始报文流与 J1939 解析，支持 ID 过滤与手动发送",
    "只记变化：等级升降、告警解除、设备上下线，可导出 CSV",
    "串口连接、总线速率与告警阈值下发"
};

} // namespace

MainWindow::MainWindow(VehicleDataHub *hub, ICANBus *bus, QWidget *parent)
    : QMainWindow(parent)
    , m_hub(hub)
    , m_bus(bus)
{
    setWindowTitle(tr("MyCarMonitor · 车载监测终端"));
    setWindowIcon(QIcon(QStringLiteral(":/res/yu.png")));
    resize(1360, 860);

    // 底部状态栏的"运行时长"从这个时刻开始算
    m_startedAt = QDateTime::currentDateTime();

    // 告警日志：只观察数据变化，不参与界面布局，先建好再接数据
    m_alarmLog = new AlarmLog(this);
    if (m_hub) {
        connect(m_hub, &VehicleDataHub::dataUpdated, m_alarmLog, &AlarmLog::onSnapshot);
    }

    buildUi();
    applyTheme(true);

    // CAN 页每秒上报收发统计，底部状态栏跟着刷新
    if (m_canDebug != nullptr) {
        connect(m_canDebug, &CanDebugPage::statsChanged, this, &MainWindow::onTrafficStats);
    }

    connect(&m_clockTimer, &QTimer::timeout, this, &MainWindow::onClockTick);
    m_clockTimer.start(1000);
    onClockTick();

    // 在线判定 1s 刷新一次（Hub 内部是 2s 窗口）
    connect(&m_onlineTimer, &QTimer::timeout, this, [this] {
        auto *can = dynamic_cast<RealCanBus *>(m_bus);

        // 链路在线 = 串口已打开 + 2 秒内收到过 SA=0x80 的报文。
        // 刚点上"连接"但一帧还没来的时候算离线，避免日志里出现
        // "上线 → 离线 → 上线"这种抖动。
        bool online = (m_hub != nullptr) && m_hub->terminalOnline();
        if (can != nullptr && !can->isOpen()) online = false;

        // 只有真实链路才记上下线；模拟模式没有"连接"这回事
        if (m_alarmLog != nullptr && can != nullptr) {
            m_alarmLog->setOnline(online);
        }

        if (can == nullptr) {
            m_statusPill->setText(tr("● 模拟数据"));   // 仅 mode=simulation 时出现
            m_statusCan->setText(QStringLiteral("CAN: 模拟"));
            return;
        }
        if (!can->isOpen()) {
            m_statusPill->setText(tr("● 未连接"));
            m_statusCan->setText(QStringLiteral("CAN: 未连接"));
            return;
        }
        m_statusPill->setText(online ? tr("● 在线") : tr("● 离线"));
        m_statusCan->setText(online ? QStringLiteral("CAN: 在线")
                                    : QStringLiteral("CAN: 离线"));
    });
    m_onlineTimer.start(1000);

    if (m_hub) {
        connect(m_hub, &VehicleDataHub::dataUpdated, this, &MainWindow::onDataUpdated);
    }
}

MainWindow::~MainWindow() = default;

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    central->setObjectName(QStringLiteral("rootWindow"));

    auto *rootLayout = new QHBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // ---------------- 左侧导航栏 ----------------
    auto *navBar = new QWidget(central);
    navBar->setObjectName(QStringLiteral("navBar"));
    navBar->setFixedWidth(220);

    auto *navLayout = new QVBoxLayout(navBar);
    navLayout->setContentsMargins(0, 18, 0, 14);
    navLayout->setSpacing(2);

    // 品牌区：图标 + 名称 + 副标题
    auto *brandRow = new QHBoxLayout;
    brandRow->setContentsMargins(16, 0, 12, 16);
    brandRow->setSpacing(10);

    auto *logoLabel = new QLabel(navBar);
    logoLabel->setObjectName(QStringLiteral("navLogo"));
    const QPixmap logo = QPixmap(QStringLiteral(":/res/yu.png"))
                             .scaled(50, 50, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    logoLabel->setPixmap(logo);
    logoLabel->setFixedSize(50, 50);

    auto *brandText = new QVBoxLayout;
    brandText->setContentsMargins(0, 0, 0, 0);
    brandText->setSpacing(1);

    auto *appTitle = new QLabel(QStringLiteral("MyCarMonitor"), navBar);
    appTitle->setObjectName(QStringLiteral("navTitle"));
    auto *appSubtitle = new QLabel(QStringLiteral("车载监测终端"), navBar);
    appSubtitle->setObjectName(QStringLiteral("navSubtitle"));

    brandText->addWidget(appTitle);
    brandText->addWidget(appSubtitle);

    brandRow->addWidget(logoLabel, 0, Qt::AlignVCenter);
    brandRow->addLayout(brandText, 1);
    navLayout->addLayout(brandRow);

    // 导航按钮
    auto *navGroup = new QButtonGroup(this);
    navGroup->setExclusive(true);

    for (int i = 0; i < kPageCount; ++i) {
        auto *button = new QPushButton(QString::fromUtf8(kPageTitles[i]), navBar);
        button->setObjectName(QStringLiteral("navButton"));
        button->setCheckable(true);
        button->setProperty("nav", true);
        button->setCursor(Qt::PointingHandCursor);
        navGroup->addButton(button, i);
        m_navButtons.append(button);
        navLayout->addWidget(button);
    }
    navLayout->addStretch(1);

    // 夜间模式开关
    auto *themeBox = new QWidget(navBar);
    auto *themeLayout = new QHBoxLayout(themeBox);
    themeLayout->setContentsMargins(16, 8, 16, 12);

    m_nightModeCheck = new QCheckBox(QStringLiteral("夜间模式"), themeBox);
    m_nightModeCheck->setObjectName(QStringLiteral("themeSwitch"));
    m_nightModeCheck->setChecked(true);
    m_nightModeCheck->setToolTip(QStringLiteral("勾选 = 深色夜间主题，取消 = 浅色日间主题"));

    themeLayout->addWidget(m_nightModeCheck);
    navLayout->addWidget(themeBox);

    connect(m_nightModeCheck, &QCheckBox::toggled, this, &MainWindow::onThemeToggled);
    connect(navGroup, &QButtonGroup::idClicked, this, &MainWindow::onNavClicked);

    // ---------------- 右侧内容区 ----------------
    auto *content = new QWidget(central);
    content->setObjectName(QStringLiteral("contentArea"));

    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(24, 18, 24, 20);
    contentLayout->setSpacing(14);

    // 页头
    auto *header = new QWidget(content);
    header->setObjectName(QStringLiteral("pageHeader"));

    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(12);

    auto *titleBox = new QVBoxLayout;
    titleBox->setContentsMargins(0, 0, 0, 0);
    titleBox->setSpacing(2);

    m_pageTitle = new QLabel(header);
    m_pageTitle->setObjectName(QStringLiteral("pageTitle"));
    m_pageSubtitle = new QLabel(header);
    m_pageSubtitle->setObjectName(QStringLiteral("pageSubtitle"));

    titleBox->addWidget(m_pageTitle);
    titleBox->addWidget(m_pageSubtitle);

    m_statusPill = new QLabel(header);
    m_statusPill->setObjectName(QStringLiteral("statusPill"));
    m_statusPill->setText(tr("● 离线"));

    // 真实硬件模式换个颜色，一眼能看出跑的是模拟还是真总线
    if (dynamic_cast<RealCanBus *>(m_bus) != nullptr) {
        m_statusPill->setProperty("mode", "real");
    }

    m_clockLabel = new QLabel(header);
    m_clockLabel->setObjectName(QStringLiteral("clockLabel"));
    m_clockLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    headerLayout->addLayout(titleBox, 1);
    headerLayout->addWidget(m_statusPill, 0, Qt::AlignVCenter);
    headerLayout->addWidget(m_clockLabel, 0, Qt::AlignVCenter);

    // 页面堆栈
    m_pages = new QStackedWidget(content);

    m_overview = new OverviewPage(m_hub, m_pages);
    m_overview->setObjectName(QStringLiteral("overviewPage"));

    m_canDebug = new CanDebugPage(m_pages);
    m_canDebug->setObjectName(QStringLiteral("canDebugPage"));
    if (m_bus) m_canDebug->bindBus(m_bus);

    m_alarmLogPage = new AlarmLogPage(m_alarmLog, m_pages);
    m_alarmLogPage->setObjectName(QStringLiteral("alarmLogPage"));

    m_settings = new SettingsPage(m_pages);
    m_settings->setObjectName(QStringLiteral("settingsPage"));
    m_settings->bindBus(m_bus);

    m_pages->addWidget(m_overview);
    m_pages->addWidget(m_canDebug);
    m_pages->addWidget(m_alarmLogPage);
    m_pages->addWidget(m_settings);

    contentLayout->addWidget(header);
    contentLayout->addWidget(m_pages, 1);

    rootLayout->addWidget(navBar);
    rootLayout->addWidget(content, 1);
    setCentralWidget(central);

    buildStatusBar();

    m_navButtons.first()->setChecked(true);
    updateHeader(0);
}

void MainWindow::buildStatusBar()
{
    QStatusBar *bar = statusBar();
    bar->setSizeGripEnabled(false);

    // 左边：链路与流量；右边：云端、告警、运行时长
    m_statusCan     = new QLabel(QStringLiteral("CAN: 未连接"), this);
    m_statusTraffic = new QLabel(QStringLiteral("RX 0 / TX 0 · 0 帧/s"), this);
    m_statusCloud   = new QLabel(QStringLiteral("云: --"), this);
    m_statusAlarm   = new QLabel(QStringLiteral("告警: 正常"), this);
    m_statusUptime  = new QLabel(QStringLiteral("运行 00:00:00"), this);

    bar->addWidget(m_statusCan);
    bar->addWidget(m_statusTraffic);
    bar->addWidget(m_statusCloud);
    bar->addPermanentWidget(m_statusAlarm);
    bar->addPermanentWidget(m_statusUptime);
}

void MainWindow::onNavClicked(int index)
{
    if (index < 0 || index >= kPageCount) return;

    m_pages->setCurrentIndex(index);
    // 程序内跳页（如 --shot-page）不经过按钮点击，这里补上高亮与焦点同步
    if (index < m_navButtons.size()) {
        m_navButtons.at(index)->setChecked(true);
        m_navButtons.at(index)->setFocus(Qt::OtherFocusReason);
    }
    updateHeader(index);
}

void MainWindow::updateHeader(int index)
{
    if (index < 0 || index >= kPageCount) return;

    m_pageTitle->setText(QString::fromUtf8(kPageTitles[index]));
    m_pageSubtitle->setText(QString::fromUtf8(kPageSubtitles[index]));
}

void MainWindow::onThemeToggled(bool night)
{
    applyTheme(night);
}

void MainWindow::applyTheme(bool night)
{
    m_night = night;

    // 自绘仪表读 qApp 的这个属性决定深浅配色，必须在设样式表之前置好
    qApp->setProperty("nightTheme", night);

    QFile styleFile(night ? QStringLiteral(":/res/style.qss")
                          : QStringLiteral(":/res/style_day.qss"));
    if (!styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning("[UI] 样式表加载失败");
        return;
    }
    qApp->setStyleSheet(QString::fromUtf8(styleFile.readAll()));

    // 样式表变更不会自动重绘自绘控件（仪表是 QPainter 直绘），逐个刷新
    const auto widgets = findChildren<QWidget *>();
    for (QWidget *w : widgets) w->update();
    update();
}

void MainWindow::onClockTick()
{
    m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));

    // 底部状态栏的运行时长：从程序启动算起，每秒刷新
    if (m_statusUptime != nullptr) {
        const qint64 secs = m_startedAt.secsTo(QDateTime::currentDateTime());
        m_statusUptime->setText(QStringLiteral("运行 %1:%2:%3")
                                    .arg(secs / 3600, 2, 10, QLatin1Char('0'))
                                    .arg((secs % 3600) / 60, 2, 10, QLatin1Char('0'))
                                    .arg(secs % 60, 2, 10, QLatin1Char('0')));
    }
}

void MainWindow::onDataUpdated(const VehicleSnapshot &snapshot)
{
    // 告警等级：0 正常 / 1 注意 / 2 警告 / 3 严重
    int level = snapshot.alarmLevel;
    if (level < 0) level = 0;
    if (level > 3) level = 3;

    if (m_statusAlarm != nullptr) {
        QString text;
        switch (level) {
        case 1:  text = QStringLiteral("注意"); break;
        case 2:  text = QStringLiteral("警告"); break;
        case 3:  text = QStringLiteral("严重"); break;
        default: text = QStringLiteral("正常"); break;
        }

        m_statusAlarm->setText(QStringLiteral("告警: %1").arg(text));
        // 2 级以上标红，其余恢复样式表的默认颜色
        m_statusAlarm->setStyleSheet(level >= 2 ? QStringLiteral("color:#f85149;")
                                               : QString());
    }

    // 弹窗规则：只在新跨入 2 级、或从 2 级升到 3 级时弹一次；
    // 一直停在 2 级不会每 100 ms 弹一次。
    if (level >= 2 && level > m_lastAlarmLevel) {
        showAlarmPopup(level, snapshot);
    } else if (level < 2 && m_alarmBox != nullptr) {
        m_alarmBox->close();             // 告警解除/降级：把旧提示框关掉
    }
    m_lastAlarmLevel = level;

    // 云端状态：固件把 MQTT/ESP 放在 65280 状态位的 bit6/bit7
    if (m_statusCloud != nullptr) {
        if (dynamic_cast<RealCanBus *>(m_bus) == nullptr) {
            m_statusCloud->setText(QStringLiteral("云: 模拟"));
        } else if (!snapshot.valid) {
            m_statusCloud->setText(QStringLiteral("云: --"));
        } else if ((snapshot.statusBits & 0x40u) != 0) {
            m_statusCloud->setText(QStringLiteral("云: 在线"));
        } else if ((snapshot.statusBits & 0x80u) != 0) {
            m_statusCloud->setText(QStringLiteral("云: 模块就绪"));
        } else {
            m_statusCloud->setText(QStringLiteral("云: 未连"));
        }
    }
}

void MainWindow::showAlarmPopup(int level, const VehicleSnapshot &snapshot)
{
    const QString levelText = (level >= 3) ? QStringLiteral("严重")
                                           : QStringLiteral("警告");

    // 把当时能拿到的物理量拼成几行；NaN 的项直接跳过
    QStringList parts;
    if (!qIsNaN(snapshot.speedKmh)) {
        parts << QStringLiteral("车速 %1 km/h").arg(snapshot.speedKmh, 0, 'f', 0);
    }
    if (!qIsNaN(snapshot.coolantC)) {
        parts << QStringLiteral("水温 %1 ℃").arg(snapshot.coolantC, 0, 'f', 0);
    }
    if (!qIsNaN(snapshot.rollDeg)) {
        parts << QStringLiteral("侧倾 %1°").arg(snapshot.rollDeg, 0, 'f', 1);
    }
    if (!qIsNaN(snapshot.humidityPct)) {
        parts << QStringLiteral("湿度 %1 %").arg(snapshot.humidityPct, 0, 'f', 0);
    }

    QString detail = QStringLiteral("告警等级：%1").arg(levelText);
    if (!parts.isEmpty()) {
        detail += QStringLiteral("\n\n") + parts.join(QStringLiteral("\n"));
    }

    if (m_alarmBox == nullptr) {
        // open() 是非阻塞的：弹窗显示时主界面还在继续刷新
        m_alarmBox = new QMessageBox(QMessageBox::Warning,
                                     QStringLiteral("车辆告警"),
                                     detail,
                                     QMessageBox::Ok,
                                     this);
        m_alarmBox->setAttribute(Qt::WA_DeleteOnClose);
        connect(m_alarmBox, &QObject::destroyed, this, [this] {
            m_alarmBox = nullptr;
        });
        m_alarmBox->open();
    } else {
        // 已经有一个提示框开着：更新内容并提到前面，不重复弹
        m_alarmBox->setText(detail);
        m_alarmBox->raise();
    }
}

void MainWindow::onTrafficStats(quint64 total, quint64 rx, quint64 tx, int fps, double load)
{
    Q_UNUSED(total)
    Q_UNUSED(load)

    if (m_statusTraffic != nullptr) {
        m_statusTraffic->setText(QStringLiteral("RX %1 / TX %2 · %3 帧/s")
                                     .arg(rx)
                                     .arg(tx)
                                     .arg(fps));
    }
}
