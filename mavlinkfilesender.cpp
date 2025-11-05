#include "mavlinkfilesender.h"
#include <QUdpSocket>
#include <QFileInfo>
#include <QDebug>
#include <QtGlobal>
#include <cstring>
#include <mavlink.h>

MavlinkFileSender::MavlinkFileSender(QObject *parent)
    : QObject(parent)
{
    udpSocket = new QUdpSocket(this);
    //rebind();

    ackTimeoutTimer.setSingleShot(true);
    hbTimer.setInterval(250);

    connect(udpSocket, &QUdpSocket::readyRead, this, &MavlinkFileSender::onSocketReadyRead);
    connect(&ackTimeoutTimer, &QTimer::timeout, this, &MavlinkFileSender::onAckTimeout);
    connect(&hbTimer, &QTimer::timeout, this, &MavlinkFileSender::checkHeartbeatTimeout);

    hbTimer.start();
}

void MavlinkFileSender::rebind()
{
    if (udpSocket->state() == QAbstractSocket::BoundState)
        udpSocket->close();

    bool ok = udpSocket->bind(QHostAddress::AnyIPv4, listenPort,
                              QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    qDebug() << "MAVLink bind @" << listenPort << (ok ? "OK" : "FAILED")
             << "localPort=" << udpSocket->localPort();
}

void MavlinkFileSender::setListenPort(quint16 p)
{
    if (listenPort == p &&
        udpSocket->state() == QAbstractSocket::BoundState &&
        udpSocket->localPort() == p) {
        return;
    }

    listenPort = p;
    rebind();
}

void MavlinkFileSender::checkHeartbeatTimeout()
{
    if (!autoTarget || busy) return;

    if (!lastHeartbeat.isValid()) return;

    if (lastHeartbeat.elapsed() > hbTimeoutMs) {
        clearTarget();
    }
}

void MavlinkFileSender::clearTarget()
{
    if (!targetAddr.isNull() || targetPort != 0) {
        targetAddr = QHostAddress();
        targetPort = 0;
        emit targetLost();
        emit targetChanged(QString(), 0);
        qDebug() << "MAVLink target cleared (HB timeout)";
    }
}

void MavlinkFileSender::setTarget(const QString &ip, quint16 port)
{
    targetAddr = QHostAddress(ip);
    targetPort = port;
    emit targetChanged(targetAddr.toString(), targetPort);
}

void MavlinkFileSender::sendFile(const QString &localFilePath)
{
    if (busy) {
        emit fileSent(false, "Transfer already in progress.");
        return;
    }

    if (autoTarget && (targetAddr.isNull() || targetPort == 0)) {
        emit fileSent(false, "No MAVLink target yet (waiting for HEARTBEAT).");
        return;
    }

    if (file.isOpen()) file.close();
    file.setFileName(localFilePath);
    if (!file.open(QIODevice::ReadOnly)) {
        emit fileSent(false, "Cannot open file: " + localFilePath);
        return;
    }

    bytesSent = 0;
    session = 0;
    retryCount = 0;
    busy = true;
    completed = false;
    lastOpcodeSent = OpInvalid;
    lastSentPacket.clear();

    sendCreateFile();
}

void MavlinkFileSender::sendCreateFile()
{
    mavlink_message_t message{};
    mavlink_file_transfer_protocol_t ftp_pkt{};
    memset(&ftp_pkt, 0, sizeof(ftp_pkt));

    ftp_pkt.target_network = 0;
    ftp_pkt.target_system = 1;
    ftp_pkt.target_component = 25;

    ftp_pkt.payload[0] = OpCreateFile;
    ftp_pkt.payload[1] = session;

    QByteArray name = QFileInfo(file.fileName()).fileName().toUtf8();
    int nameLen = qMin(name.size(), 239 - 2); // leave 2 bytes for OpCode and Session
    memcpy(&ftp_pkt.payload[2], name.constData(), nameLen);

    mavlink_msg_file_transfer_protocol_encode(1, 1, &message, &ftp_pkt);

    uint8_t buffer[MAVLINK_MAX_PACKET_LEN];
    uint16_t len = mavlink_msg_to_send_buffer(buffer, &message);
    lastSentPacket = QByteArray(reinterpret_cast<char*>(buffer), len);
    lastOpcodeSent = OpCreateFile;

    udpSocket->writeDatagram(lastSentPacket, targetAddr, targetPort);
    ackTimeoutTimer.start(1000);

    qDebug() << "CreateFile sent to" << targetAddr.toString() << targetPort << "name" << name;
}

void MavlinkFileSender::sendNextChunk()
{
    if (!file.isOpen()) {
        emit fileSent(false, "File not open");
        return;
    }

    if (file.atEnd()) {
        // send TerminateSession
        sendTerminateSession();
        return;
    }

    QByteArray chunk = file.read(chunkSize);

    mavlink_message_t message{};
    mavlink_file_transfer_protocol_t ftp_pkt{};
    memset(&ftp_pkt, 0, sizeof(ftp_pkt));

    ftp_pkt.target_network = 0;
    ftp_pkt.target_system = 1;
    ftp_pkt.target_component = 25;

    ftp_pkt.payload[0] = OpWriteFile;
    ftp_pkt.payload[1] = session;

    // write 4-byte offset (little-endian)
    ftp_pkt.payload[2] = (bytesSent & 0xFF);
    ftp_pkt.payload[3] = ((bytesSent >> 8) & 0xFF);
    ftp_pkt.payload[4] = ((bytesSent >> 16) & 0xFF);
    ftp_pkt.payload[5] = ((bytesSent >> 24) & 0xFF);

    int copyLen = qMin(chunk.size(), 239 - 6);
    memcpy(&ftp_pkt.payload[6], chunk.constData(), copyLen);

    mavlink_msg_file_transfer_protocol_encode(1, 1, &message, &ftp_pkt);

    uint8_t buffer[MAVLINK_MAX_PACKET_LEN];
    uint16_t len = mavlink_msg_to_send_buffer(buffer, &message);

    lastSentPacket = QByteArray(reinterpret_cast<char*>(buffer), len);
    lastOpcodeSent = OpWriteFile;

    udpSocket->writeDatagram(lastSentPacket, targetAddr, targetPort);
    ackTimeoutTimer.start(1000);

    qDebug() << "WriteFile offset" << bytesSent << "size" << copyLen;
    bytesSent += copyLen;
}

void MavlinkFileSender::sendTerminateSession()
{
    mavlink_message_t message{};
    mavlink_file_transfer_protocol_t ftp_pkt{};
    memset(&ftp_pkt, 0, sizeof(ftp_pkt));

    ftp_pkt.target_network = 0;
    ftp_pkt.target_system = 1;
    ftp_pkt.target_component = 25;

    ftp_pkt.payload[0] = OpTerminateSession;
    ftp_pkt.payload[1] = session;

    mavlink_msg_file_transfer_protocol_encode(1, 1, &message, &ftp_pkt);

    uint8_t buffer[MAVLINK_MAX_PACKET_LEN];
    uint16_t len = mavlink_msg_to_send_buffer(buffer, &message);

    lastSentPacket = QByteArray(reinterpret_cast<char*>(buffer), len);
    lastOpcodeSent = OpTerminateSession;

    udpSocket->writeDatagram(lastSentPacket, targetAddr, targetPort);
    ackTimeoutTimer.start(1000);

    qDebug() << "TerminateSession sent";
}

void MavlinkFileSender::onSocketReadyRead()
{
    while (udpSocket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(int(udpSocket->pendingDatagramSize()));
        QHostAddress senderAddr; quint16 senderPort = 0;
        udpSocket->readDatagram(datagram.data(), datagram.size(), &senderAddr, &senderPort);

        mavlink_message_t msg;
        mavlink_status_t status;

        for (int i = 0; i < datagram.size(); ++i) {
            if (mavlink_parse_char(MAVLINK_COMM_0, static_cast<uint8_t>(datagram[i]), &msg, &status)) {

                // 0 — HEARTBEAT
                if (msg.msgid == MAVLINK_MSG_ID_HEARTBEAT) {
                    lastHeartbeat.start();
                    if (autoTarget && !busy) {
                        targetAddr = senderAddr;
                        targetPort = (defaultTargetPort ? defaultTargetPort : senderPort);
                        emit targetChanged(targetAddr.toString(), targetPort);
                        qDebug() << "Heartbeat from" << senderAddr.toString()
                                 << "-> target set to" << targetAddr.toString() << targetPort;
                    }
                }

                // FTP
                if (msg.msgid == MAVLINK_MSG_ID_FILE_TRANSFER_PROTOCOL) {
                    mavlink_file_transfer_protocol_t ftp;
                    mavlink_msg_file_transfer_protocol_decode(&msg, &ftp);
                    const uint8_t opcode = ftp.payload[0];
                    if (opcode == OpAck) {            // ACK
                        if (busy && !completed)
                            handleAck();
                    } else if (opcode == OpNak) {     // NAK
                        if (busy && !completed)
                            handleNak();
                    }
                }
            }
        }
    }
}

void MavlinkFileSender::onAckTimeout()
{
    if (completed || lastSentPacket.isEmpty()) return;

    if (++retryCount > maxRetries) {
        ackTimeoutTimer.stop();
        file.close();
        busy = false;
        completed = false;
        lastSentPacket.clear();
        lastOpcodeSent = OpInvalid;
        emit fileSent(false, "No ACK received. Giving up.");
        return;
    }

    qDebug() << "ACK timeout. Retrying last packet. Attempt" << retryCount;
    resendLastPacket();
}

void MavlinkFileSender::resendLastPacket()
{
    udpSocket->writeDatagram(lastSentPacket, targetAddr, targetPort);
    ackTimeoutTimer.start(1000);
}

void MavlinkFileSender::handleAck()
{
    if (!busy || completed) return;

    ackTimeoutTimer.stop();
    retryCount = 0;

    if (lastOpcodeSent == OpCreateFile) {
        qDebug() << "ACK for CreateFile received.\n";
        sendNextChunk();
    } else if (lastOpcodeSent == OpWriteFile) {
        qDebug() << "ACK for WriteFile chunk.\n";
        sendNextChunk();
    } else if (lastOpcodeSent == OpTerminateSession) {
        qDebug() << "ACK for TerminateSession. Transfer complete.\n";
        file.close();
        busy = false;
        completed = true;
        lastOpcodeSent = OpInvalid;
        lastSentPacket.clear();
        emit fileSent(true, "File sent successfully.");
    }
}

void MavlinkFileSender::handleNak()
{
    qDebug() << "NAK received. Retrying.";
    onAckTimeout();
}
