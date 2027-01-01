#ifndef STRATEGYEVOLUTION_H
#define STRATEGYEVOLUTION_H

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include "../videos/SocialStatistics.h"

// Two-layer strategy evolution engine persisted in <workingDir>/strategies.json.
// Separates fixed C++ execution formats ("belief_opposition_cut", "outfit_upgrade_steps",
// "walking_outfit_upgrade", "inspiring_outfit_quote", "educational_styling_carousel",
// "reference_variant", "reference_swap")
// from evolvable JSON Strategy Cards (category target, belief/topic ID, step actions, duration,
// overlay policy) with strict 1:1 alternation between IMPROVE_WINNER and EXPLORE_NEW and
// fast-kill (>=4 measured posts) so losing beliefs or male-skewed angles are never prolonged.
class StrategyEvolution
{
public:
    struct EducationTopic
    {
        QString id;
        QString title;
        QString targetCategory; // "all" | "boots" | "pumps" | "sandals"
        QString hookTemplate;
        QString visualGuidance;
        QStringList slideCaptions; // 4 slide overlay lines
    };

    struct StrategyCard
    {
        QString id;
        QString name;
        QString archetype;          // Underlying C++ strategy tag (e.g. "reference_variant", "belief_opposition_cut", ...)
        QString executionFormat;    // "reference_variant" | "reference_swap" | "belief_opposition_cut" | "outfit_upgrade_steps" | "inspiring_outfit_quote" | "educational_styling_carousel"
        QString preferredMediaKind; // "video" | "carousel"
        int targetDurationSec = 6;  // Google Flow duration target (e.g. 5s quote loop, 6s opposition/variant, 7s upgrade)
        QString targetCategory;     // "all" | "boots" | "pumps" | "sandals"
        QString comparisonAxis;     // "outfit_pairing" | "silhouette_choice" | "color_contrast" | "style_debate" | "education_rule"
        QString beliefTopicId;      // Stable belief/topic identifier for fast-kill attribution
        QString beliefADirection;   // Beat 1 ("Before / Belief A") visual cue for belief_opposition_cut
        QStringList stepActions;    // Progressive steps for outfit_upgrade_steps
        QString visualDirection;    // Female-saveable scene/action guidance injected into planner prompts
        QString hookTemplate;       // Example high-debate or editorial women's hook
        QString overlayPolicy;      // "clean" | "classic_black_pill" | "elegance_serif" | "auto"
        // Product selection integration with workspace Major Product Type & MCP catalog:
        // - allowAllProductTypes = false (default): MCP respects workspace major type (e.g. mostly heels)
        // - allowAllProductTypes = true: strategy can pull full outfits (dresses/coats/sets + heels + bags)
        bool allowAllProductTypes = false;
        // "inherit" | "mcp_bestsellers" | "mcp_same_type_group" | "mcp_outfit_set" | "winner_reuse"
        QString productSelectionMode = QStringLiteral("inherit");
        int requiredProductCount = 1; // 0 for pure winner_grid_2x2, 1..10 for product-backed formats
        QString status;             // "active_trial" | "proven_winner" | "discarded"
        QString origin;             // "seed" | "improve_winner" | "explore_new"
        QString parentCardId;
        int measuredPosts = 0;
        int winCount = 0;
        double medianScore = 0.0;
        double avgSaveRatePct = 0.0;
        qint64 totalFollows = 0;
        double avgFemalePercent = -1.0;
        double avgFullWatchPercent = -1.0;
        QDateTime createdAtUtc;
        QDateTime updatedAtUtc;
        QString statusReason;

        QJsonObject toJson() const;
        static StrategyCard fromJson(const QJsonObject &obj);
    };

    struct EvolutionState
    {
        int schemaVersion = 2;
        int maxConcurrentTrials = 3;
        QString nextReplacementMode = QStringLiteral("improve_winner"); // alternates 1:1 with "explore_new"
        QDateTime updatedAtUtc;
        QList<StrategyCard> cards;

        QJsonObject toJson() const;
        static EvolutionState fromJson(const QJsonObject &obj);
    };

    struct EvolutionResult
    {
        int promotedWinners = 0;
        int discardedTrials = 0;
        int spawnedCards = 0;
        QStringList spawnedCardIds;
        QString nextReplacementMode;
        QString summaryLine;
        EvolutionState state;
    };

    static QString filePathForWorkspace(const QString &workingDir);
    static EvolutionState loadOrSeed(const QString &workingDir);
    static bool save(const QString &workingDir, const EvolutionState &state);

    // Curated, reliable Fashion Education Topic Bank (filtered by product category when supplied).
    static QList<EducationTopic> educationTopicBank(const QString &productCategory = {});
    static EducationTopic pickEducationTopic(const QString &productCategory, int slotSeed = 0);
    // Curated Quotes-for-Women bank for inspiring_outfit_quote videos & editorial quote reels.
    static QStringList womenQuoteBank();
    // Curated Sisterhood quotes for 2-women friendship/sisterhood reels.
    static QStringList sisterhoodQuoteBank();
    // Curated high-standards / power-couple quotes for high_status_man_delayed_reveal (2s man -> woman reveal).
    static QStringList delayedRevealQuoteBank();
    // Curated High-Status Women's Career bank: (JobTitle, OutfitBrief) for 2s career-switch videos.
    static QList<QPair<QString, QString>> highStatusCareerBank();
    // Starter multi-product & multi-outfit carousel cards (all 4 female-first carousel strategies),
    // single-image editorial Ken Burns reel cards, and advanced v3 MCP/story/winner-reuse trial cards.
    static QList<StrategyCard> carouselStarterCards();
    static QList<StrategyCard> singleImageStarterCards();
    static QList<StrategyCard> advancedTrialCards();
    // Idempotently appends any missing v3 trial cards (10-product showcases, delayed reveal,
    // gaming glow-up, sisterhood quotes, 2s gaming tags, career outfits, winner 2x2 grid & remix)
    // to <workingDir>/strategies.json as active_trial cards. Returns number of newly added cards.
    static int registerAdvancedTrialCards(const QString &workingDir);

    // Checks whether a Strategy Card matches a product's footwear category AND occasion/season
    // (e.g., blocks office/work cards for thigh-high stiletto boots or party/platform/glitter heels).
    static bool isCardCompatibleWithProduct(const StrategyCard &card,
                                            const QString &productCategory,
                                            const QString &productSummary,
                                            QString *outReason = nullptr);

    // Counts already-generated creatives per strategyCardId across <workingDir>/projects/generations/
    // so short recurring batches always pick least-tested active trial cards first instead of
    // repeatedly starving trials[1..N].
    static QHash<QString, int> countGeneratedByCard(const QString &workingDir);

    // Picks a concrete executable Strategy Card for a generation slot (~65% proven winners,
    // ~35% active trials — or 50% trials while untested 0-creative trials exist, or 100% trials
    // when newStrategiesOnly is true), matching product category, occasion compatibility, and media kind.
    // explicitMediaKind (optional): "video" | "carousel" | "image" (defaults to isVideoSlot ? "video" : "carousel").
    static StrategyCard selectCardForSlot(const QString &workingDir,
                                          const QString &productCategory,
                                          bool isVideoSlot,
                                          int slotIndex,
                                          const QString &productSummary = {},
                                          const QString &explicitMediaKind = {},
                                          const QHash<QString, int> *generatedCountsByCard = nullptr,
                                          bool newStrategiesOnly = false);

    // Evaluates active cards against direct per-card Save-First + Step-2 Creator Studio stats,
    // fast-kills losing beliefs/male-skewed trials (>=4 posts), promotes winners, and refills
    // open trial slots via strict 1:1 alternation (IMPROVE_WINNER <-> EXPLORE_NEW).
    static EvolutionResult evaluateAndEvolve(
        const QString &workingDir,
        const SocialStatistics::ReferenceExperimentSummary &summary,
        bool forceSpawnWhenSlotOpen = true);

    static QString plannerPromptAddendum(const QString &workingDir);
};

#endif // STRATEGYEVOLUTION_H
