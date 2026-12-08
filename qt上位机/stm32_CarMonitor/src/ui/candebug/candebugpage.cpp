#include "candebugpage.h"

#include "canframemodel.h"
#include "uihelpers.h"

#include "j1939request.h"

#include "hal/icanbus.h"

#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QTableView>
#include <QVBoxLayout>

namespace {

constexpr int kFlushIntervalMs = 50;

/// 从 29 位 ID 取出 PGN：PF < 240 时是 PDU1，PS 是目标地址，不算进 PGN
quint32 pgnOf(quint32 id)
{
    const quint32 pf = (id >> 16) & 0xFFu;
    const quint32 ps = (id >> 8) & 0xFFu;
    return (pf < 240u) ? (pf << 8) : ((pf << 8) | ps);
}

QLineEdit *makeByteEdit(QWidget *parent)
{
    auto *edit = new QLineEdit(parent);
    edit->setFixedWidth(38);
    edit->setAlignment(Qt::AlignCenter);
    edit->setMaxLength(2);
    edit->setPlaceholderText(QStringLiteral("--"));
    edit->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[0-9A-Fa-f]{0,2}")), edit));
    UiHelpers::styleWhiteInput(edit);
    return edit;
}

} // namespace

CanDebugPage::CanDebugPage(QWidget *parent)
    : QWidget(parent)
{
    m_model = new CanFrameModel(this);
    m_proxy = new CanFrameFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);

    m_startMs = QDateTime::currentMSecsSinceEpoch();

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    m_table = new QTableView(this);
    m_table->setObjectName(QStringLiteral("frameTable"));
    m_table->setModel(m_proxy);
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setStretchLastSection(true);

    // 列宽：时间 / ID / 方向 / DLC 固定，D0~D7 均分
    m_table->setColumnWidth(CanFrameModel::ColTime, 90);
    m_table->setColumnWidth(CanFrameModel::ColId, 110);
    m_table->setColumnWidth(CanFrameModel::ColDir, 56);
    m_table->setColumnWidth(CanFrameModel::ColDlc, 48);
    for (int c = CanFrameModel::ColD0; c <= CanFrameModel::ColD7; ++c)
        m_table->setColumnWidth(c, 42);
    m_table->setColumnWidth(CanFrameModel::ColPeriod, 64);

    root->addWidget(buildToolbar());
    root->addWidget(buildStatsBar());
    root->addWidget(m_table, 1);
    root->addWidget(buildSendPanel());
    root->addWidget(buildRequestPanel());

    connect(&m_flushTimer, &QTimer::timeout, this, &CanDebugPage::onFlushTick);
    m_flushTimer.start(kFlushIntervalMs);

    // 统计文字每秒更新一次：太快看不清，太慢没有"在动"的感觉
    connect(&m_statsTimer, &QTimer::timeout, this, &CanDebugPage::onStatsTick);
    m_statsTimer.start(1000);

    // 默认加载内置 DBC（src/res/vehicle.dbc 已打包进 qrc）
    loadDbc(QStringLiteral(":/res/vehicle.dbc"));
}

QWidget *CanDebugPage::buildToolbar()
{
    auto *bar = new QWidget(this);
    auto *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *idLabel = new QLabel(QStringLiteral("ID 过滤"), bar);
    idLabel->setObjectName(QStringLiteral("paramName"));

    m_idFilter = new QLineEdit(bar);
    m_idFilter->setPlaceholderText(QStringLiteral("如 18FE 或 0x0CFEF180"));
    m_idFilter->setFixedWidth(200);
    m_idFilter->setClearButtonEnabled(true);
    UiHelpers::styleWhiteInput(m_idFilter);

    m_dirFilter = new QComboBox(bar);
    m_dirFilter->addItems({QStringLiteral("全部方向"), QStringLiteral("只看 RX"),
                           QStringLiteral("只看 TX")});
    m_dirFilter->setFixedWidth(120);

    m_dbcLabel = new QLabel(QStringLiteral("DBC: 未加载"), bar);
    m_dbcLabel->setObjectName(QStringLiteral("hintLabel"));

    m_dbcButton = new QPushButton(QStringLiteral("加载 DBC"), bar);
    m_dbcButton->setObjectName(QStringLiteral("primaryButton"));
    m_dbcButton->setCursor(Qt::PointingHandCursor);
    m_dbcButton->setToolTip(QStringLiteral("加载 DBC 文件，在报文表最后一列显示信号值"));

    m_pauseButton = new QPushButton(QStringLiteral("暂停"), bar);
    m_pauseButton->setObjectName(QStringLiteral("primaryButton"));
    m_pauseButton->setCursor(Qt::PointingHandCursor);
    m_pauseButton->setToolTip(QStringLiteral("暂停/继续报文表；统计和状态栏继续更新"));

    auto *clearButton = new QPushButton(QStringLiteral("清空"), bar);
    clearButton->setObjectName(QStringLiteral("primaryButton"));
    clearButton->setCursor(Qt::PointingHandCursor);

    auto *exportButton = new QPushButton(QStringLiteral("导出 CSV"), bar);
    exportButton->setObjectName(QStringLiteral("primaryButton"));
    exportButton->setCursor(Qt::PointingHandCursor);

    layout->addWidget(idLabel);
    layout->addWidget(m_idFilter);
    layout->addWidget(m_dirFilter);
    layout->addWidget(m_dbcLabel);
    layout->addWidget(m_dbcButton);
    layout->addStretch(1);
    layout->addWidget(m_pauseButton);
    layout->addWidget(clearButton);
    layout->addWidget(exportButton);

    connect(m_idFilter, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_proxy->setIdFilter(text);
    });
    connect(m_dirFilter, &QComboBox::currentIndexChanged, this, [this](int index) {
        m_proxy->setDirectionFilter(index);
    });
    connect(clearButton, &QPushButton::clicked, this, &CanDebugPage::onClearClicked);
    connect(exportButton, &QPushButton::clicked, this, &CanDebugPage::onExportClicked);
    connect(m_pauseButton, &QPushButton::clicked, this, &CanDebugPage::onPauseClicked);
    connect(m_dbcButton, &QPushButton::clicked, this, &CanDebugPage::onLoadDbcClicked);

    return bar;
}

QWidget *CanDebugPage::buildStatsBar()
{
    auto *bar = new QWidget(this);
    auto *layout = new QVBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);

    m_statsLabel = new QLabel(bar);
    m_statsLabel->setObjectName(QStringLiteral("hintLabel"));
    m_statsLabel->setText(QStringLiteral(
        "累计 0 帧 · RX 0 / TX 0 · 0 帧/s · 负载 0.0%（按 250 kbit/s 估算）"));
    m_statsLabel->setToolTip(QStringLiteral(
        "负载 = 每秒帧数 × 每帧约 130 bit ÷ 250000 bit/s，只是估算。\n"
        "SLCAN 帧没有序号，真正的丢包率无法从帧里算出来。"));

    m_pgnLabel = new QLabel(bar);
    m_pgnLabel->setObjectName(QStringLiteral("hintLabel"));
    m_pgnLabel->setText(QStringLiteral(
        "PGN（RX）：65265 0 · 65262 0 · 65269 0 · 65280 0 · 其他 0"));

    layout->addWidget(m_statsLabel);
    layout->addWidget(m_pgnLabel);
    return bar;
}

QWidget *CanDebugPage::buildSendPanel()
{
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("debugPanel"));

    auto *layout = new QHBoxLayout(panel);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(8);

    auto *title = new QLabel(QStringLiteral("手动发送"), panel);
    title->setObjectName(QStringLiteral("paramTitle"));

    auto *idHint = new QLabel(QStringLiteral("ID"), panel);
    idHint->setObjectName(QStringLiteral("paramName"));

    m_sendId = new QLineEdit(panel);
    m_sendId->setPlaceholderText(QStringLiteral("18FEEE80"));
    m_sendId->setFixedWidth(110);
    m_sendId->setMaxLength(8);
    m_sendId->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[0-9A-Fa-f]{0,8}")), m_sendId));
    UiHelpers::styleWhiteInput(m_sendId);

    layout->addWidget(title);
    layout->addSpacing(8);
    layout->addWidget(idHint);
    layout->addWidget(m_sendId);

    for (int i = 0; i < 8; ++i) {
        m_sendByte[i] = makeByteEdit(panel);
        layout->addWidget(m_sendByte[i]);
    }

    auto *sendButton = new QPushButton(QStringLiteral("发送"), panel);
    sendButton->setObjectName(QStringLiteral("primaryButton"));
    sendButton->setCursor(Qt::PointingHandCursor);
    layout->addWidget(sendButton);

    m_sendHint = new QLabel(panel);
    m_sendHint->setObjectName(QStringLiteral("hintLabel"));
    layout->addWidget(m_sendHint, 1);

    connect(sendButton, &QPushButton::clicked, this, &CanDebugPage::onSendClicked);

    return panel;
}

QWidget *CanDebugPage::buildRequestPanel()
{
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("debugPanel"));

    auto *layout = new QHBoxLayout(panel);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(8);

    auto *title = new QLabel(QStringLiteral("J1939 请求"), panel);
    title->setObjectName(QStringLiteral("paramTitle"));

    auto *pgnHint = new QLabel(QStringLiteral("PGN"), panel);
    pgnHint->setObjectName(QStringLiteral("paramName"));

    m_requestBox = new QComboBox(panel);
    m_requestBox->addItem(QStringLiteral("65265 车速 / 光照"), 65265u);
    m_requestBox->addItem(QStringLiteral("65262 冷却液温度"), 65262u);
    m_requestBox->addItem(QStringLiteral("65269 环境温湿度"), 65269u);
    m_requestBox->addItem(QStringLiteral("65280 姿态 / 告警"), 65280u);

    auto *requestButton = new QPushButton(QStringLiteral("请求一次"), panel);
    requestButton->setObjectName(QStringLiteral("primaryButton"));
    requestButton->setCursor(Qt::PointingHandCursor);

    m_requestHint = new QLabel(panel);
    m_requestHint->setObjectName(QStringLiteral("hintLabel"));
    m_requestHint->setText(QStringLiteral("帧 ID 18EA80F9 · 应答会比周期提前，报文表时间戳可见"));

    layout->addWidget(title);
    layout->addSpacing(8);
    layout->addWidget(pgnHint);
    layout->addWidget(m_requestBox);
    layout->addWidget(requestButton);
    layout->addWidget(m_requestHint, 1);

    connect(requestButton, &QPushButton::clicked, this, &CanDebugPage::onRequestClicked);

    return panel;
}

void CanDebugPage::onRequestClicked()
{
    if (m_bus == nullptr || !m_bus->isOpen()) {
        m_requestHint->setText(QStringLiteral("总线未连接，先在系统设置里连接"));
        return;
    }

    const quint32 pgn = m_requestBox->currentData().toUInt();
    // 下位机收到请求后会在下一个 20 ms 调度节拍立即补发一帧，
    // 而不是等到下一个发送周期 —— 报文表里表现为"提前出现"的一帧。
    if (m_bus->sendFrame(J1939Request::kRequestId, J1939Request::payloadFor(pgn))) {
        m_requestHint->setText(QStringLiteral("已请求 PGN %1，等待下位机立即应答…").arg(pgn));
    } else {
        m_requestHint->setText(QStringLiteral("请求发送失败"));
    }
}

void CanDebugPage::bindBus(ICANBus *bus)
{
    if (m_bus != nullptr) {
        disconnect(m_bus, nullptr, this, nullptr);
    }

    m_bus = bus;
    if (m_bus == nullptr) return;

    connect(m_bus, &ICANBus::frameReceived, this, &CanDebugPage::onFrame);
}

void CanDebugPage::onFrame(quint32 id, const QByteArray &data, bool tx)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // Q4 统计：先数数，再处理表格。这里只做加法，不碰报文内容。
    ++m_totalFrames;
    if (tx) {
        ++m_txFrames;
    } else {
        ++m_rxFrames;

        // 只统计总线上收到的帧，手动发送的 TX 不混进来
        switch (pgnOf(id)) {
        case 65265: ++m_cnt65265; break;
        case 65262: ++m_cnt65262; break;
        case 65269: ++m_cnt65269; break;
        case 65280: ++m_cnt65280; break;
        default:    ++m_cntOther; break;
        }
    }

    // 暂停时只冻结报文表；上面的统计和状态栏照常更新
    if (m_paused) return;

    FrameRecord record;
    record.tsMs = now - m_startMs;
    record.id = id;
    record.extended = (id > 0x7FFu);
    record.tx = tx;
    record.data = data;
    record.signalText = m_dbc.decodeSummary(id, data);

    const auto it = m_lastTs.constFind(id);
    if (it != m_lastTs.constEnd() && it.value() > 0) {
        const qint64 delta = now - it.value();
        // 超过 2s 视为断流，周期不再沿用
        record.periodMs = (delta > 0 && delta < 2000) ? int(delta) : 0;
    }
    m_lastTs.insert(id, now);

    m_model->appendRecord(record);
}

void CanDebugPage::onFlushTick()
{
    m_model->flushBuffer();
}

void CanDebugPage::onStatsTick()
{
    // 这一秒新增了多少帧 = 当前总数 - 上一秒记录的总数
    const quint64 delta = m_totalFrames - m_lastTotalFrames;
    m_lastTotalFrames = m_totalFrames;

    // 负载估算：每秒帧数 × 每帧大约 130 bit ÷ 250000 bit/s
    // 130 bit 是 29 位 ID + 8 字节数据的粗略长度，够演示用，不是精确测量。
    const double bitsPerFrame   = 130.0;
    const double busBitsPerSec  = 250000.0;   // 本项目固定 250 kbit/s
    const double loadPercent    = (double(delta) * bitsPerFrame / busBitsPerSec) * 100.0;

    m_statsLabel->setText(QStringLiteral(
        "累计 %1 帧 · RX %2 / TX %3 · %4 帧/s · 负载 %5%（按 250 kbit/s 估算）")
        .arg(m_totalFrames)
        .arg(m_rxFrames)
        .arg(m_txFrames)
        .arg(delta)
        .arg(loadPercent, 0, 'f', 1));

    // 第二行：四个广播 PGN 各收了多少帧，直接和契约周期对照
    m_pgnLabel->setText(QStringLiteral(
        "PGN（RX）：65265 %1 · 65262 %2 · 65269 %3 · 65280 %4 · 其他 %5")
        .arg(m_cnt65265)
        .arg(m_cnt65262)
        .arg(m_cnt65269)
        .arg(m_cnt65280)
        .arg(m_cntOther));

    // 主窗口底部状态栏也在等这份统计，发一个信号出去
    emit statsChanged(m_totalFrames, m_rxFrames, m_txFrames, int(delta), loadPercent);
}

void CanDebugPage::onSendClicked()
{
    if (m_bus == nullptr) {
        m_sendHint->setText(QStringLiteral("总线未连接"));
        return;
    }

    const QString idText = m_sendId->text().trimmed();
    if (idText.isEmpty()) {
        m_sendHint->setText(QStringLiteral("请填写报文 ID"));
        return;
    }

    bool ok = false;
    const quint32 id = idText.toUInt(&ok, 16);
    if (!ok || id > 0x1FFFFFFFu) {
        m_sendHint->setText(QStringLiteral("ID 超出 29 位范围"));
        return;
    }

    QByteArray payload;
    for (int i = 0; i < 8; ++i) {
        const QString text = m_sendByte[i]->text().trimmed();
        if (text.isEmpty()) break;                 // 遇到空即认为数据到此为止
        const int value = text.toInt(&ok, 16);
        if (!ok) {
            m_sendHint->setText(QStringLiteral("第 %1 个字节不是合法十六进制").arg(i));
            return;
        }
        payload.append(char(value));
    }

    if (!m_bus->sendFrame(id, payload)) {
        m_sendHint->setText(QStringLiteral("发送失败"));
        return;
    }
    m_sendHint->setText(QStringLiteral("已发送 %1 字节").arg(payload.size()));
}

void CanDebugPage::onExportClicked()
{
    QString message;
    const QString name = QStringLiteral("can_frames_%1.csv")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));

    UiHelpers::exportModelToCsv(this, m_proxy, name, &message);
    m_sendHint->setText(message);
}

void CanDebugPage::onClearClicked()
{
    m_model->clear();
    m_lastTs.clear();

    // 按约定：清空表格时统计也一起归零，避免"表空了但数字还在涨"的困惑
    m_totalFrames     = 0;
    m_rxFrames        = 0;
    m_txFrames        = 0;
    m_lastTotalFrames = 0;
    m_cnt65265        = 0;
    m_cnt65262        = 0;
    m_cnt65269        = 0;
    m_cnt65280        = 0;
    m_cntOther        = 0;
    onStatsTick();                    // 立即把文字刷新成 0，不等下一秒

    m_sendHint->setText(QStringLiteral("已清空"));
}

void CanDebugPage::onPauseClicked()
{
    m_paused = !m_paused;

    if (m_paused) {
        m_pauseButton->setText(QStringLiteral("继续"));
        m_sendHint->setText(QStringLiteral("报文表已暂停，统计继续"));
    } else {
        m_pauseButton->setText(QStringLiteral("暂停"));
        m_lastTs.clear();             // 恢复时清掉旧周期，避免第一帧显示很大的周期
        m_sendHint->setText(QStringLiteral("报文表已继续"));
    }
}

void CanDebugPage::onLoadDbcClicked()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择 DBC 文件"), QString(),
        QStringLiteral("DBC 文件 (*.dbc)"));
    if (!path.isEmpty()) {
        loadDbc(path);
    }
}

bool CanDebugPage::loadDbc(const QString &path)
{
    QString error;

    // 先解析到临时对象，失败时保留上一份 DBC，不影响正在跑的解析
    DbcParser loaded;
    if (!loaded.loadFromFile(path, &error)) {
        m_dbcLabel->setText(QStringLiteral("DBC: 加载失败"));
        if (m_sendHint) m_sendHint->setText(error);
        return false;
    }

    m_dbc = loaded;
    m_dbcLabel->setText(QStringLiteral("DBC: %1 帧 / %2 信号")
                            .arg(m_dbc.messageCount())
                            .arg(m_dbc.signalCount()));

    // 旧行没有信号名，清掉让后续帧重新按新 DBC 解码
    m_model->clear();
    m_lastTs.clear();

    if (m_sendHint) {
        m_sendHint->setText(QStringLiteral("已加载 DBC：%1")
                                .arg(QFileInfo(path).fileName()));
    }
    return true;
}
