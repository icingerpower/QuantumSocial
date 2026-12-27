#ifndef SRTPARSER_H
#define SRTPARSER_H

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace StoryTemplates
{

struct SrtCue
{
    int index = 0;
    double startSec = 0.0;
    double endSec = 0.0;
    QString text;
    QStringList rawLines; // Optional raw lines preserved during parsing (for multi-speaker '- ' turns)

    QJsonObject toJson() const;
    static SrtCue fromJson(const QJsonObject &obj);
};

enum class SubtitleEventKind
{
    SilentGap,
    SfxOnly,
    Speech
};

struct SubtitleTimelineEvent
{
    int id = 0; // 1-based E01, E02, ...
    SubtitleEventKind kind = SubtitleEventKind::Speech;
    double startSec = 0.0;
    double endSec = 0.0;
    QString spokenText;
    QStringList sfxTags;
    QString hint;
    double wordsPerSec = 0.0;
    QStringList flags;

    double durationSec() const { return qMax(0.0, endSec - startSec); }
};

struct SubtitleUtterance
{
    int uId = 0; // 1-based U01, U02, ...
    SubtitleEventKind kind = SubtitleEventKind::Speech;
    double startSec = 0.0;
    double endSec = 0.0;
    QString text;
    QStringList sfxTags;
    QString hint;
    QStringList flags;
    QList<int> eventIds;

    double durationSec() const { return qMax(0.0, endSec - startSec); }
};

struct ColdOpenPreviewAnalysis
{
    bool detected = false;
    double previewStartSec = 0.0;
    double previewEndSec = 0.0;
    double trueBeginSec = 0.0;
    double replayStartSec = 0.0;
    double replayEndSec = 0.0;
    double loopTrimmedAtSec = 0.0;
    int matchedPhraseCount = 0;
};

struct SubtitleTimelineAnalysis
{
    double durationSec = 0.0;
    ColdOpenPreviewAnalysis coldOpen;
    QList<SubtitleTimelineEvent> events;
    QList<SubtitleUtterance> utterances;

    // Formats timeline events + stitched utterances into a compact structured prompt block.
    QString formatForPrompt() const;
};

class SrtParser
{
public:
    // Parses SubRip (.srt) or simple WebVTT (.vtt) text into sorted timed cues.
    static QList<SrtCue> parse(const QString &content, QString *outError = nullptr);
    static QList<SrtCue> parseFile(const QString &filePath, QString *outError = nullptr);

    // Deterministic structural analysis for subtitle-only scene deduction:
    // splits multi-speaker dash cues, isolates [SFX]/(SFX)/♪...♪ tags, inserts
    // explicit silent visual beat gaps, extracts pacing & discourse markers, and
    // stitches choppy mid-sentence fragments into utterance units.
    static SubtitleTimelineAnalysis analyzeTimeline(const QList<SrtCue> &cues);

    // Detects whether the opening of a subtitle track is a flash-forward cold-open preview
    // lifted from a later intense scene (distinguishing true cold-open previews from full-video loops).
    static ColdOpenPreviewAnalysis detectColdOpenAndLoop(const QList<SrtCue> &cues);

    // Strips inline stage/SFX tags ([gasps], (sighs), ♪ music ♪) from subtitle text.
    static QString stripSfxTags(const QString &text, QStringList *outSfxTags = nullptr);

    // Word-level fidelity helpers for deterministic post-validation.
    static QStringList extractNormalizedWords(const QString &text);
    static int longestCommonSubsequenceLength(const QStringList &a, const QStringList &b);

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
