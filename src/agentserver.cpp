#include "agentserver.h"

#include "accessibility.h"
#include "compositor.h"
#include "feedbackstore.h"
#include "itemtree.h"
#include "session.h"
#include "sessionmanager.h"

#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointF>
#include <QRect>
#include <QSharedPointer>

namespace {

/// Why a session has nothing on screen to act on or to read.
QString nothingOnScreen(const QString& name, const QString& state) {
    return QStringLiteral("session '%1' has no window on screen (state: %2); the application has "
                          "not mapped a surface, or has exited — see its session.log")
        .arg(name, state);
}

} // namespace

AgentServer::AgentServer(SessionManager* sessions, FeedbackStore* feedback,
                         LumenCompositor* compositor, QObject* parent)
    : QObject(parent), m_sessions(sessions), m_feedback(feedback), m_compositor(compositor) {}

AgentServer::~AgentServer() {
    if (m_server) {
        m_server->close();
    }
    if (!m_path.isEmpty()) {
        QLocalServer::removeServer(m_path);
    }
}

bool AgentServer::listen(const QString& path) {
    // A socket left behind by a crashed instance would otherwise block the
    // bind forever; the lock is per-user, so removing it is safe.
    QLocalServer::removeServer(path);
    m_server = new QLocalServer(this);
    if (!m_server->listen(path)) {
        return false;
    }
    m_path = path;
    connect(m_server, &QLocalServer::newConnection, this, [this]() {
        while (QLocalSocket* socket = m_server->nextPendingConnection()) {
            handleConnection(socket);
        }
    });
    return true;
}

void AgentServer::handleConnection(QLocalSocket* socket) {
    connect(socket, &QLocalSocket::disconnected, socket, &QLocalSocket::deleteLater);
    // Requests are newline-delimited, and a client that sends more than one on a
    // single connection has them arrive in the same read. Parsing the whole read
    // as one document would see the concatenation and reject it as invalid JSON,
    // which silently turns every such request into an error.
    auto buffer = QSharedPointer<QByteArray>::create();
    connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer]() {
        *buffer += socket->readAll();
        int newline = buffer->indexOf('\n');
        while (newline >= 0) {
            const QByteArray line = buffer->left(newline).trimmed();
            buffer->remove(0, newline + 1);
            if (!line.isEmpty()) {
                QJsonParseError parseError;
                const QJsonDocument request = QJsonDocument::fromJson(line, &parseError);
                QJsonObject response;
                if (parseError.error != QJsonParseError::NoError) {
                    response[QStringLiteral("error")] = QStringLiteral("invalid JSON request");
                } else {
                    response = dispatch(request.object());
                }
                socket->write(QJsonDocument(response).toJson(QJsonDocument::Compact) + "\n");
                socket->flush();
            }
            newline = buffer->indexOf('\n');
        }
    });
}

QJsonObject AgentServer::dispatch(const QJsonObject& request) {
    const QString command = request[QStringLiteral("cmd")].toString();
    const QString name = request[QStringLiteral("name")].toString();
    // The viewer marks its own input. Anything unmarked comes from an agent:
    // the CLI sends no source field, and that is the distinction the activity
    // overlay draws — the human is watching their own clicks happen.
    const bool human = request[QStringLiteral("source")].toString() == QLatin1String("viewer");
    QJsonObject response;

    if (command == QLatin1String("status")) {
        response[QStringLiteral("sessions")] = QJsonArray::fromVariantList(m_sessions->sessions());
        return response;
    }
    if (command == QLatin1String("ensure")) {
        QString error;
        const QString created =
            m_sessions->create(name, request[QStringLiteral("command")].toString(), true,
                               request[QStringLiteral("owner")].toString(), &error);
        if (created.isEmpty()) {
            response[QStringLiteral("error")] = error;
            return response;
        }
        response[QStringLiteral("ok")] = true;
        response[QStringLiteral("name")] = created;
        return response;
    }
    if (command == QLatin1String("stop")) {
        response[QStringLiteral("ok")] = m_sessions->stop(name);
        return response;
    }
    if (command == QLatin1String("accessibility-debug")) {
        Session* session = m_sessions->session(name);
        if (!session) {
            response[QStringLiteral("error")] = QStringLiteral("no such session");
            return response;
        }
        return Accessibility::debugWalk(session->busAddress());
    }
    if (command == QLatin1String("accessibility")) {
        Session* session = m_sessions->session(name);
        if (!session) {
            response[QStringLiteral("error")] = QStringLiteral("no such session");
            return response;
        }
        if (session->busAddress().isEmpty()) {
            response[QStringLiteral("error")] =
                QStringLiteral("session does not publish an accessibility tree");
            return response;
        }
        QString error;
        QJsonObject tree = Accessibility::tree(session->busAddress(), &error);
        if (tree.isEmpty()) {
            response[QStringLiteral("error")] = error;
            return response;
        }
        // AT-SPI bounds are window-relative; `click` takes frame coordinates.
        // The probes say where each window sits, so the bounds are moved there.
        const QJsonObject placed = ItemTree::place(ItemTree::query(session->probeDir(), false),
                                                   m_compositor->placements(name));
        const int translated = ItemTree::translateAccessibility(&tree, placed);
        tree[QStringLiteral("coordinates")] =
            translated > 0 ? QStringLiteral("frame") : QStringLiteral("window");
        if (!human) {
            announce(name, QJsonObject{{QStringLiteral("kind"), QStringLiteral("inspect")},
                                       {QStringLiteral("what"), QStringLiteral("a11y")}});
        }
        return tree;
    }
    if (command == QLatin1String("click") || command == QLatin1String("type")) {
        // Input that lands nowhere is an error, not `ok: false` on exit 0: an
        // agent reading only the exit status would otherwise carry on driving
        // a session that is showing nothing, and the human would watch a view
        // that never moves.
        Session* session = m_sessions->session(name);
        if (!session) {
            response[QStringLiteral("error")] = QStringLiteral("no such session '%1'").arg(name);
            return response;
        }
        if (!m_compositor->viewFor(name)) {
            response[QStringLiteral("error")] = nothingOnScreen(name, session->state());
            return response;
        }
        if (command == QLatin1String("click")) {
            const QPointF point(request[QStringLiteral("x")].toDouble(),
                                request[QStringLiteral("y")].toDouble());
            // Which component will it land on? Resolved before the click: a
            // menu the click opens must not shadow the target.
            LumenCompositor::SurfaceHit surface;
            const bool haveTarget = m_compositor->hitTest(name, point, &surface);
            if (!m_compositor->click(name, point)) {
                const QSize size = m_compositor->frame(name).size();
                response[QStringLiteral("error")] =
                    QStringLiteral("nothing drawn at (%1, %2) in session '%3'; its frame is %4x%5")
                        .arg(point.x())
                        .arg(point.y())
                        .arg(name)
                        .arg(size.width())
                        .arg(size.height());
                return response;
            }
            if (!human) {
                // The probe inside the hit process names the widget; the
                // announcement carries its frame rectangle, so the viewer
                // outlines the component, not just the point.
                QJsonObject event{{QStringLiteral("kind"), QStringLiteral("click")},
                                  {QStringLiteral("x"), point.x()},
                                  {QStringLiteral("y"), point.y()}};
                if (haveTarget) {
                    const QJsonObject reply = ItemTree::placeTarget(
                        ItemTree::askProbe(
                            ItemTree::probeSocketPath(session->probeDir(), surface.pid),
                            QJsonObject{{QStringLiteral("cmd"), QStringLiteral("itemAt")},
                                        {QStringLiteral("x"), surface.local.x()},
                                        {QStringLiteral("y"), surface.local.y()}}),
                        m_compositor->placements(name));
                    const QJsonObject target = reply.value(QStringLiteral("target")).toObject();
                    if (reply.value(QStringLiteral("mapped")).toBool() && !target.isEmpty()) {
                        event[QStringLiteral("rect")] = target.value(QStringLiteral("rect"));
                        QString label = target.value(QStringLiteral("type")).toString();
                        const QString targetName = target.value(QStringLiteral("name")).toString();
                        if (!targetName.isEmpty()) {
                            label += QLatin1Char(' ') + targetName;
                        }
                        event[QStringLiteral("target")] = label;
                    }
                }
                announce(name, event);
            }
        } else if (!m_compositor->type(name, request[QStringLiteral("text")].toString())) {
            response[QStringLiteral("error")] =
                QStringLiteral("session '%1' has no surface to type into").arg(name);
            return response;
        } else if (!human) {
            // Typing is announced with where it landed: the focused widget,
            // from the probe inside the process that holds keyboard focus.
            // The whole focused surface is the fallback when no probe answers.
            QJsonObject event{{QStringLiteral("kind"), QStringLiteral("type")},
                              {QStringLiteral("text"), request[QStringLiteral("text")].toString()}};
            QRect focus = m_compositor->focusRect(name);
            const qint64 pid = m_compositor->focusPid(name);
            if (pid > 0) {
                const QJsonObject reply = ItemTree::placeTarget(
                    ItemTree::askProbe(
                        ItemTree::probeSocketPath(session->probeDir(), pid),
                        QJsonObject{{QStringLiteral("cmd"), QStringLiteral("focus")}}),
                    m_compositor->placements(name));
                const QJsonObject target = reply.value(QStringLiteral("target")).toObject();
                if (reply.value(QStringLiteral("mapped")).toBool() && !target.isEmpty()) {
                    focus = QRect(target.value(QStringLiteral("rect")).toArray().at(0).toInt(),
                                  target.value(QStringLiteral("rect")).toArray().at(1).toInt(),
                                  target.value(QStringLiteral("rect")).toArray().at(2).toInt(),
                                  target.value(QStringLiteral("rect")).toArray().at(3).toInt());
                    QString label = target.value(QStringLiteral("type")).toString();
                    const QString targetName = target.value(QStringLiteral("name")).toString();
                    if (!targetName.isEmpty()) {
                        label += QLatin1Char(' ') + targetName;
                    }
                    event[QStringLiteral("target")] = label;
                }
            }
            if (!focus.isNull()) {
                event[QStringLiteral("rect")] =
                    QJsonArray{focus.x(), focus.y(), focus.width(), focus.height()};
            }
            announce(name, event);
        }
        response[QStringLiteral("ok")] = true;
        return response;
    }
    if (command == QLatin1String("frame")) {
        // The session's composited frame — exactly what the viewer shows the
        // human — as a base64 PNG. It is read from the compositor's own
        // buffers, so an agent verifies what it drew in the session the human
        // watches instead of standing up a private compositor to screenshot.
        Session* session = m_sessions->session(name);
        if (!session) {
            response[QStringLiteral("error")] = QStringLiteral("no such session '%1'").arg(name);
            return response;
        }
        const QImage frame = m_compositor->frame(name);
        if (frame.isNull()) {
            response[QStringLiteral("error")] = nothingOnScreen(name, session->state());
            return response;
        }
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!frame.save(&buffer, "PNG")) {
            response[QStringLiteral("error")] =
                QStringLiteral("could not encode the frame of session '%1'").arg(name);
            return response;
        }
        response[QStringLiteral("image")] = QString::fromLatin1(png.toBase64());
        response[QStringLiteral("width")] = frame.width();
        response[QStringLiteral("height")] = frame.height();
        if (!human) {
            announce(name, QJsonObject{{QStringLiteral("kind"), QStringLiteral("inspect")},
                                       {QStringLiteral("what"), QStringLiteral("frame")}});
        }
        return response;
    }
    if (command == QLatin1String("tree")) {
        // The complete item tree, from the probe inside each of the session's
        // processes, in frame coordinates. Where the accessibility tree names
        // controls, this has every item — plain shapes and text included —
        // with the geometry, visibility, clipping and properties that decide
        // how the session looks.
        Session* session = m_sessions->session(name);
        if (!session) {
            response[QStringLiteral("error")] = QStringLiteral("no such session '%1'").arg(name);
            return response;
        }
        const QList<QJsonObject> processes =
            ItemTree::query(session->probeDir(), request[QStringLiteral("all")].toBool());
        if (processes.isEmpty()) {
            response[QStringLiteral("error")] =
                Session::probePluginRoot().isEmpty()
                    ? QStringLiteral("the item probe is not installed beside lumen-daemon")
                    : QStringLiteral("session '%1' has no Qt process answering (state: %2); it "
                                     "is still starting, has exited, or is not a Qt application")
                          .arg(name, session->state());
            return response;
        }
        if (!human) {
            announce(name, QJsonObject{{QStringLiteral("kind"), QStringLiteral("inspect")},
                                       {QStringLiteral("what"), QStringLiteral("tree")}});
        }
        return ItemTree::place(processes, m_compositor->placements(name));
    }
    if (command == QLatin1String("feedback")) {
        const bool consume = request[QStringLiteral("consume")].toBool();
        if (consume && name.isEmpty()) {
            response[QStringLiteral("error")] = QStringLiteral("--consume requires a session name");
            return response;
        }
        if (human) {
            response[QStringLiteral("session")] = name;
        }
        response[QStringLiteral("notes")] =
            consume ? m_feedback->consume(name) : m_feedback->list(name, true);
        return response;
    }
    if (command == QLatin1String("ack")) {
        response[QStringLiteral("ok")] =
            m_feedback->ack(name, request[QStringLiteral("id")].toInteger());
        return response;
    }
    if (command == QLatin1String("add")) {
        // The human's note arrives from the viewer, carrying the annotated
        // region as a base64 PNG so the note still shows what was meant after
        // the surface has moved on.
        const QByteArray image =
            QByteArray::fromBase64(request[QStringLiteral("screenshot")].toString().toLatin1());
        const QJsonObject note =
            m_feedback->add(name, request[QStringLiteral("author")].toString(),
                            request[QStringLiteral("comment")].toString(), image);
        if (note.isEmpty()) {
            // Do not answer a failed save with a note object: the caller would
            // read it as success. Say what went wrong instead.
            response[QStringLiteral("error")] = m_feedback->lastError().isEmpty()
                                                    ? QStringLiteral("could not save the note")
                                                    : m_feedback->lastError();
            return response;
        }
        response[QStringLiteral("note")] = note;
        return response;
    }
    if (command == QLatin1String("note-image")) {
        // The screenshot a note carries, base64-encoded for the viewer.
        const QByteArray image =
            m_feedback->screenshot(name, request[QStringLiteral("id")].toInteger());
        response[QStringLiteral("image")] = QString::fromLatin1(image.toBase64());
        return response;
    }
    response[QStringLiteral("error")] = QStringLiteral("unknown command '%1'").arg(command);
    return response;
}

void AgentServer::announce(const QString& session, const QJsonObject& event) {
    emit activity(session, event);
}
