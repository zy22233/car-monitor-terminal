# hal 层：总线抽象接口 + 模拟实现 + 设备工厂
# 约束：不反向包含 core/ 或 ui/ 的任何头文件
INCLUDEPATH += $$PWD/hal

HEADERS += \
    $$PWD/hal/icanbus.h \
    $$PWD/hal/simcanbus.h \
    $$PWD/hal/realcanbus.h \
    $$PWD/hal/devicefactory.h

SOURCES += \
    $$PWD/hal/simcanbus.cpp \
    $$PWD/hal/realcanbus.cpp \
    $$PWD/hal/devicefactory.cpp
