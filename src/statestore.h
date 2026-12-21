#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

#include "paths.h"

struct NasState {
    QString host = QStringLiteral("nas.local");
    QString mount = QStringLiteral("/mnt/nas");
    bool reachable = false;
    bool mounted = false;

    QJsonObject toJson() const;
    static NasState fromJson(const QJsonObject &obj);
};

struct ActiveSync {
    bool running = false;
    bool dryRun = false;
    QString profile;
    QString phase;
    QString currentFile;
    QString direction;
    int percent = 0;
    int itemsDone = 0;
    int itemsTotal = 0;
    qint64 bytesDone = 0;
    qint64 bytesTotal = 0;
    QString rateText;
    QString etaText;

    QJsonObject toJson() const;
    static ActiveSync fromJson(const QJsonObject &obj);
};

struct ProfileStatus {
    QString name;
    QString localRoot;
    QString remoteRoot;
    QString mode = QStringLiteral("two-way");
    bool enabled = true;
    QString state = QStringLiteral("idle"); // "idle", "syncing", "warning", "error", "offline", "disabled"
    QString lastSyncAt;
    QString lastError;
    int lastTransferred = 0;
    int lastSkipped = 0;
    int lastFailed = 0;

    QJsonObject toJson() const;
    static ProfileStatus fromJson(const QJsonObject &obj);
};

struct SyncEvent {
    QString ts;
    QString runId;
    QString profile;
    QString action; // "upload", "download", "delete", "failed", "skipped", "conflict", "run"
    QString path;
    QString message;
    qint64 bytes = 0;

    QJsonObject toJson() const;
    static SyncEvent fromJson(const QJsonObject &obj);
};

struct SyncStatus {
    QString state = QStringLiteral("idle"); // "idle", "syncing", "offline", "paused", "warning", "error"
    bool paused = false;
    NasState nas;
    ActiveSync active;
    QString lastRunAt;
    QString nextRunAt;
    QString lastError;
    QList<ProfileStatus> profiles;
    QList<SyncEvent> recentEvents;

    QJsonObject toJson() const;
    static SyncStatus fromJson(const QJsonObject &obj);
};

class StateStore {
public:
    explicit StateStore(AppPaths paths);

    SyncStatus loadStatus() const;
    bool saveStatus(const SyncStatus &status, QString *error = nullptr) const;

    bool appendHistory(const QList<SyncEvent> &events, int maxEntries = 5000, QString *error = nullptr) const;
    QList<SyncEvent> readHistory(int limit = 200, const QString &profileFilter = {},
                                 const QString &actionFilter = {}) const;
    void appendLogLine(const QString &message) const;

    static QString queryNextTimerRun(const QString &timerUnit = QStringLiteral("nas-sync.timer"));

private:
    AppPaths m_paths;
};
