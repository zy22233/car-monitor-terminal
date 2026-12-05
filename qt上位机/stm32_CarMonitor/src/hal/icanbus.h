#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

/**
 * @brief CAN 总线抽象接口（HAL 层唯一对外契约）
 *
 * 收敛"打开 / 关闭 / 收发"四件事，SimCanBus 与 RealCanBus 同签名。
 * core 层只依赖本头文件，不感知底层是模拟还是真实硬件。
 */
class ICANBus : public QObject
{
    Q_OBJECT
public:
    explicit ICANBus(QObject *parent = nullptr) : QObject(parent) {}
    ~ICANBus() override = default;

    /// 打开通道，iface 形如 can0 / 模拟通道名
    virtual bool open(const QString &iface) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;

    /// 发送一帧；data 长度即 DLC（0~8）
    virtual bool sendFrame(quint32 id, const QByteArray &data) = 0;

signals:
    /// 帧进入上层系统的唯一入口
    void frameReceived(quint32 id, const QByteArray &data, bool tx);
    void errorOccurred(const QString &message);
};
