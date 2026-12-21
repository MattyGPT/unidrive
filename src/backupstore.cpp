#include "backupstore.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>

QJsonObject BackupEntry::toJson() const {
    return QJsonObject{
        {QStringLiteral("backupPath"), backupPath},
        {QStringLiteral("relativePath"), relativePath},
        {QStringLiteral("originalPath"), originalPath},
        {QStringLiteral("profileName"), profileName},
        {QStringLiteral("versionLabel"), versionLabel},
        {QStringLiteral("sizeBytes"), sizeBytes},
        {QStringLiteral("modifiedAt"), modifiedAt},
    };
}

QString BackupStore::stripUnisonVersionPrefix(const QString &relPath, QString *versionLabelOut) {
    // Unison central backup names look like: "path/to/.bak.1.filename.txt" or "path/to/filename.txt"
    const QFileInfo info(relPath);
    const QString base = info.fileName();
    static const QRegularExpression bakRe(QStringLiteral(R"(^\.bak\.(\d+)\.(.+)$)"));
    const QRegularExpressionMatch m = bakRe.match(base);
    if (m.hasMatch()) {
        if (versionLabelOut)
            *versionLabelOut = QStringLiteral("v") + m.captured(1);
        const QString dir = info.path();
        return (dir.isEmpty() || dir == QStringLiteral(".")) ? m.captured(2) : (dir + QLatin1Char('/') + m.captured(2));
    }
    if (versionLabelOut)
        *versionLabelOut = QStringLiteral("latest");
    return relPath;
}

QList<BackupEntry> BackupStore::scan(const QString &backupDir, const QList<SyncProfile> &profiles) {
    QList<BackupEntry> entries;
    const QDir root(backupDir);
    if (!root.exists())
        return entries;

    QDirIterator it(backupDir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString filePath = it.next();
        const QFileInfo info(filePath);
        const QString rel = root.relativeFilePath(filePath);

        QString version;
        const QString cleanedRel = stripUnisonVersionPrefix(rel, &version);

        BackupEntry entry;
        entry.backupPath = filePath;
        entry.relativePath = cleanedRel;
        entry.versionLabel = version;
        entry.sizeBytes = info.size();
        entry.modifiedAt = info.lastModified().toString(Qt::ISODate);

        // Try to match to a profile whose localRoot contains the file or its parent directory.
        for (const SyncProfile &p : profiles) {
            const QString candidate = p.localRoot + QLatin1Char('/') + cleanedRel;
            if (QFileInfo::exists(candidate) || QFileInfo::exists(QFileInfo(candidate).absolutePath())) {
                entry.profileName = p.name;
                entry.originalPath = candidate;
                break;
            }
        }
        if (entry.originalPath.isEmpty() && !profiles.isEmpty()) {
            entry.profileName = profiles.first().name;
            entry.originalPath = profiles.first().localRoot + QLatin1Char('/') + cleanedRel;
        }
        entries.append(entry);
    }

    std::sort(entries.begin(), entries.end(), [](const BackupEntry &a, const BackupEntry &b) {
        return a.modifiedAt > b.modifiedAt;
    });
    return entries;
}

bool BackupStore::restore(const BackupEntry &entry, QString *error) {
    if (entry.backupPath.isEmpty() || entry.originalPath.isEmpty()) {
        if (error)
            *error = QStringLiteral("Missing backup or target path.");
        return false;
    }

    QFile src(entry.backupPath);
    if (!src.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("Cannot open backup: ") + src.errorString();
        return false;
    }

    const QFileInfo dstInfo(entry.originalPath);
    if (!QDir().mkpath(dstInfo.absolutePath())) {
        if (error)
            *error = QStringLiteral("Cannot create parent folder: ") + dstInfo.absolutePath();
        return false;
    }

    // Preserve any existing file by saving a timestamped safety copy before overwriting.
    if (dstInfo.exists() && dstInfo.isFile()) {
        const QString safety = entry.originalPath + QStringLiteral(".pre-restore.")
            + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        if (!QFile::copy(entry.originalPath, safety)) {
            if (error)
                *error = QStringLiteral("Could not create safety copy before restore: ") + safety;
            return false;
        }
    }

    QSaveFile dst(entry.originalPath);
    dst.setDirectWriteFallback(false);
    if (!dst.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("Cannot write target: ") + dst.errorString();
        return false;
    }

    constexpr qint64 kChunk = 64 * 1024;
    while (!src.atEnd()) {
        const QByteArray buf = src.read(kChunk);
        if (buf.isEmpty() && src.error() != QFileDevice::NoError) {
            dst.cancelWriting();
            if (error)
                *error = src.errorString();
            return false;
        }
        if (dst.write(buf) != buf.size()) {
            dst.cancelWriting();
            if (error)
                *error = dst.errorString();
            return false;
        }
    }

    if (!dst.commit()) {
        if (error)
            *error = QStringLiteral("Could not commit restored file: ") + dst.errorString();
        return false;
    }
    return true;
}
