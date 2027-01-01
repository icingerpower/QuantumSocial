#ifndef INSPIRATIONADAPTATIONMETHOD_H
#define INSPIRATIONADAPTATIONMETHOD_H

#include <QDate>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

// Extensible strategy interface (self-registered via InspirationAdaptationMethod::Recorder)
// defining how an approved social-media reference + product (+ optional A/B scene properties)
// are turned into a regenerated starting image/carousel and a video animation prompt.
//
// Adding a new method to A/B test over time requires only defining a subclass and
// instantiating `const InspirationAdaptationMethod::Recorder rec(&instance);` — both
// Auto-Batch generation and SocialStatistics::summarizeReferenceExperiment discover
// and measure all registered methods automatically via InspirationAdaptationMethod::all().
class InspirationAdaptationMethod
{
public:
    struct PromptContext
    {
        QString productImageFile;   // e.g. "my_product.jpg"
        QString productSummary;     // e.g. "Pradize · Cheetah · Leopard Print Slingback Pumps"
        QString referenceSceneFile; // e.g. "reference_scene.png" (empty if no local media)
        QStringList referenceFrames;
        QString referenceTitle;
        QString adaptationNotes;
        QString videoFormatLabel;   // e.g. "vertical (9:16)"
        QString outputImageFile;    // e.g. "generation_source.png"
        QString propertyFragments;  // Joined A/B property prompt fragments (when usesSceneProperties() is true)
        QString seasonalGuidance;   // Current season + product-weather guardrail rule
        QString refinementFixNote;  // Optional round-2 AI vision quality-gate instruction
    };

    virtual ~InspirationAdaptationMethod() = default;

    virtual QString id() const = 0;
    virtual QString name() const = 0;
    virtual QString description() const = 0;
    virtual int sortOrder() const { return 100; }

    virtual bool requiresReferenceMedia() const { return true; }
    virtual bool supportsReferenceMedia() const { return requiresReferenceMedia(); }
    virtual bool supportsWithoutReferenceMedia() const { return !requiresReferenceMedia(); }
    virtual bool usesSceneProperties() const = 0;
    virtual bool appendsPropertiesToVideoPrompt() const { return false; }
    virtual bool isTwoStepVideoStrategy() const { return false; }

    // One-time cold-start sample target when a strategy is newly introduced: while fewer than
    // calibrationTargetCount() creatives exist on disk for this strategy (and it has not been
    // early-stopped by >=4 published flops across >=2 products with 0 wins), Auto-Batch gives it
    // 50% interleaved priority against established strategies until this sample count is reached.
    virtual int calibrationTargetCount() const { return 8; }

    virtual QString plannerSlotInstruction(const PromptContext &ctx) const = 0;
    virtual QString buildVideoStartingFramePrompt(const PromptContext &ctx) const = 0;
    virtual QString finalizeVideoAnimationPrompt(const QString &plannedPrompt,
                                                 const PromptContext &ctx) const = 0;
    virtual QString finalizeSecondStepVideoPrompt(const QString &plannedSecondPrompt,
                                                  const PromptContext &ctx) const
    {
        Q_UNUSED(plannedSecondPrompt);
        Q_UNUSED(ctx);
        return QString{};
    }
    virtual QString buildStillOrCarouselPrompt(const QString &plannedPrompt,
                                               const PromptContext &ctx,
                                               bool *outAttachReferenceScene) const = 0;

    static const QMap<QString, const InspirationAdaptationMethod *> &all();
    static QList<const InspirationAdaptationMethod *> orderedMethods(
        bool hasReferenceMedia, bool isVideoFormat = true);
    static const InspirationAdaptationMethod *selectForSlot(
        bool hasReferenceMedia,
        int slotIndex,
        int priorUsesOfReference,
        bool isExploration,
        const QString &referenceBestMethodId,
        const QString &globalWinningMethodId,
        bool isVideoFormat = true,
        const QHash<QString, int> &strategyGeneratedCounts = {},
        const QSet<QString> &earlyStoppedStrategyIds = {},
        bool forceFullCalibrationPriority = false);

    // Round 2 female-first executable format prompt builders (used by Strategy Card execution):
    // 1. Belief Opposition A -> B (Frame A = plain/alternative belief footwear, Frame B = our exact catalog product)
    static QString buildBeliefOppositionFrameAPrompt(const PromptContext &ctx,
                                                     const QString &beliefADirection);
    static QString buildBeliefOppositionFrameBPrompt(const PromptContext &ctx,
                                                     const QString &frameAFile,
                                                     const QString &beliefBDirection);
    // 2. Kerina Wang-style Step-by-Step Outfit Upgrade (chains Step N from Step N-1 for locked identity/room)
    static QString buildOutfitUpgradeStepPrompt(const PromptContext &ctx,
                                                int stepNumber,
                                                int totalSteps,
                                                const QString &previousFrameFile,
                                                const QString &stepAction);
    // 3. Mia Croft / layrs & layrs Inspiring Outfit + Quote (full-outfit quiet-luxury Frame 0 for 5s Flow loop)
    static QString buildInspiringQuoteFramePrompt(const PromptContext &ctx,
                                                  const QString &visualDirection);
    // 4. Curated Fashion Education 4-Slide Carousel prompt
    static QString buildEducationalCarouselPrompt(const PromptContext &ctx,
                                                  const QString &topicTitle,
                                                  const QString &topicVisualGuidance);
    // 5. Quick Walking Clothing Upgrade (3 chained walking beats changing style or colors mid-stride;
    //    each beat is animated as a short live-motion clip ~2.0-2.8s and merged into ~6.8s total)
    static QString buildWalkingOutfitUpgradeFramePrompt(const PromptContext &ctx,
                                                        int beatNumber,
                                                        int totalBeats,
                                                        const QString &previousFrameFile,
                                                        const QString &beatAction);
    static QString buildWalkingOutfitUpgradeVideoPrompt(const PromptContext &ctx,
                                                        int beatNumber,
                                                        int totalBeats,
                                                        const QString &beatAction,
                                                        const QString &plannedPrompt = {});
    // 5b. Multi-Camera-Views Winner Variation (opens identically from our proven starting frame,
    //     then directs Gemini Veo through ~10 rapid editorial camera views of the exact same look & shoes)
    static QString buildMultiCameraViewsVideoPrompt(const PromptContext &ctx,
                                                    const QString &plannedPrompt = {},
                                                    int cameraViewCount = 10);
    // 6. High-Contrast Multi-Product & Multi-Outfit Photo Carousels + Upgraded Single Images:
    //    - Multi-product same-outfit swap (Slide 1 establishes locked woman/outfit/setting; Slides 2..N swap ONLY footwear)
    static QString buildMultiProductSameOutfitSlidePrompt(const PromptContext &ctx,
                                                          int slideNumber,
                                                          int totalSlides,
                                                          const QString &slideProductSummary,
                                                          const QString &slideProductFile,
                                                          const QString &anchorSlideFile = {});
    //    - Multi-product occasion lineup (4 slides) or 2-slide close-product battle ("#1 or #2?")
    static QString buildMultiProductLineupSlidePrompt(const PromptContext &ctx,
                                                      int slideNumber,
                                                      int totalSlides,
                                                      const QString &slideProductSummary,
                                                      const QString &slideProductFile,
                                                      const QString &slideSceneBrief);
    //    - Single-product 4-outfits carousel (enforces 4 visibly distinct outfits & compositions)
    static QString buildSingleProductFourOutfitsSlidePrompt(const PromptContext &ctx,
                                                            int slideNumber,
                                                            int totalSlides,
                                                            const QString &slideOutfitBrief);
    //    - Single editorial image ("women_quote_poster" or "multi_product_comparison_grid") wrapped into 5s slow-zoom video
    static QString buildSingleImageEditorialPrompt(const PromptContext &ctx,
                                                   const QString &subFormat,
                                                   const QStringList &companionProductFiles = {},
                                                   const QStringList &companionProductSummaries = {});
    // 7. New v3 Narrative, Sisterhood, Career & Winner-Remix Prompt Builders:
    //    - High-status handsome man alone opener (Beat 1, 2.0s) & woman delayed reveal at his side (Beat 2)
    static QString buildDelayedManRevealBeat1FramePrompt(const PromptContext &ctx, bool twoCameraViews = false);
    static QString buildDelayedManRevealBeat1VideoPrompt(const PromptContext &ctx, bool twoCameraViews = false);
    static QString buildDelayedManRevealBeat2FramePrompt(const PromptContext &ctx,
                                                         const QString &manBeat1FrameFile);
    static QString buildDelayedManRevealBeat2VideoPrompt(const PromptContext &ctx);
    //    - Gaming glow-up: Beat 2 (underdressed/casual woman + man's polite surprise) & Beat 3 (top-model glow-up)
    static QString buildGamingGlowUpUnderdressedFramePrompt(const PromptContext &ctx,
                                                            const QString &manBeat1FrameFile);
    static QString buildGamingGlowUpUnderdressedVideoPrompt(const PromptContext &ctx);
    static QString buildGamingGlowUpTopModelFramePrompt(const PromptContext &ctx,
                                                        const QString &underdressedFrameFile,
                                                        const QString &outfitFile = {},
                                                        const QString &outfitSummary = {},
                                                        const QString &bagFile = {},
                                                        const QString &bagSummary = {});
    static QString buildGamingGlowUpTopModelVideoPrompt(const PromptContext &ctx);
    //    - Two women together + sisterhood quote
    static QString buildTwoWomenSisterhoodFramePrompt(const PromptContext &ctx,
                                                      const QString &secondProductFile,
                                                      const QString &secondProductSummary);
    static QString buildTwoWomenSisterhoodVideoPrompt(const PromptContext &ctx);
    //    - Woman walking/talking career outfit beat (2.0s per high-status career)
    static QString buildCareerTalkBeatFramePrompt(const PromptContext &ctx,
                                                  int beatNumber,
                                                  int totalBeats,
                                                  const QString &jobTitle,
                                                  const QString &careerOutfitBrief,
                                                  const QString &previousFrameFile = {},
                                                  const QString &garmentRefFile = {},
                                                  const QString &garmentSummary = {});
    static QString buildCareerTalkBeatVideoPrompt(const PromptContext &ctx,
                                                  const QString &jobTitle,
                                                  bool expressiveTalking = true);
    //    - Winner Hybrid Remix: fresh hook or fresh payoff anchored to a proven winner's boundary frame
    static QString buildWinnerHybridRemixVideoPrompt(const PromptContext &ctx,
                                                     const QString &remixMode,
                                                     const QString &winnerProductSummary);

    // Seasonal, product-occasion & silhouette coherence helpers
    static QDate effectiveCurrentDate();
    static QString currentSeasonLabel(const QDate &date = effectiveCurrentDate());
    static QString seasonalGuardrailInstruction(const QString &productSummary,
                                                const QDate &date = effectiveCurrentDate());
    static QString productStylingCoherenceInstruction(const QString &productSummary);
    static QString adaptBeatActionForProduct(const QString &beatAction,
                                             const QString &productText);
    static bool hasTextSeasonalClash(const QString &sceneText,
                                     const QString &productText,
                                     const QDate &date = effectiveCurrentDate(),
                                     QString *outReason = nullptr);
    static bool hasReferenceSeasonalClash(const QJsonObject &reference,
                                          const QJsonObject &product,
                                          const QDate &date = effectiveCurrentDate(),
                                          QString *outReason = nullptr);
    static bool hasTextProductCompatibilityClash(const QString &sceneOrStrategyText,
                                                 const QString &productText,
                                                 const QDate &date = effectiveCurrentDate(),
                                                 QString *outReason = nullptr,
                                                 bool checkOutfitSilhouette = false);
    static bool hasReferenceProductCompatibilityClash(const QJsonObject &reference,
                                                      const QJsonObject &product,
                                                      const QDate &date = effectiveCurrentDate(),
                                                      QString *outReason = nullptr);

    class Recorder
    {
    public:
        explicit Recorder(const InspirationAdaptationMethod *method);
    };
};

#endif // INSPIRATIONADAPTATIONMETHOD_H
