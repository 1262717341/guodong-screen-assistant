QT       += core gui widgets network opengl openglwidgets
CONFIG   += c++17 release
CONFIG   -= debug debug_and_release
TARGET    = ScrcpyNative
TEMPLATE  = app
DESTDIR   = $$PWD/build
# obj 目录要用相对路径：rc.exe（编译 .rc）处理不了带中文的绝对路径（RC1109），cl.exe 则两种都行
OBJECTS_DIR = build/obj
MOC_DIR     = build/moc
RCC_DIR     = build/rcc

INCLUDEPATH += src $$PWD/third_party/ffmpeg/include

DEFINES += QT_DEPRECATED_WARNINGS NOMINMAX
LIBS += -lwinmm

SOURCES += \
    src/main.cpp \
    src/MainWindow.cpp \
    src/Chrome.cpp \
    src/DetailPopup.cpp \
    src/RubberBandList.cpp \
    src/UiCardDialog.cpp \
    src/UiText.cpp \
    src/AdbManager.cpp \
    src/ScrcpySession.cpp \
    src/AudioPlayer.cpp \
    src/ScreenRecorder.cpp \
    src/H264Decoder.cpp \
    src/MirrorView.cpp \
    src/AppMeta.cpp \
    src/ApkRes.cpp \
    src/ImeHelper.cpp \
    src/DeviceGuard.cpp \
    src/pages/ConnectionsPage.cpp \
    src/pages/ControlPanel.cpp \
    src/pages/AppsPage.cpp \
    src/pages/FilesPage.cpp \
    src/pages/StatusPage.cpp \
    src/pages/SettingsPage.cpp \
    src/Theme.cpp \
    src/Icons.cpp

HEADERS += \
    src/Version.h \
    src/VideoFrame.h \
    src/MainWindow.h \
    src/Chrome.h \
    src/DetailPopup.h \
    src/RubberBandList.h \
    src/UiCardDialog.h \
    src/UiText.h \
    src/AdbManager.h \
    src/ScrcpySession.h \
    src/AudioPlayer.h \
    src/ScreenRecorder.h \
    src/H264Decoder.h \
    src/MirrorView.h \
    src/AppMeta.h \
    src/ApkRes.h \
    src/ImeHelper.h \
    src/DeviceGuard.h \
    src/pages/ConnectionsPage.h \
    src/pages/ControlPanel.h \
    src/pages/AppsPage.h \
    src/pages/FilesPage.h \
    src/pages/StatusPage.h \
    src/pages/SettingsPage.h \
    src/Settings.h \
    src/Theme.h \
    src/Icons.h

RESOURCES += resources.qrc

# exe 图标 + 版本信息资源（写相对路径，避开工程目录名里的中文）
win32: RC_FILE = ScrcpyNative_resource.rc

# 解码：FFmpeg libavcodec（与官方 scrcpy 同一路线，端到端延迟 ~70ms）。
# 系统自带的 Media Foundation DXVA 解码器实测内部攒 32 帧才交货，已弃用。
LIBS += -Lthird_party/ffmpeg/lib -lavcodec -lavutil
LIBS += -lole32 -loleaut32 -lshlwapi -ldwmapi -lwindowscodecs

# 崩溃诊断：Release 也生成 PDB
CONFIG += force_debug_info
QMAKE_CXXFLAGS_RELEASE_WITH_DEBUGINFO += /Zi
QMAKE_LFLAGS_RELEASE_WITH_DEBUGINFO += /DEBUG
