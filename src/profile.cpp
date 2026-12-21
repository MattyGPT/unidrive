#include "profile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextStream>
#include <algorithm>

namespace {

bool isRemotePath(const QString &path, const QString &nasMount) {
    if (path.startsWith(QStringLiteral("ssh://")) || path.startsWith(QStringLiteral("socket://")))
        return true;
    if (!nasMount.isEmpty() && (path == nasMount || path.startsWith(nasMount + QLatin1Char('/'))))
        return true;
    return false;
}

} // namespace

QJsonObject SyncProfile::toJson() const {
    QJsonArray ignoreArr;
    for (const QString &item : ignores)
        ignoreArr.append(item);
    QJsonArray ignoreNotArr;
    for (const QString &item : ignoreNots)
        ignoreNotArr.append(item);

    return QJsonObject{
        {QStringLiteral("name"), name},
        {QStringLiteral("filePath"), filePath},
        {QStringLiteral("localRoot"), localRoot},
        {QStringLiteral("remoteRoot"), remoteRoot},
        {QStringLiteral("mode"), mode},
        {QStringLiteral("ignores"), ignoreArr},
        {QStringLiteral("ignoreNots"), ignoreNotArr},
        {QStringLiteral("logFile"), logFile},
        {QStringLiteral("confirmBigDel"), confirmBigDel},
        {QStringLiteral("enabled"), enabled},
        {QStringLiteral("maxBackups"), maxBackups},
    };
}

bool ProfileStore::isValidProfileName(const QString &name) {
    static const QRegularExpression validRe(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_-]{0,47}$"));
    return validRe.match(name).hasMatch();
}

SyncProfile ProfileStore::loadFile(const QString &filePath, bool enabled, const QString &nasMount) {
    SyncProfile p;
    const QFileInfo info(filePath);
    p.name = info.completeBaseName();
    p.filePath = info.absoluteFilePath();
    p.enabled = enabled;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return p;

    QStringList roots;
    QString forceValue;
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed().toLower();
        const QString value = line.mid(eq + 1).trimmed();
        if (key == QStringLiteral("root")) {
            roots.append(value);
        } else if (key == QStringLiteral("ignore")) {
            p.ignores.append(value);
        } else if (key == QStringLiteral("ignorenot")) {
            p.ignoreNots.append(value);
        } else if (key == QStringLiteral("logfile")) {
            p.logFile = value;
        } else if (key == QStringLiteral("confirmbigdel")) {
            p.confirmBigDel = (value.toLower() != QStringLiteral("false"));
        } else if (key == QStringLiteral("maxbackups")) {
            bool ok = false;
            const int n = value.toInt(&ok);
            if (ok && n >= 0)
                p.maxBackups = n;
        } else if (key == QStringLiteral("force")) {
            forceValue = value;
        }
    }

    if (roots.size() >= 2) {
        if (isRemotePath(roots[0], nasMount) && !isRemotePath(roots[1], nasMount)) {
            p.remoteRoot = roots[0];
            p.localRoot = roots[1];
        } else {
            p.localRoot = roots[0];
            p.remoteRoot = roots[1];
        }
    } else if (roots.size() == 1) {
        p.localRoot = roots[0];
    }

    if (!forceValue.isEmpty()) {
        if (forceValue == p.localRoot)
            p.mode = QStringLiteral("push");
        else if (forceValue == p.remoteRoot)
            p.mode = QStringLiteral("pull");
    }

    return p;
}

QList<SyncProfile> ProfileStore::loadAll(const QString &unisonDir, const QStringList &disabledProfiles,
                                         const QString &nasMount) {
    QList<SyncProfile> list;
    const QDir dir(unisonDir);
    if (!dir.exists())
        return list;

    const QFileInfoList entries = dir.entryInfoList({QStringLiteral("*.prf")}, QDir::Files, QDir::Name);
    for (const QFileInfo &info : entries) {
        const QString name = info.completeBaseName();
        if (name == QStringLiteral("default"))
            continue;
        SyncProfile p = loadFile(info.absoluteFilePath(), !disabledProfiles.contains(name), nasMount);
        if (p.isValid())
            list.append(p);
    }

    // Keep "shared" first if present, then alphabetical for stable ordering.
    std::stable_sort(list.begin(), list.end(), [](const SyncProfile &a, const SyncProfile &b) {
        if (a.name == QStringLiteral("shared") && b.name != QStringLiteral("shared"))
            return true;
        if (b.name == QStringLiteral("shared") && a.name != QStringLiteral("shared"))
            return false;
        return a.name.toLower() < b.name.toLower();
    });
    return list;
}

bool ProfileStore::saveProfile(const QString &unisonDir, const QString &stateDir, const SyncProfile &profile,
                               QString *error) {
    if (!isValidProfileName(profile.name)) {
        if (error)
            *error = QStringLiteral("Invalid profile name (use letters, digits, hyphens, underscores).");
        return false;
    }
    if (profile.localRoot.trimmed().isEmpty() || profile.remoteRoot.trimmed().isEmpty()) {
        if (error)
            *error = QStringLiteral("Both local and NAS folders are required.");
        return false;
    }
    if (!QDir().mkpath(unisonDir)) {
        if (error)
            *error = QStringLiteral("Could not create Unison directory: ") + unisonDir;
        return false;
    }

    const QString path = unisonDir + QLatin1Char('/') + profile.name + QStringLiteral(".prf");
    QStringList out;
    out << QStringLiteral("# Managed by UniDrive (Unison NFSv3-safe profile)");
    out << QStringLiteral("root = ") + profile.localRoot.trimmed();
    out << QStringLiteral("root = ") + profile.remoteRoot.trimmed();
    out << QString();
    out << QStringLiteral("# Sync behavior");
    out << QStringLiteral("auto = true");
    out << QStringLiteral("batch = true");
    if (profile.mode == QStringLiteral("push")) {
        out << QStringLiteral("force = ") + profile.localRoot.trimmed();
    } else if (profile.mode == QStringLiteral("pull")) {
        out << QStringLiteral("force = ") + profile.remoteRoot.trimmed();
    } else {
        out << QStringLiteral("prefer = newer");
    }
    out << QStringLiteral("confirmbigdel = ") + (profile.confirmBigDel ? QStringLiteral("true") : QStringLiteral("false"));
    out << QString();
    out << QStringLiteral("# Synology NFSv3 compatibility");
    out << QStringLiteral("perms = 0");
    out << QStringLiteral("dontchmod = true");
    out << QStringLiteral("times = true");
    out << QStringLiteral("fastcheck = true");
    out << QStringLiteral("ignoreinodenumbers = true");
    out << QStringLiteral("links = true");
    out << QString();
    out << QStringLiteral("# Central backups");
    out << QStringLiteral("backup = Name *");
    out << QStringLiteral("backuploc = central");
    out << QStringLiteral("maxbackups = ") + QString::number(qBound(1, profile.maxBackups, 20));
    out << QString();
    out << QStringLiteral("# Exclusions");

    QStringList ignores = profile.ignores;
    if (ignores.isEmpty()) {
        ignores = {
            QStringLiteral("Name .DS_Store"),
            QStringLiteral("Name @eaDir"),
            QStringLiteral("Name .sync"),
            QStringLiteral("Name *_CaseConflict*"),
            QStringLiteral("Name *.lock"),
            QStringLiteral("Name *.tmp"),
            QStringLiteral("Name .unison.*"),
        };
    }
    for (const QString &ig : ignores) {
        const QString trimmed = ig.trimmed();
        if (!trimmed.isEmpty())
            out << QStringLiteral("ignore = ") + trimmed;
    }
    for (const QString &ign : profile.ignoreNots) {
        const QString trimmed = ign.trimmed();
        if (!trimmed.isEmpty())
            out << QStringLiteral("ignorenot = ") + trimmed;
    }

    const QString logFile = profile.logFile.trimmed().isEmpty()
        ? (stateDir + QStringLiteral("/unison-") + profile.name + QStringLiteral(".log"))
        : profile.logFile.trimmed();
    out << QString();
    out << QStringLiteral("logfile = ") + logFile;

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    const QByteArray data = (out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    if (file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool ProfileStore::deleteProfile(const QString &unisonDir, const QString &name, QString *error) {
    if (!isValidProfileName(name)) {
        if (error)
            *error = QStringLiteral("Invalid profile name.");
        return false;
    }
    const QString path = unisonDir + QLatin1Char('/') + name + QStringLiteral(".prf");
    if (!QFile::exists(path)) {
        if (error)
            *error = QStringLiteral("Profile does not exist: ") + name;
        return false;
    }
    if (!QFile::remove(path)) {
        if (error)
            *error = QStringLiteral("Could not delete profile file: ") + path;
        return false;
    }
    return true;
}
