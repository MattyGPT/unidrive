#pragma once

#include <QDir>
#include <QStandardPaths>
#include <QString>

struct AppPaths {
    QString unisonDir;
    QString backupDir;
    QString stateDir;
    QString configDir;
    QString lockFile;
    QString systemdUserDir;

    static AppPaths defaults() {
        const QString home = QDir::homePath();
        const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR", QStringLiteral("/tmp"));
        AppPaths p;
        p.unisonDir = home + QStringLiteral("/.unison");
        p.backupDir = p.unisonDir + QStringLiteral("/backup");
        p.stateDir = home + QStringLiteral("/.local/state/nas-sync");
        p.configDir = home + QStringLiteral("/.config/unidrive");
        p.lockFile = runtimeDir + QStringLiteral("/nas-sync.lock");
        p.systemdUserDir = home + QStringLiteral("/.config/systemd/user");
        return p;
    }

    QString statusFile() const { return stateDir + QStringLiteral("/status.json"); }
    QString historyFile() const { return stateDir + QStringLiteral("/history.jsonl"); }
    QString configFile() const { return configDir + QStringLiteral("/config.json"); }
    QString appLogFile() const { return stateDir + QStringLiteral("/nas-sync.log"); }
    QString unisonLogFile(const QString &profile) const {
        return stateDir + QStringLiteral("/unison-") + profile + QStringLiteral(".log");
    }
    QString timerFile() const { return systemdUserDir + QStringLiteral("/nas-sync.timer"); }
    QString serviceFile() const { return systemdUserDir + QStringLiteral("/nas-sync.service"); }
};
