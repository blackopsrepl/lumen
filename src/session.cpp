#include "session.h"

#include "accessibility.h"
#include "compositor.h"

#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusReply>

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

#include <csignal>

namespace {

/// Wait until the private session bus has created its socket.
bool waitForFile(const QString& path, QProcess* child, int timeoutMs) {
    QDeadlineTimer deadline(timeoutMs);
    while (!deadline.hasExpired()) {
        if (QFileInfo::exists(path)) {
            return true;
        }
        if (child && child->state() == QProcess::NotRunning) {
            return false;
        }
        QThread::msleep(25);
    }
    return false;
}

} // namespace

QString Session::probePluginRoot() {
    const QString binDir = QCoreApplication::applicationDirPath();
    for (const QString& root :
         {binDir + QStringLiteral("/plugins"), binDir + QStringLiteral("/../lib/lumen/plugins")}) {
        if (QFileInfo::exists(root + QStringLiteral("/generic/liblumenprobe.so"))) {
            return QDir(root).canonicalPath();
        }
    }
    return QString();
}

Session::Session(const QString& name, const QString& command, Origin origin, const QString& owner,
                 QObject* parent)
    : QObject(parent), m_name(name), m_command(command), m_origin(origin), m_owner(owner) {}

Session::~Session() {
    stop();
}

qint64 Session::processId() const {
    return m_process ? m_process->processId() : 0;
}

void Session::setTitle(const QString& title) {
    if (m_title == title) {
        return;
    }
    m_title = title;
    emit titleChanged();
}

void Session::setState(const QString& state) {
    if (m_state == state) {
        return;
    }
    m_state = state;
    emit stateChanged();
}

void Session::setAccessibilityReady(bool ready) {
    if (m_accessibilityReady == ready) {
        return;
    }
    m_accessibilityReady = ready;
    emit accessibilityReadyChanged();
}

bool Session::start(const QString& socketName, const QString& profileDir, const QString& dbusBin,
                    const QString& registryd, bool accessibility) {
    m_profileDir = profileDir;
    QDir().mkpath(profileDir);
    // XDG_RUNTIME_DIR must be private to the session: 0700, or Qt refuses it and
    // every runtime path resolves somewhere shared instead.
    QFile::setPermissions(profileDir,
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

    // The compositor's socket is named by an absolute path, not a bare name: a
    // session runs with its own XDG_RUNTIME_DIR (its private bus lives there),
    // so a relative WAYLAND_DISPLAY would resolve against the wrong directory
    // and the client would fail to connect.
    const QString display =
        socketName.startsWith(QLatin1Char('/'))
            ? socketName
            : QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + QLatin1Char('/') +
                  socketName;

    // A private session bus and an AT-SPI registry, started eagerly. The
    // registry cannot be relied on to start lazily: when the host runs systemd
    // the bus launcher delegates activation to systemd, which can only reach
    // the real session bus, never a private one — and the tree comes back empty.
    if (accessibility && !dbusBin.isEmpty()) {
        const QString busSocket = profileDir + QStringLiteral("/bus");
        m_busAddress = QStringLiteral("unix:path=") + busSocket;
        m_dbus = new QProcess(this);
        QProcessEnvironment busEnv = QProcessEnvironment::systemEnvironment();
        busEnv.insert(QStringLiteral("XDG_RUNTIME_DIR"), profileDir);
        m_dbus->setProcessEnvironment(busEnv);
        m_dbus->start(dbusBin, {QStringLiteral("--session"), QStringLiteral("--nofork"),
                                QStringLiteral("--address=") + m_busAddress});
        if (!m_dbus->waitForStarted(5000) || !waitForFile(busSocket, m_dbus, 10000)) {
            setState(QStringLiteral("error"));
            m_busAddress.clear();
            return false;
        }
        if (!registryd.isEmpty()) {
            m_registryd = new QProcess(this);
            QProcessEnvironment regEnv = QProcessEnvironment::systemEnvironment();
            regEnv.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), m_busAddress);
            regEnv.insert(QStringLiteral("XDG_RUNTIME_DIR"), profileDir);
            m_registryd->setProcessEnvironment(regEnv);
            m_registryd->start(registryd, {});
            // A registry that failed to come up fails the session silently:
            // the client's registration later falls through to D-Bus
            // activation, the launcher delegates it to systemd, and systemd
            // cannot reach a private bus — the tree ends up empty with
            // nothing pointing here. Say it at the source.
            if (!m_registryd->waitForStarted(5000)) {
                qWarning().noquote() << "lumen: could not start" << registryd
                                     << "— sessions will publish no accessibility tree";
            }
        }
    }

    // The client queries the accessibility bus exactly once, when its Qt
    // bridge starts — an application that asks in the window before the bus
    // launcher has published `org.a11y.Bus` starts with its bridge off and
    // publishes nothing, ever; the later retry loop only re-walks, it cannot
    // make the application re-register. Wait until the lookup answers, then
    // hand the client the address outright so it never has to race.
    QString a11yAddress;
    if (!m_busAddress.isEmpty()) {
        QElapsedTimer a11yWait;
        a11yWait.start();
        QString lookupError;
        while (a11yWait.elapsed() < 5000) {
            a11yAddress = Accessibility::busAddress(m_busAddress, &lookupError);
            if (!a11yAddress.isEmpty()) {
                break;
            }
            QThread::msleep(100);
        }
    }

    m_process = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("wayland"));
    env.insert(QStringLiteral("WAYLAND_DISPLAY"), display);
    env.insert(QStringLiteral("XDG_RUNTIME_DIR"), profileDir);
    // The session's name travels in the environment, which every descendant
    // inherits. The compositor attributes a surface by the connecting process,
    // and that is often not the one started here: a launcher script, an
    // application that re-executes itself, or one that daemonizes all connect
    // from a pid nobody registered, and their windows would belong to no
    // session — running, drivable in principle, and invisible.
    env.insert(QString::fromLatin1(LumenCompositor::kSessionEnvVar), m_name);
    // The compositor reads a session's pixels out of the buffer the client
    // commits, and that only works for a shared-memory buffer. A client that
    // renders through GL commits a dmabuf, whose pixels the compositor cannot
    // map without a GL context — which a windowless daemon does not have — so
    // the frame comes back null and the session streams nothing.
    //
    // The rendering backend is therefore the session's, not the client's
    // choice: forcing the software rasterizer makes every session commit SHM
    // buffers, which is what makes the stream work for any Qt application
    // rather than only the ones that render in software already. It also keeps
    // sessions off the GPU, which is the right default for applications being
    // driven headlessly.
    env.insert(QStringLiteral("QT_QUICK_BACKEND"), QStringLiteral("software"));
    // The probe: a generic plugin Qt loads into the application at startup,
    // which serves the complete item tree from inside the process. Qt finds
    // it through the plugin path; the application is not modified.
    const QString probeRoot = probePluginRoot();
    if (!probeRoot.isEmpty()) {
        m_probeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
                     QStringLiteral("/lumen-probe/") + m_name;
        QDir(m_probeDir).removeRecursively();
        QDir().mkpath(m_probeDir);
        QFile::setPermissions(m_probeDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                              QFileDevice::ExeOwner);
        env.insert(QStringLiteral("LUMEN_PROBE_DIR"), m_probeDir);
        const QString pluginPath = env.value(QStringLiteral("QT_PLUGIN_PATH"));
        env.insert(QStringLiteral("QT_PLUGIN_PATH"),
                   pluginPath.isEmpty() ? probeRoot : probeRoot + QLatin1Char(':') + pluginPath);
        const QString generic = env.value(QStringLiteral("QT_QPA_GENERIC_PLUGINS"));
        env.insert(QStringLiteral("QT_QPA_GENERIC_PLUGINS"),
                   generic.isEmpty() ? QStringLiteral("lumenprobe")
                                     : generic + QStringLiteral(",lumenprobe"));
    }
    if (!m_busAddress.isEmpty()) {
        env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), m_busAddress);
        // Qt only keeps its AT-SPI bridge alive when told to; on a headless
        // surface it otherwise drops accessibility entirely.
        env.insert(QStringLiteral("QT_ACCESSIBILITY"), QStringLiteral("1"));
        env.insert(QStringLiteral("QT_LINUX_ACCESSIBILITY_ALWAYS_ON"), QStringLiteral("1"));
        // And the address itself, read after the wait above. Given this, the
        // application does not have to discover the bus at all — the one
        // lookup whose failure used to be permanent.
        if (!a11yAddress.isEmpty()) {
            env.insert(QStringLiteral("AT_SPI_BUS_ADDRESS"), a11yAddress);
        }
    }
    m_process->setProcessEnvironment(env);
    m_process->setWorkingDirectory(profileDir);
    m_process->setProcessChannelMode(QProcess::MergedChannels);

    // A session's own output is the only record of why it exited, so it is kept
    // beside the session rather than discarded into the daemon's stderr.
    m_outputFile = new QFile(profileDir + QStringLiteral("/session.log"), this);
    m_outputFile->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);

    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (m_outputFile) {
            // A process that exits immediately can leave its output in
            // the pipe buffer: drain what remains before recording.
            m_outputFile->write(m_process->readAllStandardOutput());
            m_outputFile->write(m_process->readAllStandardError());
            m_outputFile->write(QStringLiteral("exited with code %1, status %2\n")
                                    .arg(code)
                                    .arg(int(status))
                                    .toUtf8());
            m_outputFile->flush();
        }
        setState(code == 0 ? QStringLiteral("ended") : QStringLiteral("crashed"));
    });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (m_outputFile) {
            m_outputFile->write(QStringLiteral("process error %1: %2\n")
                                    .arg(int(error))
                                    .arg(m_process ? m_process->errorString() : QString())
                                    .toUtf8());
            m_outputFile->flush();
        }
    });
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this]() {
        if (m_process && m_outputFile) {
            m_outputFile->write(m_process->readAllStandardOutput());
            m_outputFile->flush();
        }
    });

    const QStringList args = m_command.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (args.isEmpty()) {
        setState(QStringLiteral("error"));
        return false;
    }
    m_process->start(args.first(), args.mid(1));
    if (!m_process->waitForStarted(8000)) {
        setState(QStringLiteral("error"));
        return false;
    }
    setState(QStringLiteral("running"));
    // Accessibility readiness is never assumed. It used to be a blind
    // two-second timer that reported a tree as ready whether or not one existed
    // — so `status` promised `accessibilityReady: true` while the walk failed
    // with "could not connect to the session bus". It is now probed when
    // asked (see refreshAccessibility), and the answer is whatever the bus
    // actually says.
    return true;
}

void Session::refreshAccessibility() {
    // An application publishes its tree whenever it gets round to it — after
    // first paint, or seconds later — so a single probe taken at startup
    // answers for a moment that has passed. Once a tree has answered, it stays
    // answered; until then, each call re-probes, which is cheap (a D-Bus
    // GetChildCount on the registry) and makes `status` agree with what
    // `accessibility` will actually return.
    if (m_accessibilityReady || m_busAddress.isEmpty()) {
        return;
    }
    const QString busAddress = m_busAddress;
    // Nothing waits on the probe's result — it reports back through a queued
    // call — so it goes straight to the pool rather than through a QFuture.
    QThreadPool::globalInstance()->start([this, busAddress]() {
        // The `org.a11y.Bus` service is published by the client's own
        // accessibility bridge, which starts with the application — so there is
        // a window right after launch where the a11y bus socket exists but
        // nothing answers on the session bus yet. A single short probe lands in
        // that window and reports "not ready" for a session that will publish a
        // moment later, so this retries until it answers rather than sampling
        // once.
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 15000) {
            if (Accessibility::awaitRegistry(busAddress, 1000)) {
                QMetaObject::invokeMethod(
                    this, [this]() { setAccessibilityReady(true); }, Qt::QueuedConnection);
                return;
            }
            QThread::msleep(250);
        }
    });
}

void Session::stop() {
    for (QProcess* child : {m_process, m_registryd, m_dbus}) {
        if (!child || child->state() == QProcess::NotRunning) {
            continue;
        }
        // Signals reach the child's whole process group, so a Qt application
        // that spawned helpers is torn down completely.
        const qint64 pid = child->processId();
        if (pid > 0) {
            ::kill(-static_cast<pid_t>(pid), SIGTERM);
        }
        child->terminate();
        if (!child->waitForFinished(3000)) {
            if (pid > 0) {
                ::kill(-static_cast<pid_t>(pid), SIGKILL);
            }
            child->kill();
            child->waitForFinished(3000);
        }
    }
    m_process = nullptr;
    m_registryd = nullptr;
    m_dbus = nullptr;
    if (!m_probeDir.isEmpty()) {
        QDir(m_probeDir).removeRecursively();
    }
    setState(QStringLiteral("stopped"));
}
