#pragma once
#include <QString>

struct SecureConfig {
    // [app] — required
    QString dataDir;
    QString plinkPath;
    QString pscpPath;
    QString winscpPath;

    // [ssh] — required
    QString sshUser;
    QString sshPassword;

    // [ftps] — required
    QString ftpsHost;
    int     ftpsPort = 0;
    QString ftpsPath;
    QString ftpsFingerprint;   // WinSCP =certificate=
    QString ftpUser;           // decrypted (DPAPI)
    QString ftpPassword;       // decrypted (DPAPI)
};

class SecureConfigLoader {
public:
    static bool load(const QString& iniPath, SecureConfig& out, QString* err = nullptr);
    static QString resolveAppRelative(const QString& maybeRel);
};
