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

QString cleanSubtitleText(QString text)
{
    static const QRegularExpression htmlRe(QStringLiteral(R"(<[^>]*>)"));
    static const QRegularExpression assTagRe(QStringLiteral(R"(\{\\[^}]*\})"));
    text.remove(htmlRe);
    text.remove(assTagRe);
    text.replace(QLatin1Char('\r'), QString{});
    QStringList lines;
    for (const QString &line : text.split(QLatin1Char('\n')))
    {
        const QString trimmed = line.simplified();
        if (!trimmed.isEmpty())
        {
            lines << trimmed;
        }
    }
    return lines.join(QLatin1Char(' ')).trimmed();
}

} // namespace

QJsonObject SrtCue::toJson() const
{
    return QJsonObject{
        {QStringLiteral("index"), index},
        {QStringLiteral("startSec"), startSec},
        {QStringLiteral("endSec"), endSec},
        {QStringLiteral("text"), text},
    };
}

SrtCue SrtCue::fromJson(const QJsonObject &obj)
{
    SrtCue cue;
    cue.index = obj.value(QStringLiteral("index")).toInt();
    cue.startSec = obj.value(QStringLiteral("startSec")).toDouble();
    cue.endSec = obj.value(QStringLiteral("endSec")).toDouble();
    cue.text = obj.value(QStringLiteral("text")).toString().trimmed();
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

        const QString cleaned = cleanSubtitleText(textLines.join(QLatin1Char('\n')));
        if (!cleaned.isEmpty())
        {
            SrtCue cue;
            cue.index = cueIdx;
            cue.startSec = startSec;
            cue.endSec = qMax(endSec, startSec + 0.05);
            cue.text = cleaned;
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
