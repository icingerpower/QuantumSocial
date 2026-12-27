#ifndef VIDEOSTORYEXTRACTOR_H
#define VIDEOSTORYEXTRACTOR_H

#include "VideoStoryTemplate.h"
#include "VideoStoryTemplateStore.h"

#include <QCoro/QCoroTask>
#include <QObject>
#include <QString>

class AbstractCli;

namespace StoryTemplates
{

struct ExtractionOptions
{
    QString sourceVideoPath;      // Optional when subtitleOnlyMode is true or subtitles are supplied alone
    QString importedSrtPath;      // Optional .srt / .vtt path (required for subtitle-only unless rawSubtitleContent is set)
    QString rawSubtitleContent;   // Optional raw .srt / .vtt text (e.g. pasted subtitles)
    bool subtitleOnlyMode = false;// Force subtitle-only extraction even if a previous video path was set
    QString existingTemplateId;   // Optional: overwrite/update existing template ID
    QString customTemplateName;   // Optional display name
    QString sourceUrl;            // Optional source URL (e.g. TikTok Short Drama link)
    QString sourceContextHint;    // Optional series synopsis / episode boundary hints for subtitle-only DNA extraction
    int suggestedPartCountHint = 0; // Optional hint (e.g. number of imported episodes)
    double sceneThreshold = 0.27; // FFmpeg scene change threshold (0.05..0.90)
    double minShotSec = 0.35;     // Minimum shot length in seconds
};

struct ExtractionResult
{
    bool ok = false;
    bool cancelled = false;
    bool usedFallbackWithoutCli = false;
    VideoStoryTemplate storyTemplate;
    QString warningMessage;
    QString errorMessage;
};

// Hybrid FFmpeg + AI CLI video story extractor.
// 1. FFmpeg probes video metadata & detects frame-accurate camera cuts + keyframes.
// 2. Transcript comes from imported .srt, local Whisper (if installed), or the selected AI CLI.
// 3. The selected AI CLI structures camera cuts into Scenes (same continuous phrase)
//    and Subscenes (each camera change) and classifies Emotional Goal, Speech Kind,
//    Scene Kind, View Kind, Camera Motion, Subjects, and Background.
// 4. Small .mp4 clips are sliced asynchronously without blocking the UI.
class VideoStoryExtractor : public QObject
{
    Q_OBJECT

public:
    explicit VideoStoryExtractor(VideoStoryTemplateStore *store, QObject *parent = nullptr);

    void cancel();
    bool isCancelled() const { return m_cancelled; }
    void resetCancel() { m_cancelled = false; }

    // Full extraction pipeline from a video file (plus optional .srt).
    QCoro::Task<ExtractionResult> extract(ExtractionOptions options, AbstractCli *cli);

    // Re-runs ONLY the AI CLI grouping & semantic tagging on an existing template
    // (for example after importing a new .srt, editing cuts, or switching CLIs).
    QCoro::Task<ExtractionResult> reanalyzeAnnotations(VideoStoryTemplate currentTemplate,
                                                       AbstractCli *cli);

    // Slices missing subscene (and optional scene) small .mp4 clips and missing keyframes
    // quietly in the background, emitting subsceneClipReady as each finishes.
    QCoro::Task<bool> ensureClipsAndKeyframes(VideoStoryTemplate tpl);

    // Parses a CLI JSON response into scenes/subscenes (public for deterministic offline tests).
    static bool applyCliAnalysisJson(const QJsonObject &analysisObj,
                                     VideoStoryTemplate &inOutTemplate,
                                     bool *outAudioTranscribed = nullptr,
                                     QString *outError = nullptr);

    // Deterministic post-validator & auto-repair for subtitle-only templates:
    // strips stray [SFX] tags from spoken transcripts, enforces Silent / Music only
    // on silent subscenes, repairs timeline contiguity (0.0 -> durationSec), normalizes
    // presets, and returns a list of remaining structural issues (empty when clean).
    static QStringList validateAndRepairSubtitleTemplate(VideoStoryTemplate &inOutTemplate,
                                                         const SubtitleTimelineAnalysis &analysis);

    // Deterministic subtitle-only fallback builder when no CLI is selected or CLI fails.
    static void buildSubtitleFallbackScenes(VideoStoryTemplate &inOutTemplate,
                                            const SubtitleTimelineAnalysis &analysis);

    // Extracts the first JSON object from raw CLI output (handling markdown fences/prose).
    static QJsonObject extractFirstJsonObject(const QString &rawText);

signals:
    void progressChanged(int percent, const QString &message);
    void warningRaised(const QString &message);
    void subsceneClipReady(const QString &templateId, int sceneIdx, int subIdx,
                           const QString &clipRelPath,
                           const QString &startFrameRelPath,
                           const QString &midFrameRelPath,
                           const QString &endFrameRelPath);

private:
    QCoro::Task<ExtractionResult> _extractFromSubtitlesOnly(ExtractionOptions options, AbstractCli *cli);
    QCoro::Task<bool> _runSubtitleOnlyAiPipeline(VideoStoryTemplate &tpl,
                                                 const SubtitleTimelineAnalysis &analysis,
                                                 const QString &templateDirPath,
                                                 AbstractCli *cli,
                                                 QString *outError,
                                                 const QString &sourceContextHint = {},
                                                 int suggestedPartCountHint = 0);
    QCoro::Task<QList<SrtCue>> _tryLocalWhisperTranscribe(const QString &audioPath,
                                                          const QString &workDir);
    QCoro::Task<QJsonObject> _runCliJson(AbstractCli *cli,
                                         const QString &templateDirPath,
                                         const QString &prompt,
                                         const QString &replyFileName,
                                         const QString &requiredArrayKey,
                                         const QString &alternateArrayKey,
                                         QString *outError,
                                         bool *outHardStop = nullptr);
    QCoro::Task<QJsonObject> _runCliAnalysis(AbstractCli *cli,
                                             const QString &templateDirPath,
                                             const QString &prompt,
                                             const QString &replyFileName,
                                             QString *outError);
    QString _buildAnalysisPrompt(const VideoStoryTemplate &tpl,
                                 const QList<QPair<double, double>> &candidateShots,
                                 const QList<QStringList> &shotFrameRelPaths,
                                 const QString &audioRelPath,
                                 const QString &replyFileName) const;
    QString _buildSubtitleStage1ArchitectPrompt(const SubtitleTimelineAnalysis &analysis,
                                                const QString &replyFileName,
                                                const QString &sourceContextHint = {},
                                                int suggestedPartCountHint = 0) const;
    QString _buildSubtitleStage2DirectorPrompt(const SubtitleTimelineAnalysis &analysis,
                                               const QJsonObject &stage1Blueprint,
                                               const QString &replyFileName) const;
    QString _buildSubtitleSingleStagePrompt(const SubtitleTimelineAnalysis &analysis,
                                            const QString &replyFileName,
                                            const QString &sourceContextHint = {},
                                            int suggestedPartCountHint = 0) const;
    QString _buildSubtitleRepairPrompt(const SubtitleTimelineAnalysis &analysis,
                                       const VideoStoryTemplate &draft,
                                       const QStringList &issues,
                                       const QString &replyFileName) const;

    VideoStoryTemplateStore *m_store = nullptr;
    bool m_cancelled = false;
};

} // namespace StoryTemplates

#endif // VIDEOSTORYEXTRACTOR_H
