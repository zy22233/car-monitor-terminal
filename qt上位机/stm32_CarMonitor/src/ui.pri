# ui 层：只做布局 / 绘制 / 交互 / 展示
# 约束：不含 QCanBusFrame、位运算、帧编解码代码
#
# 页面按本项目实际需求裁剪：整车总览 / CAN 总线 / 系统设置。
# 参考工程里的"故障诊断"(UDS) 与"参数控制"(UDS 写入) 下位机没有对应实现，已移除。
# $$PWD 指向 src：让 "ui/xxx.h" "core/xxx.h" "hal/xxx.h" 这类带前缀的引用可解析
INCLUDEPATH += \
    $$PWD \
    $$PWD/ui \
    $$PWD/core \
    $$PWD/hal

HEADERS += \
    $$PWD/ui/mainwindow.h \
    $$PWD/ui/uihelpers.h \
    $$PWD/ui/overview/overviewpage.h \
    $$PWD/ui/overview/gauges.h \
    $$PWD/ui/overview/trendchart.h \
    $$PWD/ui/candebug/candebugpage.h \
    $$PWD/ui/candebug/canframemodel.h \
    $$PWD/ui/alarmlog/alarmlogpage.h \
    $$PWD/ui/settings/settingspage.h

SOURCES += \
    $$PWD/ui/mainwindow.cpp \
    $$PWD/ui/uihelpers.cpp \
    $$PWD/ui/overview/overviewpage.cpp \
    $$PWD/ui/overview/gauges.cpp \
    $$PWD/ui/overview/trendchart.cpp \
    $$PWD/ui/candebug/candebugpage.cpp \
    $$PWD/ui/candebug/canframemodel.cpp \
    $$PWD/ui/alarmlog/alarmlogpage.cpp \
    $$PWD/ui/settings/settingspage.cpp
