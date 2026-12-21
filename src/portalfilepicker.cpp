#include "portalfilepicker.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingReply>
#include <QDir>
#include <QUrl>
#include <QUuid>

namespace {
constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kFileChooserIface = "org.freedesktop.portal.FileChooser";
constexpr auto kRequestIface = "org.freedesktop.portal.Request";
} // namespace

PortalFilePicker::PortalFilePicker(QObject *parent)
    : FilePicker(parent),
      m_serviceWatcher(this) {
    if (QDBusConnection::sessionBus().isConnected()) {
        m_serviceWatcher.setConnection(QDBusConnection::sessionBus());
        m_serviceWatcher.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
        m_serviceWatcher.addWatchedService(QString::fromLatin1(kPortalService));
    }
    connect(&m_serviceWatcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        if (m_inFlight) {
            resetPending();
            emit failed(QStringLiteral("Desktop file chooser portal disconnected."));
        }
    });
}

void PortalFilePicker::resetPending() {
    if (!m_requestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(QString::fromLatin1(kPortalService),
                                                 m_requestPath,
                                                 QString::fromLatin1(kRequestIface),
                                                 QStringLiteral("Response"),
                                                 this,
                                                 SLOT(handlePortalResponse(uint,QVariantMap)));
        m_requestPath.clear();
    }
    m_inFlight = false;
}

void PortalFilePicker::pickDirectory(const QString &title, const QString &currentFolder) {
    if (m_inFlight)
        return;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(QStringLiteral("Session D-Bus is not available."));
        return;
    }

    const QString token = QStringLiteral("unidrive_") + QUuid::createUuid().toString(QUuid::Id128);
    QString sender = bus.baseService();
    sender.remove(0, 1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    m_requestPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    bus.connect(QString::fromLatin1(kPortalService),
                m_requestPath,
                QString::fromLatin1(kRequestIface),
                QStringLiteral("Response"),
                this,
                SLOT(handlePortalResponse(uint,QVariantMap)));

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    options.insert(QStringLiteral("directory"), true);
    options.insert(QStringLiteral("modal"), true);
    if (!currentFolder.isEmpty() && QDir(currentFolder).exists()) {
        QByteArray folderBytes = QFile::encodeName(currentFolder);
        folderBytes.append('\0');
        options.insert(QStringLiteral("current_folder"), folderBytes);
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(QString::fromLatin1(kPortalService),
                                                      QString::fromLatin1(kPortalPath),
                                                      QString::fromLatin1(kFileChooserIface),
                                                      QStringLiteral("OpenFile"));
    msg << QString() << title << options;

    m_inFlight = true;
    QDBusPendingCall call = bus.asyncCall(msg);
    auto *watcher = new QDBusPendingCallWatcher(call, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            const QString err = reply.error().message();
            resetPending();
            emit failed(err);
            return;
        }
        const QString actualPath = reply.value().path();
        if (!actualPath.isEmpty() && actualPath != m_requestPath) {
            QDBusConnection bus = QDBusConnection::sessionBus();
            bus.disconnect(QString::fromLatin1(kPortalService),
                           m_requestPath,
                           QString::fromLatin1(kRequestIface),
                           QStringLiteral("Response"),
                           this,
                           SLOT(handlePortalResponse(uint,QVariantMap)));
            m_requestPath = actualPath;
            bus.connect(QString::fromLatin1(kPortalService),
                        m_requestPath,
                        QString::fromLatin1(kRequestIface),
                        QStringLiteral("Response"),
                        this,
                        SLOT(handlePortalResponse(uint,QVariantMap)));
        }
    });
}

void PortalFilePicker::handlePortalResponse(uint response, const QVariantMap &results) {
    resetPending();
    if (response != 0) {
        emit cancelled();
        return;
    }
    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    if (uris.isEmpty()) {
        emit cancelled();
        return;
    }
    const QUrl url(uris.first());
    const QString local = url.isLocalFile() ? url.toLocalFile() : uris.first();
    if (local.isEmpty())
        emit cancelled();
    else
        emit directoryPicked(local);
}
