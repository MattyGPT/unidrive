#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

struct SyncProfile {
    QString name;
    QString filePath;
    QString localRoot;
    QString remoteRoot;
    QString mode = QStringLiteral("two-way"); // "two-way", "push", "pull"
    QStringList ignores;
    QStringList ignoreNots;
    QString logFile;
    bool confirmBigDel = true;
    bool enabled = true;
    int maxBackups = 3;

    QJsonObject toJson() const;
    bool isValid() const { return !name.isEmpty() && !localRoot.isEmpty() && !remoteRoot.isEmpty(); }
};

class ProfileStore {
public:
    static QList<SyncProfile> loadAll(const QString &unisonDir, const QStringList &disabledProfiles = {},
                                      const QString &nasMount = QStringLiteral("/mnt/nas"));
    static SyncProfile loadFile(const QString &filePath, bool enabled = true,
                                const QString &nasMount = QStringLiteral("/mnt/nas"));
    static bool saveProfile(const QString &unisonDir, const QString &stateDir, const SyncProfile &profile,
                            QString *error = nullptr);
    static bool deleteProfile(const QString &unisonDir, const QString &name, QString *error = nullptr);
    static bool isValidProfileName(const QString &name);
};
