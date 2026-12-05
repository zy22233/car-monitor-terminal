#pragma once

#include "vehicledatahub.h"   // 同目录；core 内部互相引用不写 "core/" 前缀

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QVector>

/**
 * @brief 一条告警日志
 *
 * 只记"发生了变化"的时刻，不按帧记流水 —— 否则 200 ms 一条，
 * 一分钟就三百条，翻都翻不完。变化只有三种：
 *   等级 0 → N   告警产生
 *   等级 N → M   等级升高 / 降低
 *   等级 N → 0   告警解除（带持续时间）
 * 外加一种系统事件：串口连接 / 断开。
 */
struct AlarmLogEntry
{
    enum Kind {
        LevelChange,   ///< 告警等级变化
        Connection     ///< 链路连接 / 断开
    };

    QDateTime time;
    Kind      kind  = LevelChange;
    int       level = 0;      ///< 0 正常 / 1 注意 / 2 警告 / 3 严重
    QString   event;          ///< 一句话说明，如「告警产生（警告）」
    QString   detail;         ///< 当时的现场数据，如「车速 95 km/h · 水温 64 ℃」
};

/**
 * @brief 告警日志记录器
 *
 * 属于 core 层：不认识任何控件，只把 VehicleSnapshot 的变化翻译成日志条目。
 * UI 只需要接 entryAdded() 往表格里插一行，方便替换展示方式。
 *
 * 用法（见 MainWindow）：
 *   connect(hub, &VehicleDataHub::dataUpdated, log, &AlarmLog::onSnapshot);
 *   log->setOnline(true);     // 由在线判定定时器每秒喂一次
 */
class AlarmLog : public QObject
{
    Q_OBJECT
public:
    /// 最多保留多少条，超出后丢弃最旧的（防止长时间运行内存一直涨）
    static constexpr int kMaxEntries = 500;

    /**
     * @param persist true = 读写 exe 同目录的 alarm_log.csv
     *                false = 纯内存模式，单元测试用，避免污染测试目录
     */
    explicit AlarmLog(QObject *parent = nullptr, bool persist = true);

    const QVector<AlarmLogEntry> &entries() const { return m_entries; }

    /// 本次运行累计产生过多少次告警（0 → 非 0 的次数）
    int alarmCount() const { return m_alarmCount; }

    /// 当前告警等级，0~3
    int currentLevel() const { return m_level; }

public slots:
    /// 每收到一帧数据调用一次；只有等级变化时才产生日志
    void onSnapshot(const VehicleSnapshot &snapshot);

    /// 链路在线状态；只有变化时才产生日志
    void setOnline(bool online);

    /// 清空列表与计数（不影响当前等级，避免清空后立刻重复记录）
    void clear();

signals:
    /// 新条目已经插到 entries() 的第 0 位
    void entryAdded(const AlarmLogEntry &entry);

    /// 列表被清空
    void cleared();

private:
    void append(const AlarmLogEntry &entry);

    /// 从 exe 同目录的 alarm_log.csv 读取上次运行的记录
    void loadFromDisk();

    /// 把当前 entries() 整体写回文件（最多 500 条，量很小）
    void saveToDisk() const;

    /// 根据已加载的记录重新估算"累计告警次数"
    void rebuildAlarmCount();

    QVector<AlarmLogEntry> m_entries;

    bool   m_persist      = true; ///< false = 只放内存，不碰磁盘
    int    m_level        = 0;    ///< 上一次的等级
    int    m_alarmCount   = 0;    ///< 累计告警次数
    qint64 m_alarmStartMs = 0;    ///< 本次告警开始时刻，算持续时间用
    int    m_lastOnline   = -1;   ///< -1 未知 / 0 离线 / 1 在线
};
