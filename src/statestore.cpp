#include "statestore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QSaveFile>
#include <QTextStream>

QJsonObject NasState::toJson() const {
    return QJsonObject{
        {QStringLiteral("host"), host},
        {QStringLiteral("mount"), mount},
        {QStringLiteral("reachable"), reachable},
        {QStringLiteral("mounted"), mounted},
    };
}

NasState NasState::fromJson(const QJsonObject &obj) {
    NasState n;
    n.host = obj.value(QStringLiteral("host")).toString(n.host);
    n.mount = obj.value(QStringLiteral("mount")).toString(n.mount);
    n.reachable = obj.value(QStringLiteral("reachable")).toBool(false);
    n.mounted = obj.value(QStringLiteral("mounted")).toBool(false);
    return n;
}

QJsonObject ActiveSync::toJson() const {
    return QJsonObject{
        {QStringLiteral("running"), running},
        {QStringLiteral("dryRun"), dryRun},
        {QStringLiteral("profile"), profile},
        {QStringLiteral("phase"), phase},
        {QStringLiteral("currentFile"), currentFile},
        {QStringLiteral("direction"), direction},
        {QStringLiteral("percent"), percent},
        {QStringLiteral("itemsDone"), itemsDone},
        {QStringLiteral("itemsTotal"), itemsTotal},
        {QStringLiteral("bytesDone"), bytesDone},
        {QStringLiteral("bytesTotal"), bytesTotal},
        {QStringLiteral("rateText"), rateText},
        {QStringLiteral("etaText"), etaText},
    };
}

ActiveSync ActiveSync::fromJson(const QJsonObject &obj) {
    ActiveSync a;
    a.running = obj.value(QStringLiteral("running")).toBool(false);
    a.dryRun = obj.value(QStringLiteral("dryRun")).toBool(false);
    a.profile = obj.value(QStringLiteral("profile")).toString();
    a.phase = obj.value(QStringLiteral("phase")).toString();
    a.currentFile = obj.value(QStringLiteral("currentFile")).toString();
    a.direction = obj.value(QStringLiteral("direction")).toString();
    a.percent = obj.value(QStringLiteral("percent")).toInt(0);
    a.itemsDone = obj.value(QStringLiteral("itemsDone")).toInt(0);
    a.itemsTotal = obj.value(QStringLiteral("itemsTotal")).toInt(0);
    a.bytesDone = static_cast<qint64>(obj.value(QStringLiteral("bytesDone")).toDouble(0));
    a.bytesTotal = static_cast<qint64>(obj.value(QStringLiteral("bytesTotal")).toDouble(0));
    a.rateText = obj.value(QStringLiteral("rateText")).toString();
    a.etaText = obj.value(QStringLiteral("etaText")).toString();
    return a;
}

QJsonObject ProfileStatus::toJson() const {
    return QJsonObject{
        {QStringLiteral("name"), name},
        {QStringLiteral("localRoot"), localRoot},
        {QStringLiteral("remoteRoot"), remoteRoot},
        {QStringLiteral("mode"), mode},
        {QStringLiteral("enabled"), enabled},
        {QStringLiteral("state"), state},
        {QStringLiteral("lastSyncAt"), lastSyncAt},
        {QStringLiteral("lastError"), lastError},
        {QStringLiteral("lastSummary"), QJsonObject{
            {QStringLiteral("transferred"), lastTransferred},
            {QStringLiteral("skipped"), lastSkipped},
            {QStringLiteral("failed"), lastFailed},
        }},
    };
}

ProfileStatus ProfileStatus::fromJson(const QJsonObject &obj) {
    ProfileStatus p;
    p.name = obj.value(QStringLiteral("name")).toString();
    p.localRoot = obj.value(QStringLiteral("localRoot")).toString();
    p.remoteRoot = obj.value(QStringLiteral("remoteRoot")).toString();
    p.mode = obj.value(QStringLiteral("mode")).toString(QStringLiteral("two-way"));
    p.enabled = obj.value(QStringLiteral("enabled")).toBool(true);
    p.state = obj.value(QStringLiteral("state")).toString(QStringLiteral("idle"));
    p.lastSyncAt = obj.value(QStringLiteral("lastSyncAt")).toString();
    p.lastError = obj.value(QStringLiteral("lastError")).toString();
    const QJsonObject sum = obj.value(QStringLiteral("lastSummary")).toObject();
    p.lastTransferred = sum.value(QStringLiteral("transferred")).toInt(0);
    p.lastSkipped = sum.value(QStringLiteral("skipped")).toInt(0);
    p.lastFailed = sum.value(QStringLiteral("failed")).toInt(0);
    return p;
}

QJsonObject SyncEvent::toJson() const {
    return QJsonObject{
        {QStringLiteral("ts"), ts},
        {QStringLiteral("runId"), runId},
        {QStringLiteral("profile"), profile},
        {QStringLiteral("action"), action},
        {QStringLiteral("path"), path},
        {QStringLiteral("message"), message},
        {QStringLiteral("bytes"), bytes},
    };
}

SyncEvent SyncEvent::fromJson(const QJsonObject &obj) {
    SyncEvent e;
    e.ts = obj.value(QStringLiteral("ts")).toString();
    e.runId = obj.value(QStringLiteral("runId")).toString();
    e.profile = obj.value(QStringLiteral("profile")).toString();
    e.action = obj.value(QStringLiteral("action")).toString();
    e.path = obj.value(QStringLiteral("path")).toString();
    e.message = obj.value(QStringLiteral("message")).toString();
    e.bytes = static_cast<qint64>(obj.value(QStringLiteral("bytes")).toDouble(0));
    return e;
}

QJsonObject SyncStatus::toJson() const {
    QJsonArray profArr;
    for (const ProfileStatus &p : profiles)
        profArr.append(p.toJson());

    QJsonArray evArr;
    for (const SyncEvent &e : recentEvents)
        evArr.append(e.toJson());

    return QJsonObject{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("state"), state},
        {QStringLiteral("paused"), paused},
        {QStringLiteral("nas"), nas.toJson()},
        {QStringLiteral("active"), active.toJson()},
        {QStringLiteral("lastRunAt"), lastRunAt},
        {QStringLiteral("nextRunAt"), nextRunAt},
        {QStringLiteral("lastError"), lastError},
        {QStringLiteral("profiles"), profArr},
        {QStringLiteral("recentEvents"), evArr},
    };
}

SyncStatus SyncStatus::fromJson(const QJsonObject &obj) {
    SyncStatus s;
    s.state = obj.value(QStringLiteral("state")).toString(QStringLiteral("idle"));
    s.paused = obj.value(QStringLiteral("paused")).toBool(false);
    s.nas = NasState::fromJson(obj.value(QStringLiteral("nas")).toObject());
    s.active = ActiveSync::fromJson(obj.value(QStringLiteral("active")).toObject());
    s.lastRunAt = obj.value(QStringLiteral("lastRunAt")).toString();
    s.nextRunAt = obj.value(QStringLiteral("nextRunAt")).toString();
    s.lastError = obj.value(QStringLiteral("lastError")).toString();
    for (const QJsonValue &v : obj.value(QStringLiteral("profiles")).toArray())
        s.profiles.append(ProfileStatus::fromJson(v.toObject()));
    for (const QJsonValue &v : obj.value(QStringLiteral("recentEvents")).toArray())
        s.recentEvents.append(SyncEvent::fromJson(v.toObject()));
    return s;
}

StateStore::StateStore(AppPaths paths) : m_paths(std::move(paths)) {}

SyncStatus StateStore::loadStatus() const {
    QFile file(m_paths.statusFile());
    if (!file.open(QIODevice::ReadOnly))
        return SyncStatus{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return SyncStatus{};
    return SyncStatus::fromJson(doc.object());
}

bool StateStore::saveStatus(const SyncStatus &status, QString *error) const {
    if (!QDir().mkpath(m_paths.stateDir)) {
        if (error)
            *error = QStringLiteral("Could not create state directory: ") + m_paths.stateDir;
        return false;
    }

    QSaveFile file(m_paths.statusFile());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    const QByteArray payload = QJsonDocument(status.toJson()).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool StateStore::appendHistory(const QList<SyncEvent> &events, int maxEntries, QString *error) const {
    if (events.isEmpty())
        return true;
    if (!QDir().mkpath(m_paths.stateDir)) {
        if (error)
            *error = QStringLiteral("Could not create state directory: ") + m_paths.stateDir;
        return false;
    }

    const QString path = m_paths.historyFile();
    QList<QByteArray> existingLines;
    if (QFile in(path); in.open(QIODevice::ReadOnly)) {
        while (!in.atEnd()) {
            const QByteArray line = in.readLine().trimmed();
            if (!line.isEmpty())
                existingLines.append(line);
        }
    }

    for (const SyncEvent &ev : events) {
        existingLines.append(QJsonDocument(ev.toJson()).toJson(QJsonDocument::Compact));
    }

    const int cap = qMax(50, maxEntries);
    if (existingLines.size() > cap) {
        existingLines = existingLines.mid(existingLines.size() - cap);
    }

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    for (const QByteArray &line : existingLines) {
        file.write(line);
        file.write("\n");
    }
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

QList<SyncEvent> StateStore::readHistory(int limit, const QString &profileFilter, const QString &actionFilter) const {
    QList<SyncEvent> result;
    QFile file(m_paths.historyFile());
    if (!file.open(QIODevice::ReadOnly))
        return result;

    QList<SyncEvent> all;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject())
            continue;
        const SyncEvent ev = SyncEvent::fromJson(doc.object());
        if (!profileFilter.isEmpty() && ev.profile != profileFilter)
            continue;
        if (!actionFilter.isEmpty() && ev.action != actionFilter)
            continue;
        all.append(ev);
    }

    // Return newest first, up to limit.
    const int count = limit > 0 ? qMin(limit, static_cast<int>(all.size())) : static_cast<int>(all.size());
    result.reserve(count);
    for (int i = static_cast<int>(all.size()) - 1; i >= static_cast<int>(all.size()) - count; --i)
        result.append(all[i]);
    return result;
}

void StateStore::appendLogLine(const QString &message) const {
    QDir().mkpath(m_paths.stateDir);
    QFile file(m_paths.appLogFile());
    if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&file);
        out << '[' << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) << "] "
            << message << '\n';
    }
}

QString StateStore::queryNextTimerRun(const QString &timerUnit) {
    QProcess proc;
    proc.start(QStringLiteral("systemctl"),
               {QStringLiteral("--user"), QStringLiteral("list-timers"), timerUnit, QStringLiteral("--output=json")});
    if (proc.waitForFinished(1500) && proc.exitCode() == 0) {
        const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput());
        if (doc.isArray() && !doc.array().isEmpty()) {
            const QJsonObject obj = doc.array().first().toObject();
            const QJsonValue nextVal = obj.value(QStringLiteral("next"));
            if (nextVal.isDouble()) {
                const qint64 usec = static_cast<qint64>(nextVal.toDouble());
                if (usec > 0)
                    return QDateTime::fromMSecsSinceEpoch(usec / 1000).toString(Qt::ISODate);
            }
        }
    }
    return {};
}
