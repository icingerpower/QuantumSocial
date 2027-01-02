#ifndef VIDEOGENERATIONWORKFLOW_H
#define VIDEOGENERATIONWORKFLOW_H

#include <functional>

#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <QCoro/QCoroTask>

#include "AbstractVideoGenerator.h"

class AbstractCli;

// Ensures the prompt begins with an explicit imperative command like
// "Generate a video: " so video models (like Gemini / Veo) do not treat
// descriptive prompts as prompt-critique requests.
QString ensureImperativeVideoPrefix(const QString &prompt);

// Ensures the requested aspect ratio is explicitly stated in the prompt text.
QString ensureFormatStated(const QString &prompt, const QString &videoFormatLabel);

// Ensures both imperative prefix and aspect ratio format.
QString ensureVideoPrompt(const QString &prompt, const QString &videoFormatLabel);

// Runs one video generation to completion, however long it takes:
//
//   round:  try the prompt up to maxTriesPerPrompt times, each try with a
//           small variation ("add/remove a bit") — rejections by the backend
//           are expected and retried;
//   stuck:  after a full round of failures, the decision CLI chooses to
//           either rewrite the prompt or regenerate the source image, and a
//           new round starts — repeated as much as needed;
//   check:  once a video is downloaded, key frames are extracted (ffmpeg)
//           and the decision CLI judges whether the clip is on topic and
//           technically sound; a refused clip is set aside and generation
//           starts over — with the CLI's improved prompt for a prompt-side
//           issue, or a REGENERATED source image for an image-side one
//           (watermark/logo/text baked into the image: no prompt rewrite
//           can fix what the video backend is only animating, see
//           causedByImage/imageFix in the check's JSON contract) — backends
//           like the Gemini web app cannot continue the previous session,
//           each attempt is a fresh one, only the prompt/image carry over.
//           After kMaxContentCheckFailures refusals (2 — same threshold as
//           ImageGeneratorCli's content-check budget), the last rejected
//           clip is accepted anyway instead of looping indefinitely: two
//           failures against the SAME brief is treated as evidence the
//           prompt/image are about as good as they will get, not a signal
//           to keep spending browser-automation rounds chasing perfection.
//
// The only ways out: a validated video, cancel(), or a setup error.
// Progress is reported through signals so a progress dialog can follow.
class VideoGenerationWorkflow : public QObject
{
    Q_OBJECT

public:
    struct Request
    {
        QString generatorId;        // AbstractVideoGenerator id
        bool repeatUnchanged = false; // replay one take without rewriting its inputs
        QString prompt;
        QString imagePath;          // source image; empty for text-only
        // Extra STATIC reference image(s) beyond imagePath (see
        // PaneGeneration's optional second project image) — included in
        // every generate() attempt for visual context, but NEVER touched by
        // the self-correction loop, which only ever regenerates imagePath.
        QStringList extraImagePaths;
        QString outputDir;          // the project's folder
        QString contextSummary;     // keyword/hook, given to the decision CLI
        // e.g. "vertical (9:16)" (DialogGenerationOptions::formatLabel),
        // used when regenerating the source image mid-run.
        QString videoFormatLabel;
        QVariantMap settings;       // TableGenerationSettings::settingsFor()
        AbstractCli *decisionCli = nullptr;  // rewrites prompts, judges frames
        AbstractCli *imageCli = nullptr;     // regenerates the source image
        // Concrete pitfalls recorded from past generations (see
        // PromptLessons) — prepended to the prompt so known mistakes aren't
        // repeated. Empty when there are none yet.
        QString knownPitfalls;
        // Called with a short, reusable takeaway whenever the content check
        // refuses a clip — the caller persists these and feeds them back
        // into future prompts (see knownPitfalls above).
        std::function<void(const QString &)> recordLesson;
        // Multi-video options
        QString chatMode = QStringLiteral("fresh"); // "fresh" or "conversation"
        QString messageAction = QStringLiteral("new"); // "new" or "edit_last"
        QString conversationUrl;
        bool multiVideoContinuation = false;
        QString previousStepVideoPath; // Optional prior step clip for exact prefix-overlap detection
        // Backend-agnostic image semantics & timed extension controls
        AbstractVideoGenerator::ImageInputMode imageInputMode
            = AbstractVideoGenerator::ImageInputMode::Auto;
        // True when preceding still beats (e.g. outfit_upgrade_steps or
        // belief_opposition_cut) will be stitched immediately before this clip,
        // making subject/outfit/room continuity with imagePath mandatory.
        bool strictStartFrameContinuity = false;
        int durationSec = 0; // 0 = use backend setting/default
        QList<AbstractVideoGenerator::TimelineSegment> timelineSegments;
        // Optional permissive fallback backend (e.g., "grok-cli") that takes over
        // automatically after `policyFallbackAfterRejections` explicit policy blocks
        // on the primary backend (empty = disabled).
        QString policyFallbackGeneratorId;
        // Optional CLI registry name passed to the fallback video backend (e.g. "Grok"
        // or "Grok - Grok 4.7 (High)" -> settings["cliName"] for grok-cli).
        QString policyFallbackCliName;
        // Optional permissive fallback CLI for mid-workflow source-image regeneration
        // (`_regenerateImage`) if `imageCli` fails `policyFallbackAfterRejections` times.
        AbstractCli *policyFallbackImageCli = nullptr;
        int policyFallbackAfterRejections = 3;
    };

    explicit VideoGenerationWorkflow(QObject *parent = nullptr);

    bool isRunning() const;
    void start(const Request &request);
    // Takes effect between steps: the step in flight (one generation, one
    // CLI call) finishes first.
    void cancel();

    QString lastConversationUrl() const { return m_lastConversationUrl; }
    QString nativeMergedVideoPath() const { return m_nativeMergedVideoPath; }
    QString usedGeneratorId() const { return m_usedGeneratorId; }
    bool promptSubmitted() const { return m_promptSubmitted; }
    bool quotaExceeded() const { return m_quotaExceeded; }

signals:
    void progress(const QString &message);
    // videoPath is empty when cancelled or on a setup error (errorMessage).
    void finished(const QString &videoPath, const QString &errorMessage);

private:
    bool m_running = false;
    bool m_cancelled = false;
    QString m_lastConversationUrl;
    QString m_nativeMergedVideoPath;
    QString m_usedGeneratorId;
    bool m_promptSubmitted = false;
    bool m_quotaExceeded = false;
    QCoro::Task<void> m_task;

    QCoro::Task<void> _run(Request request);
    // Extracts 5 to 10 key frames into framesDir; returns the frame file
    // names, or empty with errorMessage set.
    QCoro::Task<QStringList> _extractKeyFrames(QString videoPath, QString framesDir,
                                               QString *errorMessage, int frameCount = 5);
    // Asks imageCli to produce a new generation_source.png from currentImage
    // per instruction (free text — "make something different" when a whole
    // round of prompts got rejected, or "remove the watermark in the
    // bottom-right corner" when the check pinpointed an image-side defect).
    // Returns the new image's path, or empty if the CLI produced no file.
    QCoro::Task<QString> _regenerateImage(QString currentImage, QString outputDir,
                                          QString videoFormatLabel, QString instruction,
                                          AbstractCli *imageCli,
                                          AbstractCli *policyFallbackImageCli = nullptr,
                                          int policyFallbackAfter = 3);
    void _finish(const QString &videoPath, const QString &errorMessage);
};

#endif // VIDEOGENERATIONWORKFLOW_H
