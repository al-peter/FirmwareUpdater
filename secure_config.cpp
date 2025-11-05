#include "secure_config.h"
#include <QSettings>
#include <QFileInfo>
#include <QDir>
#include <QCoreApplication>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

static QString normRemotePath(QString p) {
    p = p.trimmed();
    if (p.isEmpty() || !p.startsWith('/')) p.prepend('/');
    if (!p.endsWith('/')) p.append('/');
    return p;
}

#ifdef Q_OS_WIN
static QByteArray dpapiProtect(const QByteArray& plain, const QByteArray& entropy, QString* err){
    DATA_BLOB in{DWORD(plain.size()), (BYTE*)plain.data()};
    DATA_BLOB ent{DWORD(entropy.size()), (BYTE*)entropy.data()};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"", entropy.isEmpty()?nullptr:&ent, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) { if (err) *err="CryptProtectData failed"; return {}; }
    QByteArray blob((char*)out.pbData, int(out.cbData)); LocalFree(out.pbData); return blob;
}
static QByteArray dpapiUnprotect(const QByteArray& blob, const QByteArray& entropy, QString* err){
    DATA_BLOB in{DWORD(blob.size()), (BYTE*)blob.data()};
    DATA_BLOB ent{DWORD(entropy.size()), (BYTE*)entropy.data()};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, entropy.isEmpty()?nullptr:&ent, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out)) { if (err) *err="CryptUnprotectData failed"; return {}; }
    QByteArray plain((char*)out.pbData, int(out.cbData)); LocalFree(out.pbData); return plain;
}
#endif

bool SecureConfigLoader::load(const QString& iniPath, SecureConfig& out, QString* err){
    QSettings ini(iniPath, QSettings::IniFormat);
#if QT_VERSION < QT_VERSION_CHECK(6,0,0)
    ini.setIniCodec("UTF-8");
#endif

    // ---- [app] (required) ----
    ini.beginGroup("app");
    out.dataDir    = ini.value("data_dir").toString().trimmed();
    out.plinkPath  = ini.value("plink_path").toString().trimmed();
    out.pscpPath   = ini.value("pscp_path").toString().trimmed();
    out.winscpPath = ini.value("winscp_path").toString().trimmed();
    ini.endGroup();

    if (out.dataDir.isEmpty() || out.plinkPath.isEmpty() ||
        out.pscpPath.isEmpty() || out.winscpPath.isEmpty()){
        if (err) *err = "Missing [app] keys: data_dir, plink_path, pscp_path, winscp_path";
        return false;
    }

    // ---- [ssh] (required) ----
    ini.beginGroup("ssh");
    out.sshUser     = ini.value("user").toString().trimmed();
    out.sshPassword = ini.value("password").toString();
    ini.endGroup();

    if (out.sshUser.isEmpty() || out.sshPassword.isEmpty()){
        if (err) *err = "Missing [ssh] user/password";
        return false;
    }

    // ---- [ftps] (required) ----
    ini.beginGroup("ftps");
    out.ftpsHost        = ini.value("host").toString().trimmed();
    out.ftpsPort        = ini.value("port").toInt();
    out.ftpsPath        = normRemotePath(ini.value("remote_path").toString());
    out.ftpsFingerprint = ini.value("fingerprint").toString().trimmed();
    const QString userPlain = ini.value("user").toString();
    const QString passPlain = ini.value("password").toString();
    //const QByteArray userEncB64 = ini.value("user_enc").toString().toUtf8();
    //const QByteArray passEncB64 = ini.value("pass_enc").toString().toUtf8();
    const QByteArray userEncB64 = ini.value("user_enc").toByteArray();
    const QByteArray passEncB64 = ini.value("pass_enc").toByteArray();
    ini.endGroup();

    if (out.ftpsHost.isEmpty() || out.ftpsPort <= 0 ||
        out.ftpsFingerprint.isEmpty() || out.ftpsPath.isEmpty()){
        if (err) *err = "Missing [ftps] host/port/remote_path/fingerprint";
        return false;
    }

#ifdef Q_OS_WIN
    const QByteArray entropy = out.ftpsFingerprint.toUtf8();
#endif

    // Encrypted creds present → decrypt, else first run → encrypt & scrub plaintext
    if (!userEncB64.isEmpty() && !passEncB64.isEmpty()){
#ifdef Q_OS_WIN
        QString e1,e2;
        QByteArray u = dpapiUnprotect(QByteArray::fromBase64(userEncB64), entropy, &e1);
        QByteArray p = dpapiUnprotect(QByteArray::fromBase64(passEncB64), entropy, &e2);
        if (u.isEmpty() || p.isEmpty()){ if (err) *err=QString("DPAPI decrypt failed (%1 / %2)").arg(e1,e2); return false; }
        out.ftpUser = QString::fromUtf8(u);
        out.ftpPassword = QString::fromUtf8(p);
#else
        if (err) *err="Encrypted FTPS creds present, but DPAPI not available on this OS";
        return false;
#endif
    } else {
        out.ftpUser = userPlain.trimmed();
        out.ftpPassword = passPlain;
        if (out.ftpUser.isEmpty() || out.ftpPassword.isEmpty()){
            if (err) *err="Missing [ftps] user/password (no encrypted creds yet)";
            return false;
        }
#ifdef Q_OS_WIN
        QString e1,e2;
        QByteArray uEnc = dpapiProtect(out.ftpUser.toUtf8(), entropy, &e1);
        QByteArray pEnc = dpapiProtect(out.ftpPassword.toUtf8(), entropy, &e2);
        if (!uEnc.isEmpty() && !pEnc.isEmpty()){
            QSettings w(iniPath, QSettings::IniFormat);
#if QT_VERSION < QT_VERSION_CHECK(6,0,0)
            w.setIniCodec("UTF-8");
#endif
            w.beginGroup("ftps");
            w.setValue("user_enc", uEnc.toBase64());
            w.setValue("pass_enc", pEnc.toBase64());
            w.remove("user");
            w.remove("password");
            w.endGroup();
            w.sync();
        } else {
            if (err) *err=QString("DPAPI encrypt failed (%1 / %2)").arg(e1,e2);
            return false;
        }
#endif
    }

    // Ensure data dir exists
    QDir().mkpath(SecureConfigLoader::resolveAppRelative(out.dataDir));
    return true;
}

QString SecureConfigLoader::resolveAppRelative(const QString& maybeRel){
    QFileInfo fi(maybeRel);
    if (fi.isAbsolute()) return fi.absoluteFilePath();
    return QDir(QCoreApplication::applicationDirPath()).filePath(maybeRel);
}
