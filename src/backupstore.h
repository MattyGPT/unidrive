#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>

#include "profile.h"

struct BackupEntry {
    QString backupPath;
    QString relativePath;
    QString originalPath;
    QString profileName;
    QString versionLabel;
    qint64 sizeBytes = 0;
    QString modifiedAt;

    QJsonObject toJson() const;
};

class BackupStore {
public:
    static QList<BackupEntry> scan(const QString &backupDir, const QList<SyncProfile> &profiles);
    static bool restore(const BackupEntry &entry, QString *error = nullptr);
    static QString stripUnisonVersionPrefix(const QString &relPath, QString *versionLabelOut = nullptr);
};
