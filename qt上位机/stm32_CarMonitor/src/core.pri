# core 层：报文 → 物理值
# 约束：只依赖 QtCore（无 Widgets / 无 QtSql / 无 QtNetwork），可在无界面环境复用 —— tests/ 就是这么跑的
#
# 本工程只保留一条数据链路：J1939 帧 → VehicleDataHub → VehicleSnapshot。
# 参考工程里的 UDS / SQLite / MQTT / 天气 等模块与本下位机能力无关，已整体移除，
# 原因见 README 末尾「不在范围内」；DBC 解析按 Q3 重新实现为简易版本。
INCLUDEPATH += $$PWD/core

HEADERS += \
    $$PWD/core/vehicledatahub.h \
    $$PWD/core/alarmlog.h \
    $$PWD/core/j1939request.h \
    $$PWD/core/j1939command.h \
    $$PWD/core/dbcparser.h

SOURCES += \
    $$PWD/core/vehicledatahub.cpp \
    $$PWD/core/alarmlog.cpp \
    $$PWD/core/dbcparser.cpp
