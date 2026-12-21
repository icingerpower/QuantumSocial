#ifndef SRTPARSER_H
#define SRTPARSER_H

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace StoryTemplates
{

struct SrtCue
{
    int index = 0;
    double startSec = 0.0;
    double endSec = 0.0;
    QString text;

    QJsonObject toJson() const;
    static SrtCue fromJson(const QJsonObject &obj);
};

class SrtParser
{
public:
    // Parses SubRip (.srt) or simple WebVTT (.vtt) text into sorted timed cues.
    static QList<SrtCue> parse(const QString &content, QString *outError = nullptr);
    static QList<SrtCue> parseFile(const QString &filePath, QString *outError = nullptr);

    // Formats timed cues back into standard SubRip (.srt) format.
    static QString toSrt(const QList<SrtCue> &cues);

    // Formats seconds as "00:01:23,450" (SRT) or "01:23.4" (compact UI).
    static QString formatSrtTimestamp(double seconds);
    static QString formatCompactTimestamp(double seconds);

    // Extracts transcript text overlapping [startSec, endSec]. When a cue spans
    // across a camera cut boundary, words are allocated proportionally by overlap
    // duration so each subscene gets its approximate spoken slice without duplication.
    static QString transcriptForRange(const QList<SrtCue> &cues,
                                      double startSec,
                                      double endSec);

    // Concatenates all cues into a single readable transcript string.
    static QString joinFullTranscript(const QList<SrtCue> &cues);
};

} // namespace StoryTemplates

#endif // SRTPARSER_H
