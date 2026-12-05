#pragma once

#include "icanbus.h"

#include <QByteArray>
#include <QSerialPort>
#include <QString>
#include <QStringList>

/**
 * @brief 真实 CAN 总线：SLCAN（CANable 2.0 / candleLight）串口实现
 *
 * 只用 QSerialPort，不依赖任何厂商 DLL —— 换分析仪只需换这一层。
 *
 * iface 两种写法：
 *   "COM3"              使用 setBitrate() 的值（默认 250 kbit/s）
 *   "COM3@250000"       端口 + 波特率，@ 后覆盖默认值
 *
 * SLCAN 命令速查：
 *   S0..S8   波特率 10k/20k/50k/100k/125k/250k/500k/750k/1M
 *   O / C    打开 / 关闭通道
 *   Z0 / Z1  关闭 / 开启时间戳
 *   T<8hex><dlc><data>\r   扩展帧   t<3hex><dlc><data>\r  标准帧
 *   设备以 \r 应答成功，以 \a(0x07) 应答错误
 */
class RealCanBus : public ICANBus
{
    Q_OBJECT
public:
    explicit RealCanBus(QObject *parent = nullptr);
    ~RealCanBus() override;

    bool open(const QString &iface) override;
    void close() override;
    bool isOpen() const override;
    bool sendFrame(quint32 id, const QByteArray &data) override;

    void setBitrate(int bps);
    int  bitrate() const { return m_bitrate; }

    /**
     * @brief 串口链路参数（物理层）
     *
     * 默认 115200 / 8 数据位 / 无校验 / 1 停止位，与原厂 slcan 固件、板载
     * CH340 镜像的固件设置一致。
     *
     * - CANable 2.0 是 USB CDC：参数会被设备忽略，填错也能通。
     * - CH340 / CP210x 类 SLCAN 适配器走真实 UART：必须与适配器一致，
     *   否则收到的是乱码（实测偶校验会让 1/5 的字节不可打印）。
     */
    struct SerialConfig
    {
        int baud     = 115200;
        int dataBits = 8;   ///< 5 ~ 8
        int parity   = 0;   ///< 0=无 1=偶 2=奇
        int stopBits = 1;   ///< 1 或 2

        bool isDefault() const
        {
            return baud == 115200 && dataBits == 8 && parity == 0 && stopBits == 1;
        }
    };

    void         setSerialConfig(const SerialConfig &cfg);
    SerialConfig serialConfig() const { return m_serial; }

    /// 从 config.ini 的 [serial] 段读链路参数，缺项用默认 115200 8-N-1
    static SerialConfig serialConfigFromIni(const QString &iniPath);

    /// 当前系统里的串口名列表，供 UI 下拉框使用
    static QStringList availablePorts();

    /// 把整型波特率映射到 SLCAN 的 S 码；不支持的速率返回 '\0'
    static char bitrateCode(int bps);

private slots:
    void onReadyRead();
    void onSerialError(QSerialPort::SerialPortError err);

private:
    void writeCommand(const QByteArray &cmd);
    bool waitAck(int timeoutMs);
    void handleLine(const QByteArray &line);

    QSerialPort *m_port    = nullptr;
    QByteArray   m_rx;
    int          m_bitrate = 250000;   ///< CAN 总线速率，不是串口波特率
    SerialConfig m_serial;             ///< 串口链路参数，默认 115200 8-N-1
    bool         m_open    = false;
};
