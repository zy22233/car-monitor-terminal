# ==================================================================
# MyCarMonitor.pro - 车载监测终端上位机（qmake 工程）
# 分层：core（J1939 帧 → VehicleSnapshot，只依赖 QtCore）
#       hal （ICANBus 抽象 / SLCAN 真实总线 / 虚拟 ECU / 设备工厂）
#       ui  （整车总览 / CAN 总线 / 告警日志 / 系统设置）
# 构建：Windows: qmake MyCarMonitor.pro && mingw32-make -j8
#       Linux:   qmake MyCarMonitor.pro && make -j$(nproc)
# ==================================================================
QT += core gui widgets sql network serialport
greaterThan(QT_MAJOR_VERSION, 5): QT += charts

CONFIG += c++17
TARGET = stm32carmonitor
TEMPLATE = app
VERSION = 0.1.0

# ---------------- 目录规范 ----------------
DESTDIR     = ./bin
MOC_DIR     = ./build/moc
OBJECTS_DIR = ./build/obj
UI_DIR      = ./build/ui
RCC_DIR     = ./build/rcc

# Windows 下保留控制台，便于观察报文与报警日志
win32: CONFIG += console

# 源码含中文：MSVC 需强制 UTF-8
msvc: QMAKE_CXXFLAGS += /utf-8

# ---------------- 资源 ----------------
RESOURCES += src/res/logo.qrc
# 注意：qmake 只把 .qrc 本身当依赖，不跟踪它内部列出的文件。
# 改了 style.qss / style_day.qss 后，要么 `touch src/res/logo.qrc`，
# 要么删掉 build/rcc/qrc_logo.cpp 再 make，否则样式不会重新打包进 exe。

# ---------------- 分层组织 ----------------
include(src/core.pri)
include(src/hal.pri)
include(src/ui.pri)

SOURCES += src/main.cpp
