#ifndef VIDEOGENERATORROUTER_H
#define VIDEOGENERATORROUTER_H

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

#include "TableGenerationSettings.h"

// Stateful per-batch/session video generator selector supporting:
//   - SequentialFailover: uses the highest-priority/weight backend first, then
//     switches to the next enabled backend once quota is exceeded.
//   - WeightedSplit: smoothly distributes slots across enabled backends using
//     ponderated weights (e.g. 80 & 80 -> 50% / 50%) and automatically fails
//     over to remaining backends when one hits its quota limit.
//   - Pinned mode: locks routing to one explicitly chosen backend ID.
class VideoGeneratorRouter
{
public:
    struct Candidate
    {
        QString id;
        QString name;
        int priority = 100;
        int weight = 100;
        double currentScore = 0.0;
    };

    static VideoGeneratorRouter fromSettings(const TableGenerationSettings *settings,
                                             const QStringList &restrictToIds = {});
    static VideoGeneratorRouter pinned(const QString &generatorId);
    // Alternates smoothly (WeightedSplit) across all explicitly selected generator IDs
    // regardless of the global routingMode, with automatic quota failover.
    static VideoGeneratorRouter alternating(const QStringList &generatorIds,
                                            const TableGenerationSettings *settings = nullptr);

    // Selects the next non-exhausted generator ID (advancing smooth-weighted
    // state when in WeightedSplit mode). Returns empty if all candidates are
    // exhausted.
    QString pickNext();

    // Picks an alternative non-exhausted generator ID after `failedGeneratorId`
    // hit its quota limit (marks `failedGeneratorId` exhausted first).
    QString failOverFrom(const QString &failedGeneratorId);

    void markQuotaExceeded(const QString &generatorId);
    bool isExhausted(const QString &generatorId) const;
    bool hasAvailable() const;
    bool isPinned() const { return m_pinned; }
    TableGenerationSettings::RoutingMode mode() const { return m_mode; }

    QStringList activeGeneratorIds() const;
    QStringList remainingGeneratorIds() const;
    QStringList exhaustedGeneratorIds() const;

    // Stops any OTHER running generator worker before switching to
    // `nextGeneratorId` so shared system Chrome profiles never collide on lock.
    static void releaseOtherWorkersIfNeeded(const QString &nextGeneratorId,
                                            const TableGenerationSettings *settings);

private:
    TableGenerationSettings::RoutingMode m_mode
        = TableGenerationSettings::RoutingMode::SequentialFailover;
    bool m_pinned = false;
    QList<Candidate> m_candidates;
    QSet<QString> m_exhaustedIds;
};

#endif // VIDEOGENERATORROUTER_H
