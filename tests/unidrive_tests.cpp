#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "backupstore.h"
#include "cli.h"
#include "config.h"
#include "paths.h"
#include "profile.h"
#include "statestore.h"
#include "syncrunner.h"
#include "theme.h"
#include "translator.h"
#include "unisonparser.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class UniDriveTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void backendTogglePauseAndProfileCrud() {
        QTemporaryDir dir;
        AppPaths paths;
        paths.unisonDir = dir.filePath("unison");
        paths.backupDir = paths.unisonDir + "/backup";
        paths.stateDir = dir.filePath("state");
        paths.configDir = dir.filePath("config");
        paths.lockFile = dir.filePath("lock");
        paths.systemdUserDir = dir.filePath("systemd");

        struct FakePicker : FilePicker {
            void pickDirectory(const QString &, const QString &) override {
                emit directoryPicked("/tmp/fake-folder");
            }
        } picker;

        Backend backend(paths, &picker);
        QVERIFY(!backend.paused());
        backend.togglePause();
        QVERIFY(backend.paused());
        QCOMPARE(backend.syncState(), QString("paused"));

        QVERIFY(backend.saveProfile("work", dir.filePath("local"), dir.filePath("remote"),
                                    "two-way", "Name *.tmp", true, 3, true));
        QCOMPARE(backend.profiles().size(), 1);
        QVERIFY(backend.addProfileIgnore("work", "Path .config/browser"));
        const QString ignoresText = backend.profiles().first().toMap().value("ignoresText").toString();
        QVERIFY(ignoresText.contains("Path .config/browser"));

        QVERIFY(QDir().mkpath(paths.stateDir));
        QVERIFY(write(paths.unisonLogFile("work"),
                      "Failed [.config/browser/State]: The source file /home/alice/.config/browser/State\n"
                      "has been modified during synchronization.  Transfer aborted.\n"
                      "[BGN] Copying ok.txt from /a to /b\n"));
        const QString detail = backend.lookupEventLogDetail("work", ".config/browser/State");
        QVERIFY(detail.contains("modified during synchronization"));

        QSignalSpy pickSpy(&backend, &Backend::folderPicked);
        backend.pickFolder("editLocal", "");
        QCOMPARE(pickSpy.count(), 1);
        QCOMPARE(pickSpy.first().at(1).toString(), QString("/tmp/fake-folder"));
    }

    void configSavesAndLoadsAtomically() {
        QTemporaryDir dir;
        const QString file = dir.filePath("config/config.json");
        AppConfig cfg;
        cfg.nasHost = "10.0.0.5";
        cfg.nasMount = "/mnt/testnas";
        cfg.paused = true;
        cfg.syncIntervalMin = 5;
        cfg.watchLocalChanges = true;
        cfg.disabledProfiles = {"archive"};
        QString err;
        QVERIFY2(cfg.save(file, &err), qPrintable(err));

        const AppConfig loaded = AppConfig::load(file);
        QCOMPARE(loaded.nasHost, QString("10.0.0.5"));
        QCOMPARE(loaded.nasMount, QString("/mnt/testnas"));
        QVERIFY(loaded.paused);
        QCOMPARE(loaded.syncIntervalMin, 5);
        QVERIFY(loaded.watchLocalChanges);
        QCOMPARE(loaded.disabledProfiles, QStringList{"archive"});
    }

    void profileStoreParsesAndWritesNfsv3SafeProfiles() {
        QTemporaryDir dir;
        SyncProfile prof;
        prof.name = "docs";
        prof.localRoot = "/home/user/Docs";
        prof.remoteRoot = "/mnt/synology/user/Drive/Docs";
        prof.mode = "two-way";
        prof.ignores = {"Name .DS_Store", "Path .cache"};
        prof.ignoreNots = {"Path .config/keep"};
        prof.maxBackups = 4;

        QString err;
        QVERIFY2(ProfileStore::saveProfile(dir.path(), dir.filePath("state"), prof, &err), qPrintable(err));

        QFile raw(dir.filePath("docs.prf"));
        QVERIFY(raw.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(raw.readAll());
        QVERIFY(text.contains("confirmbigdel = true"));
        QVERIFY(text.contains("perms = 0"));
        QVERIFY(text.contains("dontchmod = true"));
        QVERIFY(text.contains("ignoreinodenumbers = true"));
        QVERIFY(text.contains("backuploc = central"));

        const QList<SyncProfile> loaded = ProfileStore::loadAll(dir.path(), {}, "/mnt/synology");
        QCOMPARE(loaded.size(), 1);
        QCOMPARE(loaded[0].name, QString("docs"));
        QCOMPARE(loaded[0].localRoot, QString("/home/user/Docs"));
        QCOMPARE(loaded[0].remoteRoot, QString("/mnt/synology/user/Drive/Docs"));
        QCOMPARE(loaded[0].mode, QString("two-way"));
        QCOMPARE(loaded[0].maxBackups, 4);
        QCOMPARE(loaded[0].ignores, (QStringList{"Name .DS_Store", "Path .cache"}));
        QCOMPARE(loaded[0].ignoreNots, (QStringList{"Path .config/keep"}));
    }

    void unisonParserExtractsLiveProgressAndEvents() {
        UnisonParser parser("workstation", "/home/alice", "/mnt/nas/alice/Drive/Workstation", false);
        const QString sample =
            "Unison 2.54.0 (ocaml 5.4.1): Contacting server...\n"
            "Looking for changes\n"
            "\\ Documents/notes.md\r"
            "3 items will be synced, 1 skipped\n"
            "1.50 MiB to be synced from alice to Workstation\n"
            "Unison 2.54.0 started propagating changes\n"
            "[BGN] Copying Documents/notes.md from /home/alice to /mnt/nas/alice/Drive/Workstation\n"
            " 33%  0/3  (512 KiB of 1.50 MiB)   10.4 MiB/s    00:00:01 ETA\r"
            "[END] Copying Documents/notes.md\n"
            "[BGN] Updating file photos/a.jpg from /mnt/nas/alice/Drive/Workstation to /home/alice\n"
            "[END] Updating file photos/a.jpg\n"
            "[BGN] Deleting old.txt from /mnt/nas/alice/Drive/Workstation\n"
            "[END] Deleting old.txt\n"
            "Failed [.codex]: Error in copying locally:\n"
            "/home/alice/.codex/state.sqlite-wal: No such file or directory\n"
            "Failed [.config/chrome/Local State]: The source file /home/alice/.config/chrome/Local State\n"
            "has been modified during synchronization.  Transfer aborted.\n"
            "Synchronization complete at 19:15:00  (3 items transferred, 1 skipped, 2 failed)\n";

        // Feed in small chunks to verify streaming buffer handling.
        QList<ParsedEvent> events;
        for (qsizetype i = 0; i < sample.size(); i += 19)
            events.append(parser.feed(sample.mid(i, 19)));
        events.append(parser.finish());

        QCOMPARE(events.size(), 5);
        QCOMPARE(events[0].action, QString("upload"));
        QCOMPARE(events[0].path, QString("Documents/notes.md"));
        QCOMPARE(events[1].action, QString("download"));
        QCOMPARE(events[1].path, QString("photos/a.jpg"));
        QCOMPARE(events[2].action, QString("delete"));
        QCOMPARE(events[2].path, QString("old.txt"));
        QCOMPARE(events[3].action, QString("failed"));
        QCOMPARE(events[3].path, QString(".codex"));
        QVERIFY(events[3].message.contains("No such file or directory"));
        QCOMPARE(events[4].action, QString("failed"));
        QCOMPARE(events[4].path, QString(".config/chrome/Local State"));
        QVERIFY(events[4].message.contains("modified during synchronization"));

        QCOMPARE(parser.progress().percent, 100);
        QCOMPARE(parser.progress().transferred, 3);
        QCOMPARE(parser.progress().skipped, 1);
        QCOMPARE(parser.progress().failed, 2);
        QCOMPARE(parser.progress().rateText, QString("10.4 MiB/s"));
        QCOMPARE(UnisonParser::parseHumanBytes("1.50 MiB"), static_cast<qint64>(1572864));
    }

    void stateStorePersistsStatusAndPrunesHistory() {
        QTemporaryDir dir;
        AppPaths paths;
        paths.stateDir = dir.filePath("state");
        StateStore store(paths);

        SyncStatus st;
        st.state = "idle";
        st.nas.reachable = true;
        st.nas.mounted = true;
        st.lastRunAt = "2026-12-20T19:00:00-05:00";
        QVERIFY(store.saveStatus(st));

        const SyncStatus loaded = store.loadStatus();
        QCOMPARE(loaded.state, QString("idle"));
        QVERIFY(loaded.nas.mounted);
        QCOMPARE(loaded.lastRunAt, QString("2026-12-20T19:00:00-05:00"));

        QList<SyncEvent> batch;
        for (int i = 0; i < 80; ++i) {
            SyncEvent e;
            e.ts = QStringLiteral("2026-12-20T19:%1:00-05:00").arg(i % 60, 2, 10, QLatin1Char('0'));
            e.profile = (i % 2 == 0) ? "shared" : "workstation";
            e.action = (i % 3 == 0) ? "upload" : "download";
            e.path = QStringLiteral("file_%1.txt").arg(i);
            batch.append(e);
        }
        QVERIFY(store.appendHistory(batch, 60));

        const QList<SyncEvent> all = store.readHistory(200);
        QCOMPARE(all.size(), 60);
        // Newest first.
        QCOMPARE(all.first().path, QString("file_79.txt"));
        QCOMPARE(all.last().path, QString("file_20.txt"));

        const QList<SyncEvent> filtered = store.readHistory(200, "shared", "upload");
        QVERIFY(!filtered.isEmpty());
        for (const SyncEvent &e : filtered) {
            QCOMPARE(e.profile, QString("shared"));
            QCOMPARE(e.action, QString("upload"));
        }
    }

    void backupStoreScansAndRestoresSafely() {
        QTemporaryDir dir;
        const QString localRoot = dir.filePath("local");
        const QString backupDir = dir.filePath("backup");
        QVERIFY(QDir().mkpath(localRoot + "/notes"));
        QVERIFY(QDir().mkpath(backupDir + "/notes"));
        QVERIFY(write(localRoot + "/notes/plan.md", "new version"));
        QVERIFY(write(backupDir + "/notes/.bak.1.plan.md", "old version"));

        SyncProfile p;
        p.name = "shared";
        p.localRoot = localRoot;
        p.remoteRoot = dir.filePath("remote");

        const QList<BackupEntry> entries = BackupStore::scan(backupDir, {p});
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries[0].relativePath, QString("notes/plan.md"));
        QCOMPARE(entries[0].versionLabel, QString("v1"));
        QCOMPARE(entries[0].originalPath, localRoot + "/notes/plan.md");

        QString err;
        QVERIFY2(BackupStore::restore(entries[0], &err), qPrintable(err));

        QFile restored(localRoot + "/notes/plan.md");
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), QByteArray("old version"));

        // Safety pre-restore copy must exist.
        const QStringList safetyCopies = QDir(localRoot + "/notes").entryList({"plan.md.pre-restore.*"}, QDir::Files);
        QCOMPARE(safetyCopies.size(), 1);
    }

    void syncRunnerExecutesRealTwoWayUnisonAndDryRun() {
        QTemporaryDir dir;
        AppPaths paths;
        paths.unisonDir = dir.filePath("unison");
        paths.backupDir = paths.unisonDir + "/backup";
        paths.stateDir = dir.filePath("state");
        paths.configDir = dir.filePath("config");
        paths.lockFile = dir.filePath("unidrive.lock");
        paths.systemdUserDir = dir.filePath("systemd");

        const QString localRoot = dir.filePath("local");
        const QString remoteRoot = dir.filePath("remote");
        QVERIFY(QDir().mkpath(localRoot));
        QVERIFY(QDir().mkpath(remoteRoot));
        QVERIFY(write(localRoot + "/from_local.txt", "hello from local"));
        QVERIFY(write(remoteRoot + "/from_nas.txt", "hello from nas"));

        SyncProfile prof;
        prof.name = "testprof";
        prof.localRoot = localRoot;
        prof.remoteRoot = remoteRoot;
        prof.mode = "two-way";
        QVERIFY(ProfileStore::saveProfile(paths.unisonDir, paths.stateDir, prof));

        SyncRunner runner(paths);
        runner.setNotificationsEnabledOverride(false);
        runner.setGuardFunction([](const AppConfig &, const QList<SyncProfile> &) {
            return GuardResult{true, true, {}};
        });

        // 1. Live 2-way sync.
        QSignalSpy doneSpy(&runner, &SyncRunner::finished);
        SyncOptions opts;
        opts.target = "testprof";
        runner.start(opts);
        QTRY_COMPARE_WITH_TIMEOUT(doneSpy.count(), 1, 15000);
        QCOMPARE(doneSpy.first().at(0).toInt(), 0);

        QVERIFY(QFile::exists(remoteRoot + "/from_local.txt"));
        QVERIFY(QFile::exists(localRoot + "/from_nas.txt"));

        StateStore store(paths);
        const SyncStatus st = store.loadStatus();
        QCOMPARE(st.state, QString("idle"));
        QCOMPARE(st.profiles.size(), 1);
        QCOMPARE(st.profiles[0].lastTransferred, 2);
        QCOMPARE(st.recentEvents.size(), 2);
        QCOMPARE(store.readHistory(50).size(), 2);

        // 2. Dry run after an edit must NOT copy the file yet.
        QVERIFY(write(localRoot + "/dry_only.txt", "preview me"));
        QSignalSpy drySpy(&runner, &SyncRunner::dryRunEventsReady);
        doneSpy.clear();
        SyncOptions dryOpts;
        dryOpts.target = "testprof";
        dryOpts.dryRun = true;
        runner.start(dryOpts);
        QTRY_COMPARE_WITH_TIMEOUT(doneSpy.count(), 1, 15000);
        QVERIFY(!QFile::exists(remoteRoot + "/dry_only.txt"));
        QCOMPARE(drySpy.count(), 1);

        // 3. Offline guard transitions quietly to offline with exit 0.
        runner.setGuardFunction([](const AppConfig &, const QList<SyncProfile> &) {
            return GuardResult{false, false, "NAS unreachable"};
        });
        doneSpy.clear();
        runner.start(opts);
        QTRY_COMPARE_WITH_TIMEOUT(doneSpy.count(), 1, 5000);
        QCOMPARE(doneSpy.first().at(0).toInt(), 0);
        QCOMPARE(store.loadStatus().state, QString("offline"));

        // 4. Paused scheduled run skips quietly.
        QVERIFY(SyncRunner::setPaused(paths, true));
        doneSpy.clear();
        SyncOptions schedOpts;
        schedOpts.target = "all";
        schedOpts.scheduled = true;
        runner.start(schedOpts);
        QTRY_COMPARE_WITH_TIMEOUT(doneSpy.count(), 1, 5000);
        QCOMPARE(doneSpy.first().at(0).toInt(), 0);
        QCOMPARE(store.loadStatus().state, QString("paused"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme, and paths so the test never depends on the desktop's.
        QTemporaryDir dir;
        AppPaths paths;
        paths.unisonDir = dir.filePath("unison");
        paths.backupDir = paths.unisonDir + "/backup";
        paths.stateDir = dir.filePath("state");
        paths.configDir = dir.filePath("config");
        paths.lockFile = dir.filePath("lock");
        paths.systemdUserDir = dir.filePath("systemd");

        SyncProfile sampleProf;
        sampleProf.name = "shared";
        sampleProf.localRoot = dir.filePath("local_shared");
        sampleProf.remoteRoot = dir.filePath("remote_shared");
        QVERIFY(ProfileStore::saveProfile(paths.unisonDir, paths.stateDir, sampleProf));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        struct NoopPicker : FilePicker {
            void pickDirectory(const QString &, const QString &) override { emit cancelled(); }
        } picker;
        Backend backend(paths, &picker);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Keyboard tab switching (1-4)
        QCOMPARE(window->property("tab").toInt(), 0);
        QTest::keyClick(window, '2');
        QTRY_COMPARE(window->property("tab").toInt(), 1);
        QTest::keyClick(window, '3');
        QTRY_COMPARE(window->property("tab").toInt(), 2);
        QTest::keyClick(window, '4');
        QTRY_COMPARE(window->property("tab").toInt(), 3);
        QTest::keyClick(window, '1');
        QTRY_COMPARE(window->property("tab").toInt(), 0);

        // Pause toggle via P key
        QVERIFY(!backend.paused());
        QTest::keyClick(window, 'p');
        QTRY_VERIFY(backend.paused());
        auto *statusLabel = item(window->contentItem(), "statusLabel");
        QVERIFY(statusLabel);
        QCOMPARE(statusLabel->property("text").toString(), QString("Paused"));

        // The Sync Now caption reads on the accent: black on the fallback yellow.
        auto *button = item(window->contentItem(), "syncNowButton");
        QVERIFY(button);
        QCOMPARE(button->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // Help overlay opens on ? and closes on Escape
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // New profile dialog opens on N and closes on Escape
        auto *newDialog = window->findChild<QObject *>("newProfileDialog");
        QVERIFY(newDialog);
        QTest::keyClick(window, 'n');
        QTRY_VERIFY(newDialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!newDialog->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(UniDriveTests)
#include "unidrive_tests.moc"
