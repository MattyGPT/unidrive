#include "cli.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QTextStream>
#include <QTimer>

#include <csignal>
#include <cstdio>
#include <termios.h>
#include <unistd.h>

#include "backupstore.h"
#include "config.h"
#include "profile.h"
#include "statestore.h"
#include "syncrunner.h"

namespace {

void printUsage(QTextStream &out) {
    out << "UniDrive — Native 2-way Synology NAS sync (Unison + NFSv3)\n\n"
        << "Usage:\n"
        << "  unidrive [open]                              Launch desktop GUI\n"
        << "  unidrive sync [all|<profile>] [options]      Run 2-way sync\n"
        << "      --dry-run                                Preview planned changes without writing\n"
        << "      --scheduled                              Skip quietly when paused (for systemd timer)\n"
        << "      --json                                   Emit JSON result\n"
        << "  unidrive status [--json]                     Show sync and NAS status\n"
        << "  unidrive history [--json] [--limit N]        Show transfer history\n"
        << "      [--profile P] [--action A]\n"
        << "  unidrive profiles [--json]                   List configured Unison profiles\n"
        << "  unidrive backups [--json]                    List central Unison backups\n"
        << "      [--restore <backupPath>]\n"
        << "  unidrive pause                               Pause automatic syncing\n"
        << "  unidrive resume                              Resume automatic syncing\n"
        << "  unidrive watch                               Watch local folders & trigger debounced sync\n"
        << "  unidrive tui                                 Interactive terminal dashboard\n"
        << "  unidrive --help | --version                  Show help or version\n";
}

QString actionGlyph(const QString &action) {
    if (action == QStringLiteral("upload") || action == QStringLiteral("dry_upload"))
        return QStringLiteral("↑");
    if (action == QStringLiteral("download") || action == QStringLiteral("dry_download"))
        return QStringLiteral("↓");
    if (action == QStringLiteral("delete") || action == QStringLiteral("dry_delete"))
        return QStringLiteral("×");
    if (action == QStringLiteral("failed") || action == QStringLiteral("conflict"))
        return QStringLiteral("!");
    if (action == QStringLiteral("skipped"))
        return QStringLiteral("·");
    return QStringLiteral("•");
}

QString shortTime(const QString &iso) {
    const QDateTime dt = QDateTime::fromString(iso, Qt::ISODate);
    if (!dt.isValid())
        return iso.isEmpty() ? QStringLiteral("never") : iso;
    return dt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

int runStatus(const AppPaths &paths, bool asJson) {
    QTextStream out(stdout);
    const AppConfig cfg = AppConfig::load(paths.configFile());
    StateStore store(paths);
    SyncStatus st = store.loadStatus();
    st.paused = cfg.paused;
    st.nas.host = cfg.nasHost;
    st.nas.mount = cfg.nasMount;

    // Ensure profiles reflect ~/.unison/*.prf even before the first unidrive sync run.
    const QList<SyncProfile> diskProfiles = ProfileStore::loadAll(paths.unisonDir, cfg.disabledProfiles, cfg.nasMount);
    if (st.profiles.isEmpty() && !diskProfiles.isEmpty()) {
        for (const SyncProfile &p : diskProfiles) {
            ProfileStatus ps;
            ps.name = p.name;
            ps.localRoot = p.localRoot;
            ps.remoteRoot = p.remoteRoot;
            ps.mode = p.mode;
            ps.enabled = p.enabled;
            ps.state = p.enabled ? QStringLiteral("idle") : QStringLiteral("disabled");
            st.profiles.append(ps);
        }
    }
    if (st.nextRunAt.isEmpty())
        st.nextRunAt = StateStore::queryNextTimerRun();

    if (asJson) {
        out << QString::fromUtf8(QJsonDocument(st.toJson()).toJson(QJsonDocument::Indented));
        return 0;
    }

    out << "UniDrive Status: " << st.state.toUpper() << (st.paused ? " (paused)" : "") << "\n";
    out << "NAS:             " << st.nas.host << " (" << st.nas.mount << ") "
        << (st.nas.mounted ? "[mounted]" : (st.nas.reachable ? "[reachable, unmounted]" : "[offline]")) << "\n";
    out << "Last run:        " << shortTime(st.lastRunAt) << "\n";
    out << "Next scheduled:  " << shortTime(st.nextRunAt) << "\n";
    if (!st.lastError.isEmpty())
        out << "Last issue:      " << st.lastError << "\n";
    if (st.active.running) {
        out << "Active sync:     " << st.active.profile << " (" << st.active.phase << ") "
            << st.active.percent << "% " << st.active.currentFile << "\n";
    }
    out << "\nProfiles:\n";
    for (const ProfileStatus &ps : std::as_const(st.profiles)) {
        out << "  - " << ps.name << " [" << ps.state << "] " << ps.localRoot << " <-> " << ps.remoteRoot
            << " (last: " << shortTime(ps.lastSyncAt) << ")\n";
    }
    if (!st.recentEvents.isEmpty()) {
        out << "\nRecent activity:\n";
        const int n = qMin(10, static_cast<int>(st.recentEvents.size()));
        for (int i = 0; i < n; ++i) {
            const SyncEvent &e = st.recentEvents[i];
            out << "  " << actionGlyph(e.action) << " [" << e.profile << "] " << e.path
                << " (" << shortTime(e.ts) << ")\n";
        }
    }
    return 0;
}

int runHistory(const AppPaths &paths, const QStringList &args) {
    bool asJson = args.contains(QStringLiteral("--json"));
    int limit = 50;
    QString profile;
    QString action;
    for (int i = 0; i < args.size(); ++i) {
        if (args[i] == QStringLiteral("--limit") && i + 1 < args.size())
            limit = qBound(1, args[++i].toInt(), 5000);
        else if (args[i] == QStringLiteral("--profile") && i + 1 < args.size())
            profile = args[++i];
        else if (args[i] == QStringLiteral("--action") && i + 1 < args.size())
            action = args[++i];
    }

    StateStore store(paths);
    const QList<SyncEvent> events = store.readHistory(limit, profile, action);
    QTextStream out(stdout);
    if (asJson) {
        QJsonArray arr;
        for (const SyncEvent &ev : events)
            arr.append(ev.toJson());
        out << QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Indented));
        return 0;
    }

    if (events.isEmpty()) {
        out << "No sync history recorded yet.\n";
        return 0;
    }
    for (const SyncEvent &ev : events) {
        out << shortTime(ev.ts) << "  " << actionGlyph(ev.action) << "  [" << ev.profile << "]  " << ev.path;
        if (!ev.message.isEmpty())
            out << "  (" << ev.message << ")";
        out << "\n";
    }
    return 0;
}

int runProfiles(const AppPaths &paths, bool asJson) {
    const AppConfig cfg = AppConfig::load(paths.configFile());
    const QList<SyncProfile> profiles = ProfileStore::loadAll(paths.unisonDir, cfg.disabledProfiles, cfg.nasMount);
    QTextStream out(stdout);
    if (asJson) {
        QJsonArray arr;
        for (const SyncProfile &p : profiles)
            arr.append(p.toJson());
        out << QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Indented));
        return 0;
    }
    if (profiles.isEmpty()) {
        out << "No Unison profiles found in " << paths.unisonDir << "\n";
        return 0;
    }
    for (const SyncProfile &p : profiles) {
        out << p.name << (p.enabled ? "" : " (disabled)") << "  [" << p.mode << "]\n"
            << "  local:  " << p.localRoot << "\n"
            << "  remote: " << p.remoteRoot << "\n";
    }
    return 0;
}

int runBackups(const AppPaths &paths, const QStringList &args) {
    const bool asJson = args.contains(QStringLiteral("--json"));
    QString restorePath;
    for (int i = 0; i < args.size(); ++i) {
        if (args[i] == QStringLiteral("--restore") && i + 1 < args.size())
            restorePath = args[++i];
    }

    const AppConfig cfg = AppConfig::load(paths.configFile());
    const QList<SyncProfile> profiles = ProfileStore::loadAll(paths.unisonDir, cfg.disabledProfiles, cfg.nasMount);
    const QList<BackupEntry> entries = BackupStore::scan(paths.backupDir, profiles);

    QTextStream out(stdout);
    QTextStream err(stderr);

    if (!restorePath.isEmpty()) {
        for (const BackupEntry &e : entries) {
            if (e.backupPath == restorePath || e.relativePath == restorePath) {
                QString errMsg;
                if (!BackupStore::restore(e, &errMsg)) {
                    err << "Restore failed: " << errMsg << "\n";
                    return 1;
                }
                if (asJson) {
                    out << QString::fromUtf8(QJsonDocument(QJsonObject{
                                                 {QStringLiteral("ok"), true},
                                                 {QStringLiteral("restored"), e.originalPath},
                                             })
                                                 .toJson(QJsonDocument::Compact))
                        << "\n";
                } else {
                    out << "Restored " << e.backupPath << " -> " << e.originalPath << "\n";
                }
                return 0;
            }
        }
        err << "Backup not found: " << restorePath << "\n";
        return 1;
    }

    if (asJson) {
        QJsonArray arr;
        for (const BackupEntry &e : entries)
            arr.append(e.toJson());
        out << QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Indented));
        return 0;
    }

    if (entries.isEmpty()) {
        out << "No backup files in " << paths.backupDir << "\n";
        return 0;
    }
    for (const BackupEntry &e : entries) {
        out << shortTime(e.modifiedAt) << "  [" << e.profileName << ":" << e.versionLabel << "]  "
            << e.relativePath << " (" << e.sizeBytes << " B)\n";
    }
    return 0;
}

int runSync(const AppPaths &paths, const QStringList &args) {
    SyncOptions opts;
    bool asJson = false;
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args[i];
        if (a == QStringLiteral("--dry-run"))
            opts.dryRun = true;
        else if (a == QStringLiteral("--scheduled"))
            opts.scheduled = true;
        else if (a == QStringLiteral("--json"))
            asJson = true;
        else if (!a.startsWith(QLatin1Char('-')) && opts.target == QStringLiteral("all"))
            opts.target = a;
    }
    opts.verboseStdout = !asJson && !opts.scheduled;

    SyncRunner runner(paths);
    QJsonArray dryRunArr;
    QTextStream out(stdout);

    QObject::connect(&runner, &SyncRunner::outputLine, [&](const QString &line) {
        out << line << "\n";
        out.flush();
    });
    QObject::connect(&runner, &SyncRunner::dryRunEventsReady, [&](const QString &, const QList<ParsedEvent> &events) {
        for (const ParsedEvent &ev : events) {
            dryRunArr.append(QJsonObject{
                {QStringLiteral("profile"), ev.profile},
                {QStringLiteral("action"), ev.action},
                {QStringLiteral("path"), ev.path},
                {QStringLiteral("message"), ev.message},
            });
        }
    });

    int finalCode = 0;
    QObject::connect(&runner, &SyncRunner::finished, [&](int exitCode, const QString &summary) {
        finalCode = exitCode;
        if (asJson) {
            StateStore store(paths);
            QJsonObject obj{
                {QStringLiteral("ok"), exitCode == 0},
                {QStringLiteral("exitCode"), exitCode},
                {QStringLiteral("summary"), summary},
                {QStringLiteral("dryRun"), opts.dryRun},
                {QStringLiteral("status"), store.loadStatus().toJson()},
            };
            if (opts.dryRun)
                obj.insert(QStringLiteral("planned"), dryRunArr);
            out << QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented));
        } else {
            out << summary << "\n";
        }
        out.flush();
        QCoreApplication::exit(exitCode);
    });

    QTimer::singleShot(0, &runner, [&runner, opts] { runner.start(opts); });
    return QCoreApplication::exec() == 0 ? finalCode : finalCode;
}

int runWatch(const AppPaths &paths) {
    QTextStream out(stdout);
    const AppConfig cfg = AppConfig::load(paths.configFile());
    const QList<SyncProfile> profiles = ProfileStore::loadAll(paths.unisonDir, cfg.disabledProfiles, cfg.nasMount);

    QFileSystemWatcher watcher;
    for (const SyncProfile &p : profiles) {
        if (p.enabled && QDir(p.localRoot).exists())
            watcher.addPath(p.localRoot);
    }

    SyncRunner runner(paths);
    QTimer debounce;
    debounce.setSingleShot(true);
    debounce.setInterval(qBound(5, cfg.watchDebounceSec, 300) * 1000);

    QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &debounce, [&debounce, &out](const QString &dir) {
        out << "Change detected in " << dir << "; scheduling sync...\n";
        out.flush();
        debounce.start();
    });
    QObject::connect(&debounce, &QTimer::timeout, &runner, [&runner] {
        if (!runner.isRunning()) {
            SyncOptions opts;
            opts.target = QStringLiteral("all");
            opts.scheduled = true;
            runner.start(opts);
        }
    });
    QObject::connect(&runner, &SyncRunner::finished, &runner, [&out](int, const QString &summary) {
        out << "[watch] " << summary << "\n";
        out.flush();
    });

    out << "UniDrive watching " << watcher.directories().size()
        << " local root(s) (debounce " << cfg.watchDebounceSec << "s). Press Ctrl+C to stop.\n";
    out.flush();
    return QCoreApplication::exec();
}

struct TermiosGuard {
    termios orig{};
    bool active = false;
    TermiosGuard() {
        if (::isatty(STDIN_FILENO) && ::tcgetattr(STDIN_FILENO, &orig) == 0) {
            termios raw = orig;
            raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            if (::tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0)
                active = true;
        }
    }
    ~TermiosGuard() {
        if (active)
            ::tcsetattr(STDIN_FILENO, TCSANOW, &orig);
        std::fputs("\033[?25h\033[0m\n", stdout);
        std::fflush(stdout);
    }
};

int runTui(const AppPaths &paths) {
    TermiosGuard ttyGuard;
    StateStore store(paths);
    SyncRunner runner(paths);
    QString bannerMsg;

    auto render = [&]() {
        const AppConfig cfg = AppConfig::load(paths.configFile());
        SyncStatus st = store.loadStatus();
        st.paused = cfg.paused;
        st.nas.host = cfg.nasHost;
        st.nas.mount = cfg.nasMount;
        if (st.profiles.isEmpty()) {
            for (const SyncProfile &p : ProfileStore::loadAll(paths.unisonDir, cfg.disabledProfiles, cfg.nasMount)) {
                ProfileStatus ps;
                ps.name = p.name;
                ps.localRoot = p.localRoot;
                ps.remoteRoot = p.remoteRoot;
                ps.mode = p.mode;
                ps.enabled = p.enabled;
                st.profiles.append(ps);
            }
        }

        QTextStream out(stdout);
        out << "\033[2J\033[H\033[?25l";
        out << "\033[1mUniDrive TUI\033[0m  —  Synology NAS 2-Way Sync (Unison + NFSv3)\n";
        out << "────────────────────────────────────────────────────────────────────────\n";
        out << "State:   \033[1m" << st.state.toUpper() << "\033[0m"
            << (st.paused ? "  [PAUSED]" : "")
            << "   NAS: " << st.nas.host << " ("
            << (st.nas.mounted ? "mounted" : (st.nas.reachable ? "reachable" : "offline")) << ")\n";
        out << "Last:    " << shortTime(st.lastRunAt) << "   Next: " << shortTime(st.nextRunAt) << "\n";
        if (st.active.running) {
            out << "Active:  " << st.active.profile << " [" << st.active.phase << "] "
                << st.active.percent << "% (" << st.active.itemsDone << "/" << st.active.itemsTotal << ") "
                << st.active.rateText << " " << st.active.etaText << "\n";
            if (!st.active.currentFile.isEmpty())
                out << "File:    " << st.active.currentFile << "\n";
        }
        if (!st.lastError.isEmpty())
            out << "\033[33mIssue:   " << st.lastError << "\033[0m\n";
        if (!bannerMsg.isEmpty())
            out << "\033[36m> " << bannerMsg << "\033[0m\n";

        out << "\n\033[1mProfiles\033[0m\n";
        for (int i = 0; i < st.profiles.size(); ++i) {
            const ProfileStatus &p = st.profiles[i];
            out << "  [" << (i + 1) << "] " << p.name.leftJustified(14)
                << " " << p.state.leftJustified(9)
                << " " << p.localRoot << " <-> " << p.remoteRoot << "\n";
        }

        out << "\n\033[1mRecent Activity\033[0m\n";
        if (st.recentEvents.isEmpty()) {
            out << "  (no recent transfers)\n";
        } else {
            const int n = qMin(12, static_cast<int>(st.recentEvents.size()));
            for (int i = 0; i < n; ++i) {
                const SyncEvent &e = st.recentEvents[i];
                out << "  " << actionGlyph(e.action) << " [" << e.profile << "] " << e.path
                    << "  (" << shortTime(e.ts) << ")\n";
            }
        }

        out << "\n────────────────────────────────────────────────────────────────────────\n";
        out << "Keys: [s] Sync All  [1-9] Sync Profile  [d] Dry Run  [p] Pause/Resume  [r] Refresh  [q] Quit\n";
        out.flush();
    };

    QFileSystemWatcher watcher;
    if (QDir(paths.stateDir).exists())
        watcher.addPath(paths.stateDir);
    if (QFile::exists(paths.statusFile()))
        watcher.addPath(paths.statusFile());

    auto rearmWatch = [&]() {
        if (QFile::exists(paths.statusFile()) && !watcher.files().contains(paths.statusFile()))
            watcher.addPath(paths.statusFile());
        render();
    };
    QObject::connect(&watcher, &QFileSystemWatcher::fileChanged, rearmWatch);
    QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, rearmWatch);
    QObject::connect(&runner, &SyncRunner::statusUpdated, [&](const SyncStatus &) { render(); });
    QObject::connect(&runner, &SyncRunner::finished, [&](int, const QString &summary) {
        bannerMsg = summary;
        render();
    });

    QSocketNotifier stdinNotifier(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&stdinNotifier, &QSocketNotifier::activated, [&]() {
        char ch = 0;
        while (::read(STDIN_FILENO, &ch, 1) == 1) {
            if (ch == 'q' || ch == 'Q' || ch == 3) {
                runner.cancel();
                QCoreApplication::quit();
                return;
            }
            if (ch == 'r' || ch == 'R') {
                bannerMsg = QStringLiteral("Refreshed.");
                render();
            } else if (ch == 's' || ch == 'S') {
                if (!runner.isRunning()) {
                    bannerMsg = QStringLiteral("Starting sync (all)...");
                    render();
                    SyncOptions opts;
                    opts.target = QStringLiteral("all");
                    runner.start(opts);
                }
            } else if (ch == 'd' || ch == 'D') {
                if (!runner.isRunning()) {
                    bannerMsg = QStringLiteral("Starting dry run...");
                    render();
                    SyncOptions opts;
                    opts.target = QStringLiteral("all");
                    opts.dryRun = true;
                    runner.start(opts);
                }
            } else if (ch == 'p' || ch == 'P') {
                const AppConfig cfg = AppConfig::load(paths.configFile());
                SyncRunner::setPaused(paths, !cfg.paused);
                bannerMsg = !cfg.paused ? QStringLiteral("Automatic syncing paused.") : QStringLiteral("Automatic syncing resumed.");
                render();
            } else if (ch >= '1' && ch <= '9') {
                const int idx = ch - '1';
                const AppConfig cfg = AppConfig::load(paths.configFile());
                const QList<SyncProfile> profs = ProfileStore::loadAll(paths.unisonDir, cfg.disabledProfiles, cfg.nasMount);
                if (idx < profs.size() && !runner.isRunning()) {
                    bannerMsg = QStringLiteral("Syncing ") + profs[idx].name + QStringLiteral("...");
                    render();
                    SyncOptions opts;
                    opts.target = profs[idx].name;
                    runner.start(opts);
                }
            }
        }
    });

    render();
    return QCoreApplication::exec();
}

} // namespace

namespace Cli {

bool isCliCommand(const QStringList &args) {
    if (args.size() <= 1)
        return false;
    const QString &cmd = args[1];
    if (cmd == QStringLiteral("open"))
        return false;
    return true;
}

int run(const QStringList &args, const AppPaths &paths) {
    const QString cmd = args.size() > 1 ? args[1] : QStringLiteral("--help");
    const QStringList subArgs = args.mid(1);
    QTextStream out(stdout);
    QTextStream err(stderr);

    if (cmd == QStringLiteral("--help") || cmd == QStringLiteral("-h") || cmd == QStringLiteral("help")) {
        printUsage(out);
        return 0;
    }
    if (cmd == QStringLiteral("--version") || cmd == QStringLiteral("-v") || cmd == QStringLiteral("version")) {
        out << "unidrive 0.1.0\n";
        return 0;
    }
    if (cmd == QStringLiteral("status")) {
        return runStatus(paths, subArgs.contains(QStringLiteral("--json")));
    }
    if (cmd == QStringLiteral("history")) {
        return runHistory(paths, subArgs);
    }
    if (cmd == QStringLiteral("profiles")) {
        return runProfiles(paths, subArgs.contains(QStringLiteral("--json")));
    }
    if (cmd == QStringLiteral("backups")) {
        return runBackups(paths, subArgs);
    }
    if (cmd == QStringLiteral("pause") || cmd == QStringLiteral("resume")) {
        const bool pause = (cmd == QStringLiteral("pause"));
        QString errMsg;
        if (!SyncRunner::setPaused(paths, pause, &errMsg)) {
            err << "Failed: " << errMsg << "\n";
            return 1;
        }
        if (subArgs.contains(QStringLiteral("--json"))) {
            out << QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("paused"), pause}})
                                         .toJson(QJsonDocument::Compact))
                << "\n";
        } else {
            out << (pause ? "Automatic syncing paused.\n" : "Automatic syncing resumed.\n");
        }
        return 0;
    }
    if (cmd == QStringLiteral("sync")) {
        return runSync(paths, subArgs);
    }
    if (cmd == QStringLiteral("watch")) {
        return runWatch(paths);
    }
    if (cmd == QStringLiteral("tui")) {
        return runTui(paths);
    }

    err << "Unknown command: " << cmd << "\n\n";
    printUsage(err);
    return 2;
}

} // namespace Cli
