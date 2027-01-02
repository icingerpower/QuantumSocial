#ifndef WORLD3DPRODUCTIONWORKFLOW_H
#define WORLD3DPRODUCTIONWORKFLOW_H

#include "World3dLearningJournal.h"
#include "World3dSchemas.h"

#include <QCoro/QCoroTask>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <functional>

class AbstractCli;
class AbstractImageGenerator;
class AbstractVideoGenerator;
class ResearchStore;
class TableGenerationSettings;
class VideoGeneratorRouter;

namespace World3d
{

// Resumable 9-step orchestrator for the 3D World long-video generation method:
//   1. Speech-focused initial script (grounded in selected Social Need + Narrative Mechanism)
//   2. Review/improve loop for maximum emotion & curiosity until done (bounded safety cap)
//   3. Scene breakdown (characters w/ locked Kokoro voices, places, scenes hitting the configured clip
//      proportions, >= 5 min duration, strictly simple grounded actions)
//   4. Scene breakdown review/improve loop until done
//   5. Optional Fashion Upgrade pass (Pradize outfit-change scenes highlighting pradize.com)
//   6. Audio-first locked Kokoro TTS + 3D world CLI spec + rigged 3D render (exact first/last
//      3D frames per scene) + mood-reactive music bed + Pradize upgrade cards/SFX
//   7. Optional realistic/manga/cartoon image regeneration + alternating multi-backend video
//      generation for scenes with people, ALWAYS remuxing locked Step 6 character voices
//   8. 3-tier escalation ladder (1: text prompt -> 2: image regen -> 3: scene redesign)
//      tracked by exact totalRetryAfterTweak accounting & persistent Learning Journal
//   9. Per-clip Vision QA (frame extraction + TRIM_END fast path + retry/escalate)
// Plus interactive human review actions: regenerate single scene, insert scene via CLI,
// trim clip, and re-assemble final video.
class World3dProductionWorkflow : public QObject
{
    Q_OBJECT

public:
    struct RunContext
    {
        AbstractCli *scriptCli = nullptr;
        AbstractCli *sceneBreakdownCli = nullptr;
        AbstractCli *reviewCli = nullptr;
        AbstractCli *threeDGenCli = nullptr;
        AbstractCli *imageRegenCli = nullptr;
        AbstractCli *qaCli = nullptr;
        // Permissive fallback CLI used on policy/safety blocks (images & video)
        // after primary attempts fail, before giving up (default: Grok; nullptr = disabled).
        AbstractCli *policyFallbackCli = nullptr;
        // Optional explicit video generator override for policy-fallback video retries
        // (mainly for deterministic testing; when null, invokes VideoGeneratorGrok::generateWithCli).
        AbstractVideoGenerator *policyFallbackVideoGeneratorOverride = nullptr;
        // Extra Gemini Web Ultra image generator fallback (cbettingerpro@gmail.com)
        // used automatically when primary image CLI hits capacity/quota limits.
        bool enableGeminiWebImageFallback = true;
        // Optional explicit override for deterministic testing (when null, uses ImageGeneratorGeminiWeb).
        AbstractImageGenerator *geminiWebImageGeneratorOverride = nullptr;
        // Maximum seconds to auto-wait when all backends hit quota and a reset time is known (0 = disable).
        int maxQuotaAutoWaitSec = 24 * 3600;
        // Safety buffer after reset timestamp before resuming (seconds).
        int quotaResetBufferSec = 30;
        // Base backoff seconds for transient HTTP 503 image capacity spikes (0 = immediate in tests).
        int capacityBackoffBaseSec = 15;
        TableGenerationSettings *generationSettings = nullptr;
        ResearchStore *researchStore = nullptr;
        QString workingDirPath;
        struct StageReviewAction
        {
            bool approve = false;
            int redesignIndex = -1; // >= 0: redesign sample card at redesignIndex with feedback
            QString feedback;
        };
        std::function<bool(const QList<QPair<QString, QString>> &, const QString &)> reviewStage;
        std::function<StageReviewAction(const QList<QPair<QString, QString>> &, const QString &)> reviewStageInteractive;
    };

    struct StepResult
    {
        bool ok = false;
        QString message;
        QString outputPath;
    };

    explicit World3dProductionWorkflow(QObject *parent = nullptr);

    void setProjectDir(const QString &projectDir);
    QString projectDir() const { return m_projectDir; }
    QString manifestPath() const { return m_manifestPath; }

    const World3dProductionState &state() const { return m_state; }
    World3dProductionState &mutableState() { return m_state; }
    void setState(const World3dProductionState &state);
    bool loadManifest();
    bool saveManifest() const;

    void cancel();
    void resetCancel();
    bool isCancelled() const { return m_cancelled; }

    // Full resumable pipeline (Steps 1 -> 9).
    // When config.totalParts > 1, pass targetPartNumber = 1 first so Part 1 renders/generates
    // before spending render/video budget on Parts 2..N; later invoke with targetPartNumber = 2, 3...
    // Pass targetPartNumber = 0 to render all parts.
    QCoro::Task<StepResult> runFullPipeline(RunContext ctx, int targetPartNumber = 1);

    // Individual stages (can also be triggered directly from Studio tabs)
    QCoro::Task<StepResult> runStep1InitialScript(RunContext ctx);
    QCoro::Task<StepResult> runStep1bClarityCompletion(RunContext ctx);
    QCoro::Task<StepResult> runStep1cSelectiveEscalation(RunContext ctx);
    QCoro::Task<StepResult> runStep2ScriptReviewLoop(RunContext ctx);
    QCoro::Task<StepResult> runStep3SceneBreakdown(RunContext ctx);
    QCoro::Task<StepResult> runStep4SceneReviewLoop(RunContext ctx);
    QCoro::Task<StepResult> runStep5FashionUpgradePass(RunContext ctx);
    // Dedicated scroll-stop hook pass: rewrites/splits/inserts the opening prefix so the very
    // first 5 seconds deliver intense human stakes & at least 2 snappy visual beats (even when numberOfBegins == 1).
    QCoro::Task<StepResult> runOpeningHookOptimization(RunContext ctx);
    // A positive extraCount appends to the existing openings and keeps the selected opening.
    QCoro::Task<StepResult> generateBeginVariants(RunContext ctx, int extraCount = 0);
    QCoro::Task<StepResult> runStep6Render3dWorld(RunContext ctx, int onlySceneIdx = -1, int targetPartNumber = 0);
    QCoro::Task<StepResult> runStep7To9StyledVideoAndQa(RunContext ctx, int onlySceneIdx = -1, int targetPartNumber = 0);
    // Runs Step 7-9 only for alternate opening Begin variants (Begin 2..N) and assembles each Begin preview.
    QCoro::Task<StepResult> runStep7To9BeginVariantsOnly(RunContext ctx);

    bool isPartComplete(int part) const;
    QString finishedPartPath(int part) const;
    QStringList finishedOpeningClips(int openingIndex) const;
    StepResult approve3dPart(int part);
    QString previewRevision(int part) const;
    bool hasCurrentStage(int part) const;
    StepResult check3dApproval(int part) const;
    void selectBeginVariant(int variantIndex);
    StepResult setOpeningDecision(int variantIndex, OpeningDecision decision);

    // Human-in-the-loop surgical actions (like Method 3)
    QCoro::Task<StepResult> regenerateSingleScene(RunContext ctx,
                                                  int sceneIdx,
                                                  const QString &humanInstruction,
                                                  int startTier = 1);
    QCoro::Task<StepResult> insertSceneWithAi(RunContext ctx,
                                              int insertAtIndex,
                                              const QString &humanRequest,
                                              bool renderImmediately = true);
    QCoro::Task<StepResult> trimSceneClip(int sceneIdx, double targetSec);
    QCoro::Task<StepResult> assembleFinalVideo(bool force3dOnly = false, int targetPartNumber = 0);
    // Fast cached 3D Full-Part-1 preview for a specific opening variant (without restarting Step 6).
    QCoro::Task<StepResult> assemblePart1PreviewForOpening(int openingIndex);
    QCoro::Task<StepResult> exportApprovedOpenings(QString directory);
    // Safe read-only preview merge of ONLY the contiguous [APPROVED] clips finished so far
    // (does not mutate state or manifest, so it can be run live while Step 7 is in progress).
    QCoro::Task<StepResult> assembleApprovedSoFar(int targetPartNumber = 0);

signals:
    void logMessage(const QString &line);
    void stageProgress(int current, int total, const QString &label);
    void stateChanged();
    void sceneUpdated(int sceneIndex);

private:
    QString deliveryClips(QStringList &clips, bool force3dOnly, int part, int openingIndex) const;
    void invalidateOpeningPreviews(bool selectionChanged);
    QCoro::Task<StepResult> _reviewStage(const RunContext &ctx,
                                         int part,
                                         int pass = 0,
                                         const QString &statusNote = {});
    QString _journalDir(const RunContext &ctx) const;
    QString _scenesDir() const;
    QString _audioDir() const;
    QString _framesDir() const;
    QString _videosDir() const;

    QCoro::Task<void> _reviewAndPolishBeginVariant(const RunContext &ctx,
                                                   World3dBeginVariant &variant,
                                                   const QString &primaryLocationId,
                                                   const QString &handoffDesc,
                                                   const QString &begin1Summary);
    QCoro::Task<StepResult> _synthesizeSceneVoice(World3dScene &scene, const World3dCharacter &speaker);
    QCoro::Task<StepResult> _composeSceneAudioAndOverlay(const World3dScene &scene,
                                                         double sceneStartOffsetSec,
                                                         const QString &inputVideoPath,
                                                         const QString &outputVideoPath,
                                                         bool keepNativeAudio = false);
    QCoro::Task<StepResult> _render3dSceneObject(const RunContext &ctx,
                                                 World3dScene &scene,
                                                 double startOffsetSec);
    QCoro::Task<StepResult> _renderOne3dScene(const RunContext &ctx, int sceneIdx, double startOffsetSec);
    QCoro::Task<bool> _runPolicyFallbackVideoAttempt(const RunContext &ctx,
                                                     World3dScene &scene,
                                                     double startOffsetSec,
                                                     const QString &videoPrompt,
                                                     const QString &startImagePath,
                                                     const QVariantMap &baseSettings,
                                                     World3dLearningJournal &journal,
                                                     const QString &priorFailureCategory,
                                                     const QString &priorFailureReason,
                                                     QString *outErrorReason,
                                                     QString *outErrorCategory,
                                                     int maxFallbackAttempts = 1);
    QCoro::Task<StepResult> _runStyledVideoAndQaForScene(const RunContext &ctx,
                                                         World3dScene &scene,
                                                         double startOffsetSec,
                                                         ::VideoGeneratorRouter &router,
                                                         World3dLearningJournal &journal,
                                                         bool *outQuotaExhaustedAll);
    QCoro::Task<bool> _waitUntilResetOrCancel(const QDateTime &resumeAtUtc,
                                              const QString &backendLabel,
                                              int maxWaitSec,
                                              int bufferSec);
    QCoro::Task<void> _ensureCharacterReferenceSheets(const RunContext &ctx,
                                                      int onlySceneIdx = -1,
                                                      int targetPartNumber = 0);
    QCoro::Task<StepResult> _regenerateStyledFrames(const RunContext &ctx,
                                                    World3dScene &scene,
                                                    const QString &tweakGuidance,
                                                    bool needEndFrame,
                                                    bool *outQuotaOrAuth = nullptr,
                                                    QDateTime *outEarliestResetUtc = nullptr);
    QCoro::Task<StepResult> _inspectClipWithQa(const RunContext &ctx,
                                               const World3dScene &scene,
                                               const QString &videoPath,
                                               QString *outVerdict,
                                               double *outTrimSec,
                                               QString *outReason,
                                               QString *outCategory,
                                               int *outScore);
    QCoro::Task<void> _compareWarningTakes(const RunContext &ctx,
                                           World3dScene &scene,
                                           int firstScore,
                                           double startOffsetSec,
                                           AbstractVideoGenerator *generator,
                                           const QString &prompt,
                                           const QStringList &images,
                                           const QString &attemptDir,
                                           QVariantMap settings,
                                           bool keepNativeAudio);
    QCoro::Task<bool> _applyEscalationTierOnScene(const RunContext &ctx,
                                                  World3dScene &scene,
                                                  int tier,
                                                  const QString &failureReason,
                                                  const QString &failureCategory,
                                                  const World3dLearningJournal &journal,
                                                  QString *outAppliedSummary);
    QCoro::Task<bool> _applyEscalationTier(const RunContext &ctx,
                                           int sceneIdx,
                                           int tier,
                                           const QString &failureReason,
                                           const QString &failureCategory,
                                           const World3dLearningJournal &journal,
                                           QString *outAppliedSummary);

    QString m_projectDir;
    QString m_manifestPath;
    World3dProductionState m_state;
    bool m_cancelled = false;
    bool m_preferredFaceGenExhausted = false;
    QDateTime m_preferredFaceGenResetAt;
    bool m_policyFallbackExhausted = false;
    QDateTime m_policyFallbackResetAt;
    bool m_imageCliExhausted = false;
    QDateTime m_imageCliResetAt;
    bool m_geminiWebImageExhausted = false;
    QDateTime m_geminiWebImageResetAt;
};

} // namespace World3d

#endif // WORLD3DPRODUCTIONWORKFLOW_H
