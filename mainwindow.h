#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QString>
#include <QVector>
#include <QSet>
#include <QTimer>
#include <QElapsedTimer>
#include "secure_config.h"

class QLabel;
class QPushButton;
class QProcess;
class MavlinkFileSender;

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

struct DeviceInfo {
    QString ip;
    QString folder;
    QLabel* connectionLabel;
    QPushButton* updateButton;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    void setConfig(const SecureConfig& cfg);

signals:
    void downloadFinished(bool success, const QString& message);

private slots:
    void pingAllDevices();
    void onDownloadFirmwareClicked();
    void updateFirmware75();
    void updateFirmware100();
    void updateFirmware125();
    void updateFirmware185();
    void onSendFileClicked();

private:
    QString      m_overrideUrl;
    SecureConfig m_cfg;
    QString      m_configPath;
    static QString buildDisplayFtpsUrl(const SecureConfig& c);
    static bool    parseFtpsUrl(const QString& in, QString& host, int& port, QString& path);
    void           showFirmwareUrlMenu(const QPoint& pos);
    bool           ensureConfigLoaded();

private:
    Ui::MainWindow      *ui;
    QTimer              *reachTimer;
    QVector<DeviceInfo> devices;
    QSet<QString>       updatingDevices;
    QString             firmwareBasePath;

    MavlinkFileSender   *fileSender = nullptr;

    QProcess*     m_winscpProc    = nullptr;
    QByteArray    m_winscpBuf;
    QTimer        m_winscpStall;
    bool          m_wasNetTimeout = false;
    QElapsedTimer m_dlTimer;

    QString       m_tempScriptPath;
    QString       m_logPath;

    bool          m_userCancelled = false;
    QElapsedTimer m_lastUiTick;
    QString       m_lastSpeed;
    QString       m_progressBase;

private:
    void showResultBox(bool ok, const QString& text);
    void setupDevices();
    bool isHostReachable(const QString& ip, quint16 port = 22, int timeout = 1000);
    void UI_DevicesReachability(const DeviceInfo& device, bool reachable);
    void refreshStatus();
    void setStatus(const QString& s, bool clearSpeed, bool stopElapsed);
    void hookWinScpProcess(QProcess* p);
    void parseWinScpLines(const QStringList& lines);
    void startFirmwareUpdate(const QString& ip, const QString& folder);
    void updateWfbVersions();
};
#endif // MAINWINDOW_H
