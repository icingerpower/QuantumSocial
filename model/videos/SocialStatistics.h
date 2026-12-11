#ifndef SOCIALSTATISTICS_H
#define SOCIALSTATISTICS_H

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <functional>
#include <memory>

#include <QCoro/QCoroTask>

#include "TableVideos.h"

class FavoriteHooks;
class PreferredHashtags;
class QHeaderView;
class QWidget;
class ResearchStore;
class TableAccounts;

// Shared abstraction for social-media video statistics across PaneProperties
// (TreeProperties) and PaneStatistics (TableVideoStatistics):
//   1. Defines the canonical statistics columns (headers, default widths,
//      display formatting, and numeric sort values) so adding a metric or
//      updating how platform stats are displayed happens in one place.
//   2. Centralizes the "Retrieve" workflow that scans registered accounts in
//      TableAccounts, matches published posts back to TableVideos records,
//      and records publications + snapshots.
class SocialStatistics
{
public:
    enum class StatColumn
    {
        Views = 0,
        Likes,
        Comments,
        Shares,
        Follows,
        FemalePct,
        AvgWatch,
        FullWatch,
        ForYouPct,
        NormViews,
        Engagement,
        Count
    };

    static constexpr int columnCount()
    {
        return static_cast<int>(StatColumn::Count);
    }

    static QString header(int statColumnIndex);
    static QStringList headers();
    static int defaultColumnWidth(int statColumnIndex);
    static void applyColumnWidths(QHeaderView *header, int firstStatColumnIndex);

    static QVariant displayValue(const TableVideos::AggregateStats &stats, int statColumnIndex);
    static QString tooltipValue(const TableVideos::AggregateStats &stats, int statColumnIndex);
    static double numericSortValue(const TableVideos::AggregateStats &stats, int statColumnIndex);

    static bool hasAnyVideoStat(const AbstractSocialAccount::VideoStatistics &stats);
    // Save-First Female-Intent score: weights bookmarks/saves (6x) + shares (8x) + comments (2.5x)
    // ahead of raw views (0.30x) and heavily discounts zero-save vanity likes (0.10x vs 0.25x),
    // preventing male-gaze high-like / zero-save bait from being crowned a winner.
    static double computeFemaleIntentScore(const AbstractSocialAccount::VideoStatistics &stats,
                                           qint64 followersAtPublish);
    // Normalizes product title / category strings into stable fashion segments ("boots", "pumps", "sandals", "other").
    static QString inferProductCategory(const QString &productTitle, const QString &productCategory = {});
    // Extracts a stable debate/comparison pair key (e.g. "denim_pairing", "stiletto_vs_flat") from DNA or hook text.
    static QString extractComparisonPairKey(const QString &hook,
                                            const QString &explicitAxis = {},
                                            const QString &explicitPair = {});
    static AbstractSocialAccount *resolveSocialAccount(const QString &typeOrId);
    static const TableVideos::VideoRecord *matchVideoRecord(
        const TableVideos *videos,
        const AbstractSocialAccount::AccountPostStatistics &post);

    struct WinningVideoTextEntry
    {
        QString shortCode;
        QString text;
        QString styleId;
        qint64 views = 0;
        qint64 likes = 0;
    };

    struct VideoTextStyleStats
    {
        QString styleId;
        int count = 0;
        double avgViews = 0.0;
        double avgEngagementPct = 0.0;
        qint64 bestViews = 0;
    };

    struct VideoTextExperimentSummary
    {
        int withTextCount = 0;
        double withTextAvgViews = 0.0;
        double withTextAvgEngagementPct = 0.0;
        qint64 withTextBestViews = 0;

        int withoutTextCount = 0;
        double withoutTextAvgViews = 0.0;
        double withoutTextAvgEngagementPct = 0.0;
        qint64 withoutTextBestViews = 0;

        QString recommendation; // "explore", "prefer_text", "prefer_clean", "balanced"
        QString winningStyle;   // Non-empty once >= 2 styles measured and a clear leader emerges
        QList<VideoTextStyleStats> styleBreakdown;
        QList<WinningVideoTextEntry> winningTexts;

        QJsonObject toJson() const;
        QString humanSummary() const;
        QString plannerPromptAddendum() const;
    };

    static VideoTextExperimentSummary summarizeVideoTextExperiment(
        const TableVideos *videos,
        FavoriteHooks *favoriteHooksToPromote = nullptr);

    struct StrategyExperimentState
    {
        QString strategyId;
        bool archived = false;
        QDateTime archivedAtUtc;
        QString archiveReason;
        int testRound = 1;
        QDateTime retestStartedAtUtc;
        int baselineGeneratedCount = 0;
        QStringList priorShortCodes;
    };

    struct AdaptationStrategyStats
    {
        QString strategyId; // "reference_swap", "reference_variant", "two_step_reveal", "editorial_ab", ...
        int count = 0;               // Lifetime measured published posts
        int generatedCount = 0;      // Total saved creatives on disk (published + unpublished)
        int roundGeneratedCount = 0; // Saved creatives generated in current testRound
        int testRound = 1;           // 1 initially; increments each time "Put in test again" is clicked
        int roundCount = 0;          // Measured published posts in current testRound
        int calibrationTarget = 8;   // One-time initial sample target from calibrationTargetCount()
        int winCount = 0;            // Current-round measured posts >= benchmarkScore
        int lowPerformerCount = 0;   // Current-round measured posts < benchmarkScore
        int failedProductCount = 0;  // Distinct products among current-round low-performing posts
        int mature24hCount = 0;      // Current-round measured posts with >=24h statistics
        int matureTop10HitCount = 0; // Current-round >=24h posts in the account's top 10% after 24h
        double matureMeanScore = 0.0;
        double matureAvgViews = 0.0;
        qint64 matureBestViews = 0;
        bool inCalibration = false;          // roundGeneratedCount < calibrationTarget && !isEarlyStopped && !isArchived
        bool isEarlyStopped = false;         // lowPerformerCount >= 4 && failedProductCount >= 2 && winCount == 0 (in round)
        bool isArchived = false;             // Persisted in strategy_experiments.json
        bool isAutoArchiveCandidate = false; // >=calibrationTarget mature24h tests, below >=24h avg, 0 top-10% hits
        QString archiveReason;
        QDateTime archivedAtUtc;
        double medianScore = 0.0;
        double avgViews = 0.0;
        double avgEngagementPct = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        int femaleMeasuredCount = 0;
        double avgFemalePercent = -1.0;
        double avgWatchSeconds = -1.0;
        double avgFullWatchPercent = -1.0;
        double avgForYouPercent = -1.0;
    };

    struct OriginLeagueStats
    {
        QString origin; // "human" or "ai"
        int postCount = 0;
        int winCount = 0;
        int lowPerformerCount = 0;
        double winRatePct = 0.0;
        double medianScore = 0.0;
        double avgViews = 0.0;
        qint64 bestViews = 0;
    };

    struct ReferencePerformance
    {
        QString referenceId;
        QString referenceUrl;
        QString referenceOrigin; // "human" or "ai"
        int publishedCount = 0;
        int successCount = 0;
        int lowPerformerCount = 0;
        int distinctProductCount = 0;
        int failedProductCount = 0;
        QStringList failedProductIds;
        double medianScore = 0.0;
        double avgViews = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        int femaleMeasuredCount = 0;
        double avgFemalePercent = -1.0;
        int swapCount = 0;
        double swapMedianScore = -1.0;
        int variantCount = 0;
        double variantMedianScore = -1.0;
        QString bestStrategy; // "reference_swap", "reference_variant", or "reference_reimagine"
        bool isWinner = false;
        bool isMaleSkewedDiscard = false;    // >= 3 analytics-measured posts averaging <35% women
        bool isAutoDiscardCandidate = false; // >= 4 low-performing posts across >= 2 products OR male-skewed discard
        bool isRetired = false;              // Same threshold as isAutoDiscardCandidate
    };

    struct CategoryPerformance
    {
        QString category; // "boots", "pumps", "sandals", "other"
        int postCount = 0;
        int winCount = 0;
        double medianScore = 0.0;
        double avgViews = 0.0;
        double avgSaveRatePct = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double avgFemalePercent = -1.0;
        QString topStrategy;
        QString topReferenceUrl;
    };

    struct ComparisonPairStats
    {
        QString pairKey;   // e.g. "denim_pairing", "stiletto_vs_flat", "classic_black_vs_color"
        QString axis;      // e.g. "outfit_pairing", "silhouette_choice", "color_contrast", "style_debate"
        QString sampleHook;
        int postCount = 0;
        int winCount = 0;
        double medianScore = 0.0;
        double avgViews = 0.0;
        double avgSaveRatePct = 0.0;
        double avgComments = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double avgFemalePercent = -1.0;
    };

    struct GeneratorPerformance
    {
        QString generatorId; // e.g. "google-flow-browser", "gemini-browser"
        int postCount = 0;
        int winCount = 0;
        double medianScore = 0.0;
        double avgViews = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        int femaleMeasuredCount = 0;
        double avgFemalePercent = -1.0;
        double avgWatchSeconds = -1.0;
        double avgFullWatchPercent = -1.0;
        double avgForYouPercent = -1.0;
    };

    struct StrategyCardPerformance
    {
        QString cardId;
        int postCount = 0;
        int winCount = 0;
        double medianScore = 0.0;
        double avgViews = 0.0;
        double avgSaveRatePct = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        int femaleMeasuredCount = 0;
        double avgFemalePercent = -1.0;
        double avgFullWatchPercent = -1.0;
    };

    struct ReachHealthStatus
    {
        int recentSampleCount = 0;
        int baselineSampleCount = 0;
        double recentAvgViews = 0.0;
        double baselineAvgViews = 0.0;
        double reachRatioPct = 100.0;
        double recentAvgForYouPercent = -1.0;
        double baselineAvgForYouPercent = -1.0;
        bool isReachDropDetected = false; // True when trailing >=6 mature posts < 55% of prior mature baseline
        int recommendedCooldownDays = 0;
        double recoveryRateFactor = 1.0;  // 0.50 after a cooldown break
    };

    struct ReferenceExperimentSummary
    {
        static constexpr int kMinPostsPerSideForAutoScale = 8;

        int totalMeasuredPosts = 0;
        int totalMature24hPosts = 0;
        int analyticsMeasuredPosts = 0;
        qint64 totalNewFollowers = 0;
        double accountAvgFemalePercent = -1.0;
        double accountAvgWatchSeconds = -1.0;
        double accountAvgFullWatchPercent = -1.0;
        double accountAvgForYouPercent = -1.0;
        double accountMedianScore = 0.0;
        double accountMeanScore = 0.0;
        double accountMature24hMeanScore = 0.0;
        double accountMature24hMeanViews = 0.0;
        double accountTop10PctScoreThreshold = 0.0;
        qint64 accountTop10PctViewsThreshold = 0;
        double benchmarkScore = 0.0;
        QString winningStrategy; // Non-empty once >= 2 strategies measured with >= 15% lead
        QList<AdaptationStrategyStats> strategyBreakdown;
        QStringList calibratingStrategies;  // Strategies currently in <N cold-start / re-test calibration
        QStringList earlyStoppedStrategies; // Strategies halted early after >=4 flops across >=2 products with 0 wins
        QStringList archivedStrategies;     // Archived strategies (auto-archived after 8 >=24h tests or manual)
        QList<ReferencePerformance> references; // Sorted by medianScore descending
        QList<CategoryPerformance> categoryBreakdown; // Per-category performance ("boots", "pumps", "sandals", ...)
        QList<ComparisonPairStats> comparisonPairBreakdown; // Per debate/comparison pair performance
        QList<GeneratorPerformance> generatorBreakdown; // Per video backend ("google-flow-browser" vs "gemini-browser")
        QList<StrategyCardPerformance> strategyCardBreakdown; // Per StrategyEvolution cardId performance
        ReachHealthStatus reachHealth;
        OriginLeagueStats humanOriginStats;
        OriginLeagueStats aiOriginStats;
        QHash<QString, int> generatedCountByStrategy;
        int recommendedAiSharePct = 50; // 50% initially; adapts in [20..80]% once both sides >= 8 posts

        QJsonObject toJson() const;
        QString humanSummary() const;
        QString originLeagueSummary() const;
        QString plannerPromptAddendum() const;
    };

    static constexpr qint64 kAutoStatsSyncIntervalSeconds = 12 * 3600;

    static QHash<QString, int> countGeneratedCreativesByStrategy(
        const TableVideos *videos,
        QHash<QString, QStringList> *outShortCodesByStrategy = nullptr);

    static QHash<QString, int> countRoundGeneratedCreativesByStrategy(
        const TableVideos *videos);

    static QString strategyExperimentsFilePath();
    static bool isAutoArchiveStrategiesEnabled();
    static void setAutoArchiveStrategiesEnabled(bool enabled);
    static QHash<QString, StrategyExperimentState> loadStrategyExperimentStates();
    static void saveStrategyExperimentStates(const QHash<QString, StrategyExperimentState> &states);
    static int applyAutoArchiveStrategiesFromExperiment(
        const ReferenceExperimentSummary &summary);
    static bool putStrategyInTestAgain(
        const QString &strategyId,
        const TableVideos *videos);
    static bool setStrategyArchivedManual(
        const QString &strategyId,
        bool archived,
        const QString &reason = {});

    static ReferenceExperimentSummary summarizeReferenceExperiment(
        const TableVideos *videos);

    static int applyAutoDiscardFromExperiment(
        ResearchStore *researchStore,
        const ReferenceExperimentSummary &summary);

    static QString statsSyncStateFilePath();
    static QDateTime lastStatisticsRetrievalUtc(const TableVideos *fallbackVideos = nullptr);
    static void recordStatisticsRetrievalCompleted(int autoDiscardedCount = 0);
    static bool isStatisticsRetrievalDue(
        const TableAccounts *accounts,
        qint64 maxAgeSeconds = kAutoStatsSyncIntervalSeconds,
        const TableVideos *fallbackVideos = nullptr);

    struct RetrieveSummary
    {
        int matchedVideos = 0;
        int analyticsEnriched = 0;
        bool analyticsLoginRequired = false;
        bool analyticsCancelled = false;
        int autoDiscardedReferences = 0;
        int harvestedHashtags = 0;
        int harvestedHooks = 0;
        QStringList errors;
    };

    static QCoro::Task<void> retrieveFromAccounts(TableAccounts *accounts,
                                                  TableVideos *videos,
                                                  QWidget *parentWidget = nullptr,
                                                  PreferredHashtags *hashtags = nullptr,
                                                  FavoriteHooks *favoriteHooks = nullptr,
                                                  ResearchStore *researchStore = nullptr,
                                                  bool includeAnalyticsStep = true,
                                                  bool allowInteractiveLogin = true,
                                                  const std::function<void(const QString &)> &onLog = {},
                                                  std::shared_ptr<bool> cancelFlag = {},
                                                  const QString &analyticsUrlOverride = {},
                                                  const std::function<void(int current, int total, const QString &stage)> &onProgress = {},
                                                  RetrieveSummary *outSummary = nullptr);
};

#endif // SOCIALSTATISTICS_H
