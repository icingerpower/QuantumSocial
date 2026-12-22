#ifndef STORYPRODUCTIONWORKFLOW_H
#define STORYPRODUCTIONWORKFLOW_H

#include "StorySchemas.h"

#include <QCoro/QCoroTask>
#include <QObject>
#include <QString>
#include <QVariantMap>

class AbstractCli;
class TableGenerationSettings;

namespace Storytelling
{

// Persistent, resumable state-machine workflow orchestrating a complete storytelling
// video production:
//   Stage A: Production Bible + per-shot start/end keyframes (validated before video spend)
//   Stage B: Shot-by-shot generation (Google Flow / Gemini / still_beat / website_capture)
//            with typed Vision QA review & deterministic repair (TRIM_END, REBUILD_START_FRAME,
//            SIMPLIFY_SHOT, RETRY_SAME, ESCALATE on exhausted retry budget)
//   Stage C: FFmpeg trim + merge + UpgradeOverlayComposer (optional gaming/luxury upgrade card,
//            optional price, unlock SFX, subtitles, voice-over)
//   Stage D: Optional Cold-Audience Final Review (blind reconstruction vs intended brief)
class StoryProductionWorkflow : public QObject
{
    Q_OBJECT

public:
    explicit StoryProductionWorkflow(QObject *parent = nullptr);
    ~StoryProductionWorkflow() override = default;

    bool isRunning() const { return m_running; }
    void cancel();

    StoryProductionState &state() { return m_state; }
    const StoryProductionState &state() const { return m_state; }
    void setState(const StoryProductionState &state) { m_state = state; }
    void setManifestPath(const QString &manifestPath) { m_manifestPath = manifestPath; }
    QString manifestPath() const { return m_manifestPath; }

    // Stage A: Generate character sheet, actor portraits, location refs, card icons & per-shot keyframes
    // (skips already-approved assets unless force=true; set onlyPartNumber=1|2|3 to generate ONLY assets needed for that part!)
    QCoro::Task<bool> generateAssets(QString projectDir,
                                     AbstractCli *imageCli,
                                     AbstractCli *decisionCli,
                                     bool forceRegenerate = false,
                                     int onlyShotIndex = -1,
                                     int onlyPartNumber = 0,
                                     bool continueOnEscalation = false);

    // Stage B (single shot): Generate, review, and repair one shot up to shot.maxAttempts
    QCoro::Task<bool> produceSingleShot(int shotIndex,
                                        QString projectDir,
                                        TableGenerationSettings *generationSettings,
                                        AbstractCli *decisionCli,
                                        AbstractCli *imageCli,
                                        bool resetExisting = false);

    enum class AssemblyScope
    {
        Part1Only,
        Part2Only,
        Part3Only,
        FullCombined
    };

    // Stage B (all pending shots, or Part 1 / teaser-only up to part1LastShotIndex).
    // When respectHumanGate is true and m_state.humanInTheLoop is true, pauses right after
    // each newly produced shot so the human can visually confirm clip-to-clip style continuity
    // and upgrade-card effect before proceeding to the next clip.
    QCoro::Task<bool> runProduction(QString projectDir,
                                    TableGenerationSettings *generationSettings,
                                    AbstractCli *decisionCli,
                                    AbstractCli *imageCli,
                                    bool teaserOnly = false,
                                    bool respectHumanGate = false,
                                    bool continueOnEscalation = false);

    // Multi-Part Episodic Continuation: Generates ONLY the requested chapter/part (1, 2, or 3),
    // automatically anchoring its opening shot to the previous part's ending frame when they share the same location.
    QCoro::Task<bool> runPartProduction(int partNumber,
                                        QString projectDir,
                                        TableGenerationSettings *generationSettings,
                                        AbstractCli *decisionCli,
                                        AbstractCli *imageCli,
                                        bool respectHumanGate = false,
                                        bool continueOnEscalation = false);

    // 2-Step Episodic Continuation convenience wrapper (Part 2)
    QCoro::Task<bool> runPart2Production(QString projectDir,
                                         TableGenerationSettings *generationSettings,
                                         AbstractCli *decisionCli,
                                         AbstractCli *imageCli,
                                         bool respectHumanGate = false,
                                         bool continueOnEscalation = false);

    // Surgical Post-Finish Repair: Regenerates ONLY one failed shot in an otherwise finished video
    // with the human's plain-English fix instruction (and optional start-keyframe rebuild), leaving all
    // other approved shots completely untouched!
    QCoro::Task<bool> patchFailedShot(int shotIndex,
                                      QString projectDir,
                                      TableGenerationSettings *generationSettings,
                                      AbstractCli *decisionCli,
                                      AbstractCli *imageCli,
                                      QString fixInstruction,
                                      bool rebuildStartFrame = false);

    // Stage C: Trim approved clips, merge via FFmpeg, composite upgrade overlay + SFX + subtitles/VO
    QCoro::Task<QString> assembleVideo(QString projectDir,
                                       QString outputVideoPath,
                                       bool teaserOnly = false);
    QCoro::Task<QString> assembleVideoScope(QString projectDir,
                                            QString outputVideoPath,
                                            AssemblyScope scope);

    // Stage D: Cold-audience blind reviewer watches assembled film frames without the script
    QCoro::Task<ColdAudienceReview> runColdAudienceReview(QString projectDir,
                                                          AbstractCli *visualQa,
                                                          int partNumber = 0,
                                                          AbstractCli *storyJury = nullptr);
    QCoro::Task<ColdAudienceReview> reviewAndRepairCut(QString projectDir, AbstractCli *visualQa,
                                                      int partNumber, AbstractCli *storyJury);

    // Human-in-the-loop helpers (supports BOTH batch per-clip feedback AND Dev step-by-step):
    struct BatchFeedbackResult
    {
        bool ok = true;
        int approvedCount = 0;
        int trimmedCount = 0;
        int regeneratedCount = 0;
        int rechainedCount = 0;
        int failedCount = 0;
        QStringList errors;
    };

    // Record per-clip human feedback for batch execution (action: "" | "approve" | "trim" | "regenerate")
    bool setClipHumanFeedback(int shotIndex,
                              const QString &action,
                              const QString &feedbackNote = {},
                              double trimToSec = 0.0,
                              bool rebuildStartFrame = false,
                              bool rechainNextClip = false,
                              int replacementCount = 1);
    // Convenience: mark all generated-but-unreviewed clips in range as approved
    int approveAllUnreviewedShots(int startIdx = 0, int endIdxExclusive = -1);
    // Apply all queued per-clip feedback (trims + regenerations + optional next-clip chaining) in ONE batch pass
    QCoro::Task<BatchFeedbackResult> applyAllClipFeedback(QString projectDir,
                                                          TableGenerationSettings *generationSettings,
                                                          AbstractCli *decisionCli,
                                                          AbstractCli *imageCli,
                                                          int startIdx = 0,
                                                          int endIdxExclusive = -1,
                                                          AbstractCli *directorCli = nullptr);

    // Confirm a shot's visual continuity & style (marks APPROVED + humanApproved)
    bool confirmShotByHuman(int shotIndex, const QString &note = {});
    // Reject a shot with human style/continuity guidance and queue it for regeneration
    bool requestShotRegenerationWithNote(int shotIndex, const QString &humanStyleNote);
    // Fast single-clip composite preview WITH the current upgrade card + unlock SFX so human can judge the effect
    QCoro::Task<QString> previewShotWithUpgradeEffect(int shotIndex, QString projectDir);
    // Extracts a clip's final frame PNG so the human can inspect Shot N-1 -> Shot N continuity side-by-side
    static QCoro::Task<QString> extractLastFrame(QString videoPath, QString outputPngPath);

    // Helper: Manually trim an existing shot clip (e.g. from UI) and mark it APPROVED + humanApproved
    QCoro::Task<bool> trimAndApproveShot(int shotIndex, double targetDurationSec);

    // Control whether Google Flow / video-provider quota hits automatically pause
    // and wait (with periodic retries & live log heartbeats) until quota returns.
    // Enabled by default for hands-free overnight/long drama runs.
    void setAutoWaitOnVideoQuota(bool enabled) { m_autoWaitOnVideoQuota = enabled; }
    bool autoWaitOnVideoQuota() const { return m_autoWaitOnVideoQuota; }

    // Testing helper: override quota wait duration in milliseconds (-1 = production smart schedule).
    void setQuotaRetryDelayMsForTesting(int delayMs) { m_quotaRetryDelayMsOverride = delayMs; }

    // Parse a human-readable quota reset hint from a provider error message into
    // wait seconds (e.g. "in 45 minutes", "at 14:30", "daily limit", or polite backoff).
    static int computeVideoQuotaWaitSeconds(const QString &errorMsg, int waitRound);

signals:
    void progress(const QString &message);
    void progressChanged(int current, int total, const QString &stageLabel);
    void stateUpdated();
    void shotUpdated(int shotIndex);
    void shotReadyForHumanReview(int shotIndex);
    void batchReviewReady(int generatedShotCount);
    void imageCliQuotaReached(const QString &cliName, const QString &errorDetail);
    void paused(const QString &reason);

private:
    QCoro::Task<QString> _replaceClip(int index, QString projectDir, TableGenerationSettings *settings,
                                      AbstractCli *director, AbstractCli *reviewer, AbstractCli *imageCli,
                                      QJsonObject previousAtBatchStart);
    StoryProductionWorkflow *m_replacement = nullptr;
    QString m_frameCorrection;
    QString m_motionCorrection;
    int m_splitStart = -1;
    int m_splitCount = 0;
    int m_splitCreditsRemaining = -1;
    bool m_silentLeadIn = false;
    QString m_flowFailure;
    StoryProductionState m_state;
    QString m_manifestPath;
    bool m_running = false;
    bool m_cancelled = false;
    bool m_lastShotQuotaPaused = false;
    bool m_autoWaitOnVideoQuota = true;
    int m_quotaRetryDelayMsOverride = -1;
    int m_batchProgressBase = -1;
    int m_batchProgressTotal = 0;
    int m_videoSessionDepth = 0;
    bool m_usedVideoGeneratorInSession = false;

    QCoro::Task<bool> _reviewStoryboard(QString projectDir, int part, AbstractCli *critic, AbstractCli *imageCli,
                                        bool continueOnEscalation = false);
    QCoro::Task<bool> _retryPendingReviews(int first, int end, QString projectDir,
                                           TableGenerationSettings *settings, AbstractCli *critic, AbstractCli *imageCli);
    void _emitShotSubProgress(int subStep, const QString &label);
    void _closeGeneratorBrowserIfConfigured(TableGenerationSettings *generationSettings);

    void _saveManifest();
    QCoro::Task<bool> _generateImageWithCli(QString prompt,
                                            QString workingDir,
                                            QString expectedFileName,
                                            AbstractCli *imageCli,
                                            bool *outQuotaExceeded = nullptr,
                                            QString *outError = nullptr,
                                            AbstractCli *reviewer = nullptr);
    QCoro::Task<QStringList> _extractReviewFrames(QString videoPath,
                                                  QString framesDir,
                                                  int maxFrames,
                                                  QString *outError = nullptr,
                                                  double sampleRate = 2.0);
    QCoro::Task<ShotReview> _reviewShot(int shotIndex,
                                        const ShotContract &shot,
                                        int attemptNum,
                                        QString clipPath,
                                        QString shotDir,
                                        AbstractCli *decisionCli);
};

} // namespace Storytelling

#endif // STORYPRODUCTIONWORKFLOW_H
