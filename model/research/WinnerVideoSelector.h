#ifndef WINNERVIDEOSELECTOR_H
#define WINNERVIDEOSELECTOR_H

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUuid>

class TableVideos;

struct WinnerVideoCriteria
{
    qint64 minViews = 650;          // User-confirmed threshold: >= 650 views
    double minFemalePercent = 55.0; // User-confirmed threshold: >= 55% women
    bool excludeAlreadyRemixed = false; // Allow reusing original winners across distinct remix combos
};

// Selects proven winning videos from TableVideos + on-disk creative_dna.json for
// Winner-Reuse strategies:
//   1. winner_grid_2x2: groups 4 "close" successful videos into a synchronized 2x2 grid.
//   2. winner_hybrid_remix: selects 1-2 successful videos whose strong segments are kept
//      while a fresh part (opening hook or payoff/product swap) is regenerated and merged.
class WinnerVideoSelector
{
public:
    using Criteria = WinnerVideoCriteria;

    struct WinnerCandidate
    {
        QUuid videoId;
        QUuid projectId;
        QString shortCode;
        QString videoFilePath;
        QString productCategory; // "boots" | "pumps" | "heels" | "sandals" | "dresses" | "all"
        QString productName;
        QString strategyCardId;
        QString executionFormat;
        QString colorHint;
        qint64 views = 0;
        double femalePercent = -1.0;
        double saveRatePct = 0.0;
        qint64 follows = 0;
        double compositeScore = 0.0;
        QDateTime generatedDate;
        QJsonObject dna;
    };

    struct QuadSelection
    {
        QList<WinnerCandidate> winners; // Exactly 4 when valid
        QString groupCategory;
        QString combinationKey;         // Canonical sorted short-code key to avoid duplicate 2x2 grids
        QString error;
    };

    struct RemixSelection
    {
        WinnerCandidate primary;
        WinnerCandidate secondary;      // Optional second close winner for multi-winner hybrid splice
        bool hasSecondary = false;
        QString remixMode;              // "fresh_hook_proven_body" | "proven_hook_fresh_payoff"
        QString error;
    };

    // Scans TableVideos + <workingDir>/projects/generations/ for all published original/non-grid
    // MP4 videos meeting criteria (default: views >= 650 AND femalePercent >= 55%).
    static QList<WinnerCandidate> findEligibleWinners(const TableVideos *videos,
                                                      const QString &workingDir,
                                                      const Criteria &criteria = {});

    // Collects canonical sorted short-code keys of already-generated 2x2 grids so we never
    // produce duplicate grids of the same 4 videos.
    static QSet<QString> collectUsedCombinationKeys(const QString &workingDir);

    // Selects 4 "close" winners (preferring same product category, e.g. 4 Pumps or 4 Boots,
    // and closest color/aesthetic similarity) that have not already been merged together.
    static QuadSelection selectCloseWinnerQuad(const TableVideos *videos,
                                               const QString &workingDir,
                                               const QString &preferredCategory = {},
                                               int slotSeed = 0,
                                               const Criteria &criteria = {});

    // Selects a winning video (and optional close companion) for cut-and-regenerate remixing.
    static RemixSelection selectRemixSource(const TableVideos *videos,
                                            const QString &workingDir,
                                            const QString &preferredCategory = {},
                                            int slotSeed = 0,
                                            const Criteria &criteria = {});

    // Canonical combination key for a set of short codes (sorted uppercase joined with '+').
    static QString makeCombinationKey(const QStringList &shortCodes);
};

#endif // WINNERVIDEOSELECTOR_H
