#include "mainwindow.h"
#include "secure_config.h"
#include <QDir>
#include <QMessageBox>
#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    a.setApplicationName("FIRMWARE UPDATER");
    QIcon appIcon(QCoreApplication::applicationDirPath() + "/res/maintenance.ico");
    a.setWindowIcon(appIcon);

    SecureConfig cfg;
    QString err;
    if (!SecureConfigLoader::load(QDir(QCoreApplication::applicationDirPath()).filePath("config.ini"), cfg, &err)) {
        QMessageBox::critical(nullptr, "Config error", "Cannot load config.ini:\n" + err);
        return 1;
    }

    MainWindow w;
    w.setConfig(cfg);
    w.show();
    return a.exec();
}
