#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

struct ParsedEvent {
    QString ts;
    QString profile;
    QString action; // "upload", "download", "delete", "failed", "skipped", "conflict", "dry_upload", "dry_download", "dry_delete"
    QString path;
    QString message;
    qint64 bytes = 0;
};

struct ParsedProgress {
    QString phase;       // "scanning", "reconciling", "propagating", "complete"
    QString currentFile;
    QString direction;   // "upload", "download", "delete", ""
    int percent = 0;
    int itemsDone = 0;
    int itemsTotal = 0;
    qint64 bytesDone = 0;
    qint64 bytesTotal = 0;
    QString rateText;
    QString etaText;
    int transferred = 0;
    int skipped = 0;
    int failed = 0;
    bool nothingToDo = false;
    bool sawProceedPrompt = false;
};

class UnisonParser {
public:
    UnisonParser(const QString &profileName, const QString &localRoot, const QString &remoteRoot, bool dryRun = false);

    // Feed arbitrary stdout/stderr bytes from QProcess; returns newly completed events.
    QList<ParsedEvent> feed(const QString &chunk);
    // Flush any remaining buffered line at EOF.
    QList<ParsedEvent> finish();

    const ParsedProgress &progress() const { return m_progress; }
    const QList<ParsedEvent> &allEvents() const { return m_allEvents; }
    const QString &lastError() const { return m_lastError; }

    static qint64 parseHumanBytes(const QString &text);

private:
    void processLine(const QString &rawLine, QList<ParsedEvent> *emitted);
    QString classifyDirection(const QString &srcRoot, const QString &dstRoot) const;
    static QString cleanRoot(const QString &root);

    QString m_profile;
    QString m_localRoot;
    QString m_remoteRoot;
    bool m_dryRun = false;
    bool m_inReconcile = false;
    QString m_buffer;
    QHash<QString, QString> m_inFlightAction; // path -> action ("upload", "download", "delete")
    QHash<QString, QString> m_inFlightNote;   // path -> detail note
    bool m_hasPendingFailure = false;
    ParsedEvent m_pendingFailure;
    ParsedProgress m_progress;
    QList<ParsedEvent> m_allEvents;
    QString m_lastError;

    void flushPendingFailure(QList<ParsedEvent> *emitted);
};
