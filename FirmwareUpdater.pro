QT       += core gui network concurrent
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG += c++17
CONFIG += windows
RC_ICONS = $$PWD/res/maintenance.ico

CONFIG(release, debug|release) {
    DEFINES += QT_NO_DEBUG_OUTPUT
    DEFINES += QT_NO_WARNING_OUTPUT
}

#INCLUDEPATH -= D:/mavlink/common
#DEPENDPATH  -= D:/mavlink/common

INCLUDEPATH += $$PWD/third_party/mavlink/common
DEPENDPATH  += $$PWD/third_party/mavlink/common

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

SOURCES += \
    firmwareudpater.cpp \
    main.cpp \
    mainwindow.cpp \
    mavlinkfilesender.cpp \
    secure_config.cpp

HEADERS += \
    firmwareupdater.h \
    mainwindow.h \
    mavlinkfilesender.h \
    secure_config.h

FORMS += \
    mainwindow.ui

win32: LIBS += -lcrypt32 -ladvapi32

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
