#include "backend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QVariantMap>

#include "portalfilepicker.h"

Backend::Backend(AppPaths paths, FilePicker *picker, QObject *parent)
    : QObject(parent),
      m_paths(std::move(paths)),
      m_store(m_paths),
      m_runner(m_paths, this),
      m_picker(picker ? picker : new PortalFilePicker(this)) {
    m_watchDebounce.setSingleShot(true);

    connect(&m_runner, &SyncRunner::statusUpdated, this, [this](const SyncStatus &st) {
        m_status = st;
        rebuildProfilesModel();
        emit stateChanged();
    });
    connect(&m_runner, &SyncRunner::dryRunEventsReady, this, [this](const QString &, const QList<ParsedEvent> &events) {
        for (const ParsedEvent &ev : events) {
            m_dryRunModel.append(QVariantMap{
                {QStringLiteral("profile"), ev.profile},
                {QStringLiteral("action"), ev.action},
                {QStringLiteral("path"), ev.path},
                {QStringLiteral("message"), ev.message},
            });
        }
        emit dryRunChanged();
    });
    connect(&m_runner, &SyncRunner::finished, this, [this](int exitCode, const QString &summary) {
        reloadAll();
        setFeedback(summary, exitCode != 0);
    });

    connect(m_picker, &FilePicker::directoryPicked, this, [this](const QString &path) {
        const QString field = m_pendingPickField;
        m_pendingPickField.clear();
        emit folderPicked(field, path);
    });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &msg) {
        m_pendingPickField.clear();
        setFeedback(msg, true);
    });
    connect(m_picker, &FilePicker::cancelled, this, [this] {
        m_pendingPickField.clear();
    });

    auto onFsChanged = [this] {
        armWatchers();
        reloadAll();
    };
    connect(&m_stateWatcher, &QFileSystemWatcher::fileChanged, this, onFsChanged);
    connect(&m_stateWatcher, &QFileSystemWatcher::directoryChanged, this, onFsChanged);

    connect(&m_localWatcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (m_config.watchLocalChanges && !m_config.paused)
            m_watchDebounce.start(qBound(5, m_config.watchDebounceSec, 300) * 1000);
    });
    connect(&m_watchDebounce, &QTimer::timeout, this, [this] {
        if (m_config.watchLocalChanges && !m_config.paused && !m_runner.isRunning()) {
            SyncOptions opts;
            opts.target = QStringLiteral("all");
            opts.scheduled = true;
            m_runner.start(opts);
        }
    });

    reloadAll();
    armWatchers();
}

void Backend::armWatchers() {
    auto watchIfExists = [this](const QString &path) {
        if (!QFileInfo::exists(path))
            return;
        if (QFileInfo(path).isDir()) {
            if (!m_stateWatcher.directories().contains(path))
                m_stateWatcher.addPath(path);
        } else {
            if (!m_stateWatcher.files().contains(path))
                m_stateWatcher.addPath(path);
        }
    };
    watchIfExists(m_paths.stateDir);
    watchIfExists(m_paths.statusFile());
    watchIfExists(m_paths.historyFile());
    watchIfExists(m_paths.configDir);
    watchIfExists(m_paths.configFile());
    watchIfExists(m_paths.unisonDir);
}

void Backend::armLocalChangeWatcher() {
    const QStringList dirs = m_localWatcher.directories();
    if (!dirs.isEmpty())
        m_localWatcher.removePaths(dirs);
    if (!m_config.watchLocalChanges)
        return;
    for (const SyncProfile &p : std::as_const(m_diskProfiles)) {
        if (p.enabled && QDir(p.localRoot).exists())
            m_localWatcher.addPath(p.localRoot);
    }
}

void Backend::reloadAll() {
    m_config = AppConfig::load(m_paths.configFile());
    m_status = m_store.loadStatus();
    m_status.paused = m_config.paused;
    m_status.nas.host = m_config.nasHost;
    m_status.nas.mount = m_config.nasMount;
    if (m_status.state.isEmpty())
        m_status.state = m_config.paused ? QStringLiteral("paused") : QStringLiteral("idle");
    if (m_status.nextRunAt.isEmpty())
        m_status.nextRunAt = StateStore::queryNextTimerRun();

    m_diskProfiles = ProfileStore::loadAll(m_paths.unisonDir, m_config.disabledProfiles, m_config.nasMount);
    rebuildProfilesModel();
    rebuildHistoryModel();
    refreshBackups();
    armLocalChangeWatcher();

    emit stateChanged();
    emit settingsChanged();
}

void Backend::rebuildProfilesModel() {
    QHash<QString, ProfileStatus> statusByName;
    for (const ProfileStatus &ps : std::as_const(m_status.profiles))
        statusByName.insert(ps.name, ps);

    QVariantList list;
    for (const SyncProfile &p : std::as_const(m_diskProfiles)) {
        const ProfileStatus ps = statusByName.value(p.name);
        list.append(QVariantMap{
            {QStringLiteral("name"), p.name},
            {QStringLiteral("localRoot"), p.localRoot},
            {QStringLiteral("remoteRoot"), p.remoteRoot},
            {QStringLiteral("mode"), p.mode},
            {QStringLiteral("enabled"), p.enabled},
            {QStringLiteral("confirmBigDel"), p.confirmBigDel},
            {QStringLiteral("maxBackups"), p.maxBackups},
            {QStringLiteral("ignoresText"), p.ignores.join(QLatin1Char('\n'))},
            {QStringLiteral("state"), !p.enabled ? QStringLiteral("disabled")
                                                 : (ps.state.isEmpty() ? QStringLiteral("idle") : ps.state)},
            {QStringLiteral("lastSyncAt"), ps.lastSyncAt},
            {QStringLiteral("lastError"), ps.lastError},
            {QStringLiteral("lastTransferred"), ps.lastTransferred},
            {QStringLiteral("lastSkipped"), ps.lastSkipped},
            {QStringLiteral("lastFailed"), ps.lastFailed},
        });
    }
    m_profilesModel = list;
    emit profilesChanged();
}

void Backend::rebuildHistoryModel() {
    const QList<SyncEvent> all = m_store.readHistory(500);
    QVariantList filtered;
    QVariantList conflictList;
    const QString needle = m_historySearch.trimmed().toLower();

    for (const SyncEvent &ev : all) {
        const bool isIssue = (ev.action == QStringLiteral("failed")
                              || ev.action == QStringLiteral("conflict")
                              || ev.action == QStringLiteral("skipped"));
        if (isIssue && conflictList.size() < 50) {
            conflictList.append(QVariantMap{
                {QStringLiteral("ts"), ev.ts},
                {QStringLiteral("profile"), ev.profile},
                {QStringLiteral("action"), ev.action},
                {QStringLiteral("path"), ev.path},
                {QStringLiteral("message"), ev.message},
            });
        }

        if (!m_historyProfile.isEmpty() && ev.profile != m_historyProfile)
            continue;
        if (m_historyFilter == QStringLiteral("upload") && ev.action != QStringLiteral("upload"))
            continue;
        if (m_historyFilter == QStringLiteral("download") && ev.action != QStringLiteral("download"))
            continue;
        if (m_historyFilter == QStringLiteral("delete") && ev.action != QStringLiteral("delete"))
            continue;
        if (m_historyFilter == QStringLiteral("issues") && !isIssue)
            continue;
        if (!needle.isEmpty()
            && !ev.path.toLower().contains(needle)
            && !ev.profile.toLower().contains(needle)
            && !ev.message.toLower().contains(needle)) {
            continue;
        }

        filtered.append(QVariantMap{
            {QStringLiteral("ts"), ev.ts},
            {QStringLiteral("profile"), ev.profile},
            {QStringLiteral("action"), ev.action},
            {QStringLiteral("path"), ev.path},
            {QStringLiteral("message"), ev.message},
        });
    }

    m_historyModel = filtered;
    m_conflictsModel = conflictList;
    emit historyChanged();
}

void Backend::setFeedback(const QString &msg, bool isError) {
    m_feedbackMessage = msg;
    m_feedbackIsError = isError;
    emit feedbackChanged();
}

void Backend::clearFeedback() {
    if (!m_feedbackMessage.isEmpty()) {
        m_feedbackMessage.clear();
        m_feedbackIsError = false;
        emit feedbackChanged();
    }
}

void Backend::syncAll() {
    clearDryRun();
    SyncOptions opts;
    opts.target = QStringLiteral("all");
    m_runner.start(opts);
}

void Backend::syncProfile(const QString &name) {
    clearDryRun();
    SyncOptions opts;
    opts.target = name;
    m_runner.start(opts);
}

void Backend::dryRunAll() {
    clearDryRun();
    SyncOptions opts;
    opts.target = QStringLiteral("all");
    opts.dryRun = true;
    m_runner.start(opts);
}

void Backend::dryRunProfile(const QString &name) {
    clearDryRun();
    SyncOptions opts;
    opts.target = name;
    opts.dryRun = true;
    m_runner.start(opts);
}

void Backend::cancelSync() {
    m_runner.cancel();
}

void Backend::clearDryRun() {
    if (!m_dryRunModel.isEmpty()) {
        m_dryRunModel.clear();
        emit dryRunChanged();
    }
}

void Backend::togglePause() {
    QString err;
    if (!SyncRunner::setPaused(m_paths, !m_config.paused, &err)) {
        setFeedback(err, true);
        return;
    }
    reloadAll();
    setFeedback(m_config.paused ? QStringLiteral("Automatic syncing paused.")
                                : QStringLiteral("Automatic syncing resumed."));
}

void Backend::setHistoryFilter(const QString &filter) {
    if (m_historyFilter == filter)
        return;
    m_historyFilter = filter;
    rebuildHistoryModel();
}

void Backend::setHistoryProfile(const QString &profile) {
    if (m_historyProfile == profile)
        return;
    m_historyProfile = profile;
    rebuildHistoryModel();
}

void Backend::setHistorySearch(const QString &search) {
    if (m_historySearch == search)
        return;
    m_historySearch = search;
    rebuildHistoryModel();
}

bool Backend::saveProfile(const QString &name, const QString &localRoot, const QString &remoteRoot,
                          const QString &mode, const QString &ignoresText, bool confirmBigDel,
                          int maxBackups, bool enabled) {
    SyncProfile p;
    // Preserve any ignorenot lines from an existing profile of the same name.
    for (const SyncProfile &existing : std::as_const(m_diskProfiles)) {
        if (existing.name == name) {
            p.ignoreNots = existing.ignoreNots;
            p.logFile = existing.logFile;
            break;
        }
    }
    p.name = name.trimmed();
    p.localRoot = localRoot.trimmed();
    p.remoteRoot = remoteRoot.trimmed();
    p.mode = (mode == QStringLiteral("push") || mode == QStringLiteral("pull")) ? mode : QStringLiteral("two-way");
    p.confirmBigDel = confirmBigDel;
    p.maxBackups = qBound(1, maxBackups, 20);
    p.enabled = enabled;
    for (const QString &line : ignoresText.split(QLatin1Char('\n'))) {
        const QString t = line.trimmed();
        if (!t.isEmpty())
            p.ignores.append(t);
    }

    QString err;
    if (!ProfileStore::saveProfile(m_paths.unisonDir, m_paths.stateDir, p, &err)) {
        setFeedback(err, true);
        return false;
    }

    if (enabled)
        m_config.disabledProfiles.removeAll(p.name);
    else if (!m_config.disabledProfiles.contains(p.name))
        m_config.disabledProfiles.append(p.name);
    m_config.save(m_paths.configFile());

    reloadAll();
    setFeedback(QStringLiteral("Saved profile '%1'.").arg(p.name));
    return true;
}

bool Backend::addProfileIgnore(const QString &profileName, const QString &ignoreExpr) {
    const QString expr = ignoreExpr.trimmed();
    if (profileName.trimmed().isEmpty() || expr.isEmpty()) {
        setFeedback(QStringLiteral("Missing profile name or ignore expression."), true);
        return false;
    }
    for (SyncProfile p : std::as_const(m_diskProfiles)) {
        if (p.name != profileName)
            continue;
        if (p.ignores.contains(expr)) {
            setFeedback(QStringLiteral("Profile '%1' already ignores %2.").arg(profileName, expr));
            return true;
        }
        p.ignores.append(expr);
        QString err;
        if (!ProfileStore::saveProfile(m_paths.unisonDir, m_paths.stateDir, p, &err)) {
            setFeedback(err, true);
            return false;
        }
        reloadAll();
        setFeedback(QStringLiteral("Added ignore '%1' to profile '%2'.").arg(expr, profileName));
        return true;
    }
    setFeedback(QStringLiteral("Profile not found: ") + profileName, true);
    return false;
}

QString Backend::lookupEventLogDetail(const QString &profileName, const QString &relativePath) const {
    if (profileName.isEmpty() || relativePath.isEmpty())
        return {};

    QString logPath = m_paths.unisonLogFile(profileName);
    for (const SyncProfile &p : std::as_const(m_diskProfiles)) {
        if (p.name == profileName && !p.logFile.isEmpty()) {
            logPath = p.logFile;
            break;
        }
    }

    QFile file(logPath);
    if (!file.open(QIODevice::ReadOnly))
        return {};

    // Read up to the last 512 KiB of the profile log so lookup stays instant.
    constexpr qint64 kMaxTail = 512 * 1024;
    if (file.size() > kMaxTail)
        file.seek(file.size() - kMaxTail);

    const QString text = QString::fromUtf8(file.readAll());
    const QString needle = QStringLiteral("Failed [") + relativePath + QStringLiteral("]:");
    const qsizetype pos = text.lastIndexOf(needle);
    if (pos < 0)
        return {};

    const QStringList lines = text.mid(pos).split(QLatin1Char('\n'));
    QStringList collected;
    for (qsizetype i = 0; i < lines.size() && i < 8; ++i) {
        const QString line = lines[i].trimmed();
        if (i > 0) {
            if (line.isEmpty()
                || line.startsWith(QStringLiteral("[BGN]"))
                || line.startsWith(QStringLiteral("[END]"))
                || line.startsWith(QStringLiteral("Failed ["))
                || line.startsWith(QStringLiteral("Unison "))
                || line.startsWith(QStringLiteral("Synchronization "))) {
                break;
            }
        }
        collected.append(line);
    }
    return collected.join(QLatin1Char('\n'));
}

void Backend::openProfileLog(const QString &profileName) {
    QString logPath = m_paths.unisonLogFile(profileName);
    for (const SyncProfile &p : std::as_const(m_diskProfiles)) {
        if (p.name == profileName && !p.logFile.isEmpty()) {
            logPath = p.logFile;
            break;
        }
    }
    if (QFileInfo::exists(logPath))
        QProcess::startDetached(QStringLiteral("xdg-open"), {logPath});
    else
        setFeedback(QStringLiteral("No Unison log file found yet for '%1'.").arg(profileName), true);
}

void Backend::toggleProfileEnabled(const QString &name) {
    if (m_config.disabledProfiles.contains(name))
        m_config.disabledProfiles.removeAll(name);
    else
        m_config.disabledProfiles.append(name);
    m_config.save(m_paths.configFile());
    reloadAll();
}

bool Backend::deleteProfile(const QString &name) {
    QString err;
    if (!ProfileStore::deleteProfile(m_paths.unisonDir, name, &err)) {
        setFeedback(err, true);
        return false;
    }
    m_config.disabledProfiles.removeAll(name);
    m_config.save(m_paths.configFile());
    reloadAll();
    setFeedback(QStringLiteral("Deleted profile '%1'.").arg(name));
    return true;
}

void Backend::pickFolder(const QString &targetField, const QString &currentFolder) {
    m_pendingPickField = targetField;
    m_picker->pickDirectory(QStringLiteral("Choose Folder"), currentFolder);
}

void Backend::refreshBackups() {
    m_backupEntries = BackupStore::scan(m_paths.backupDir, m_diskProfiles);
    QVariantList list;
    for (const BackupEntry &e : std::as_const(m_backupEntries)) {
        list.append(QVariantMap{
            {QStringLiteral("backupPath"), e.backupPath},
            {QStringLiteral("relativePath"), e.relativePath},
            {QStringLiteral("originalPath"), e.originalPath},
            {QStringLiteral("profileName"), e.profileName},
            {QStringLiteral("versionLabel"), e.versionLabel},
            {QStringLiteral("sizeBytes"), e.sizeBytes},
            {QStringLiteral("modifiedAt"), e.modifiedAt},
        });
    }
    m_backupsModel = list;
    emit backupsChanged();
}

bool Backend::restoreBackup(const QString &backupPath) {
    for (const BackupEntry &e : std::as_const(m_backupEntries)) {
        if (e.backupPath == backupPath) {
            QString err;
            if (!BackupStore::restore(e, &err)) {
                setFeedback(err, true);
                return false;
            }
            setFeedback(QStringLiteral("Restored %1 (previous version backed up).").arg(e.relativePath));
            return true;
        }
    }
    setFeedback(QStringLiteral("Backup entry not found."), true);
    return false;
}

bool Backend::saveSettings(const QString &nasHost, const QString &nasMount, int intervalMin,
                           bool notifyOnError, bool notifyOnComplete, bool watchLocal, int watchDebounceSec) {
    const int prevInterval = m_config.syncIntervalMin;
    m_config.nasHost = nasHost.trimmed().isEmpty() ? m_config.nasHost : nasHost.trimmed();
    m_config.nasMount = nasMount.trimmed().isEmpty() ? m_config.nasMount : nasMount.trimmed();
    m_config.syncIntervalMin = qBound(1, intervalMin, 1440);
    m_config.notifyOnError = notifyOnError;
    m_config.notifyOnComplete = notifyOnComplete;
    m_config.watchLocalChanges = watchLocal;
    m_config.watchDebounceSec = qBound(5, watchDebounceSec, 300);

    QString err;
    if (!m_config.save(m_paths.configFile(), &err)) {
        setFeedback(err, true);
        return false;
    }

    if (m_config.syncIntervalMin != prevInterval) {
        if (!SyncRunner::updateTimerInterval(m_paths, m_config.syncIntervalMin, &err)) {
            setFeedback(QStringLiteral("Saved settings, but timer update failed: ") + err, true);
            reloadAll();
            return false;
        }
    }

    reloadAll();
    setFeedback(QStringLiteral("Settings saved."));
    return true;
}

void Backend::openFolder(const QString &path) {
    if (path.isEmpty())
        return;
    const QFileInfo info(path);
    const QString target = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
    QProcess::startDetached(QStringLiteral("xdg-open"), {target});
}

void Backend::openEventFolder(const QString &profileName, const QString &relativePath) {
    for (const SyncProfile &p : std::as_const(m_diskProfiles)) {
        if (p.name == profileName) {
            const QString full = relativePath.isEmpty() ? p.localRoot : (p.localRoot + QLatin1Char('/') + relativePath);
            const QFileInfo info(full);
            openFolder(info.exists() ? (info.isDir() ? full : info.absolutePath()) : p.localRoot);
            return;
        }
    }
}

void Backend::openSynologyWeb() {
    QProcess::startDetached(QStringLiteral("omarchy-launch-webapp"), {m_config.webAppUrl});
}
