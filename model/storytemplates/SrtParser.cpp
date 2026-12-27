#include "SrtParser.h"

#include <QFile>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace StoryTemplates
{

namespace
{

bool parseTimestampToken(const QString &token, double *outSec)
{
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*(?:(\d{1,2}):)?(\d{1,2}):(\d{1,2})[,.](\d{1,3})\s*$)"));
    const auto m = re.match(token);
    if (!m.hasMatch())
    {
        return false;
    }
    const int hours = m.captured(1).isEmpty() ? 0 : m.captured(1).toInt();
    const int mins = m.captured(2).toInt();
    const int secs = m.captured(3).toInt();
    QString msStr = m.captured(4);
    while (msStr.size() < 3)
    {
        msStr.append(QLatin1Char('0'));
    }
    const int ms = msStr.left(3).toInt();
    if (outSec)
    {
        *outSec = hours * 3600.0 + mins * 60.0 + secs + ms / 1000.0;
    }
    return true;
}

QString cleanSingleLine(QString text)
{
    static const QRegularExpression htmlRe(QStringLiteral(R"(<[^>]*>)"));
    static const QRegularExpression assTagRe(QStringLiteral(R"(\{\\[^}]*\})"));
    text.remove(htmlRe);
    text.remove(assTagRe);
    text.replace(QLatin1Char('\r'), QString{});
    return text.simplified();
}

QStringList cleanSubtitleLines(const QStringList &rawLines)
{
    QStringList lines;
    lines.reserve(rawLines.size());
    for (const QString &raw : rawLines)
    {
        const QString cleaned = cleanSingleLine(raw);
        if (!cleaned.isEmpty())
        {
            lines << cleaned;
        }
    }
    return lines;
}

double roundHundredths(double v)
{
    return std::round(v * 100.0) / 100.0;
}

} // namespace

QString SubtitleTimelineAnalysis::formatForPrompt() const
{
    QStringList lines;
    lines << QStringLiteral("Total duration: %1s").arg(QString::number(durationSec, 'f', 2));
    if (coldOpen.loopTrimmedAtSec > 0.0)
    {
        lines << QStringLiteral("NOTE: Source video looped verbatim at %1s (analyzed unique story up to %1s).")
                     .arg(QString::number(coldOpen.loopTrimmedAtSec, 'f', 1));
    }
    if (coldOpen.detected)
    {
        lines << QStringLiteral(
            "COLD-OPEN FLASH-FORWARD PREVIEW DETECTED:\n"
            "  - Opening preview hook: %1s - %2s (lifted from later intense scene at %4s - %5s; %6 matched phrases)\n"
            "  - TRUE chronological beginning of story: %3s\n"
            "  - Mark the opening preview as a flash-forward Hook, identify the true beginning at %3s, "
            "and note why the later intense scene (%4s - %5s) works as a spoiler-free preview hook.")
                     .arg(QString::number(coldOpen.previewStartSec, 'f', 1),
                          QString::number(coldOpen.previewEndSec, 'f', 1),
                          QString::number(coldOpen.trueBeginSec, 'f', 1),
                          QString::number(coldOpen.replayStartSec, 'f', 1),
                          QString::number(coldOpen.replayEndSec, 'f', 1))
                     .arg(coldOpen.matchedPhraseCount);
    }
    lines << QString{};
    lines << QStringLiteral("TIMELINE EVENTS (multi-speaker turns split, explicit silent visual beats & SFX separated):");
    for (const SubtitleTimelineEvent &ev : events)
    {
        const QString idStr = QStringLiteral("E%1").arg(ev.id, 2, 10, QLatin1Char('0'));
        const QString span = QStringLiteral("[%1s - %2s] (%3s)")
            .arg(QString::number(ev.startSec, 'f', 2),
                 QString::number(ev.endSec, 'f', 2),
                 QString::number(ev.durationSec(), 'f', 2));
        if (ev.kind == SubtitleEventKind::SilentGap)
        {
            lines << QStringLiteral("  %1 %2 SILENT_GAP: %3").arg(idStr, span, ev.hint);
        }
        else if (ev.kind == SubtitleEventKind::SfxOnly)
        {
            lines << QStringLiteral("  %1 %2 SFX_ONLY: %3").arg(idStr, span, ev.sfxTags.join(QLatin1Char(' ')));
        }
        else
        {
            const QString flagStr = ev.flags.isEmpty()
                ? QString{}
                : QStringLiteral(" | flags=[%1]").arg(ev.flags.join(QStringLiteral(", ")));
            lines << QStringLiteral("  %1 %2 (%3 w/s) SPEECH: \"%4\"%5")
                .arg(idStr,
                     span,
                     QString::number(ev.wordsPerSec, 'f', 2),
                     ev.spokenText,
                     flagStr);
        }
    }

    lines << QString{};
    lines << QStringLiteral("STITCHED UTTERANCES & SILENT BEATS (choppy mid-sentence fragments merged):");
    for (const SubtitleUtterance &u : utterances)
    {
        const QString idStr = QStringLiteral("U%1").arg(u.uId, 2, 10, QLatin1Char('0'));
        const QString span = QStringLiteral("[%1s - %2s]")
            .arg(QString::number(u.startSec, 'f', 2),
                 QString::number(u.endSec, 'f', 2));
        if (u.kind == SubtitleEventKind::SilentGap)
        {
            lines << QStringLiteral("  %1 %2 SILENT_GAP: %3").arg(idStr, span, u.hint);
        }
        else if (u.kind == SubtitleEventKind::SfxOnly)
        {
            lines << QStringLiteral("  %1 %2 SFX_ONLY: %3").arg(idStr, span, u.sfxTags.join(QLatin1Char(' ')));
        }
        else
        {
            const QString flagStr = u.flags.isEmpty()
                ? QString{}
                : QStringLiteral(" | flags=[%1]").arg(u.flags.join(QStringLiteral(", ")));
            lines << QStringLiteral("  %1 %2 SPEECH: \"%3\"%4").arg(idStr, span, u.text, flagStr);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

QJsonObject SrtCue::toJson() const
{
    QJsonObject obj{
        {QStringLiteral("index"), index},
        {QStringLiteral("startSec"), startSec},
        {QStringLiteral("endSec"), endSec},
        {QStringLiteral("text"), text},
    };
    if (rawLines.size() > 1)
    {
        QJsonArray arr;
        for (const QString &l : rawLines)
        {
            arr.append(l);
        }
        obj.insert(QStringLiteral("rawLines"), arr);
    }
    return obj;
}

SrtCue SrtCue::fromJson(const QJsonObject &obj)
{
    SrtCue cue;
    cue.index = obj.value(QStringLiteral("index")).toInt();
    cue.startSec = obj.value(QStringLiteral("startSec")).toDouble();
    cue.endSec = obj.value(QStringLiteral("endSec")).toDouble();
    cue.text = obj.value(QStringLiteral("text")).toString().trimmed();
    for (const QJsonValue &v : obj.value(QStringLiteral("rawLines")).toArray())
    {
        const QString l = v.toString().trimmed();
        if (!l.isEmpty())
        {
            cue.rawLines.append(l);
        }
    }
    return cue;
}

QList<SrtCue> SrtParser::parse(const QString &content, QString *outError)
{
    QString normalized = content;
    if (normalized.startsWith(QChar(0xFEFF)))
    {
        normalized.remove(0, 1);
    }
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    QList<SrtCue> cues;
    const QStringList lines = normalized.split(QLatin1Char('\n'));

    int i = 0;
    while (i < lines.size())
    {
        QString line = lines[i].trimmed();
        if (line.isEmpty() || line.startsWith(QStringLiteral("WEBVTT"), Qt::CaseInsensitive)
            || line.startsWith(QStringLiteral("NOTE")))
        {
            ++i;
            continue;
        }

        // Optional numeric cue index line
        int cueIdx = cues.size() + 1;
        bool isIndexLine = false;
        const int parsedIdx = line.toInt(&isIndexLine);
        if (isIndexLine && i + 1 < lines.size() && lines[i + 1].contains(QStringLiteral("-->")))
        {
            cueIdx = parsedIdx;
            ++i;
            line = lines[i].trimmed();
        }

        const int arrowPos = line.indexOf(QStringLiteral("-->"));
        if (arrowPos < 0)
        {
            ++i;
            continue;
        }

        const QString leftPart = line.left(arrowPos).trimmed();
        QString rightPart = line.mid(arrowPos + 3).trimmed();
        // Strip optional WebVTT positioning settings after the end timestamp.
        const int spaceInRight = rightPart.indexOf(QLatin1Char(' '));
        if (spaceInRight > 0)
        {
            rightPart = rightPart.left(spaceInRight).trimmed();
        }

        double startSec = 0.0;
        double endSec = 0.0;
        if (!parseTimestampToken(leftPart, &startSec) || !parseTimestampToken(rightPart, &endSec))
        {
            ++i;
            continue;
        }
        if (endSec < startSec)
        {
            std::swap(startSec, endSec);
        }

        ++i;
        QStringList textLines;
        while (i < lines.size() && !lines[i].trimmed().isEmpty())
        {
            textLines << lines[i];
            ++i;
        }

        const QStringList cleanedLines = cleanSubtitleLines(textLines);
        const QString cleaned = cleanedLines.join(QLatin1Char(' ')).trimmed();
        if (!cleaned.isEmpty())
        {
            SrtCue cue;
            cue.index = cueIdx;
            cue.startSec = startSec;
            cue.endSec = qMax(endSec, startSec + 0.05);
            cue.text = cleaned;
            cue.rawLines = cleanedLines;
            cues.append(cue);
        }
    }

    std::stable_sort(cues.begin(), cues.end(), [](const SrtCue &a, const SrtCue &b) {
        if (std::abs(a.startSec - b.startSec) > 1e-4)
        {
            return a.startSec < b.startSec;
        }
        return a.endSec < b.endSec;
    });

    for (int idx = 0; idx < cues.size(); ++idx)
    {
        cues[idx].index = idx + 1;
    }

    if (cues.isEmpty() && outError)
    {
        *outError = QObject::tr("No valid subtitle cues found in SRT content.");
    }
    return cues;
}

QList<SrtCue> SrtParser::parseFile(const QString &filePath, QString *outError)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
    {
        if (outError)
        {
            *outError = QObject::tr("Could not open SRT file '%1': %2").arg(filePath, file.errorString());
        }
        return {};
    }
    const QByteArray raw = file.readAll();
    const QString text = QString::fromUtf8(raw);
    return parse(text, outError);
}

QString SrtParser::formatSrtTimestamp(double seconds)
{
    const qint64 totalMs = qMax<qint64>(0, qRound64(seconds * 1000.0));
    const qint64 hours = totalMs / 3600000;
    const qint64 mins = (totalMs % 3600000) / 60000;
    const qint64 secs = (totalMs % 60000) / 1000;
    const qint64 ms = totalMs % 1000;
    return QStringLiteral("%1:%2:%3,%4")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(mins, 2, 10, QLatin1Char('0'))
        .arg(secs, 2, 10, QLatin1Char('0'))
        .arg(ms, 3, 10, QLatin1Char('0'));
}

QString SrtParser::formatCompactTimestamp(double seconds)
{
    const double clamped = qMax(0.0, seconds);
    const int totalTenths = qRound(clamped * 10.0);
    const int mins = totalTenths / 600;
    const int secs = (totalTenths % 600) / 10;
    const int tenths = totalTenths % 10;
    return QStringLiteral("%1:%2.%3")
        .arg(mins, 2, 10, QLatin1Char('0'))
        .arg(secs, 2, 10, QLatin1Char('0'))
        .arg(tenths);
}

QString SrtParser::toSrt(const QList<SrtCue> &cues)
{
    QStringList blocks;
    blocks.reserve(cues.size());
    for (int i = 0; i < cues.size(); ++i)
    {
        const SrtCue &c = cues[i];
        if (c.text.trimmed().isEmpty())
        {
            continue;
        }
        blocks << QStringLiteral("%1\n%2 --> %3\n%4")
                      .arg(i + 1)
                      .arg(formatSrtTimestamp(c.startSec),
                           formatSrtTimestamp(qMax(c.endSec, c.startSec + 0.05)),
                           c.text.trimmed());
    }
    return blocks.join(QStringLiteral("\n\n")) + (blocks.isEmpty() ? QString{} : QStringLiteral("\n"));
}

QString SrtParser::transcriptForRange(const QList<SrtCue> &cues,
                                      double startSec,
                                      double endSec)
{
    if (cues.isEmpty() || endSec <= startSec)
    {
        return {};
    }

    QStringList parts;
    for (const SrtCue &cue : cues)
    {
        const double cueDur = qMax(0.05, cue.endSec - cue.startSec);
        const double ovStart = qMax(startSec, cue.startSec);
        const double ovEnd = qMin(endSec, cue.endSec);
        const double overlap = ovEnd - ovStart;
        if (overlap <= 0.02)
        {
            continue;
        }

        const double ratio = overlap / cueDur;
        if (ratio >= 0.85)
        {
            parts << cue.text.trimmed();
            continue;
        }

        // Cue spans across a camera cut boundary: slice proportionally by word count
        // so consecutive subscenes sharing one phrase receive sequential word slices.
        const QStringList words = cue.text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.isEmpty())
        {
            continue;
        }
        if (words.size() == 1)
        {
            const double mid = 0.5 * (cue.startSec + cue.endSec);
            if (mid >= startSec && mid < endSec)
            {
                parts << words.first();
            }
            continue;
        }

        const double relStart = qBound(0.0, (ovStart - cue.startSec) / cueDur, 1.0);
        const double relEnd = qBound(0.0, (ovEnd - cue.startSec) / cueDur, 1.0);
        const int wordStart = qBound(0, int(std::floor(relStart * words.size() + 1e-6)), words.size());
        const int wordEnd = qBound(wordStart, int(std::floor(relEnd * words.size() + 1e-6)), words.size());
        if (wordEnd > wordStart)
        {
            parts << words.mid(wordStart, wordEnd - wordStart).join(QLatin1Char(' '));
        }
    }

    return parts.join(QLatin1Char(' ')).simplified();
}

QString SrtParser::stripSfxTags(const QString &text, QStringList *outSfxTags)
{
    static const QRegularExpression sfxRe(
        QStringLiteral(R"((\[[^\]]+\]|\([^)]+\)|♪[^♪]*♪|♫[^♫]*♫))"));
    if (outSfxTags)
    {
        outSfxTags->clear();
        auto it = sfxRe.globalMatch(text);
        while (it.hasNext())
        {
            const QString tag = it.next().captured(1).trimmed();
            if (!tag.isEmpty())
            {
                outSfxTags->append(tag);
            }
        }
    }
    QString stripped = text;
    stripped.remove(sfxRe);
    return stripped.simplified();
}

QStringList SrtParser::extractNormalizedWords(const QString &text)
{
    QString clean = stripSfxTags(text).toLower();
    static const QRegularExpression punctRe(QStringLiteral(R"([^\p{L}\p{N}']+)"));
    clean.replace(punctRe, QStringLiteral(" "));
    QStringList out;
    for (QString w : clean.split(QLatin1Char(' '), Qt::SkipEmptyParts))
    {
        while (w.startsWith(QLatin1Char('\''))) w.remove(0, 1);
        while (w.endsWith(QLatin1Char('\''))) w.chop(1);
        if (!w.isEmpty())
        {
            out.append(w);
        }
    }
    return out;
}

int SrtParser::longestCommonSubsequenceLength(const QStringList &a, const QStringList &b)
{
    if (a.isEmpty() || b.isEmpty())
    {
        return 0;
    }
    QList<int> dp(b.size() + 1, 0);
    for (const QString &x : a)
    {
        int prev = 0;
        for (int j = 0; j < b.size(); ++j)
        {
            const int cur = dp[j + 1];
            if (x == b[j])
            {
                dp[j + 1] = prev + 1;
            }
            else if (dp[j] > dp[j + 1])
            {
                dp[j + 1] = dp[j];
            }
            prev = cur;
        }
    }
    return dp.last();
}

ColdOpenPreviewAnalysis SrtParser::detectColdOpenAndLoop(const QList<SrtCue> &cues)
{
    ColdOpenPreviewAnalysis result;
    if (cues.size() < 8)
    {
        return result;
    }

    struct WordPos
    {
        double startSec = 0.0;
        double endSec = 0.0;
        int cueIdx = 0;
        QString word;
    };

    QList<WordPos> stream;
    stream.reserve(cues.size() * 8);
    for (int ci = 0; ci < cues.size(); ++ci)
    {
        const QStringList words = extractNormalizedWords(cues[ci].text);
        for (const QString &w : words)
        {
            stream.append({cues[ci].startSec, cues[ci].endSec, ci, w});
        }
    }
    const int kShingle = 4;
    if (stream.size() < kShingle * 6)
    {
        return result;
    }

    const double fullDur = cues.last().endSec;
    auto makeKey = [&](int idx) -> QString {
        return stream[idx].word + QLatin1Char(' ') + stream[idx + 1].word
               + QLatin1Char(' ') + stream[idx + 2].word + QLatin1Char(' ') + stream[idx + 3].word;
    };

    // Index all 4-word shingles across the entire timeline.
    QHash<QString, QList<int>> shingleMap;
    shingleMap.reserve(stream.size());
    for (int i = 0; i <= stream.size() - kShingle; ++i)
    {
        shingleMap[makeKey(i)].append(i);
    }

    // 1. Detect full-video compilation loop (e.g. a 6m48s drama repeated 16x in a 108m YouTube video):
    // Look for a later timestamp T >= 90s where BOTH the opening (0..30s) AND the post-opening (40..100s)
    // repeat at the SAME constant time offset T.
    double uniqueEndSec = fullDur;
    if (fullDur >= 240.0)
    {
        QHash<int, int> offsetVotes; // bucketed by 5s
        QHash<int, double> offsetMinLater;
        for (int i = 0; i <= stream.size() - kShingle; ++i)
        {
            const double t0 = stream[i].startSec;
            if (t0 > 120.0) break;
            const auto &occ = shingleMap.value(makeKey(i));
            for (int j : occ)
            {
                const double delta = stream[j].startSec - t0;
                if (delta < 120.0) continue;
                const int b = int(std::round(delta / 5.0)) * 5;
                offsetVotes[b] += 1;
                if (!offsetMinLater.contains(b) || stream[j].startSec < offsetMinLater[b])
                {
                    offsetMinLater[b] = stream[j].startSec;
                }
            }
        }
        int bestLoopBucket = 0;
        int bestLoopVotes = 0;
        for (auto it = offsetVotes.cbegin(); it != offsetVotes.cend(); ++it)
        {
            if (it.value() >= 25 && (bestLoopBucket == 0 || it.key() < bestLoopBucket))
            {
                // Verify both an early slice (<35s) AND a later slice (45..110s) match this same offset
                int earlyHits = 0;
                int midHits = 0;
                for (int i = 0; i <= stream.size() - kShingle; ++i)
                {
                    const double t0 = stream[i].startSec;
                    if (t0 > 110.0) break;
                    const auto &occ = shingleMap.value(makeKey(i));
                    for (int j : occ)
                    {
                        if (std::abs((stream[j].startSec - t0) - it.key()) <= 8.0)
                        {
                            if (t0 < 35.0) ++earlyHits;
                            else if (t0 >= 45.0) ++midHits;
                            break;
                        }
                    }
                }
                if (earlyHits >= 4 && midHits >= 8)
                {
                    bestLoopBucket = it.key();
                    bestLoopVotes = it.value();
                }
            }
        }
        if (bestLoopBucket > 0 && bestLoopVotes >= 25)
        {
            uniqueEndSec = double(bestLoopBucket);
            result.loopTrimmedAtSec = roundHundredths(uniqueEndSec);
        }
    }

    // 2. Cold-open flash-forward detection inside [0 .. uniqueEndSec]:
    // Find opening shingles in [0 .. openingCap] that repeat later inside [t0 + 25s .. uniqueEndSec].
    const double openingCap = qMin(90.0, uniqueEndSec * 0.30);
    struct ReplayHit
    {
        double openStart = 0.0;
        double openEnd = 0.0;
        int openCueIdx = 0;
        double laterStart = 0.0;
        double laterEnd = 0.0;
    };
    QList<ReplayHit> hits;
    for (int i = 0; i <= stream.size() - kShingle; ++i)
    {
        const double t0 = stream[i].startSec;
        if (t0 > openingCap) break;
        const auto &occ = shingleMap.value(makeKey(i));
        for (int j : occ)
        {
            const double lt = stream[j].startSec;
            if (lt >= uniqueEndSec - 2.0) continue;
            if (lt - t0 < qMax(20.0, openingCap * 0.5)) continue;
            hits.append({t0, stream[i + kShingle - 1].endSec, stream[i + kShingle - 1].cueIdx,
                         lt, stream[j + kShingle - 1].endSec});
            break; // earliest replay inside unique story
        }
    }

    if (hits.size() < 3)
    {
        return result;
    }

    // Cluster hits by later timestamp window (within 90s of each other so a single intense scene
    // with a redacted spoiler middle like [285..299] + [339..362] groups into ONE cluster!).
    std::sort(hits.begin(), hits.end(), [](const ReplayHit &a, const ReplayHit &b) {
        return a.laterStart < b.laterStart;
    });
    int bestStart = 0;
    int bestEnd = 0;
    int curStart = 0;
    for (int idx = 1; idx <= hits.size(); ++idx)
    {
        const bool split = (idx == hits.size()) || (hits[idx].laterStart - hits[idx - 1].laterStart > 60.0);
        if (split)
        {
            if ((idx - curStart) > (bestEnd - bestStart))
            {
                bestStart = curStart;
                bestEnd = idx;
            }
            curStart = idx;
        }
    }

    const int clusterSize = bestEnd - bestStart;
    if (clusterSize < 3)
    {
        return result;
    }

    double pStart = hits[bestStart].openStart;
    double pEnd = hits[bestStart].openEnd;
    int maxOpenCue = hits[bestStart].openCueIdx;
    double rStart = hits[bestStart].laterStart;
    double rEnd = hits[bestStart].laterEnd;
    for (int k = bestStart; k < bestEnd; ++k)
    {
        pStart = qMin(pStart, hits[k].openStart);
        pEnd = qMax(pEnd, hits[k].openEnd);
        maxOpenCue = qMax(maxOpenCue, hits[k].openCueIdx);
        rStart = qMin(rStart, hits[k].laterStart);
        rEnd = qMax(rEnd, hits[k].laterEnd);
    }

    // Confirm the opening actually starts near 0s (within first 20s) and ends before the replay starts.
    if (pStart <= 20.0 && pEnd < rStart - 10.0)
    {
        result.detected = true;
        result.previewStartSec = 0.0;
        result.trueBeginSec = (maxOpenCue + 1 < cues.size())
            ? roundHundredths(cues[maxOpenCue + 1].startSec)
            : roundHundredths(pEnd);
        result.previewEndSec = roundHundredths(qMin(pEnd, result.trueBeginSec));
        result.replayStartSec = roundHundredths(rStart);
        result.replayEndSec = roundHundredths(rEnd);
        result.matchedPhraseCount = clusterSize;
    }
    return result;
}

SubtitleTimelineAnalysis SrtParser::analyzeTimeline(const QList<SrtCue> &cues)
{
    SubtitleTimelineAnalysis analysis;
    if (cues.isEmpty())
    {
        return analysis;
    }

    analysis.coldOpen = detectColdOpenAndLoop(cues);

    struct ExpandedCue
    {
        double startSec = 0.0;
        double endSec = 0.0;
        QString text;
        bool speakerTurnMarker = false;
    };

    static const QRegularExpression leadDashRe(QStringLiteral(R"(^\s*[-–—]\s*(\S.*)$)"));
    static const QRegularExpression inlineMultiDashRe(QStringLiteral(R"(\s+[-–—]\s+(?=[\p{Lu}"'«]))"));
    static const QRegularExpression timeJumpRe(
        QStringLiteral(R"(\b(later|next morning|next day|weeks later|hours later|days later|months later|years later|meanwhile|flashback|earlier that day)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression pivotRe(
        QStringLiteral(R"(^(wait|hold on|until|actually|except|no way|stop|exactly|listen|look|excuse me)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression endSentRe(QStringLiteral(R"([.!?]["'»”]?$)"));

    QList<ExpandedCue> expanded;
    expanded.reserve(cues.size() + 8);

    for (const SrtCue &c : cues)
    {
        QStringList candidateTurns;
        if (c.rawLines.size() >= 2)
        {
            QStringList dashLines;
            for (const QString &line : c.rawLines)
            {
                const auto m = leadDashRe.match(line);
                if (m.hasMatch())
                {
                    dashLines.append(m.captured(1).trimmed());
                }
            }
            if (dashLines.size() >= 2)
            {
                candidateTurns = dashLines;
            }
        }

        // Fallback for cues loaded from legacy JSON (no rawLines): detect inline "- A - B" turns.
        if (candidateTurns.isEmpty())
        {
            const auto leadM = leadDashRe.match(c.text);
            if (leadM.hasMatch())
            {
                const QString body = leadM.captured(1).trimmed();
                const QStringList split = body.split(inlineMultiDashRe, Qt::SkipEmptyParts);
                if (split.size() >= 2)
                {
                    for (const QString &part : split)
                    {
                        const QString t = part.trimmed();
                        if (!t.isEmpty())
                        {
                            candidateTurns.append(t);
                        }
                    }
                }
            }
        }

        if (candidateTurns.size() >= 2)
        {
            int totalChars = 0;
            for (const QString &turn : candidateTurns)
            {
                totalChars += qMax(1, turn.size());
            }
            const double dur = qMax(0.10, c.endSec - c.startSec);
            double cur = c.startSec;
            for (int i = 0; i < candidateTurns.size(); ++i)
            {
                const double frac = double(qMax(1, candidateTurns[i].size())) / double(qMax(1, totalChars));
                const double nxt = (i == candidateTurns.size() - 1)
                    ? c.endSec
                    : roundHundredths(cur + dur * frac);
                ExpandedCue ec;
                ec.startSec = roundHundredths(cur);
                ec.endSec = roundHundredths(qMax(nxt, cur + 0.10));
                ec.text = candidateTurns[i];
                ec.speakerTurnMarker = true;
                expanded.append(ec);
                cur = ec.endSec;
            }
        }
        else
        {
            QString txt = c.text.trimmed();
            bool hasDash = false;
            const auto m = leadDashRe.match(txt);
            if (m.hasMatch())
            {
                hasDash = true;
                txt = m.captured(1).trimmed();
            }
            ExpandedCue ec;
            ec.startSec = roundHundredths(c.startSec);
            ec.endSec = roundHundredths(qMax(c.endSec, c.startSec + 0.05));
            ec.text = txt;
            ec.speakerTurnMarker = hasDash;
            expanded.append(ec);
        }
    }

    // Build chronological timeline events with explicit SILENT_GAP and SFX_ONLY beats.
    double prevEnd = 0.0;
    for (const ExpandedCue &ec : expanded)
    {
        const double gap = roundHundredths(ec.startSec - prevEnd);
        if (prevEnd <= 0.001 && gap >= 0.80)
        {
            SubtitleTimelineEvent gapEv;
            gapEv.id = analysis.events.size() + 1;
            gapEv.kind = SubtitleEventKind::SilentGap;
            gapEv.startSec = 0.0;
            gapEv.endSec = ec.startSec;
            gapEv.hint = QStringLiteral("Opening silent visual beat before first subtitle (likely visual hook / establishing shot)");
            analysis.events.append(gapEv);
        }
        else if (prevEnd > 0.001 && gap >= 1.20)
        {
            SubtitleTimelineEvent gapEv;
            gapEv.id = analysis.events.size() + 1;
            gapEv.kind = SubtitleEventKind::SilentGap;
            gapEv.startSec = prevEnd;
            gapEv.endSec = ec.startSec;
            gapEv.hint = (gap >= 2.20)
                ? QStringLiteral("Major silent visual beat / transition / reaction / montage")
                : QStringLiteral("Dramatic pause / reaction beat");
            analysis.events.append(gapEv);
        }

        QStringList sfxTags;
        const QString spoken = stripSfxTags(ec.text, &sfxTags);
        const double dur = qMax(0.05, ec.endSec - ec.startSec);
        const QStringList words = spoken.isEmpty()
            ? QStringList{}
            : spoken.split(QLatin1Char(' '), Qt::SkipEmptyParts);

        SubtitleTimelineEvent ev;
        ev.id = analysis.events.size() + 1;
        ev.kind = spoken.isEmpty() ? SubtitleEventKind::SfxOnly : SubtitleEventKind::Speech;
        ev.startSec = ec.startSec;
        ev.endSec = ec.endSec;
        ev.spokenText = spoken;
        ev.sfxTags = sfxTags;
        ev.wordsPerSec = spoken.isEmpty() ? 0.0 : roundHundredths(double(words.size()) / dur);

        if (ec.speakerTurnMarker)
        {
            ev.flags << QStringLiteral("EXPLICIT_SPEAKER_CHANGE");
        }
        if (!sfxTags.isEmpty())
        {
            ev.flags << QStringLiteral("SFX:") + sfxTags.join(QLatin1Char(','));
        }
        if (!spoken.isEmpty())
        {
            if (spoken.endsWith(QLatin1Char('?')))
            {
                ev.flags << QStringLiteral("QUESTION");
            }
            else if (spoken.endsWith(QLatin1Char('!')))
            {
                ev.flags << QStringLiteral("EXCLAMATION");
            }
            else if (spoken.endsWith(QStringLiteral("—"))
                     || spoken.endsWith(QStringLiteral("--"))
                     || spoken.endsWith(QStringLiteral("...")))
            {
                ev.flags << QStringLiteral("INTERRUPTED_OR_TRAILING");
            }
            if (timeJumpRe.match(spoken).hasMatch())
            {
                ev.flags << QStringLiteral("TIME_OR_SCENE_JUMP");
            }
            if (pivotRe.match(spoken).hasMatch())
            {
                ev.flags << QStringLiteral("PIVOT_OR_TURN");
            }
        }

        analysis.events.append(ev);
        prevEnd = qMax(prevEnd, ec.endSec);
    }

    // Stitch contiguous mid-sentence SPEECH fragments into coherent Utterance units.
    bool hasActiveUtterance = false;
    SubtitleUtterance curU;
    for (const SubtitleTimelineEvent &ev : analysis.events)
    {
        if (ev.kind != SubtitleEventKind::Speech)
        {
            if (hasActiveUtterance)
            {
                analysis.utterances.append(curU);
                hasActiveUtterance = false;
            }
            SubtitleUtterance nonSpeech;
            nonSpeech.uId = analysis.utterances.size() + 1;
            nonSpeech.kind = ev.kind;
            nonSpeech.startSec = ev.startSec;
            nonSpeech.endSec = ev.endSec;
            nonSpeech.sfxTags = ev.sfxTags;
            nonSpeech.hint = ev.hint;
            nonSpeech.eventIds.append(ev.id);
            analysis.utterances.append(nonSpeech);
            continue;
        }

        bool shouldJoin = false;
        if (hasActiveUtterance)
        {
            const double gapFromPrev = ev.startSec - curU.endSec;
            const bool prevEndedSentence = endSentRe.match(curU.text.trimmed()).hasMatch();
            const bool explicitTurn = ev.flags.contains(QStringLiteral("EXPLICIT_SPEAKER_CHANGE"));
            const bool timeJump = ev.flags.contains(QStringLiteral("TIME_OR_SCENE_JUMP"));
            if (!prevEndedSentence
                && !explicitTurn
                && !timeJump
                && gapFromPrev < 0.70
                && (ev.endSec - curU.startSec) < 7.50)
            {
                shouldJoin = true;
            }
        }

        if (shouldJoin)
        {
            curU.endSec = ev.endSec;
            curU.text = (curU.text + QLatin1Char(' ') + ev.spokenText).simplified();
            curU.eventIds.append(ev.id);
            for (const QString &f : ev.flags)
            {
                if (!curU.flags.contains(f))
                {
                    curU.flags.append(f);
                }
            }
            for (const QString &tag : ev.sfxTags)
            {
                curU.sfxTags.append(tag);
            }
        }
        else
        {
            if (hasActiveUtterance)
            {
                analysis.utterances.append(curU);
            }
            curU = SubtitleUtterance{};
            curU.uId = analysis.utterances.size() + 1;
            curU.kind = SubtitleEventKind::Speech;
            curU.startSec = ev.startSec;
            curU.endSec = ev.endSec;
            curU.text = ev.spokenText;
            curU.sfxTags = ev.sfxTags;
            curU.flags = ev.flags;
            curU.eventIds.append(ev.id);
            hasActiveUtterance = true;
        }
    }
    if (hasActiveUtterance)
    {
        analysis.utterances.append(curU);
    }

    analysis.durationSec = roundHundredths(prevEnd);
    return analysis;
}

QString SrtParser::joinFullTranscript(const QList<SrtCue> &cues)
{
    QStringList parts;
    parts.reserve(cues.size());
    for (const SrtCue &cue : cues)
    {
        const QString t = cue.text.trimmed();
        if (!t.isEmpty())
        {
            parts << t;
        }
    }
    return parts.join(QLatin1Char(' ')).simplified();
}

} // namespace StoryTemplates
