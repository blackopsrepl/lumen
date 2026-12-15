// The frame stream: the daemon renders the active session and sends JPEG frames
// to whoever is watching.
//
// Rendering is driven by subscription, not by a timer: with no viewer attached
// the daemon still keeps the compositor's frame callbacks flowing (so clients
// stay interactive) but does not encode anything. That is what makes a windowless
// daemon cheap as well as correct.
//
// The stream carries more than frames. Every message is framed the same way —
// a one-byte type, a four-byte big-endian length, then the payload — so the
// viewer can find boundaries on a byte stream and tell a frame from an activity
// event. Frames (TypeFrame) are JPEG; events (TypeEvent) are one compact JSON
// object describing what an agent just did to the session, which the viewer
// renders as the activity overlay. Daemon and viewer ship together, so the
// framing has no version negotiation: an old viewer against a new daemon would
// misread the type byte as a length, and both binaries always install as one.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QtGlobal>

class LumenCompositor;
class QLocalServer;
class QLocalSocket;

class FrameStream : public QObject {
    Q_OBJECT

  public:
    /// Message types. One byte before the length prefix.
    static constexpr quint8 TypeFrame = 0x01;
    static constexpr quint8 TypeEvent = 0x02;

    explicit FrameStream(LumenCompositor* compositor, QObject* parent = nullptr);
    ~FrameStream() override;

    /// Listen for viewers on `path`. Returns false when it is already taken.
    bool listen(const QString& path);
    QString path() const { return m_path; }

    /// Which session a viewer is watching.
    void subscribe(QLocalSocket* viewer, const QString& session);

    /// An agent just acted on `session`; tell the viewers watching it.
    ///
    /// The session's name is stamped into the event before it goes out, so a
    /// viewer that switched sessions in the same instant can drop an event that
    /// no longer answers what it is looking at.
    void publishEvent(const QString& session, const QJsonObject& event);

  private:
    void pump();
    void send(QLocalSocket* viewer, quint8 type, const QByteArray& payload);

    LumenCompositor* m_compositor;
    QLocalServer* m_server = nullptr;
    QString m_path;
    /// The session each viewer is watching.
    QHash<QLocalSocket*, QString> m_subscriptions;
    /// The session each viewer was last sent a frame for, so a switch resets it.
    QHash<QLocalSocket*, QString> m_lastSession;
};
