#include "syncrunner.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace {

QString isoNow() {
    return QDateTime::currentDateTime().toString(Qt::ISODate);
}

QString resolveTargetAlias(const QString &target, const QList<SyncProfile> &profiles) {
    if (target == QStringLiteral("home")) {
        for (const SyncProfile &p : profiles) {
            if (p.name == QStringLiteral("home"))
                return p.name;
        }
        const QString homeDir = QDir::cleanPath(QDir::homePath());
        for (const SyncProfile &p : profiles) {
            if (QDir::cleanPath(p.localRoot) == homeDir)
                return p.name;
        }
    }
    return target;
}

} // namespace

SyncRunner::SyncRunner(AppPaths paths, QObject *parent)
    : QObject(parent),
      m_paths(std::move(paths)),
      m_store(m_paths),
      m_guardFn(&SyncRunner::defaultGuardCheck) {}

SyncRunner::~SyncRunner() {
    if (m_process) {
        m_process->disconnect(this);
        if (m_process->state() != QProcess::NotRunning) {
            m_process->terminate();
            m_process->waitForFinished(1000);
        }
    }
    releaseLock();
}

bool SyncRunner::acquireLock() {
    const QFileInfo info(m_paths.lockFile);
    QDir().mkpath(info.absolutePath());
    const QByteArray encoded = QFile::encodeName(m_paths.lockFile);
    m_lockFd = ::open(encoded.constData(), O_CREAT | O_RDWR, 0644);
    if (m_lockFd < 0)
        return false;
    if (::flock(m_lockFd, LOCK_EX | LOCK_NB) != 0) {
        ::close(m_lockFd);
        m_lockFd = -1;
        return false;
    }
    return true;
}

void SyncRunner::releaseLock() {
    if (m_lockFd >= 0) {
        ::flock(m_lockFd, LOCK_UN);
        ::close(m_lockFd);
        m_lockFd = -1;
    }
}

GuardResult SyncRunner::defaultGuardCheck(const AppConfig &config, const QList<SyncProfile> &profiles) {
    GuardResult res;

    // Guard 1: Check NAS reachability via ping (silently skip when off home LAN).
    QProcess ping;
    ping.start(QStringLiteral("ping"), {QStringLiteral("-c"), QStringLiteral("1"), QStringLiteral("-W"), QStringLiteral("2"), config.nasHost});
    if (!ping.waitForFinished(3500) || ping.exitCode() != 0) {
        res.reason = QStringLiteral("Synology NAS (") + config.nasHost + QStringLiteral(") unreachable (not on home LAN).");
        return res;
    }
    res.reachable = true;

    // Guard 2: Trigger autofs by touching a target remote directory, then confirm NFS via findmnt.
    for (const SyncProfile &p : profiles) {
        if (!p.remoteRoot.isEmpty()) {
            QDir(p.remoteRoot).entryList(QDir::NoDotAndDotDot | QDir::AllEntries);
            break;
        }
    }

    QProcess findmnt;
    findmnt.start(QStringLiteral("findmnt"),
                  {QStringLiteral("-n"), QStringLiteral("-o"), QStringLiteral("FSTYPE"),
                   QStringLiteral("--target"), config.nasMount});
    bool nfsMounted = false;
    if (findmnt.waitForFinished(3000) && findmnt.exitCode() == 0) {
        const QStringList lines = QString::fromUtf8(findmnt.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &l : lines) {
            if (l.trimmed().startsWith(QStringLiteral("nfs"))) {
                nfsMounted = true;
                break;
            }
        }
    }

    if (!nfsMounted) {
        res.reason = config.nasMount + QStringLiteral(" is not mounted via NFS.");
        return res;
    }

    for (const SyncProfile &p : profiles) {
        if (!QDir(p.remoteRoot).exists()) {
            res.reason = QStringLiteral("Target NAS folder is missing: ") + p.remoteRoot;
            return res;
        }
    }

    res.mounted = true;
    return res;
}

bool SyncRunner::setPaused(const AppPaths &paths, bool paused, QString *error) {
    AppConfig cfg = AppConfig::load(paths.configFile());
    cfg.paused = paused;
    if (!cfg.save(paths.configFile(), error))
        return false;

    StateStore store(paths);
    SyncStatus st = store.loadStatus();
    st.paused = paused;
    st.nas.host = cfg.nasHost;
    st.nas.mount = cfg.nasMount;
    if (!st.active.running) {
        if (paused)
            st.state = QStringLiteral("paused");
        else if (st.state == QStringLiteral("paused"))
            st.state = st.nas.mounted ? QStringLiteral("idle") : QStringLiteral("offline");
    }
    st.nextRunAt = StateStore::queryNextTimerRun();
    return store.saveStatus(st, error);
}

bool SyncRunner::updateTimerInterval(const AppPaths &paths, int minutes, QString *error) {
    const int clamped = qBound(1, minutes, 1440);
    const QString timerPath = paths.timerFile();
    QString contents;
    if (QFile in(timerPath); in.open(QIODevice::ReadOnly | QIODevice::Text)) {
        contents = QString::fromUtf8(in.readAll());
    } else {
        contents = QStringLiteral(
            "[Unit]\n"
            "Description=Run 2-way Synology NAS sync every %1 minutes when on home LAN\n\n"
            "[Timer]\n"
            "OnBootSec=3min\n"
            "OnUnitActiveSec=%1min\n"
            "Persistent=true\n"
            "RandomizedDelaySec=30s\n\n"
            "[Install]\n"
            "WantedBy=timers.target\n").arg(clamped);
    }

    static const QRegularExpression activeRe(QStringLiteral(R"(^OnUnitActiveSec=.*$)"), QRegularExpression::MultilineOption);
    if (activeRe.match(contents).hasMatch()) {
        contents.replace(activeRe, QStringLiteral("OnUnitActiveSec=%1min").arg(clamped));
    } else {
        contents.replace(QStringLiteral("[Timer]\n"), QStringLiteral("[Timer]\nOnUnitActiveSec=%1min\n").arg(clamped));
    }

    const QFileInfo info(timerPath);
    QDir().mkpath(info.absolutePath());
    QSaveFile out(timerPath);
    out.setDirectWriteFallback(false);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error)
            *error = out.errorString();
        return false;
    }
    const QByteArray bytes = contents.toUtf8();
    if (out.write(bytes) != bytes.size() || !out.commit()) {
        if (error)
            *error = out.errorString();
        return false;
    }

    QProcess reload;
    reload.start(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("daemon-reload")});
    reload.waitForFinished(3000);
    QProcess restart;
    restart.start(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("restart"), QStringLiteral("nas-sync.timer")});
    restart.waitForFinished(3000);
    return true;
}

void SyncRunner::start(const SyncOptions &options) {
    if (m_running) {
        emit finished(0, QStringLiteral("A sync is already running in this instance."));
        return;
    }

    m_options = options;
    m_config = AppConfig::load(m_paths.configFile());
    m_status = m_store.loadStatus();
    m_status.paused = m_config.paused;
    m_status.nas.host = m_config.nasHost;
    m_status.nas.mount = m_config.nasMount;

    // Refresh profile list in status.json from ~/.unison/*.prf while keeping prior timestamps/summaries.
    const QList<SyncProfile> allProfiles = ProfileStore::loadAll(m_paths.unisonDir, m_config.disabledProfiles, m_config.nasMount);
    QHash<QString, ProfileStatus> priorByName;
    for (const ProfileStatus &ps : std::as_const(m_status.profiles))
        priorByName.insert(ps.name, ps);

    QList<ProfileStatus> mergedProfiles;
    for (const SyncProfile &p : allProfiles) {
        ProfileStatus ps = priorByName.value(p.name);
        ps.name = p.name;
        ps.localRoot = p.localRoot;
        ps.remoteRoot = p.remoteRoot;
        ps.mode = p.mode;
        ps.enabled = p.enabled;
        if (!p.enabled)
            ps.state = QStringLiteral("disabled");
        else if (ps.state == QStringLiteral("disabled") || ps.state.isEmpty())
            ps.state = QStringLiteral("idle");
        mergedProfiles.append(ps);
    }
    m_status.profiles = mergedProfiles;

    // Scheduled runs honor the paused flag silently.
    if (m_options.scheduled && m_config.paused) {
        m_status.state = QStringLiteral("paused");
        m_status.active = ActiveSync{};
        m_status.nextRunAt = StateStore::queryNextTimerRun();
        m_store.saveStatus(m_status);
        m_store.appendLogLine(QStringLiteral("SKIP: automatic sync paused."));
        emit statusUpdated(m_status);
        emit finished(0, QStringLiteral("Paused"));
        return;
    }

    // Select profiles to run.
    const QString target = resolveTargetAlias(
        m_options.target.trimmed().isEmpty() ? QStringLiteral("all") : m_options.target.trimmed(),
        allProfiles);
    m_queue.clear();
    if (target == QStringLiteral("all")) {
        for (const SyncProfile &p : allProfiles) {
            if (p.enabled)
                m_queue.append(p);
        }
    } else {
        for (const SyncProfile &p : allProfiles) {
            if (p.name == target) {
                m_queue.append(p);
                break;
            }
        }
        if (m_queue.isEmpty()) {
            const QString msg = QStringLiteral("Unknown profile: ") + target;
            m_store.appendLogLine(QStringLiteral("ERROR: ") + msg);
            emit finished(2, msg);
            return;
        }
    }

    if (m_queue.isEmpty()) {
        m_status.state = m_config.paused ? QStringLiteral("paused") : QStringLiteral("idle");
        m_store.saveStatus(m_status);
        emit statusUpdated(m_status);
        emit finished(0, QStringLiteral("No enabled profiles to sync."));
        return;
    }

    // Acquire non-blocking flock so concurrent timer/manual runs never collide.
    if (!m_options.dryRun && !acquireLock()) {
        m_store.appendLogLine(QStringLiteral("SKIP: another sync run is already in progress."));
        emit finished(0, QStringLiteral("Another sync run is already in progress."));
        return;
    }

    // Guard check: home LAN reachability + NFS mount.
    const GuardResult guard = m_guardFn ? m_guardFn(m_config, m_queue) : defaultGuardCheck(m_config, m_queue);
    m_status.nas.reachable = guard.reachable;
    m_status.nas.mounted = guard.mounted;
    if (!guard.reachable || !guard.mounted) {
        releaseLock();
        m_status.state = m_config.paused ? QStringLiteral("paused") : QStringLiteral("offline");
        m_status.active = ActiveSync{};
        m_status.nextRunAt = StateStore::queryNextTimerRun();
        if (!m_options.dryRun)
            m_store.saveStatus(m_status);
        m_store.appendLogLine(QStringLiteral("SKIP: ") + guard.reason);
        emit statusUpdated(m_status);
        emit finished(0, guard.reason);
        return;
    }

    m_running = true;
    m_cancelled = false;
    m_locker = std::make_unique<QEventLoopLocker>();
    m_runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_queueIndex = -1;
    m_runEvents.clear();
    m_totalTransferred = 0;
    m_totalSkipped = 0;
    m_totalFailed = 0;
    m_hadFatalError = false;
    m_hadWarning = false;
    m_status.lastError.clear();
    m_status.state = QStringLiteral("syncing");
    m_status.active = ActiveSync{};
    m_status.active.running = true;
    m_status.active.dryRun = m_options.dryRun;
    m_statusFlushTimer.start();

    flushStatus(true);
    runNextProfile();
}

void SyncRunner::cancel() {
    if (!m_running)
        return;
    m_cancelled = true;
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_process->terminate();
    }
}

void SyncRunner::runNextProfile() {
    if (m_cancelled) {
        finishRun(130, QStringLiteral("Sync cancelled."));
        return;
    }

    ++m_queueIndex;
    if (m_queueIndex >= m_queue.size()) {
        QString summary;
        if (m_options.dryRun) {
            summary = QStringLiteral("Dry run complete (%1 planned change(s)).").arg(m_runEvents.size());
        } else if (m_hadFatalError) {
            summary = QStringLiteral("Sync finished with errors: ") + m_status.lastError;
        } else if (m_hadWarning || m_totalFailed > 0 || m_totalSkipped > 0) {
            summary = QStringLiteral("Sync finished with warnings (%1 transferred, %2 skipped, %3 failed).")
                          .arg(m_totalTransferred)
                          .arg(m_totalSkipped)
                          .arg(m_totalFailed);
        } else {
            summary = QStringLiteral("Sync complete (%1 transferred).").arg(m_totalTransferred);
        }
        finishRun(m_hadFatalError ? 3 : 0, summary);
        return;
    }

    const SyncProfile &profile = m_queue[m_queueIndex];
    m_parser = std::make_unique<UnisonParser>(profile.name, profile.localRoot, profile.remoteRoot, m_options.dryRun);
    m_sentDryRunAbort = false;

    m_status.active = ActiveSync{};
    m_status.active.running = true;
    m_status.active.dryRun = m_options.dryRun;
    m_status.active.profile = profile.name;
    m_status.active.phase = QStringLiteral("scanning");
    for (ProfileStatus &ps : m_status.profiles) {
        if (ps.name == profile.name)
            ps.state = QStringLiteral("syncing");
    }
    flushStatus(true);

    if (!m_options.dryRun)
        m_store.appendLogLine(QStringLiteral("START: unison ") + profile.name + QStringLiteral(" (") + profile.mode + QLatin1Char(')'));

    if (m_process) {
        m_process->deleteLater();
        m_process = nullptr;
    }

    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("UNISON"), m_paths.unisonDir);
    if (!m_config.unisonLocalHostname.isEmpty())
        env.insert(QStringLiteral("UNISONLOCALHOSTNAME"), m_config.unisonLocalHostname);
    m_process->setProcessEnvironment(env);

    QStringList args;
    args << profile.name
         << QStringLiteral("-ui") << QStringLiteral("text")
         << QStringLiteral("-dumbtty")
         << QStringLiteral("-color=false");
    if (m_options.dryRun) {
        args << QStringLiteral("-auto=true")
             << QStringLiteral("-batch=false")
             << QStringLiteral("-log=false");
    } else {
        args << QStringLiteral("-batch=true")
             << QStringLiteral("-auto=true");
    }

    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        if (m_process)
            handleProcessOutput(m_process->readAllStandardOutput());
    });
    connect(m_process, &QProcess::finished, this, &SyncRunner::handleProcessFinished);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) {
            m_hadFatalError = true;
            m_status.lastError = QStringLiteral("Failed to launch Unison binary: ") + m_unisonBinary;
            finishRun(127, m_status.lastError);
        }
    });

    m_process->start(m_unisonBinary, args);
}

void SyncRunner::handleProcessOutput(const QByteArray &bytes) {
    const QString text = QString::fromUtf8(bytes);
    if (m_options.verboseStdout) {
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (const QString &l : lines) {
            if (!l.trimmed().isEmpty())
                emit outputLine(l);
        }
    }

    if (!m_parser)
        return;

    const QList<ParsedEvent> events = m_parser->feed(text);
    const ParsedProgress &prog = m_parser->progress();

    if (m_options.dryRun && prog.sawProceedPrompt && !m_sentDryRunAbort && m_process) {
        m_sentDryRunAbort = true;
        m_process->write("n\n");
        m_process->closeWriteChannel();
    }

    m_status.active.phase = prog.phase;
    m_status.active.currentFile = prog.currentFile;
    m_status.active.direction = prog.direction;
    m_status.active.percent = prog.percent;
    m_status.active.itemsDone = prog.itemsDone;
    m_status.active.itemsTotal = prog.itemsTotal;
    m_status.active.bytesDone = prog.bytesDone;
    m_status.active.bytesTotal = prog.bytesTotal;
    m_status.active.rateText = prog.rateText;
    m_status.active.etaText = prog.etaText;

    QList<SyncEvent> batch;
    batch.reserve(events.size());
    for (const ParsedEvent &pe : events) {
        SyncEvent ev;
        ev.ts = pe.ts;
        ev.runId = m_runId;
        ev.profile = pe.profile;
        ev.action = pe.action;
        ev.path = pe.path;
        ev.message = pe.message;
        ev.bytes = pe.bytes;
        m_runEvents.append(ev);
        batch.append(ev);

        if (!m_options.dryRun) {
            m_status.recentEvents.prepend(ev);
            while (m_status.recentEvents.size() > m_config.recentEventsLimit)
                m_status.recentEvents.removeLast();
        }
    }

    if (!m_options.dryRun && !batch.isEmpty())
        m_store.appendHistory(batch, m_config.maxHistoryEntries);

    flushStatus(false);
}

void SyncRunner::handleProcessFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (m_process) {
        const QByteArray remaining = m_process->readAllStandardOutput();
        if (!remaining.isEmpty())
            handleProcessOutput(remaining);
    }

    const SyncProfile &profile = m_queue[m_queueIndex];
    if (m_parser) {
        const QList<ParsedEvent> tailEvents = m_parser->finish();
        QList<SyncEvent> tailBatch;
        tailBatch.reserve(tailEvents.size());
        for (const ParsedEvent &pe : tailEvents) {
            SyncEvent ev;
            ev.ts = pe.ts;
            ev.runId = m_runId;
            ev.profile = pe.profile;
            ev.action = pe.action;
            ev.path = pe.path;
            ev.message = pe.message;
            ev.bytes = pe.bytes;
            m_runEvents.append(ev);
            tailBatch.append(ev);
            if (!m_options.dryRun) {
                m_status.recentEvents.prepend(ev);
                while (m_status.recentEvents.size() > m_config.recentEventsLimit)
                    m_status.recentEvents.removeLast();
            }
        }
        if (!m_options.dryRun && !tailBatch.isEmpty())
            m_store.appendHistory(tailBatch, m_config.maxHistoryEntries);
    }

    if (m_options.dryRun) {
        if (m_parser)
            emit dryRunEventsReady(profile.name, m_parser->allEvents());
        runNextProfile();
        return;
    }

    const ParsedProgress prog = m_parser ? m_parser->progress() : ParsedProgress{};
    const QString parserErr = m_parser ? m_parser->lastError() : QString{};

    int transferred = prog.transferred;
    int skipped = prog.skipped;
    int failed = prog.failed;
    if (transferred == 0 && !prog.nothingToDo) {
        // Fallback count from observed [END] events if summary line wasn't printed.
        for (const SyncEvent &ev : std::as_const(m_runEvents)) {
            if (ev.profile == profile.name
                && (ev.action == QStringLiteral("upload") || ev.action == QStringLiteral("download")
                    || ev.action == QStringLiteral("delete"))) {
                ++transferred;
            }
        }
    }

    m_totalTransferred += transferred;
    m_totalSkipped += skipped;
    m_totalFailed += failed;

    QString profileState = QStringLiteral("idle");
    QString profileErr;
    if (m_cancelled) {
        profileState = QStringLiteral("idle");
    } else if (exitStatus == QProcess::CrashExit || exitCode >= 3) {
        m_hadFatalError = true;
        profileState = QStringLiteral("error");
        profileErr = parserErr.isEmpty() ? QStringLiteral("Unison exited with code %1").arg(exitCode) : parserErr;
        m_status.lastError = profile.name + QStringLiteral(": ") + profileErr;
        m_store.appendLogLine(QStringLiteral("ERROR: unison ") + profile.name + QStringLiteral(" failed (rc=")
                              + QString::number(exitCode) + QStringLiteral(") ") + profileErr);
    } else if (exitCode == 1 || exitCode == 2 || failed > 0 || skipped > 0) {
        m_hadWarning = true;
        profileState = QStringLiteral("warning");
        profileErr = parserErr.isEmpty()
            ? QStringLiteral("%1 skipped, %2 failed").arg(skipped).arg(failed)
            : parserErr;
        if (m_status.lastError.isEmpty())
            m_status.lastError = profile.name + QStringLiteral(": ") + profileErr;
        m_store.appendLogLine(QStringLiteral("WARN: unison ") + profile.name + QStringLiteral(" finished with warnings (rc=")
                              + QString::number(exitCode) + QLatin1Char(')'));
    } else {
        m_store.appendLogLine(QStringLiteral("DONE: unison ") + profile.name + QStringLiteral(" (")
                              + QString::number(transferred) + QStringLiteral(" transferred)"));
    }

    const QString now = isoNow();
    for (ProfileStatus &ps : m_status.profiles) {
        if (ps.name == profile.name) {
            ps.state = profileState;
            ps.lastSyncAt = now;
            ps.lastError = profileErr;
            ps.lastTransferred = transferred;
            ps.lastSkipped = skipped;
            ps.lastFailed = failed;
            break;
        }
    }

    flushStatus(true);
    runNextProfile();
}

void SyncRunner::flushStatus(bool force) {
    if (!force && m_statusFlushTimer.isValid() && m_statusFlushTimer.elapsed() < 250)
        return;
    m_statusFlushTimer.restart();
    if (!m_options.dryRun)
        m_store.saveStatus(m_status);
    emit statusUpdated(m_status);
}

void SyncRunner::finishRun(int exitCode, const QString &summary) {
    m_running = false;
    m_status.active = ActiveSync{};

    if (!m_options.dryRun) {
        m_status.lastRunAt = isoNow();
        m_status.nextRunAt = StateStore::queryNextTimerRun();
        if (m_hadFatalError)
            m_status.state = QStringLiteral("error");
        else if (m_hadWarning || m_totalFailed > 0 || m_totalSkipped > 0)
            m_status.state = QStringLiteral("warning");
        else if (m_config.paused)
            m_status.state = QStringLiteral("paused");
        else
            m_status.state = QStringLiteral("idle");

        m_store.saveStatus(m_status);

        if (m_allowNotify) {
            if ((m_hadFatalError || m_hadWarning) && m_config.notifyOnError) {
                sendNotification(QStringLiteral("UniDrive Sync Issue"), summary);
            } else if (!m_cancelled && m_totalTransferred > 0 && m_config.notifyOnComplete) {
                sendNotification(QStringLiteral("UniDrive Sync Complete"), summary);
            }
        }
    }

    releaseLock();
    emit statusUpdated(m_status);
    emit finished(exitCode, summary);
    m_locker.reset();
}

void SyncRunner::sendNotification(const QString &title, const QString &body) const {
    QProcess::startDetached(QStringLiteral("omarchy-notification-send"), {title, body});
}
