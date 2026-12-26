QT += core gui gui-private qml quick quickcontrols2 multimedia multimedia-private concurrent

# Qt Quick's private headers, where installed: which item's cursor shows at
# a point (trimcursors.cpp).
qtHaveModule(quick-private) {
    QT += quick-private
    DEFINES += A1EDIT_QUICK_PRIVATE
}
qtHaveModule(svg) {
    QT += svg
    DEFINES += A1EDIT_SVG
}

CONFIG += c++20 release link_pkgconfig
PKGCONFIG += libavformat libavcodec libavutil libswscale libswresample
TARGET = a1edit
# The version, from VERSION (Semantic Versioning, such as 0.0.1-beta).
A1EDIT_VERSION = $$cat($$PWD/VERSION)
DEFINES += A1EDIT_VERSION=\\\"$$A1EDIT_VERSION\\\"
TEMPLATE = app

include(src/sources.pri)
SOURCES += src/main.cpp

# The QML is compiled to bytecode at build time, so a first launch (and the
# first after an update) doesn't compile every .qml before the window shows.
CONFIG += qtquickcompiler
# Several pixels at a time in the software renderer, the same bits.
!msvc: QMAKE_CXXFLAGS += -fno-math-errno -fno-trapping-math
QMLCACHE_FLAGS += --only-bytecode

# macOS: the bundle says why it wants the microphone, without which the
# system refuses voice-over recording.
macx: QMAKE_INFO_PLIST = assets/Info.plist
