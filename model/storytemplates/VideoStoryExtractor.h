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
    QString sourceVideoPath;
    QString importedSrtPath;
    QString existingTemplateId;   // Optional: overwrite/update existing template ID
    QString customTemplateName;   // Optional display name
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
    QCoro::Task<QList<SrtCue>> _tryLocalWhisperTranscribe(const QString &audioPath,
                                                          const QString &workDir);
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

    VideoStoryTemplateStore *m_store = nullptr;
    bool m_cancelled = false;
};

} // namespace StoryTemplates

#endif // VIDEOSTORYEXTRACTOR_H
