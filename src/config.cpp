#include "config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

AppConfig AppConfig::load(const QString &filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return AppConfig{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return AppConfig{};
    return fromJson(doc.object());
}

bool AppConfig::save(const QString &filePath, QString *error) const {
    const QFileInfo info(filePath);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error)
            *error = QStringLiteral("Could not create config directory: ") + info.absolutePath();
        return false;
    }

    QSaveFile file(filePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    const QByteArray payload = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

QJsonObject AppConfig::toJson() const {
    QJsonArray disabled;
    for (const QString &p : disabledProfiles)
        disabled.append(p);

    return QJsonObject{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("nasHost"), nasHost},
        {QStringLiteral("nasMount"), nasMount},
        {QStringLiteral("unisonLocalHostname"), unisonLocalHostname},
        {QStringLiteral("webAppUrl"), webAppUrl},
        {QStringLiteral("paused"), paused},
        {QStringLiteral("notifyOnError"), notifyOnError},
        {QStringLiteral("notifyOnComplete"), notifyOnComplete},
        {QStringLiteral("watchLocalChanges"), watchLocalChanges},
        {QStringLiteral("watchDebounceSec"), watchDebounceSec},
        {QStringLiteral("syncIntervalMin"), syncIntervalMin},
        {QStringLiteral("disabledProfiles"), disabled},
        {QStringLiteral("maxHistoryEntries"), maxHistoryEntries},
        {QStringLiteral("recentEventsLimit"), recentEventsLimit},
    };
}

AppConfig AppConfig::fromJson(const QJsonObject &obj) {
    AppConfig c;
    if (obj.contains(QStringLiteral("nasHost")))
        c.nasHost = obj.value(QStringLiteral("nasHost")).toString(c.nasHost);
    if (obj.contains(QStringLiteral("nasMount")))
        c.nasMount = obj.value(QStringLiteral("nasMount")).toString(c.nasMount);
    if (obj.contains(QStringLiteral("unisonLocalHostname")))
        c.unisonLocalHostname = obj.value(QStringLiteral("unisonLocalHostname")).toString(c.unisonLocalHostname);
    if (obj.contains(QStringLiteral("webAppUrl")))
        c.webAppUrl = obj.value(QStringLiteral("webAppUrl")).toString(c.webAppUrl);
    if (obj.contains(QStringLiteral("paused")))
        c.paused = obj.value(QStringLiteral("paused")).toBool(c.paused);
    if (obj.contains(QStringLiteral("notifyOnError")))
        c.notifyOnError = obj.value(QStringLiteral("notifyOnError")).toBool(c.notifyOnError);
    if (obj.contains(QStringLiteral("notifyOnComplete")))
        c.notifyOnComplete = obj.value(QStringLiteral("notifyOnComplete")).toBool(c.notifyOnComplete);
    if (obj.contains(QStringLiteral("watchLocalChanges")))
        c.watchLocalChanges = obj.value(QStringLiteral("watchLocalChanges")).toBool(c.watchLocalChanges);
    if (obj.contains(QStringLiteral("watchDebounceSec")))
        c.watchDebounceSec = qBound(5, obj.value(QStringLiteral("watchDebounceSec")).toInt(c.watchDebounceSec), 300);
    if (obj.contains(QStringLiteral("syncIntervalMin")))
        c.syncIntervalMin = qBound(1, obj.value(QStringLiteral("syncIntervalMin")).toInt(c.syncIntervalMin), 1440);
    if (obj.contains(QStringLiteral("maxHistoryEntries")))
        c.maxHistoryEntries = qBound(100, obj.value(QStringLiteral("maxHistoryEntries")).toInt(c.maxHistoryEntries), 50000);
    if (obj.contains(QStringLiteral("recentEventsLimit")))
        c.recentEventsLimit = qBound(5, obj.value(QStringLiteral("recentEventsLimit")).toInt(c.recentEventsLimit), 100);
    if (obj.value(QStringLiteral("disabledProfiles")).isArray()) {
        for (const QJsonValue &v : obj.value(QStringLiteral("disabledProfiles")).toArray()) {
            const QString name = v.toString().trimmed();
            if (!name.isEmpty() && !c.disabledProfiles.contains(name))
                c.disabledProfiles.append(name);
        }
    }
    return c;
}
