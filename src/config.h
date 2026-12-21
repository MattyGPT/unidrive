#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

struct AppConfig {
    QString nasHost = QStringLiteral("nas.local");
    QString nasMount = QStringLiteral("/mnt/nas");
    QString unisonLocalHostname;
    QString webAppUrl = QStringLiteral("http://nas.local:5000/?launchApp=SYNO.SDS.Drive.Application");
    bool paused = false;
    bool notifyOnError = true;
    bool notifyOnComplete = false;
    bool watchLocalChanges = false;
    int watchDebounceSec = 15;
    int syncIntervalMin = 15;
    QStringList disabledProfiles;
    int maxHistoryEntries = 5000;
    int recentEventsLimit = 25;

    static AppConfig load(const QString &filePath);
    bool save(const QString &filePath, QString *error = nullptr) const;
    QJsonObject toJson() const;
    static AppConfig fromJson(const QJsonObject &obj);
};
