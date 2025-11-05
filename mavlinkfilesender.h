#ifndef MAVLINKFILESENDER_H
#define MAVLINKFILESENDER_H

#include <QObject>
#include <QHostAddress>
#include <QFile>
#include <QElapsedTimer>
#include <QTimer>

class QUdpSocket;

class MavlinkFileSender : public QObject
{
    Q_OBJECT
public:
    explicit MavlinkFileSender(QObject *parent = nullptr);

    void setListenPort(quint16 p);
    void setDefaultTargetPort(quint16 p)     { defaultTargetPort = p; }
    void setAutoTargetFromHeartbeats(bool on){ autoTarget = on; }
    void setHeartbeatTimeoutMs(int ms)       { hbTimeoutMs = ms; }

    void setTarget(const QString& ip, quint16 port);
    void sendFile(const QString& localFilePath);

signals:
    void fileSent(bool success, const QString& message);
    void targetChanged(const QString& ip, quint16 port);
    void targetLost();

private slots:
    void onSocketReadyRead();
    void onAckTimeout();

private:
    enum : quint8 {
        OpTerminateSession = 1,
        OpCreateFile       = 6,
        OpWriteFile        = 7,
        OpAck              = 128,
        OpNak              = 129,
        OpInvalid          = 0xFF
    };
    quint8 lastOpcodeSent = OpInvalid;

private:
    QUdpSocket*   udpSocket = nullptr;
    quint16       listenPort = 14551;
    quint16       defaultTargetPort = 14550;
    bool          autoTarget = true;
    QHostAddress  targetAddr;
    quint16       targetPort = 0;
    bool          busy = false;

    QElapsedTimer lastHeartbeat;
    QTimer        hbTimer;
    int           hbTimeoutMs = 3000;

    QFile         file;
    quint8        session = 0;
    qint64        bytesSent = 0;
    static constexpr qint64 chunkSize = 233;

    QTimer        ackTimeoutTimer;
    QByteArray    lastSentPacket;
    static constexpr int maxRetries = 5;
    int           retryCount = 0;
    bool          completed      = false;

private:
    void rebind();
    void checkHeartbeatTimeout();
    void clearTarget();
    void resendLastPacket();
    void sendCreateFile();
    void sendNextChunk();
    void sendTerminateSession();
    void handleAck();
    void handleNak();
};
#endif // MAVLINKFILESENDER_H
