#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "firmwareupdater.h"
#include "mavlinkfilesender.h"
#include "secure_config.h"

#include <QCoreApplication>
#include <QMessageBox>
#include <QProcess>
#include <QFile>
#include <QFileInfo>
#include <QPixmap>
#include <QDir>
#include <QUrl>
#include <QTemporaryFile>
#include <QTextStream>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QFileDialog>
#include <QtConcurrent>
#include <QDebug>
#include <QInputDialog>
#include <QMenu>
#include <QClipboard>
#include <QGuiApplication>
#include <QUrlQuery>
#include <QSettings>

// absolute path under the app's directory
static inline QString appPath(const QString& rel) {
    return QDir(QCoreApplication::applicationDirPath()).filePath(rel);
}

// Constructor: setup UI, initialize timers, buttons and ping check
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
    ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    setWindowTitle("FIRMWARE UPDATER");
    const QRect rc = ui->centralwidget->childrenRect();
    const int pad = 8;
    ui->centralwidget->setMinimumSize(rc.right() + pad, rc.bottom() + pad);
    this->adjustSize();
    setFixedSize(size());

    //setWindowFlag(Qt::MSWindowsFixedSizeDialogHint, true);
    //setWindowFlags(windowFlags() & ~Qt::WindowMaximizeButtonHint);

    ui->firmwareUrl->setReadOnly(true);
    ui->firmwareUrl->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->firmwareUrl, &QWidget::customContextMenuRequested,
            this, &MainWindow::showFirmwareUrlMenu);


    ui->progressBar->setTextVisible(false);
    ui->progressBar->setRange(0, 1);
    ui->progressBar->setValue(0);
    setStatus("Idle", /*clearSpeed=*/true, /*stopElapsed=*/true);
    ui->cancelDownload->setEnabled(false);
    ui->Update75->setEnabled(false);
    ui->Update100->setEnabled(false);
    ui->Update125->setEnabled(false);
    ui->Update185->setEnabled(false);

    setupDevices();    // default setup

    pingAllDevices(); // initial check on app start

    reachTimer = new QTimer(this);
    connect(reachTimer, &QTimer::timeout, this, &MainWindow::pingAllDevices);
    reachTimer->start(5000); // periodic ping every 5 sec

    connect(ui->DownloadFirmware, &QPushButton::clicked, this, &MainWindow::onDownloadFirmwareClicked);

    connect(ui->cancelDownload, &QPushButton::clicked, this, [this]{
        if (m_winscpProc && m_winscpProc->state() != QProcess::NotRunning)
        {
            m_userCancelled = true;
            setStatus("Cancelling…", /*clearSpeed=*/true, /*stopElapsed=*/false);
            ui->cancelDownload->setEnabled(false);
            m_winscpStall.stop();
            m_winscpProc->terminate();
            QTimer::singleShot(1500, this, [this]{ if (m_winscpProc) m_winscpProc->kill(); });
        }else {
            ui->cancelDownload->setEnabled(false);
        }
    });

    connect(this, &MainWindow::downloadFinished, this, [=](bool success, const QString &message){
        //QMessageBox::information(this, success ? "Success" : "Error", message);
        showResultBox(success, message);
    });

    m_winscpStall.setSingleShot(true);
    connect(&m_winscpStall, &QTimer::timeout, this, [this]{
        m_wasNetTimeout = true;
        setStatus("Network timeout…", /*clearSpeed*/true, /*stopElapsed*/true);
        ui->cancelDownload->setEnabled(false);
        if (m_winscpProc) m_winscpProc->kill();
    });

    connect(ui->Update75,  &QPushButton::clicked, this, &MainWindow::updateFirmware75);
    connect(ui->Update100, &QPushButton::clicked, this, &MainWindow::updateFirmware100);
    connect(ui->Update125, &QPushButton::clicked, this, &MainWindow::updateFirmware125);
    connect(ui->Update185, &QPushButton::clicked, this, &MainWindow::updateFirmware185);

    fileSender = new MavlinkFileSender(this);
    fileSender->setListenPort(14551);
    fileSender->setDefaultTargetPort(14550);
    fileSender->setHeartbeatTimeoutMs(3000);
    fileSender->setAutoTargetFromHeartbeats(true);

    ui->sendFile->setEnabled(false);
    ui->MAVtargetLabel->setText("waiting for HEARTBEAT…");

    connect(fileSender, &MavlinkFileSender::targetChanged, this,
            [=](const QString& ip, quint16 port){
                const bool ok = (!ip.isEmpty() && port != 0);
                ui->sendFile->setEnabled(ok);
                ui->MAVtargetLabel->setText(ok
                                                ? QString(" %1:%2 ").arg(ip).arg(port)
                                                : "waiting for HEARTBEAT…");
            });

    connect(fileSender, &MavlinkFileSender::targetLost, this, [=]{
        ui->sendFile->setEnabled(false);
        ui->MAVtargetLabel->setText("waiting for HEARTBEAT…");
    });

    connect(fileSender, &MavlinkFileSender::fileSent, this,
            [=](bool success, const QString &msg){
                ui->sendFile->setEnabled(true);
                showResultBox(success, msg);
            });

    connect(ui->sendFile, &QPushButton::clicked, this, &MainWindow::onSendFileClicked);

    //fileSender->setTarget("192.168.144.75", 14550); // exact ip, port of target board to send via MavlinkFTP
}

MainWindow::~MainWindow()
{
    delete ui;
}

QString MainWindow::buildDisplayFtpsUrl(const SecureConfig& c)
{
    return QString("ftps://%1:%2%3")
        .arg(c.ftpsHost)
        .arg(c.ftpsPort)
        .arg(c.ftpsPath);
}

bool MainWindow::parseFtpsUrl(const QString& in, QString& host, int& port, QString& path)
{
    QString url = in.trimmed();
    if (!url.startsWith("ftps://", Qt::CaseInsensitive) &&
        !url.startsWith("ftpes://", Qt::CaseInsensitive)) {
        url.prepend("ftps://");
    }
    if (!url.endsWith('/')) url.append('/');

    QUrl u(url);
    if (!u.isValid() || u.host().isEmpty()) return false;

    host = u.host();
    port = (u.port() > 0 ? u.port() : 21);
    path = u.path();
    if (path.isEmpty() || !path.startsWith('/')) path.prepend('/');
    if (!path.endsWith('/')) path.append('/');
    return true;
}

void MainWindow::showFirmwareUrlMenu(const QPoint& pos)
{
    QMenu m(this);
    m.addAction("Copy", [this]{
        QGuiApplication::clipboard()->setText(ui->firmwareUrl->text().trimmed());
    });
    m.addSeparator();
    m.addAction(m_overrideUrl.isEmpty() ? "Set override…" : "Clear override", [this]{
        if (m_overrideUrl.isEmpty()) {
            bool ok = false;
            const QString s = QInputDialog::getText(
                this, "Override FTPS URL",
                "ftps://host:port/path/",
                QLineEdit::Normal,
                buildDisplayFtpsUrl(m_cfg),
                &ok);
            if (ok && !s.trimmed().isEmpty()) {
                QString h, pth; int prt = 0;
                if (!parseFtpsUrl(s, h, prt, pth)) {
                    showResultBox(false, "Invalid FTPS URL format.");
                    return;
                }
                m_overrideUrl = s.trimmed();
                ui->firmwareUrl->setText(m_overrideUrl);
            }
        } else {
            m_overrideUrl.clear();
            ui->firmwareUrl->setText(buildDisplayFtpsUrl(m_cfg));
        }
    });
    m.exec(ui->firmwareUrl->mapToGlobal(pos));
}

void MainWindow::setConfig(const SecureConfig& cfg)
{
    m_cfg = cfg;

    firmwareBasePath = SecureConfigLoader::resolveAppRelative(m_cfg.dataDir);
    QDir().mkpath(firmwareBasePath);

    ui->firmwareUrl->setText(buildDisplayFtpsUrl(m_cfg));
}


bool MainWindow::ensureConfigLoaded()
{
    QString err;
    if (SecureConfigLoader::load(m_configPath, m_cfg, &err))
        return true;

    // First-run interactive path: ask only for the specific missing FTPS creds case
    if (err.contains("Missing [ftps] user/password", Qt::CaseInsensitive)) {
        bool okU = false, okP = false;
        const QString u = QInputDialog::getText(this, "FTPS credentials",
                                                "User:", QLineEdit::Normal, QString(), &okU);
        if (!okU || u.trimmed().isEmpty()) return false;

        const QString p = QInputDialog::getText(this, "FTPS credentials",
                                                "Password:", QLineEdit::Password, QString(), &okP);
        if (!okP || p.isEmpty()) return false;

        QSettings w(m_configPath, QSettings::IniFormat);
#if QT_VERSION < QT_VERSION_CHECK(6,0,0)
        w.setIniCodec("UTF-8");
#endif
        w.beginGroup("ftps");
        w.setValue("user", u.trimmed());
        w.setValue("password", p);
        w.endGroup();
        w.sync();

        err.clear();
        return SecureConfigLoader::load(m_configPath, m_cfg, &err);
    }

    // Any other config error → fail
    QMessageBox::critical(this, "Config error", err);
    return false;
}

// Show modal message box with success/error icon
void MainWindow::showResultBox(bool ok, const QString& text)
{
    QMessageBox box(this);
    box.setWindowTitle(ok ? "Success" : "Failure");
    box.setText(text);

    const QString iconPath = ok ? appPath("res/success.png")
                                : appPath("res/failure.png");

    qDebug() << "iconPath =" << iconPath
             << "exists?" << QFileInfo(iconPath).exists();

    QPixmap px(iconPath);
    if (!px.isNull()) {
        box.setIconPixmap(px.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        box.setIcon(ok ? QMessageBox::Information : QMessageBox::Critical);
    }
    box.exec();
}

// Setup IPs, labels and buttons for each device
void MainWindow::setupDevices()
{
    devices = {
        {"192.168.144.75",  "75",  ui->labelConnectionStatus75,  ui->Update75 },
        {"192.168.144.100", "100", ui->labelConnectionStatus100, ui->Update100},
        {"192.168.144.125", "125", ui->labelConnectionStatus125, ui->Update125},
        {"192.168.144.185", "185", ui->labelConnectionStatus185, ui->Update185}
    };
}

// Simple TCP ping to port 22
bool MainWindow::isHostReachable(const QString& ip, quint16 port, int timeout)
{
    QTcpSocket socket;
    socket.connectToHost(ip, port);
    return socket.waitForConnected(timeout);
}

// Ping all devices in parallel using QtConcurrent
void MainWindow::pingAllDevices()
{
    for (const auto& device : devices)
    {
        if (updatingDevices.contains(device.ip)) continue;
        QtConcurrent::run([=]() {
            bool isReachable = isHostReachable(device.ip, 22, 1000);
            QMetaObject::invokeMethod(this, [=]() {
                UI_DevicesReachability(device, isReachable);
            }, Qt::QueuedConnection);
        });
    }
}

// Update label and button based on ping result
void MainWindow::UI_DevicesReachability(const DeviceInfo& device, bool isReachable)
{
    // badge styles (green/online, red/offline)
    static const char* kStyleBadgeOnline =
        "background-color: rgb(230,245,234);"
        "color: rgb(11,122,52);"
        "border: 1px solid rgb(191,230,200);"
        "border-radius: 6px;"
        "padding: 2px 6px;";

    static const char* kStyleBadgeOffline =
        "background-color: rgb(253,236,234);"
        "color: rgb(179,38,30);"
        "border-color: rgba(255,107,107,0.35);"
        "border: 1px solid rgb(245,194,192);"
        "border-radius: 6px;"
        "padding: 2px 6px;";

    if (isReachable) {
        device.connectionLabel->setText("Connected");
        device.connectionLabel->setStyleSheet(kStyleBadgeOnline);
        device.updateButton->setEnabled(true);
    } else {
        device.connectionLabel->setText("Not Connected");
        device.connectionLabel->setStyleSheet(kStyleBadgeOffline);
        device.updateButton->setEnabled(false);
    }
}

// Rebuild "status · elapsed" text and push to label.
void MainWindow::refreshStatus()
{
    // show speed if known, otherwise base status
    const QString base = m_lastSpeed.isEmpty() ? m_progressBase : m_lastSpeed;
    QString t = base;
    if (m_dlTimer.isValid())
        t += QString("  ·  elapsed %1s").arg(m_dlTimer.elapsed() / 1000);
    ui->progressLabel->setText(t);
}

// Update base status and refresh label.
void MainWindow::setStatus(const QString& s, bool clearSpeed, bool stopElapsed)
{
    if (clearSpeed) m_lastSpeed.clear();
    if (stopElapsed) m_dlTimer.invalidate();
    m_progressBase = s;
    refreshStatus();
}

// Wire WinSCP process I/O and lifecycle to our UI/state.
void MainWindow::hookWinScpProcess(QProcess* p)
{
    connect(p, &QProcess::readyRead, this, [this, p]{
        //m_winscpStall.start(30000);

        // read and accumulate mixed stdout/stderr
        m_winscpBuf += p->readAll();

        QByteArray norm = m_winscpBuf;
        for (int i = 0; i < norm.size(); ++i)
            if (norm[i] == '\r') norm[i] = '\n';

        int lastNL = norm.lastIndexOf('\n');

        if (lastNL < 0)
        {
            QStringList lines{ QString::fromLocal8Bit(norm).trimmed() };
            parseWinScpLines(lines);
            return;
        }

        QByteArray completed = norm.left(lastNL + 1);
        m_winscpBuf = norm.mid(lastNL + 1);

        QStringList lines;
        lines.reserve(64);
        int start = 0;
        for (int i = 0; i <= completed.size(); ++i)
        {
            if (i == completed.size() || completed[i] == '\n')
            {
                QByteArray slice = completed.mid(start, i - start);
                start = i + 1;
                QString s = QString::fromLocal8Bit(slice).trimmed();
                if (!s.isEmpty()) lines << s;
            }
        }
        parseWinScpLines(lines);
    });

    connect(p, QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this,p](int code, QProcess::ExitStatus st){
                m_winscpStall.stop();
                const bool netTimeout = m_wasNetTimeout;
                m_wasNetTimeout = false;

                if (!m_tempScriptPath.isEmpty())
                {
                    QFile::remove(m_tempScriptPath);
                    m_tempScriptPath.clear();
                }

                m_winscpProc = nullptr;

                ui->DownloadFirmware->setEnabled(true);
                ui->cancelDownload->setEnabled(false);
                ui->progressBar->setRange(0, 1);
                ui->progressBar->setValue(0);

                m_winscpBuf.clear();
                m_lastUiTick.invalidate();
                m_lastSpeed.clear();

                const bool ok = (st == QProcess::NormalExit && code == 0);
                if (m_userCancelled)
                {
                    setStatus("Cancelled", /*clearSpeed*/true, /*stopElapsed*/true);
                    m_userCancelled = false;
                    emit downloadFinished(false, "Cancelled!");
                }
                else if (ok)
                {
                    setStatus("Done", /*clearSpeed*/true, /*stopElapsed*/true);
                    emit downloadFinished(true, "Firmware successfully downloaded!");
                    updateWfbVersions();
                } else if(netTimeout) {
                    setStatus("Network timeout", /*clearSpeed*/true, /*stopElapsed*/true);
                    emit downloadFinished(false, "Error! Network timeout (no progress).");}
                else
                {
                    // const QString out = QString::fromUtf8(p->readAll());
                    // qDebug() << "FTPS download via WinSCP FAILED. Output:\n" << out
                    //          << "\nSee log:" << QDir::toNativeSeparators(m_logPath);
                    setStatus("Failed", /*clearSpeed*/true, /*stopElapsed*/true);
                    emit downloadFinished(false, "Error! Firmware was not downloaded (WinSCP).");
                }
                p->deleteLater();
            });

    connect(p, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e){
        m_winscpStall.stop();
        if (e == QProcess::FailedToStart)
        {
            setStatus("WinSCP not found", /*clearSpeed*/true, /*stopElapsed*/true);
            showResultBox(false, "WinSCP not found or failed to start");
            ui->DownloadFirmware->setEnabled(true);
            ui->cancelDownload->setEnabled(false);
        }
    });
}

// Parse WinSCP output lines: detect phase/speed, tick UI, feed stall watchdog.
void MainWindow::parseWinScpLines(const QStringList& lines)
{
    if (m_userCancelled) return;

    static QRegularExpression reSpeed(
        R"((\d+(?:[.,]\d+)?)\s*(?:[KMGT]?i?B|B)?/s)",
        QRegularExpression::CaseInsensitiveOption);

    bool anySpeedSeen = false;

    for (const QString& ln : lines) {
        if (ln.contains("Connecting to", Qt::CaseInsensitive)) {
            setStatus("Connecting...", /*clearSpeed=*/true, /*stopElapsed=*/false);
        } else if (ln.contains("TLS connection established", Qt::CaseInsensitive)) {
            setStatus("Logging in...", /*clearSpeed=*/true, /*stopElapsed=*/false);
            m_winscpStall.start(15000);
        } else if (ln.contains("Session started", Qt::CaseInsensitive)) {
            setStatus("Listing...", /*clearSpeed=*/true, /*stopElapsed=*/false);
            m_winscpStall.start(15000);
        }

        auto ms = reSpeed.match(ln);
        if (ms.hasMatch()) {
            QString token = ms.captured(0);
            token.replace(',', '.');
            token = token.simplified().trimmed();
            m_lastSpeed = token;
            anySpeedSeen = true;
            m_winscpStall.start(15000);
        }
    }

    //if (anySpeedSeen) m_winscpStall.start(15000);

    if (!m_lastUiTick.isValid())
        m_lastUiTick.start();

    if (anySpeedSeen || m_lastUiTick.hasExpired(150)) {
        m_lastUiTick.restart();
        refreshStatus();
    }
}

void MainWindow::onDownloadFirmwareClicked()
{
    // Local destination dir from INI (already created in ctor)
    QString localDir = QDir::toNativeSeparators(firmwareBasePath);
    if (localDir.endsWith('\\')) localDir.chop(1);
    if (!QDir().mkpath(localDir)) {
        showResultBox(false, "Cannot create local dir: " + localDir);
        return;
    }

    QString host  = m_cfg.ftpsHost;
    int     port  = m_cfg.ftpsPort;
    QString rpath = m_cfg.ftpsPath;
    QString user  = m_cfg.ftpUser;
    QString pass  = m_cfg.ftpPassword;
    QString fp    = m_cfg.ftpsFingerprint;

    //Override for FirmwareUrl
    //example: ftps://firmwareuser:orangepi@127.0.0.1:21/main/#fp=fingerprint
    if (!m_overrideUrl.isEmpty()) {
        QString urlText = m_overrideUrl.trimmed();
        if (urlText.startsWith('"') && urlText.endsWith('"') && urlText.size() >= 2)
            urlText = urlText.mid(1, urlText.size() - 2);
        if (!urlText.contains("://"))
            urlText.prepend("ftps://");

        QUrl u(urlText);
        if (!u.isValid() || u.host().isEmpty()) {
            showResultBox(false, "Invalid override FTPS URL.");
            return;
        }

        // host/port/path
        host = u.host();
        port = (u.port() > 0 ? u.port() : 21);

        QString pth = u.path();
        if (pth.isEmpty() || !pth.startsWith('/')) pth.prepend('/');
        if (!pth.endsWith('/')) pth.append('/');
        rpath = pth;

        // user/pass:
        QUrlQuery q(u);
        QString uUser = u.userName();
        QString uPass = u.password();
        if (uUser.isEmpty()) uUser = q.queryItemValue("u");
        if (uPass.isEmpty()) uPass = q.queryItemValue("p");
        if (!uUser.isEmpty()) user = uUser;
        if (!uPass.isEmpty()) pass = uPass;

        // fingerprint:
        const QString frag = u.fragment();
        if (frag.startsWith("fp=", Qt::CaseInsensitive)) {
            const QString cand = frag.mid(3).trimmed();
            if (!cand.isEmpty()) fp = cand;
        }
    }

    // WinSCP path from INI (strict). If you want PATH fallback, add it back.
    QString winscp = SecureConfigLoader::resolveAppRelative(m_cfg.winscpPath);
    if (!QFileInfo::exists(winscp)) {
        showResultBox(false, "WinSCP path from INI not found:\n" + winscp);
        return;
    }

    const QString userEnc = QString::fromUtf8(QUrl::toPercentEncoding(user));
    const QString passEnc = QString::fromUtf8(QUrl::toPercentEncoding(pass));

    // const QString openLine = QString(
    //                              "open ftpes://%1:%2@%3:%4/ -certificate=\"%5\" -rawsettings ProxyPort=0 -timeout=30")
    //                              .arg(m_cfg.ftpUser, m_cfg.ftpPassword, host)
    //                              .arg(port)
    //                              .arg(m_cfg.ftpsFingerprint);

    const QString openLine = QString(
                                 "open ftpes://%1:%2@%3:%4/ -certificate=\"%5\" -rawsettings ProxyPort=0 -timeout=30"
                                 ).arg(userEnc, passEnc, host).arg(port).arg(fp);

    QTemporaryFile tf(QDir::toNativeSeparators(QDir::tempPath()) + "/winscp_XXXXXX.txt");
    tf.setAutoRemove(false);
    if (!tf.open()) {
        showResultBox(false, "Cannot create temp script file");
        return;
    }
    {
        QTextStream ts(&tf);
#if QT_VERSION >= QT_VERSION_CHECK(6,0,0)
        ts.setEncoding(QStringConverter::Utf8);
#else
        ts.setCodec("UTF-8");
#endif
        ts << "option batch abort\n";
        ts << "option confirm off\n";
        ts << "option transfer binary\n";
        ts << openLine << "\n";
        ts << "cd \""  << rpath << "\"\n";
        ts << "lcd \"" << localDir    << "\"\n";
        ts << "get -filemask=|.DS_Store -preservetime -resume *\n";
        ts << "exit\n";
        ts.flush();
    }
    tf.close();
    m_tempScriptPath = tf.fileName();
    m_logPath = appPath("WinSCP.log");

    QStringList args;
    args << ("/log=" + m_logPath)
         << "/ini=nul"
         << ("/script=" + m_tempScriptPath);

    QProcess *p = new QProcess(this);
    p->setProcessChannelMode(QProcess::MergedChannels);

    m_winscpProc = p;
    m_winscpBuf.clear();
    m_dlTimer.start();
    m_lastUiTick.invalidate();
    m_lastSpeed.clear();

    ui->DownloadFirmware->setEnabled(false);
    ui->cancelDownload->setEnabled(true);
    ui->progressBar->setRange(0, 0);
    setStatus("Connecting...", /*clearSpeed=*/true, /*stopElapsed=*/false);

    m_userCancelled = false;
    m_wasNetTimeout = false;

    hookWinScpProcess(p);
    p->start(winscp, args);

    m_winscpStall.start(40000);
}

// Parse downloaded firmware versions from config files
void MainWindow::updateWfbVersions()
{
    struct Device {
        QString folder;
        QLabel* versionLabel;
    };

    QVector<Device> devices = {
        {"75", ui->WfbVersion75},
        {"100", ui->WfbVersion100},
        {"125", ui->WfbVersion125},
        {"185", ui->WfbVersion185}
    };

    for (const auto& device : devices)
    {
        QString cfgPath = firmwareBasePath + device.folder + "/wfb_server/wfb_server.cfg";
        QFile file(cfgPath);

        if (!file.exists()) {
            device.versionLabel->setText("Loaded Firmware: ---");
            continue;
        }

        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            device.versionLabel->setText("Loaded Firmware: ---");
            continue;
        }

        QTextStream in(&file);
        QString versionLine = in.readLine().trimmed();
        file.close();

        static const QRegularExpression regex(R"#(#wfb_server\s+v(\d+\.\d+\.\d+))#");
        QRegularExpressionMatch match = regex.match(versionLine);

        if (match.hasMatch()) {
            QString version = match.captured(1);
            device.versionLabel->setText("Loaded Firmware: " + version);
        } else {
            device.versionLabel->setText("Loaded Firmware: ---");
        }
    }
}

// Launch update process for selected device
void MainWindow::startFirmwareUpdate(const QString& ip, const QString& folder)
{
    updatingDevices.insert(ip);
    for (const auto& d : devices)
        if (d.ip == ip) d.updateButton->setEnabled(false);

    FirmwareUpdater *updater = new FirmwareUpdater(
        this,
        m_cfg.sshUser, m_cfg.sshPassword, ip,
        SecureConfigLoader::resolveAppRelative(m_cfg.plinkPath),
        SecureConfigLoader::resolveAppRelative(m_cfg.pscpPath),
        SecureConfigLoader::resolveAppRelative(m_cfg.dataDir)
        );

    connect(updater, &FirmwareUpdater::updateFinished, this, [=](bool success, const QString& message){
        //QMessageBox::information(this, success ? "Success" : "Error", message);
        showResultBox(success, message);
        updatingDevices.remove(ip);
        updater->deleteLater();
    });

    updater->startUpdate(folder);
}

// Per-device button handlers
void MainWindow::updateFirmware75()  { startFirmwareUpdate("192.168.144.75",  "75"); }
void MainWindow::updateFirmware100() { startFirmwareUpdate("192.168.144.100", "100"); }
void MainWindow::updateFirmware125() { startFirmwareUpdate("192.168.144.125", "125"); }
void MainWindow::updateFirmware185() { startFirmwareUpdate("192.168.144.185", "185"); }

// Opens file dialog and sends selected file via MavlinkFileSender
void MainWindow::onSendFileClicked()
{
    QString filePath = QFileDialog::getOpenFileName(this, "Select file to send");
    if (filePath.isEmpty()) return;

    ui->sendFile->setEnabled(false);
    fileSender->sendFile(filePath);
}
