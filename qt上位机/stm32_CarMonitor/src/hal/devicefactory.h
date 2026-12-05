#pragma once

#include <QObject>
#include <QString>

class ICANBus;

// 设备工厂：读 config.ini 的 [global] mode，simulation 返回 SimCanBus，real 返回 RealCanBus
class DeviceFactory : public QObject
{
    Q_OBJECT
public:
    explicit DeviceFactory(QObject *parent = nullptr);

    /**
     * 按配置创建并打开总线，调用方接管所有权。
     * real 模式下串口打不开时自动回落到模拟总线，并输出 qWarning。
     */
    static ICANBus *create(QObject *parent = nullptr);

    /// 首次启动把内置默认配置释放到可执行目录
    static void ensureDefaultConfig(const QString &configPath);
};
