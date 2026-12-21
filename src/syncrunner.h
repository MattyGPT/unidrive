#pragma once

#include <QElapsedTimer>
#include <QEventLoopLocker>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

#include "config.h"
#include "paths.h"
#include "profile.h"
#include "statestore.h"
#include "unisonparser.h"

struct SyncOptions {
    QString target = QStringLiteral("all"); // "all", profile name, or "home" (matches profile rooted at $HOME)
    bool dryRun = false;
    bool scheduled = false;
    bool verboseStdout = false;
};

struct GuardResult {
    bool reachable = false;
    bool mounted = false;
    QString reason;
};

class SyncRunner : public QObject {
    Q_OBJECT

public:
    using GuardFn = std::function<GuardResult(const AppConfig &, const QList<SyncProfile> &)>;

    explicit SyncRunner(AppPaths paths = AppPaths::defaults(), QObject *parent = nullptr);
    ~SyncRunner() override;

    bool isRunning() const { return m_running; }
    void setUnisonBinary(const QString &binary) { m_unisonBinary = binary; }
    void setGuardFunction(GuardFn fn) { m_guardFn = std::move(fn); }
    void setNotificationsEnabledOverride(bool allow) { m_allowNotify = allow; }

    // Starts an asynchronous sync run. Emits finished(exitCode, summary) when done.
    void start(const SyncOptions &options);
    void cancel();

    // Update paused state in config.json and status.json atomically.
    static bool setPaused(const AppPaths &paths, bool paused, QString *error = nullptr);
    // Update nas-sync.timer interval cleanly and reload systemd user daemon.
    static bool updateTimerInterval(const AppPaths &paths, int minutes, QString *error = nullptr);
    // Default home-LAN ping + NFSv3 findmnt guard.
    static GuardResult defaultGuardCheck(const AppConfig &config, const QList<SyncProfile> &profiles);

signals:
    void statusUpdated(const SyncStatus &status);
    void outputLine(const QString &line);
    void dryRunEventsReady(const QString &profile, const QList<ParsedEvent> &events);
    void finished(int exitCode, const QString &summary);

private:
    bool acquireLock();
    void releaseLock();
    void runNextProfile();
    void handleProcessOutput(const QByteArray &bytes);
    void handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void flushStatus(bool force = false);
    void finishRun(int exitCode, const QString &summary);
    void sendNotification(const QString &title, const QString &body) const;

    AppPaths m_paths;
    StateStore m_store;
    AppConfig m_config;
    SyncOptions m_options;
    QString m_unisonBinary = QStringLiteral("unison");
    GuardFn m_guardFn;
    bool m_allowNotify = true;

    bool m_running = false;
    bool m_cancelled = false;
    int m_lockFd = -1;
    std::unique_ptr<QEventLoopLocker> m_locker;

    QString m_runId;
    SyncStatus m_status;
    QList<SyncProfile> m_queue;
    int m_queueIndex = -1;
    QList<SyncEvent> m_runEvents;
    int m_totalTransferred = 0;
    int m_totalSkipped = 0;
    int m_totalFailed = 0;
    bool m_hadFatalError = false;
    bool m_hadWarning = false;

    QProcess *m_process = nullptr;
    std::unique_ptr<UnisonParser> m_parser;
    bool m_sentDryRunAbort = false;
    QElapsedTimer m_statusFlushTimer;
};
