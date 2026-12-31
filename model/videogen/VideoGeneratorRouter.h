#ifndef VIDEOGENERATORROUTER_H
#define VIDEOGENERATORROUTER_H

#include <QDateTime>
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
    // Prefers `preferredId` when it is an active, non-exhausted candidate (and
    // routing is not explicitly pinned to another backend); otherwise falls back
    // to pickNext().
    QString pickNextPreferring(const QString &preferredId);

    // Picks an alternative non-exhausted generator ID after `failedGeneratorId`
    // hit its quota limit (marks `failedGeneratorId` exhausted first).
    QString failOverFrom(const QString &failedGeneratorId,
                         const QDateTime &resetAtUtc = {});

    void markQuotaExceeded(const QString &generatorId,
                           const QDateTime &resetAtUtc = {});
    // Re-enables any exhausted generator whose known quota reset timestamp has elapsed.
    // Returns the list of generator IDs that became available again.
    QStringList refreshAvailable(const QDateTime &nowUtc = QDateTime::currentDateTimeUtc());
    bool isExhausted(const QString &generatorId) const;
    bool hasAvailable(const QDateTime &nowUtc = QDateTime::currentDateTimeUtc()) const;
    QDateTime resetTimeFor(const QString &generatorId) const;
    // Returns the earliest valid reset timestamp among currently exhausted candidates.
    QDateTime earliestResetAt(QString *outGeneratorId = nullptr) const;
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
    QHash<QString, QDateTime> m_resetAtById;
};

#endif // VIDEOGENERATORROUTER_H
