#ifndef STRATEGYEVOLUTION_H
#define STRATEGYEVOLUTION_H

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include "../videos/SocialStatistics.h"

// Two-layer strategy evolution engine persisted in <workingDir>/strategies.json.
// Separates fixed C++ execution formats ("belief_opposition_cut", "outfit_upgrade_steps",
// "inspiring_outfit_quote", "educational_styling_carousel", "reference_variant", "reference_swap")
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

    // Picks a concrete executable Strategy Card for a generation slot (~65% proven winners,
    // ~35% active trials), matching product category and media kind when available.
    static StrategyCard selectCardForSlot(const QString &workingDir,
                                          const QString &productCategory,
                                          bool isVideoSlot,
                                          int slotIndex);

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
