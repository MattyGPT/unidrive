#pragma once

#include "filepicker.h"

#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QVariantMap>

// Native xdg-desktop-portal folder picker over D-Bus (org.freedesktop.portal.FileChooser),
// resilient to portal restarts and timeouts.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    void pickDirectory(const QString &title, const QString &currentFolder) override;

private slots:
    void handlePortalResponse(uint response, const QVariantMap &results);

private:
    void resetPending();

    QString m_requestPath;
    QDBusServiceWatcher m_serviceWatcher;
    bool m_inFlight = false;
};
