#include "core/vehicledatahub.h"
#include "hal/devicefactory.h"
#include "hal/icanbus.h"
#include "hal/realcanbus.h"
#include "hal/simcanbus.h"
#include "ui/mainwindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QScopedPointer>
#include <QStringConverter>
#include <QTextStream>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace {

quint32 pgnOf(quint32 id)
{
    const quint32 pf = (id >> 16) & 0xFFu;
    const quint32 ps = (id >> 8) & 0xFFu;
    return (pf < 240u) ? (pf << 8) : ((pf << 8) | ps);
}

/**
 * --can-probe [COM3[@250000]]
 *
 * 纯控制台模式：打开 SLCAN 适配器，把收到的帧按 PGN 打印，5 秒后退出。
 * 返回码：0 = 收到帧，1 = 一帧都没收到，2 = 端口打不开。
 */
int runCanProbe(int argc, char *argv[])
{
    // 统一按 UTF-8 输出，并把 Windows 控制台代码页切到 65001
#ifdef Q_OS_WIN
    SetConsoleOutputCP(CP_UTF8);
#endif
    QTextStream out(stdout);
    QTextStream err(stderr);
    out.setEncoding(QStringConverter::Utf8);
    err.setEncoding(QStringConverter::Utf8);

    QString iface;
    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        if (a.startsWith(QLatin1String("--can-probe="))) {
            iface = a.mid(int(qstrlen("--can-probe=")));
        } else if (a == QLatin1String("--can-probe") && (i + 1) < argc) {
            const QString next = QString::fromLocal8Bit(argv[i + 1]);
            if (!next.startsWith(QLatin1Char('-'))) iface = next;
        }
    }

    if (iface.isEmpty()) {
        const QStringList ports = RealCanBus::availablePorts();
        if (ports.isEmpty()) {
            err << "[CAN] 没有找到任何串口，请插好 CANable 后重试" << Qt::endl;
            return 2;
        }
        iface = ports.first();
        out << "[CAN] 未指定端口，使用 " << iface << Qt::endl;
    }

    // iface 传 sim 时走内置虚拟 ECU，用来验证上位机的解析链路
    QScopedPointer<ICANBus> bus;
    const bool useSim = (iface.compare(QLatin1String("sim"), Qt::CaseInsensitive) == 0);

    if (useSim) {
        out << "[CAN] 使用内置虚拟 ECU（不访问硬件）" << Qt::endl;
        auto *sim = new SimCanBus;
        QObject::connect(sim, &ICANBus::errorOccurred, [&err](const QString &msg) {
            err << "[CAN] " << msg << Qt::endl;
        });
        sim->open(QStringLiteral("sim"));
        bus.reset(sim);
    } else {
        auto *real = new RealCanBus;
        // 探针和界面用同一份 [serial] 配置，免得"界面能连、探针连不上"
        real->setSerialConfig(RealCanBus::serialConfigFromIni(
            QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("config.ini"))));
        // 先把错误通道接上：串口被占用、驱动异常这类失败都发生在 open() 里，
        // 连晚了就只剩一个退出码 2，看不出原因。
        QObject::connect(real, &ICANBus::errorOccurred, [&err](const QString &msg) {
            err << "[CAN] " << msg << Qt::endl;
        });
        out << "[CAN] 打开 " << iface << " ..." << Qt::endl;
        if (!real->open(iface)) {
            delete real;
            return 2;
        }
        bus.reset(real);
    }

    int frames = 0;

    QObject::connect(bus.data(), &ICANBus::frameReceived,
                     [&out, &frames](quint32 id, const QByteArray &data, bool tx) {
        ++frames;
        out << (tx ? "TX  " : "RX  ")
            << "id=0x" << QString::number(id, 16).rightJustified(8, '0').toUpper()
            << "  pgn=" << pgnOf(id)
            << "  dlc=" << data.size()
            << "  " << QString::fromLatin1(data.toHex(' ').toUpper())
            << Qt::endl;
    });

    out << "[CAN] 监听 5 秒（下位机应每 100 ms 发一帧车速）..." << Qt::endl;

    QEventLoop loop;
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    loop.exec();

    bus->close();
    out << "[CAN] 共收到 " << frames << " 帧" << Qt::endl;

    return frames > 0 ? 0 : 1;
}

} // namespace

// 程序入口：初始化应用、加载全局样式并显示主窗口
int main(int argc, char *argv[])
{
    bool probe = false;
    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        if (a == QLatin1String("--can-probe") || a.startsWith(QLatin1String("--can-probe="))) {
            probe = true;
            break;
        }
    }

    if (probe) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("MyCarMonitor"));
        return runCanProbe(argc, argv);
    }

    QApplication app(argc, argv); // 应用实例，管理事件循环与全局资源
    app.setApplicationName("MyCarMonitor");
    app.setApplicationVersion("0.1.0");

    // HAL：按 config.ini 的 [global] mode 创建总线
    //      --can COM3 临时覆盖配置；--can sim 走内置虚拟 ECU（与探针一致）
    QString canPort;
    {
        const QStringList a = app.arguments();
        const int i = a.indexOf(QLatin1String("--can"));
        if (i >= 0 && (i + 1) < a.size()) canPort = a.at(i + 1);
    }

    ICANBus *bus = nullptr;
    if (!canPort.isEmpty()) {
        if (canPort.compare(QLatin1String("sim"), Qt::CaseInsensitive) == 0) {
            auto *sim = new SimCanBus(&app);
            sim->open(QStringLiteral("sim"));

            // --sim-fault：虚拟 ECU 把车速拉到 200 km/h，用来演示 2 级告警弹窗
            if (app.arguments().contains(QStringLiteral("--sim-fault"))) {
                sim->injectFault(SimCanBus::SpeedSpike);
            }

            bus = sim;
        } else {
            auto *real = new RealCanBus(&app);
            if (!real->open(canPort)) {
                qWarning().noquote() << "[CAN]" << canPort << "打不开，界面显示未连接";
            }
            bus = real;             // 保留对象，设置页可以重新连接
        }
    }
    if (bus == nullptr) bus = DeviceFactory::create(&app);

    // core：报文 → 物理值的唯一聚合层
    VehicleDataHub hub;
    if (bus) {
        QObject::connect(bus, &ICANBus::frameReceived, &hub, &VehicleDataHub::onFrame);
    }

    QObject::connect(bus, &ICANBus::errorOccurred, &app, [](const QString &msg) {
        qWarning().noquote() << "[CAN]" << msg;
    });

    MainWindow w(&hub, bus);
    w.show();

    // --shot <path>：布局稳定后把窗口自身渲染成图片再退出，用于无人值守的界面校验
    const QStringList args = app.arguments();
    const int shotIndex = args.indexOf(QLatin1String("--shot"));
    if (shotIndex >= 0 && (shotIndex + 1) < args.size()) {
        const QString shotPath = args.at(shotIndex + 1);

        int page = 0;
        const int pageIndex = args.indexOf(QLatin1String("--shot-page"));
        if (pageIndex >= 0 && (pageIndex + 1) < args.size())
            page = args.at(pageIndex + 1).toInt();

        // --shot-delay ms：先跑一段时间再截图，用来等模拟数据产生告警记录
        int delayMs = 1800;
        const int delayIndex = args.indexOf(QLatin1String("--shot-delay"));
        if (delayIndex >= 0 && (delayIndex + 1) < args.size())
            delayMs = args.at(delayIndex + 1).toInt();

        QTimer::singleShot(delayMs, &app, [&w, shotPath, page]() {
            if (page > 0)
                QMetaObject::invokeMethod(&w, "onNavClicked", Q_ARG(int, page));
            QTimer::singleShot(700, [&w, shotPath]() {
                w.grab().save(shotPath);
                QCoreApplication::quit();
            });
        });
    }

    return app.exec();
}
