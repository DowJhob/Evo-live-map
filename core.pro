# livemap-core: the livemap engine without its Qt window, driven by the Tauri web UI.
# It builds from exactly the same sources as livemap.pro; only main() is replaced.
include(livemap.pro)

TARGET = livemap-core
CONFIG += console
QT += qml          # QJSEngine for EvoScan formulas

SOURCES -= src/main.cpp
SOURCES += core/core_main.cpp \
    core/coreserver.cpp \
    core/patchset.cpp \
    core/evoscanlog.cpp \
    core/wideband.cpp
HEADERS += core/coreserver.h \
    core/patchset.h \
    core/evoscanlog.h \
    core/wideband.h \
    core/wbparsers.h
