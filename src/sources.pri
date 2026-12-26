# Everything but main.cpp, shared by the app and the test binary. Sources,
# QML and shaders are picked up by name, so adding a file needs no edit here.
INCLUDEPATH += $$PWD

# The effect catalog is written as aggregates that leave trailing members at
# their defaults on purpose.
QMAKE_CXXFLAGS_WARN_ON += -Wno-missing-field-initializers

# The desktop portal file chooser is a Linux thing; macOS and Windows use
# Qt Quick's native dialogs.
linux:!android {
    QT += dbus
    DEFINES += A1EDIT_PORTAL
    # The X11 global shortcut (globalshortcut.cpp) grabs its key with xcb.
    packagesExist(xcb) {
        PKGCONFIG += xcb
        DEFINES += A1EDIT_XCB
    }
    # Scrubbing past the screen edge locks the pointer (pointerscrub.cpp).
    packagesExist(wayland-client) {
        PKGCONFIG += wayland-client
        DEFINES += A1EDIT_WAYLAND
    }
}
win32: LIBS += -luser32 -ldxgi -lole32 -lpsapi
macx {
    LIBS += -framework Carbon -framework CoreGraphics -framework ApplicationServices \
            -framework CoreMedia -framework Foundation -framework AppKit -framework Metal -framework IOKit \
            -framework ImageIO -framework CoreFoundation \
            -framework UniformTypeIdentifiers -weak_framework ScreenCaptureKit
    # Objective-C++ for the macOS-only parts (loopback_mac.mm: ScreenCaptureKit).
    OBJECTIVE_SOURCES += $$files($$PWD/*.mm)
    QMAKE_OBJECTIVE_CFLAGS += -fobjc-arc
}

# Windows: GPU memory for the System Compatibility Report (settings.cpp).
win32: LIBS += -ldxgi

HEADERS += $$files($$PWD/*.h)
ALL_SOURCES = $$files($$PWD/*.cpp)
for (file, ALL_SOURCES): !equals(file, $$PWD/main.cpp): SOURCES += $$file

# Camera RAW SDKs (rawsdk.h): each bridge is built when its SDK is named,
# from the qmake command line or the environment. Blackmagic's dispatch
# source comes with its SDK and dlopens libBlackmagicRawAPI.so; RED's static
# library dlopens REDR3D-x64.so.
isEmpty(BRAW_SDK_DIR): BRAW_SDK_DIR = $$(BRAW_SDK_DIR)
!isEmpty(BRAW_SDK_DIR) {
    !exists($$BRAW_SDK_DIR/Include/BlackmagicRawAPI.h): error("BRAW_SDK_DIR has no Include/BlackmagicRawAPI.h: $$BRAW_SDK_DIR")
    DEFINES += A1EDIT_BRAW
    INCLUDEPATH += $$BRAW_SDK_DIR/Include
    SOURCES += $$BRAW_SDK_DIR/Include/BlackmagicRawAPIDispatch.cpp
    LIBS += -ldl
}
isEmpty(R3DSDK_DIR): R3DSDK_DIR = $$(R3DSDK_DIR)
!isEmpty(R3DSDK_DIR) {
    !exists($$R3DSDK_DIR/Include/R3DSDK.h): error("R3DSDK_DIR has no Include/R3DSDK.h: $$R3DSDK_DIR")
    DEFINES += A1EDIT_R3D
    INCLUDEPATH += $$R3DSDK_DIR/Include
    R3D_LIB = $$files($$R3DSDK_DIR/Lib/linux64/libR3DSDKPIC*.a)
    isEmpty(R3D_LIB): R3D_LIB = $$files($$R3DSDK_DIR/Lib/linux64/*.a)
    LIBS += $$first(R3D_LIB) -ldl -lpthread
}

# Shaders are compiled to .qsb (SPIR-V plus GLSL, HLSL and MSL) by qsb from
# Qt Shader Tools each time qmake runs, which bin/build does on every build.
QSB = $$[QT_HOST_LIBEXECS]/qsb
!exists($$QSB): QSB = $$[QT_INSTALL_BINS]/qsb
# 300 es and 330 as well: an ES 3 or GL 3.3 context given only 100 es or
# 120 source has no textureLod and no loops with computed bounds, and strict
# drivers (Mali, Adreno, PowerVR, a Raspberry Pi's) refuse the pipeline.
GLSL_TARGETS = "100 es,120,150,300 es,330"
SHADER_OUT = $$OUT_PWD/shaders
mkpath($$SHADER_OUT)
SHADERS = $$files($$PWD/shaders/*.vert) $$files($$PWD/shaders/*.frag)
for (shader, SHADERS) {
    name = $$basename(shader)
    QSB_ARGS = --glsl $$shell_quote($$GLSL_TARGETS) --hlsl 50 --msl 12 -o $$shell_quote($$SHADER_OUT/$${name}.qsb) $$shell_quote($$shader)
    # On Windows, Direct3D bytecode from fxc (-c) when the Windows SDK is on
    # the PATH: HLSL source would be compiled when first drawn, for minutes.
    win32 {
        system($$QSB -c $$QSB_ARGS): next()
        # Said once: without fxc the build still works, and every first draw
        # on Direct3D then waits on the HLSL compiler.
        isEmpty(QSB_FXC_WARNED) {
            QSB_FXC_WARNED = 1
            FXC_REQUIRED = $$(A1EDIT_REQUIRE_FXC)
            !isEmpty(FXC_REQUIRED): error("qsb -c failed on $$shader and A1EDIT_REQUIRE_FXC is set: run from a Windows SDK prompt so fxc.exe is on the PATH")
            warning("qsb -c failed (fxc.exe not on the PATH?): shipping HLSL source, compiled at first draw. Set A1EDIT_REQUIRE_FXC=1 to make this an error.")
        }
    }
    !system($$QSB $$QSB_ARGS): error("qsb failed on $$shader")
}

# One resource file for QML, shaders and assets, written fresh by qmake.
# qmldir is generated too: Style and Ui are singletons, every other .qml
# file in qml/ is a component.
QML_FILES = $$files($$PWD/qml/*.qml)
QMLDIR_LINES = "singleton Style 1.0 Style.qml" "singleton Ui 1.0 Ui.qml"
for (file, QML_FILES) {
    component = $$basename(file)
    component ~= s/\\.qml$//
    !contains(component, ^(Style|Ui|Main)$): QMLDIR_LINES += "$$component 1.0 $$basename(file)"
}
write_file($$OUT_PWD/qmldir, QMLDIR_LINES)

RESOURCE_LINES = "<RCC><qresource prefix=\"/\">"
for (file, QML_FILES): RESOURCE_LINES += "<file alias=\"qml/$$basename(file)\">$$file</file>"
RESOURCE_LINES += "<file alias=\"qml/qmldir\">$$OUT_PWD/qmldir</file>"
for (shader, SHADERS): RESOURCE_LINES += "<file alias=\"shaders/$$basename(shader).qsb\">$$SHADER_OUT/$$basename(shader).qsb</file>"
I18N_FILES = $$files($$PWD/i18n/*.json)
for (file, I18N_FILES): RESOURCE_LINES += "<file alias=\"i18n/$$basename(file)\">$$file</file>"
TEMPLATE_FILES = $$files($$PWD/templates/*.json)
for (file, TEMPLATE_FILES): RESOURCE_LINES += "<file alias=\"templates/$$basename(file)\">$$file</file>"
LOOK_FILES = $$files($$PWD/looks/*.cube)
# Looks stay uncompressed: reading one's TITLE line then needs no
# decompression of the whole table.
for (file, LOOK_FILES): RESOURCE_LINES += "<file alias=\"looks/$$basename(file)\" compression-algorithm=\"none\">$$file</file>"
MODEL_FILES = $$files($$PWD/models/*.xml)
for (file, MODEL_FILES): RESOURCE_LINES += "<file alias=\"models/$$basename(file)\">$$file</file>"
# The first-start benchmark's clips (machinebench.cpp), already compressed.
BENCH_FILES = $$files($$PWD/bench/*.mp4)
for (file, BENCH_FILES): RESOURCE_LINES += "<file alias=\"bench/$$basename(file)\" compression-algorithm=\"none\">$$file</file>"
# The interface's fonts (interfacefont.cpp), OFL: licenses/OFL-*.txt.
FONT_FILES = $$files($$PWD/fonts/*.ttf)
for (file, FONT_FILES): RESOURCE_LINES += "<file alias=\"fonts/$$basename(file)\">$$file</file>"
RESOURCE_LINES += "<file alias=\"skill/SKILL.md\">$$PWD/skill/SKILL.md</file>"
RESOURCE_LINES += "<file alias=\"help/README.md\">$$PWD/../README.md</file>"
RESOURCE_LINES += "<file alias=\"icon.svg\">$$PWD/icon.svg</file>"
RESOURCE_LINES += "</qresource></RCC>"
write_file($$OUT_PWD/a1edit.qrc, RESOURCE_LINES)
RESOURCES += $$OUT_PWD/a1edit.qrc
