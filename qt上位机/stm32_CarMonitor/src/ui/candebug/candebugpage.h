#pragma once

#include <QByteArray>
#include <QHash>
#include <QTimer>
#include <QWidget>

#include "dbcparser.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class ICANBus;
class CanFrameModel;
class CanFrameFilterProxyModel;

/**
 * @brief CAN 总线调试页
 *
 * 版面：顶部过滤工具栏（含暂停 / 清空 / 导出） + 统计行（总数 + 按 PGN 分组）
 *       + 中部报文流表格 + 底部手动发送面板 + J1939 请求面板。
 *
 * 帧源统一来自 ICANBus::frameReceived：
 *   RX 是总线上收到的，TX 是自己发出去的回显（SimCanBus 与 RealCanBus 行为一致）。
 */
class CanDebugPage : public QWidget
{
    Q_OBJECT
public:
    explicit CanDebugPage(QWidget *parent = nullptr);

    /// 绑定总线并开始记录报文；重复调用会先断开旧的
    void bindBus(ICANBus *bus);

signals:
    /// 每秒上报一次统计：总帧数 / RX / TX / 帧率 / 负载估算
    void statsChanged(quint64 total, quint64 rx, quint64 tx, int fps, double load);

private slots:
    void onFrame(quint32 id, const QByteArray &data, bool tx);
    void onFlushTick();
    void onSendClicked();
    void onRequestClicked();
    void onExportClicked();
    void onClearClicked();

    /// 暂停 / 继续：只冻结报文表，统计和状态栏继续更新
    void onPauseClicked();

    /// 选择并加载一个外部 DBC 文件
    void onLoadDbcClicked();

    /// 每秒刷新一次统计文字：总帧数 / RX / TX / 帧率 / 负载估算
    void onStatsTick();

private:
    QWidget *buildToolbar();

    /// 顶部统计行：一行文字，显示累计帧数与估算负载
    QWidget *buildStatsBar();

    QWidget *buildSendPanel();
    QWidget *buildRequestPanel();

    /// 加载 DBC；成功返回 true，并清空表格让后续帧重新带信号名
    bool loadDbc(const QString &path);

    ICANBus *m_bus = nullptr;
    CanFrameModel *m_model = nullptr;
    CanFrameFilterProxyModel *m_proxy = nullptr;
    QTableView *m_table = nullptr;

    QLineEdit *m_idFilter = nullptr;
    QComboBox *m_dirFilter = nullptr;
    QPushButton *m_pauseButton = nullptr;  ///< 文字在「暂停 / 继续」之间切换
    QPushButton *m_dbcButton = nullptr;    ///< 加载外部 DBC
    QLabel      *m_dbcLabel = nullptr;     ///< DBC: 5 帧 / 28 信号
    bool m_paused = false;                 ///< true = 报文表停止追加

    DbcParser m_dbc;                       ///< 当前加载的 DBC

    QLineEdit *m_sendId = nullptr;
    QLineEdit *m_sendByte[8] = {};
    QLabel    *m_sendHint = nullptr;

    QComboBox *m_requestBox  = nullptr;
    QLabel    *m_requestHint = nullptr;

    QTimer m_flushTimer;
    QTimer m_statsTimer;               ///< 1 秒触发一次，刷新统计文字

    QHash<quint32, qint64> m_lastTs;   // ID → 上一帧时刻，用于算周期
    qint64 m_startMs = 0;

    // ---- Q4 统计：只做最简单的累加，不参与报文解析 ----
    QLabel  *m_statsLabel = nullptr;   ///< 显示总数 / 帧率 / 负载的那一行
    QLabel  *m_pgnLabel = nullptr;     ///< 显示按 PGN 分组帧数的那一行
    quint64  m_totalFrames = 0;        ///< 连接以来收到的总帧数（RX + TX）
    quint64  m_rxFrames = 0;           ///< 其中 RX（总线上收到的）
    quint64  m_txFrames = 0;           ///< 其中 TX（本机发出的回显）
    quint64  m_lastTotalFrames = 0;    ///< 上一秒的总帧数，用来算帧率

    // 四个广播 PGN 各收了多少帧（只数 RX，手动发送的 TX 不算进来）
    quint64  m_cnt65265 = 0;           ///< 车速 / 光照
    quint64  m_cnt65262 = 0;           ///< 冷却液温度
    quint64  m_cnt65269 = 0;           ///< 环境温湿度
    quint64  m_cnt65280 = 0;           ///< 姿态 / 告警
    quint64  m_cntOther = 0;           ///< 其余 PGN（含 59904 请求等）
};
