# 协议层独立测试 target：复用 src/core.pri，不需要 GUI
# 被测代码只依赖 QtCore，所以这里也只链 core —— 一旦有人在 core 里偷偷引入
# Widgets / Sql / Network，这个 target 会立刻编不过，等于一道架构护栏。
QT += core
QT -= gui widgets

CONFIG += console c++17
CONFIG -= app_bundle

TEMPLATE = app
TARGET = test_protocol
DESTDIR = $$PWD/bin

OBJECTS_DIR = $$PWD/build/obj
MOC_DIR = $$PWD/build/moc

include(../src/core.pri)

SOURCES += test_protocol.cpp
