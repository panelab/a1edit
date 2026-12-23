QT += core gui gui-private qml quick quickcontrols2 multimedia concurrent testlib
CONFIG += c++20 testcase link_pkgconfig
PKGCONFIG += libavformat libavcodec libavutil libswscale libswresample
TARGET = a1edit_tests
TEMPLATE = app

# As in a1edit.pro. The window tests need these headers too.
QT += quick-private
DEFINES += A1EDIT_QUICK_PRIVATE

include(../src/sources.pri)
SOURCES += a1edit_tests.cpp particles_reference.cpp

# The VST3 plug-in the processing test loads, built beside the tests.
VST3_FIXTURE = $$OUT_PWD/vst3_fixture.so
vst3fixture.target = $$VST3_FIXTURE
vst3fixture.depends = $$PWD/vst3fixture.cpp
vst3fixture.commands = $$QMAKE_CXX -std=c++20 -O2 -fPIC -shared -I$$shell_quote($$PWD/../src) $$shell_quote($$PWD/vst3fixture.cpp) -o $$shell_quote($$VST3_FIXTURE)
QMAKE_EXTRA_TARGETS += vst3fixture
PRE_TARGETDEPS += $$VST3_FIXTURE
DEFINES += VST3_FIXTURE_PATH=\\\"$$VST3_FIXTURE\\\"
