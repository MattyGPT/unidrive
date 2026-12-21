#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include "backupstore.h"
#include "config.h"
#include "filepicker.h"
#include "paths.h"
#include "profile.h"
#include "statestore.h"
#include "syncrunner.h"

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString syncState READ syncState NOTIFY stateChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(QString nasHost READ nasHost NOTIFY stateChanged)
    Q_PROPERTY(QString nasMount READ nasMount NOTIFY stateChanged)
    Q_PROPERTY(bool nasReachable READ nasReachable NOTIFY stateChanged)
    Q_PROPERTY(bool nasMounted READ nasMounted NOTIFY stateChanged)
    Q_PROPERTY(QString lastRunAt READ lastRunAt NOTIFY stateChanged)
    Q_PROPERTY(QString nextRunAt READ nextRunAt NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)

    Q_PROPERTY(QString activeProfile READ activeProfile NOTIFY stateChanged)
    Q_PROPERTY(QString activePhase READ activePhase NOTIFY stateChanged)
    Q_PROPERTY(QString activeFile READ activeFile NOTIFY stateChanged)
    Q_PROPERTY(int activePercent READ activePercent NOTIFY stateChanged)
    Q_PROPERTY(int activeItemsDone READ activeItemsDone NOTIFY stateChanged)
    Q_PROPERTY(int activeItemsTotal READ activeItemsTotal NOTIFY stateChanged)
    Q_PROPERTY(QString activeRate READ activeRate NOTIFY stateChanged)
    Q_PROPERTY(QString activeEta READ activeEta NOTIFY stateChanged)
    Q_PROPERTY(bool activeDryRun READ activeDryRun NOTIFY stateChanged)

    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
    Q_PROPERTY(QVariantList history READ history NOTIFY historyChanged)
    Q_PROPERTY(QVariantList dryRunPreview READ dryRunPreview NOTIFY dryRunChanged)
    Q_PROPERTY(QVariantList backups READ backups NOTIFY backupsChanged)
    Q_PROPERTY(QVariantList conflicts READ conflicts NOTIFY historyChanged)

    Q_PROPERTY(QString historyFilter READ historyFilter NOTIFY historyChanged)
    Q_PROPERTY(QString historyProfile READ historyProfile NOTIFY historyChanged)
    Q_PROPERTY(QString historySearch READ historySearch NOTIFY historyChanged)

    Q_PROPERTY(int syncIntervalMin READ syncIntervalMin NOTIFY settingsChanged)
    Q_PROPERTY(bool notifyOnError READ notifyOnError NOTIFY settingsChanged)
    Q_PROPERTY(bool notifyOnComplete READ notifyOnComplete NOTIFY settingsChanged)
    Q_PROPERTY(bool watchLocalChanges READ watchLocalChanges NOTIFY settingsChanged)
    Q_PROPERTY(int watchDebounceSec READ watchDebounceSec NOTIFY settingsChanged)
    Q_PROPERTY(QString webAppUrl READ webAppUrl NOTIFY settingsChanged)

    Q_PROPERTY(QString feedbackMessage READ feedbackMessage NOTIFY feedbackChanged)
    Q_PROPERTY(bool feedbackIsError READ feedbackIsError NOTIFY feedbackChanged)

public:
    explicit Backend(AppPaths paths = AppPaths::defaults(), FilePicker *picker = nullptr, QObject *parent = nullptr);

    QString syncState() const { return m_status.state; }
    bool paused() const { return m_config.paused; }
    bool running() const { return m_runner.isRunning() || m_status.active.running; }
    QString nasHost() const { return m_config.nasHost; }
    QString nasMount() const { return m_config.nasMount; }
    bool nasReachable() const { return m_status.nas.reachable; }
    bool nasMounted() const { return m_status.nas.mounted; }
    QString lastRunAt() const { return m_status.lastRunAt; }
    QString nextRunAt() const { return m_status.nextRunAt; }
    QString lastError() const { return m_status.lastError; }

    QString activeProfile() const { return m_status.active.profile; }
    QString activePhase() const { return m_status.active.phase; }
    QString activeFile() const { return m_status.active.currentFile; }
    int activePercent() const { return m_status.active.percent; }
    int activeItemsDone() const { return m_status.active.itemsDone; }
    int activeItemsTotal() const { return m_status.active.itemsTotal; }
    QString activeRate() const { return m_status.active.rateText; }
    QString activeEta() const { return m_status.active.etaText; }
    bool activeDryRun() const { return m_status.active.dryRun; }

    QVariantList profiles() const { return m_profilesModel; }
    QVariantList history() const { return m_historyModel; }
    QVariantList dryRunPreview() const { return m_dryRunModel; }
    QVariantList backups() const { return m_backupsModel; }
    QVariantList conflicts() const { return m_conflictsModel; }

    QString historyFilter() const { return m_historyFilter; }
    QString historyProfile() const { return m_historyProfile; }
    QString historySearch() const { return m_historySearch; }

    int syncIntervalMin() const { return m_config.syncIntervalMin; }
    bool notifyOnError() const { return m_config.notifyOnError; }
    bool notifyOnComplete() const { return m_config.notifyOnComplete; }
    bool watchLocalChanges() const { return m_config.watchLocalChanges; }
    int watchDebounceSec() const { return m_config.watchDebounceSec; }
    QString webAppUrl() const { return m_config.webAppUrl; }

    QString feedbackMessage() const { return m_feedbackMessage; }
    bool feedbackIsError() const { return m_feedbackIsError; }

    SyncRunner *runner() { return &m_runner; }

    Q_INVOKABLE void reloadAll();
    Q_INVOKABLE void syncAll();
    Q_INVOKABLE void syncProfile(const QString &name);
    Q_INVOKABLE void dryRunAll();
    Q_INVOKABLE void dryRunProfile(const QString &name);
    Q_INVOKABLE void cancelSync();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void clearDryRun();

    Q_INVOKABLE void setHistoryFilter(const QString &filter);
    Q_INVOKABLE void setHistoryProfile(const QString &profile);
    Q_INVOKABLE void setHistorySearch(const QString &search);

    Q_INVOKABLE bool saveProfile(const QString &name, const QString &localRoot, const QString &remoteRoot,
                                 const QString &mode, const QString &ignoresText, bool confirmBigDel,
                                 int maxBackups, bool enabled);
    Q_INVOKABLE bool addProfileIgnore(const QString &profileName, const QString &ignoreExpr);
    Q_INVOKABLE QString lookupEventLogDetail(const QString &profileName, const QString &relativePath) const;
    Q_INVOKABLE void openProfileLog(const QString &profileName);
    Q_INVOKABLE void toggleProfileEnabled(const QString &name);
    Q_INVOKABLE bool deleteProfile(const QString &name);

    Q_INVOKABLE void pickFolder(const QString &targetField, const QString &currentFolder);
    Q_INVOKABLE void refreshBackups();
    Q_INVOKABLE bool restoreBackup(const QString &backupPath);

    Q_INVOKABLE bool saveSettings(const QString &nasHost, const QString &nasMount, int intervalMin,
                                  bool notifyOnError, bool notifyOnComplete, bool watchLocal,
                                  int watchDebounceSec);
    Q_INVOKABLE void openFolder(const QString &path);
    Q_INVOKABLE void openEventFolder(const QString &profileName, const QString &relativePath);
    Q_INVOKABLE void openSynologyWeb();
    Q_INVOKABLE void clearFeedback();

signals:
    void stateChanged();
    void profilesChanged();
    void historyChanged();
    void dryRunChanged();
    void backupsChanged();
    void settingsChanged();
    void feedbackChanged();
    void folderPicked(const QString &targetField, const QString &path);

private:
    void armWatchers();
    void armLocalChangeWatcher();
    void rebuildProfilesModel();
    void rebuildHistoryModel();
    void setFeedback(const QString &msg, bool isError = false);

    AppPaths m_paths;
    StateStore m_store;
    AppConfig m_config;
    SyncStatus m_status;
    SyncRunner m_runner;
    FilePicker *m_picker = nullptr;
    QString m_pendingPickField;

    QFileSystemWatcher m_stateWatcher;
    QFileSystemWatcher m_localWatcher;
    QTimer m_watchDebounce;

    QList<SyncProfile> m_diskProfiles;
    QList<BackupEntry> m_backupEntries;
    QVariantList m_profilesModel;
    QVariantList m_historyModel;
    QVariantList m_conflictsModel;
    QVariantList m_dryRunModel;
    QVariantList m_backupsModel;

    QString m_historyFilter = QStringLiteral("all");
    QString m_historyProfile;
    QString m_historySearch;
    QString m_feedbackMessage;
    bool m_feedbackIsError = false;
};
