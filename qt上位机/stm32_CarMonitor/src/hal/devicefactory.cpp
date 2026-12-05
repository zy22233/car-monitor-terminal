#include "devicefactory.h"

#include "icanbus.h"
#include "realcanbus.h"
#include "simcanbus.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSettings>

namespace {

QString configFilePath()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("config.ini"));
}

} // namespace

DeviceFactory::DeviceFactory(QObject *parent)
    : QObject(parent)
{
}

ICANBus *DeviceFactory::create(QObject *parent)
{
    const QString path = configFilePath();
    ensureDefaultConfig(path);

    QSettings settings(path, QSettings::IniFormat);
    const QString mode = settings.value(QStringLiteral("global/mode"),
                                        QStringLiteral("simulation")).toString().trimmed();

    if (mode.compare(QLatin1String("real"), Qt::CaseInsensitive) == 0) {
        // 真实模式：只创建对象，不自动打开。
        // 端口由用户在「系统设置」页从下拉里选，点「连接」才开，
        // 免得每次启动都去抢一个可能已经插着别的设备的 COM 口。
        auto *bus = new RealCanBus(parent);
        bus->setBitrate(settings.value(QStringLiteral("can/bitrate"), 250000).toInt());

        // 串口链路参数：默认 115200 8-N-1，工程模式里改过才与默认不同
        bus->setSerialConfig(RealCanBus::serialConfigFromIni(path));
        return bus;
    }

    auto *sim = new SimCanBus(parent);
    sim->open(QStringLiteral("sim"));
    return sim;
}

void DeviceFactory::ensureDefaultConfig(const QString &configPath)
{
    if (QFile::exists(configPath)) return;

    QFile src(QStringLiteral(":/res/config.ini"));
    if (!src.open(QIODevice::ReadOnly)) {
        qWarning("[CFG] 内置 config.ini 不存在，跳过释放");
        return;
    }

    QFile dst(configPath);
    if (!dst.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning().noquote() << "[CFG] 无法写入" << configPath;
        return;
    }
    dst.write(src.readAll());
    dst.close();
    qInfo().noquote() << "[CFG] 已释放默认配置到" << configPath;
}
