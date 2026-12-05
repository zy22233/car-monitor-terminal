#include "realcanbus.h"

#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QSettings>
#include <QTextStream>
#include <QThread>

namespace {

/// 把一行 SLCAN 帧拆成 id + 数据；不是帧则返回 false
bool parseFrameLine(const QByteArray &line, quint32 *id, QByteArray *data)
{
    if (line.isEmpty()) return false;

    const char head = line.at(0);
    if (head != 't' && head != 'T') return false;

    const bool ext  = (head == 'T');
    const int  idLen = ext ? 8 : 3;
    if (line.size() < 1 + idLen + 1) return false;

    bool ok = false;
    const quint32 v = line.mid(1, idLen).toUInt(&ok, 16);
    if (!ok) return false;

    const int dlc = line.mid(1 + idLen, 1).toInt(&ok, 16);
    if (!ok || dlc < 0 || dlc > 8) return false;

    const QByteArray hex = line.mid(1 + idLen + 1, dlc * 2);
    if (hex.size() != dlc * 2) return false;

    if (id)   *id   = v;
    if (data) *data = QByteArray::fromHex(hex);
    return true;
}

QSerialPort::DataBits mapDataBits(int v)
{
    switch (v) {
    case 5:  return QSerialPort::Data5;
    case 6:  return QSerialPort::Data6;
    case 7:  return QSerialPort::Data7;
    default: return QSerialPort::Data8;
    }
}

QSerialPort::Parity mapParity(int v)
{
    switch (v) {
    case 1:  return QSerialPort::EvenParity;
    case 2:  return QSerialPort::OddParity;
    default: return QSerialPort::NoParity;
    }
}

} // namespace

RealCanBus::RealCanBus(QObject *parent)
    : ICANBus(parent)
{
}

RealCanBus::~RealCanBus()
{
    close();
}

QStringList RealCanBus::availablePorts()
{
    QStringList list;
    const auto infos = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &info : infos) {
        list << info.portName();
    }
    return list;
}

char RealCanBus::bitrateCode(int bps)
{
    switch (bps) {
    case 10000:   return '0';
    case 20000:   return '1';
    case 50000:   return '2';
    case 100000:  return '3';
    case 125000:  return '4';
    case 250000:  return '5';
    case 500000:  return '6';
    case 750000:  return '7';
    case 1000000: return '8';
    default:      return '\0';
    }
}

void RealCanBus::setBitrate(int bps)
{
    m_bitrate = bps;
}

RealCanBus::SerialConfig RealCanBus::serialConfigFromIni(const QString &iniPath)
{
    QSettings settings(iniPath, QSettings::IniFormat);
    SerialConfig cfg;
    cfg.baud     = settings.value(QStringLiteral("serial/baud"), 115200).toInt();
    cfg.dataBits = settings.value(QStringLiteral("serial/dataBits"), 8).toInt();
    cfg.parity   = settings.value(QStringLiteral("serial/parity"), 0).toInt();
    cfg.stopBits = settings.value(QStringLiteral("serial/stopBits"), 1).toInt();
    return cfg;
}

void RealCanBus::setSerialConfig(const SerialConfig &cfg)
{
    // 越界的组合直接夹回合法值，避免 open() 时才失败
    m_serial = cfg;
    if (m_serial.baud < 1200 || m_serial.baud > 4000000) m_serial.baud = 115200;
    if (m_serial.dataBits < 5 || m_serial.dataBits > 8)   m_serial.dataBits = 8;
    if (m_serial.parity < 0 || m_serial.parity > 2)       m_serial.parity = 0;
    if (m_serial.stopBits != 2)                           m_serial.stopBits = 1;
}

bool RealCanBus::isOpen() const
{
    return m_open;
}

void RealCanBus::writeCommand(const QByteArray &cmd)
{
    if (m_port == nullptr || !m_port->isOpen()) return;
    m_port->write(cmd);
    // flush() 只把数据交给驱动层，不等待真正发出。严格握手时 waitAck()
    // 的事件循环会顺带推动写缓冲，但无应答固件（canable2-fw）的
    // C / S / O 序列之间没有等待，命令可能滞留在缓冲区里 ——
    // 表现为"串口打开了，但设备一帧都不发"。这里显式确认写完成。
    m_port->waitForBytesWritten(50);
}

/// 等待设备应答一行（成功）或 '\a'（失败）；超时返回 false
bool RealCanBus::waitAck(int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();

    while (timer.elapsed() < timeoutMs) {
        if (!m_port->waitForReadyRead(20)) continue;

        m_rx.append(m_port->readAll());

        int idx;
        while ((idx = m_rx.indexOf('\r')) >= 0) {
            const QByteArray line = m_rx.left(idx);
            m_rx.remove(0, idx + 1);
            // 错误应答是 '\a'；成功应答有两种写法：
            //   · CANable 原厂 slcan 只回一个 '\r'（拆出来是空行）
            //   · 部分固件回显 "OK" / 命令本身
            // 所以空行必须当成成功，否则插上真设备也会打不开。
            if (line.contains('\a')) return false;
            return true;
        }
    }
    return false;
}

bool RealCanBus::open(const QString &iface)
{
    close();

    if (iface.trimmed().isEmpty()) {
        emit errorOccurred(tr("未指定串口，例如 COM3 或 COM3@250000"));
        return false;
    }

    QString portName = iface.trimmed();
    int     baud     = m_bitrate;

    const int at = portName.indexOf(QLatin1Char('@'));
    if (at > 0) {
        bool ok = false;
        const int v = portName.mid(at + 1).toInt(&ok);
        if (ok && v > 0) baud = v;
        portName = portName.left(at);
    }

    const char code = bitrateCode(baud);
    if (code == '\0') {
        emit errorOccurred(tr("SLCAN 不支持 %1 bit/s，可选 10k/20k/50k/100k/125k/250k/500k/750k/1M")
                               .arg(baud));
        return false;
    }

    m_port = new QSerialPort(this);
    m_port->setPortName(portName);
    // 串口链路参数见 SerialConfig：默认 115200 8-N-1。
    //   CANable 走 USB CDC，这些值被设备忽略；
    //   板载 CH340 镜像走真实 UART，必须与固件 USART1 一致
    //   （BRR = 0x2D9 @ APB2 84 MHz），否则收到乱码。
    m_port->setBaudRate(m_serial.baud);
    m_port->setDataBits(mapDataBits(m_serial.dataBits));
    m_port->setParity(mapParity(m_serial.parity));
    m_port->setStopBits(m_serial.stopBits == 2 ? QSerialPort::TwoStop
                                               : QSerialPort::OneStop);
    m_port->setFlowControl(QSerialPort::NoFlowControl);

    connect(m_port, &QSerialPort::errorOccurred, this, &RealCanBus::onSerialError);

    if (!m_port->open(QIODevice::ReadWrite)) {
        emit errorOccurred(tr("打开串口 %1 失败：%2").arg(portName, m_port->errorString()));
        m_port->deleteLater();
        m_port = nullptr;
        return false;
    }

    m_port->clear();
    m_rx.clear();

    // CH340 的 DTR#/RTS# 常接到板子的 NRST/BOOT0，极性各板不同：
    // 一种电平会把板子按在复位里（此时一个字节都收不到），另一种才让它跑。
    // 两种都试一遍，谁能收到数据就用谁。
    bool streaming = false;
    for (int level = 0; level < 2 && !streaming; ++level) {
        if (level == 1) {
            // 第二遍才动控制线：DTR# 可能接 NRST、RTS# 可能接 BOOT0，
            // 两种电平都可能让板子不跑用户程序
            m_port->setDataTerminalReady(false);
            m_port->setRequestToSend(false);
        }
        m_port->clear();
        m_rx.clear();

        QElapsedTimer probe;
        probe.start();
        // 第一轮 1 s：板载镜像一打开就在流，够判断；
        // 第二轮 2 s：切换 DTR/RTS 后板子可能复位重启，给足启动+首帧时间。
        // （原先是两轮各 2.5 s，加上后面的握手，点"连接"要卡 8 秒）
        const int windowMs = (level == 0) ? 1000 : 2000;
        while (probe.elapsed() < windowMs) {
            // 不依赖 waitForReadyRead：某些 CH340 驱动下它返回 false 但数据其实已到
            QCoreApplication::processEvents();   // QSerialPort 的异步读要靠事件循环推进
            if (m_port->bytesAvailable() > 0) {
                m_rx.append(m_port->readAll());
                if (m_rx.contains('\r')) { streaming = true; break; }
            }
            QThread::msleep(20);
        }
    }

    if (streaming) {
        // 帧已经在流：镜像设备不需要 SLCAN 握手，直接进入接收
        m_rx.clear();
        connect(m_port, &QSerialPort::readyRead, this, &RealCanBus::onReadyRead);
        m_bitrate = baud;
        m_open    = true;
        qInfo().noquote() << QString("[CAN] %1 已打开（数据流模式），%2 kbit/s")
                                 .arg(portName)
                                 .arg(baud / 1000);
        return true;
    }

    // ---- 第二种情况：标准 SLCAN 适配器（CANable），按协议握手 ----
    m_port->clear();
    m_rx.clear();

    // SLCAN 固件分两类：
    //   · 原厂 slcan / 部分克隆：每条设置命令都回一个 '\r'
    //   · canable2-fw（CANable 2.0 官方）：Z0 / C / S 全部静默，
    //     只有 'O' 之后直接开始推帧（实测 16e7497 版本就是这种）
    // 先发一次 Z0 探测属于哪一类，再决定握手方式。
    writeCommand(QByteArrayLiteral("Z0\r"));
    const bool ackStyle = waitAck(500);
    m_rx.clear();

    QByteArray cmd;
    cmd += 'S';
    cmd += code;
    cmd += '\r';

    if (ackStyle) {
        // 严格握手：每条命令都要求确认，失败重发三次
        auto handshake = [this](const QByteArray &c, int timeoutMs) {
            for (int attempt = 0; attempt < 3; ++attempt) {
                writeCommand(c);
                if (waitAck(timeoutMs)) return true;
            }
            return false;
        };

        handshake(cmd, 400);

        if (!handshake(QByteArrayLiteral("O\r"), 700)) {
            emit errorOccurred(tr("%1 无法打开 CAN 通道，检查总线是否短路或终端电阻").arg(portName));
            close();
            return false;
        }
    } else {
        // 无应答固件：命令照发（设备不确认），用 "O 之后有没有帧" 判成功
        writeCommand(QByteArrayLiteral("C\r"));
        QThread::msleep(100);
        writeCommand(cmd);
        QThread::msleep(100);

        bool got = false;
        // 上电/复位窗口里第一条 O 可能被吃掉，最多试两次
        for (int attempt = 0; attempt < 2 && !got; ++attempt) {
            m_rx.clear();
            writeCommand(QByteArrayLiteral("O\r"));

            // 总线上只要有节点在发帧，O 之后 1 s 内必然收到数据
            QElapsedTimer probe;
            probe.start();
            while (probe.elapsed() < 1200 && !got) {
                QCoreApplication::processEvents();
                if (m_port->bytesAvailable() > 0) {
                    m_rx.append(m_port->readAll());
                    if (m_rx.contains('\r')) got = true;
                }
                QThread::msleep(20);
            }
        }
        m_rx.clear();

        if (!got) {
            // 命令已经发出去了，适配器多半已开通道，只是总线上没有节点
            qInfo().noquote() << QString("[CAN] %1 已发送打开命令，但 1.2 s 内总线无数据"
                                         "（请确认下位机已上电并在发帧）").arg(portName);
        }
    }

    m_bitrate = baud;
    m_open    = true;
    connect(m_port, &QSerialPort::readyRead, this, &RealCanBus::onReadyRead);

    qInfo().noquote() << QString("[CAN] %1 已打开，%2 kbit/s%3")
                             .arg(portName)
                             .arg(baud / 1000)
                             .arg(ackStyle ? QString()
                                           : QStringLiteral("（无应答固件模式）"));
    return true;
}

void RealCanBus::close()
{
    if (m_port != nullptr) {
        if (m_port->isOpen()) {
            m_port->write("C\r");
            m_port->flush();
            m_port->waitForBytesWritten(100);
            m_port->close();
        }
        m_port->deleteLater();
        m_port = nullptr;
    }
    m_open = false;
    m_rx.clear();
}

bool RealCanBus::sendFrame(quint32 id, const QByteArray &data)
{
    if (!m_open || m_port == nullptr) return false;
    if (data.size() > 8) return false;

    const bool ext = (id > 0x7FFu);

    QByteArray cmd;
    if (ext) {
        cmd += 'T';
        cmd += QByteArray::number(id, 16).rightJustified(8, '0').toUpper();
    } else {
        cmd += 't';
        cmd += QByteArray::number(id, 16).rightJustified(3, '0').toUpper();
    }
    cmd += QByteArray::number(data.size(), 16).toUpper();
    cmd += data.toHex().toUpper();
    cmd += '\r';

    writeCommand(cmd);

    // 与 SimCanBus 行为一致：把自己发出的帧回显给上层，报文表里能看到 TX
    emit frameReceived(id, data.left(8), true);
    return true;
}

void RealCanBus::onReadyRead()
{
    if (m_port == nullptr) return;

    m_rx.append(m_port->readAll());

    int idx;
    while ((idx = m_rx.indexOf('\r')) >= 0) {
        const QByteArray line = m_rx.left(idx);
        m_rx.remove(0, idx + 1);
        if (!line.isEmpty()) handleLine(line);
    }

    if (m_rx.size() > 8192) m_rx.clear();   // 异常数据流保护
}

void RealCanBus::handleLine(const QByteArray &line)
{
    if (line.contains('\a')) {
        emit errorOccurred(tr("CAN 设备返回错误，可能是波特率不匹配或总线故障"));
        return;
    }

    quint32    id = 0;
    QByteArray data;
    if (!parseFrameLine(line, &id, &data)) {
        return;   // 命令应答等，忽略
    }

    emit frameReceived(id, data, false);
}

void RealCanBus::onSerialError(QSerialPort::SerialPortError err)
{
    // waitForReadyRead() 超时会也走这个信号，属于正常节奏，不要刷屏
    if (err == QSerialPort::NoError || err == QSerialPort::TimeoutError
        || err == QSerialPort::NotOpenError) {
        return;
    }

    const QString msg = m_port ? m_port->errorString() : QString();
    emit errorOccurred(tr("串口错误：%1").arg(msg));

    if (err == QSerialPort::ResourceError) {
        close();   // 拔线
    }
}
