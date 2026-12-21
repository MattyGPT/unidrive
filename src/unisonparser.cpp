#include "unisonparser.h"

#include <QRegularExpression>
#include <cmath>

namespace {

QString isoNow() {
    return QDateTime::currentDateTime().toString(Qt::ISODate);
}

} // namespace

UnisonParser::UnisonParser(const QString &profileName, const QString &localRoot, const QString &remoteRoot, bool dryRun)
    : m_profile(profileName),
      m_localRoot(cleanRoot(localRoot)),
      m_remoteRoot(cleanRoot(remoteRoot)),
      m_dryRun(dryRun) {
    m_progress.phase = QStringLiteral("scanning");
}

QString UnisonParser::cleanRoot(const QString &root) {
    QString out = root.trimmed();
    while (out.size() > 1 && out.endsWith(QLatin1Char('/')))
        out.chop(1);
    return out;
}

qint64 UnisonParser::parseHumanBytes(const QString &text) {
    static const QRegularExpression re(QStringLiteral(R"(([0-9]+(?:\.[0-9]+)?)\s*(B|KiB|MiB|GiB|TiB|KB|MB|GB|TB)\b)"));
    const QRegularExpressionMatch m = re.match(text.trimmed());
    if (!m.hasMatch())
        return 0;
    const double val = m.captured(1).toDouble();
    const QString unit = m.captured(2);
    double mult = 1.0;
    if (unit == QStringLiteral("KiB") || unit == QStringLiteral("KB"))
        mult = 1024.0;
    else if (unit == QStringLiteral("MiB") || unit == QStringLiteral("MB"))
        mult = 1024.0 * 1024.0;
    else if (unit == QStringLiteral("GiB") || unit == QStringLiteral("GB"))
        mult = 1024.0 * 1024.0 * 1024.0;
    else if (unit == QStringLiteral("TiB") || unit == QStringLiteral("TB"))
        mult = 1024.0 * 1024.0 * 1024.0 * 1024.0;
    return static_cast<qint64>(std::llround(val * mult));
}

QString UnisonParser::classifyDirection(const QString &srcRoot, const QString &dstRoot) const {
    const QString src = cleanRoot(srcRoot);
    const QString dst = cleanRoot(dstRoot);
    if (!m_localRoot.isEmpty() && src == m_localRoot)
        return QStringLiteral("upload");
    if (!m_remoteRoot.isEmpty() && src == m_remoteRoot)
        return QStringLiteral("download");
    if (!m_remoteRoot.isEmpty() && dst == m_remoteRoot)
        return QStringLiteral("upload");
    if (!m_localRoot.isEmpty() && dst == m_localRoot)
        return QStringLiteral("download");
    return QStringLiteral("upload");
}

QList<ParsedEvent> UnisonParser::feed(const QString &chunk) {
    QList<ParsedEvent> emitted;
    m_buffer.append(chunk);

    // Check interactive prompts that do not end in a newline.
    if (m_buffer.contains(QStringLiteral("Proceed with propagating updates?"))) {
        m_progress.sawProceedPrompt = true;
    }

    qsizetype start = 0;
    for (qsizetype i = 0; i < m_buffer.size(); ++i) {
        const QChar c = m_buffer[i];
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
            const QString line = m_buffer.mid(start, i - start);
            processLine(line, &emitted);
            start = i + 1;
        }
    }
    if (start > 0)
        m_buffer.remove(0, start);
    return emitted;
}

QList<ParsedEvent> UnisonParser::finish() {
    QList<ParsedEvent> emitted;
    if (!m_buffer.isEmpty()) {
        processLine(m_buffer, &emitted);
        m_buffer.clear();
    }
    flushPendingFailure(&emitted);
    return emitted;
}

void UnisonParser::flushPendingFailure(QList<ParsedEvent> *emitted) {
    if (!m_hasPendingFailure)
        return;
    m_hasPendingFailure = false;
    m_lastError = m_pendingFailure.path + QStringLiteral(": ") + m_pendingFailure.message;
    m_allEvents.append(m_pendingFailure);
    emitted->append(m_pendingFailure);
    m_pendingFailure = ParsedEvent{};
}

void UnisonParser::processLine(const QString &rawLine, QList<ParsedEvent> *emitted) {
    const QString line = rawLine.trimmed();
    if (line.isEmpty()) {
        flushPendingFailure(emitted);
        return;
    }

    // Unison often wraps `Failed [path]: ...` explanations across 2+ lines
    // (e.g. "has been modified during synchronization. Transfer aborted." or
    // "/path/to/file: No such file or directory"). Keep appending continuation
    // lines until the next structured Unison record starts.
    if (m_hasPendingFailure) {
        static const QRegularExpression nextRecordRe(
            QStringLiteral(R"(^(?:\[BGN\]|\[END\]|Failed\s+\[|Synchronization\s+|Unison\s+\d|Nothing to do:|Saving synchronizer|\d+%\s+\d+/\d+|failed:|skipped:))"),
            QRegularExpression::CaseInsensitiveOption);
        if (!nextRecordRe.match(line).hasMatch()) {
            if (!m_pendingFailure.message.isEmpty())
                m_pendingFailure.message.append(QLatin1Char(' '));
            m_pendingFailure.message.append(line);
            return;
        }
        flushPendingFailure(emitted);
    }

    if (line.contains(QStringLiteral("Proceed with propagating updates?"))) {
        m_progress.sawProceedPrompt = true;
        return;
    }

    if (line.startsWith(QStringLiteral("Looking for changes")) || line.contains(QStringLiteral("Contacting server"))) {
        m_progress.phase = QStringLiteral("scanning");
        m_inReconcile = false;
        return;
    }

    // Scanning spinner lines: "\ Camera Uploads/..." or "| path" or "/ path" or "- path"
    if (m_progress.phase == QStringLiteral("scanning") && line.size() > 3) {
        const QChar c0 = line[0];
        if ((c0 == QLatin1Char('\\') || c0 == QLatin1Char('|') || c0 == QLatin1Char('/') || c0 == QLatin1Char('-'))
            && line[1] == QLatin1Char(' ')) {
            m_progress.currentFile = line.mid(2).trimmed();
            return;
        }
    }

    if (line == QStringLiteral("Reconciling changes")) {
        m_progress.phase = QStringLiteral("reconciling");
        m_inReconcile = true;
        return;
    }

    if (line == QStringLiteral("Propagating updates") || line.contains(QStringLiteral("started propagating changes"))) {
        m_progress.phase = QStringLiteral("propagating");
        m_inReconcile = false;
        return;
    }

    if (line.startsWith(QStringLiteral("Nothing to do:"))) {
        m_progress.nothingToDo = true;
        m_progress.phase = QStringLiteral("complete");
        m_progress.percent = 100;
        m_inReconcile = false;
        return;
    }

    // Plan summary: "120 items will be synced, 0 skipped"
    static const QRegularExpression planRe(QStringLiteral(R"(^(\d+)\s+items?\s+will be synced,\s+(\d+)\s+skipped)"));
    if (const QRegularExpressionMatch m = planRe.match(line); m.hasMatch()) {
        m_progress.itemsTotal = m.captured(1).toInt();
        m_progress.skipped = m.captured(2).toInt();
        m_inReconcile = false;
        return;
    }

    // Planned bytes: "15.47 GiB to be synced from local to nas"
    static const QRegularExpression bytesPlanRe(QStringLiteral(R"(^([0-9]+(?:\.[0-9]+)?\s*(?:B|KiB|MiB|GiB|TiB|KB|MB|GB|TB))\s+to be synced from )"));
    if (const QRegularExpressionMatch m = bytesPlanRe.match(line); m.hasMatch()) {
        m_progress.bytesTotal += parseHumanBytes(m.captured(1));
        return;
    }

    // Reconcile table lines (captured during dry-run or conflicts):
    // "file     ---->            foo.txt"
    // "         <---- deleted    bar.txt"
    // "changed  <-?-> changed    conflict.txt"
    if (m_inReconcile) {
        static const QRegularExpression arrowRightRe(QStringLiteral(R"(^(file|dir|changed|deleted|props|new file|link)\s+---->\s+(.+)$)"));
        static const QRegularExpression arrowLeftRe(QStringLiteral(R"(^<----\s+(file|dir|changed|deleted|props|new file|link)\s+(.+)$)"));
        static const QRegularExpression conflictRe(QStringLiteral(R"(^(\S+)\s+<-\?->\s+(\S+)\s+(.+)$)"));

        if (const QRegularExpressionMatch m = conflictRe.match(line); m.hasMatch()) {
            ParsedEvent ev;
            ev.ts = isoNow();
            ev.profile = m_profile;
            ev.action = QStringLiteral("conflict");
            ev.path = m.captured(3).trimmed();
            ev.message = m.captured(1) + QStringLiteral(" vs ") + m.captured(2);
            m_allEvents.append(ev);
            emitted->append(ev);
            return;
        }
        if (m_dryRun) {
            if (const QRegularExpressionMatch m = arrowRightRe.match(line); m.hasMatch()) {
                const QString kind = m.captured(1);
                ParsedEvent ev;
                ev.ts = isoNow();
                ev.profile = m_profile;
                ev.action = (kind == QStringLiteral("deleted")) ? QStringLiteral("dry_delete") : QStringLiteral("dry_upload");
                ev.path = m.captured(2).trimmed();
                ev.message = QStringLiteral("local -> nas (") + kind + QLatin1Char(')');
                m_allEvents.append(ev);
                emitted->append(ev);
                return;
            }
            if (const QRegularExpressionMatch m = arrowLeftRe.match(line); m.hasMatch()) {
                const QString kind = m.captured(1);
                ParsedEvent ev;
                ev.ts = isoNow();
                ev.profile = m_profile;
                ev.action = (kind == QStringLiteral("deleted")) ? QStringLiteral("dry_delete") : QStringLiteral("dry_download");
                ev.path = m.captured(2).trimmed();
                ev.message = QStringLiteral("nas -> local (") + kind + QLatin1Char(')');
                m_allEvents.append(ev);
                emitted->append(ev);
                return;
            }
        }
    }

    // [BGN] Copying|Updating file|Copying properties for <path> from <src> to <dst>
    static const QRegularExpression bgnCopyRe(
        QStringLiteral(R"(^\[BGN\]\s+(?:Copying properties for|Updating file|Copying)\s+(.+)\s+from\s+(.+)\s+to\s+(.+)$)"));
    if (const QRegularExpressionMatch m = bgnCopyRe.match(line); m.hasMatch()) {
        const QString path = m.captured(1).trimmed();
        const QString dir = classifyDirection(m.captured(2), m.captured(3));
        m_progress.phase = QStringLiteral("propagating");
        m_progress.currentFile = path;
        m_progress.direction = dir;
        m_inFlightAction.insert(path, dir);
        return;
    }

    // [BGN] Deleting <path> from <root>
    static const QRegularExpression bgnDelRe(QStringLiteral(R"(^\[BGN\]\s+Deleting\s+(.+)\s+from\s+(.+)$)"));
    if (const QRegularExpressionMatch m = bgnDelRe.match(line); m.hasMatch()) {
        const QString path = m.captured(1).trimmed();
        const QString root = cleanRoot(m.captured(2));
        m_progress.phase = QStringLiteral("propagating");
        m_progress.currentFile = path;
        m_progress.direction = QStringLiteral("delete");
        m_inFlightAction.insert(path, QStringLiteral("delete"));
        if (!m_localRoot.isEmpty() && root == m_localRoot)
            m_inFlightNote.insert(path, QStringLiteral("Deleted locally"));
        else
            m_inFlightNote.insert(path, QStringLiteral("Deleted on NAS"));
        return;
    }

    // [END] Copying|Updating file|Copying properties for|Deleting <path>
    static const QRegularExpression endRe(
        QStringLiteral(R"(^\[END\]\s+(?:Copying properties for|Updating file|Copying|Deleting)\s+(.+)$)"));
    if (const QRegularExpressionMatch m = endRe.match(line); m.hasMatch()) {
        const QString path = m.captured(1).trimmed();
        const QString action = m_inFlightAction.take(path);
        const QString note = m_inFlightNote.take(path);
        ParsedEvent ev;
        ev.ts = isoNow();
        ev.profile = m_profile;
        ev.action = action.isEmpty() ? (line.contains(QStringLiteral("Deleting")) ? QStringLiteral("delete") : QStringLiteral("upload")) : action;
        ev.path = path;
        ev.message = note;
        m_progress.itemsDone = qMax(m_progress.itemsDone + 1, m_progress.itemsDone);
        m_allEvents.append(ev);
        emitted->append(ev);
        return;
    }

    // Progress line: "16%  13/120  (2.52 GiB of 15.47 GiB)  10.4 MiB/s  00:18:30 ETA"
    // or "42%  0/2  (6 B of 12 B)  --:-- ETA"
    static const QRegularExpression progRe(
        QStringLiteral(R"(^(\d+)%\s+(\d+)/(\d+)\s+\(([^)]+?)\s+of\s+([^)]+?)\)(?:\s+([0-9.]+\s*(?:B|KiB|MiB|GiB|TiB|KB|MB|GB|TB)/s))?\s+(\S+\s+ETA))"));
    if (const QRegularExpressionMatch m = progRe.match(line); m.hasMatch()) {
        m_progress.phase = QStringLiteral("propagating");
        m_progress.percent = qBound(0, m.captured(1).toInt(), 100);
        m_progress.itemsDone = m.captured(2).toInt();
        m_progress.itemsTotal = m.captured(3).toInt();
        m_progress.bytesDone = parseHumanBytes(m.captured(4));
        const qint64 total = parseHumanBytes(m.captured(5));
        if (total > 0)
            m_progress.bytesTotal = total;
        if (!m.captured(6).isEmpty())
            m_progress.rateText = m.captured(6).trimmed();
        m_progress.etaText = m.captured(7).trimmed();
        return;
    }

    // Failed [<path>]: <reason> (may continue on subsequent lines)
    static const QRegularExpression failedRe(QStringLiteral(R"(^Failed\s+\[(.+?)\]:\s*(.*)$)"));
    if (const QRegularExpressionMatch m = failedRe.match(line); m.hasMatch()) {
        const QString path = m.captured(1).trimmed();
        const QString reason = m.captured(2).trimmed();
        m_inFlightAction.remove(path);
        m_inFlightNote.remove(path);
        m_pendingFailure = ParsedEvent{};
        m_pendingFailure.ts = isoNow();
        m_pendingFailure.profile = m_profile;
        m_pendingFailure.action = QStringLiteral("failed");
        m_pendingFailure.path = path;
        m_pendingFailure.message = reason;
        m_hasPendingFailure = true;
        return;
    }

    // Skipped: "skipped: <path>"
    static const QRegularExpression skippedRe(QStringLiteral(R"(^skipped:\s*(.+)$)"), QRegularExpression::CaseInsensitiveOption);
    if (const QRegularExpressionMatch m = skippedRe.match(line); m.hasMatch()) {
        ParsedEvent ev;
        ev.ts = isoNow();
        ev.profile = m_profile;
        ev.action = QStringLiteral("skipped");
        ev.path = m.captured(1).trimmed();
        m_allEvents.append(ev);
        emitted->append(ev);
        return;
    }

    // Fatal error lines
    if (line.startsWith(QStringLiteral("Fatal error:")) || line.startsWith(QStringLiteral("Error:"))) {
        m_lastError = line;
        return;
    }

    // Completion line: "Synchronization complete at 18:26:36  (2 items transferred, 0 skipped, 0 failed)"
    static const QRegularExpression doneRe(
        QStringLiteral(R"(^Synchronization (?:complete|incomplete).*?\((\d+)\s+items?\s+transferred,\s+(\d+)\s+skipped,\s+(\d+)\s+failed\))"));
    if (const QRegularExpressionMatch m = doneRe.match(line); m.hasMatch()) {
        m_progress.phase = QStringLiteral("complete");
        m_progress.percent = 100;
        m_progress.transferred = m.captured(1).toInt();
        m_progress.skipped = m.captured(2).toInt();
        m_progress.failed = m.captured(3).toInt();
        return;
    }
}
