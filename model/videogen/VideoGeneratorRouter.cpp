#include "VideoGeneratorRouter.h"

#include <algorithm>

#include "../imagegen/AbstractImageGenerator.h"
#include "AbstractVideoGenerator.h"

namespace
{
bool usesSystemChromeProfile(const QString &generatorId,
                             const TableGenerationSettings *settings)
{
    if (!settings)
    {
        return true;
    }
    const QVariantMap map = settings->settingsFor(generatorId);
    if (!map.contains(QStringLiteral("useSystemChromeProfile")))
    {
        return false;
    }
    return map.value(QStringLiteral("useSystemChromeProfile"), true).toBool();
}
} // namespace

VideoGeneratorRouter VideoGeneratorRouter::fromSettings(
    const TableGenerationSettings *settings,
    const QStringList &restrictToIds)
{
    VideoGeneratorRouter router;
    router.m_mode = settings
        ? settings->routingMode()
        : TableGenerationSettings::RoutingMode::SequentialFailover;

    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    QStringList ids = restrictToIds.isEmpty()
        ? (settings ? settings->registeredGeneratorIds() : allGens.keys())
        : restrictToIds;

    QList<Candidate> allCandidates;
    int positiveCount = 0;
    for (const QString &id : ids)
    {
        AbstractVideoGenerator *gen = allGens.value(id);
        if (!gen)
        {
            continue;
        }
        Candidate c;
        c.id = id;
        c.name = gen->getName();
        c.priority = gen->defaultPriority();
        c.weight = settings ? settings->usageWeight(id) : gen->defaultUsageWeight();
        if (c.weight > 0)
        {
            ++positiveCount;
        }
        allCandidates << c;
    }

    // If at least one backend has weight > 0, keep only positive-weight backends
    // (0 disables a backend). If all are 0, fall back to equal weights so routing
    // still works gracefully.
    for (Candidate &c : allCandidates)
    {
        if (positiveCount > 0)
        {
            if (c.weight > 0)
            {
                router.m_candidates << c;
            }
        }
        else
        {
            c.weight = 100;
            router.m_candidates << c;
        }
    }

    std::sort(router.m_candidates.begin(), router.m_candidates.end(),
              [](const Candidate &a, const Candidate &b) {
        if (a.weight != b.weight)
        {
            return a.weight > b.weight;
        }
        if (a.priority != b.priority)
        {
            return a.priority < b.priority;
        }
        return a.id < b.id;
    });

    return router;
}

VideoGeneratorRouter VideoGeneratorRouter::pinned(const QString &generatorId)
{
    VideoGeneratorRouter router;
    router.m_pinned = true;
    router.m_mode = TableGenerationSettings::RoutingMode::SequentialFailover;
    if (auto *gen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(generatorId))
    {
        Candidate c;
        c.id = generatorId;
        c.name = gen->getName();
        c.priority = gen->defaultPriority();
        c.weight = 100;
        router.m_candidates << c;
    }
    return router;
}

VideoGeneratorRouter VideoGeneratorRouter::alternating(
    const QStringList &generatorIds,
    const TableGenerationSettings *settings)
{
    VideoGeneratorRouter router;
    router.m_mode = TableGenerationSettings::RoutingMode::WeightedSplit;
    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    for (const QString &id : generatorIds)
    {
        AbstractVideoGenerator *gen = allGens.value(id);
        if (!gen)
        {
            continue;
        }
        Candidate c;
        c.id = id;
        c.name = gen->getName();
        c.priority = gen->defaultPriority();
        const int configuredWeight = settings ? settings->usageWeight(id) : 100;
        c.weight = configuredWeight > 0 ? configuredWeight : 100;
        router.m_candidates << c;
    }
    std::sort(router.m_candidates.begin(), router.m_candidates.end(),
              [](const Candidate &a, const Candidate &b) {
        if (a.priority != b.priority)
        {
            return a.priority < b.priority;
        }
        return a.id < b.id;
    });
    return router;
}

QString VideoGeneratorRouter::pickNext()
{
    refreshAvailable();
    QList<int> availableIndices;
    double totalWeight = 0.0;
    for (int i = 0; i < m_candidates.size(); ++i)
    {
        if (!m_exhaustedIds.contains(m_candidates[i].id) && m_candidates[i].weight > 0)
        {
            availableIndices << i;
            totalWeight += m_candidates[i].weight;
        }
    }
    if (availableIndices.isEmpty())
    {
        return QString{};
    }

    if (m_mode == TableGenerationSettings::RoutingMode::SequentialFailover
        || availableIndices.size() == 1
        || totalWeight <= 0.0)
    {
        // m_candidates is already ordered by (weight DESC, priority ASC, id ASC)
        return m_candidates[availableIndices.first()].id;
    }

    // Nginx-style smooth weighted round-robin:
    // Every step adds each active candidate's weight to its running score, picks
    // the candidate with the highest score (tie-broken by priority, then id),
    // and subtracts totalWeight from the chosen candidate's score.
    // Result: 80 & 80 -> exact alternating 50/50; 75 & 25 -> G, G, F, G.
    int bestIdx = -1;
    for (int idx : availableIndices)
    {
        Candidate &c = m_candidates[idx];
        c.currentScore += static_cast<double>(c.weight);
        if (bestIdx < 0)
        {
            bestIdx = idx;
            continue;
        }
        const Candidate &best = m_candidates[bestIdx];
        if (c.currentScore > best.currentScore + 1e-9)
        {
            bestIdx = idx;
        }
        else if (qAbs(c.currentScore - best.currentScore) <= 1e-9)
        {
            if (c.priority < best.priority
                || (c.priority == best.priority && c.id < best.id))
            {
                bestIdx = idx;
            }
        }
    }

    if (bestIdx < 0)
    {
        return QString{};
    }
    m_candidates[bestIdx].currentScore -= totalWeight;
    return m_candidates[bestIdx].id;
}

QString VideoGeneratorRouter::pickNextPreferring(const QString &preferredId)
{
    refreshAvailable();
    const QString cleanPref = preferredId.trimmed();
    if (!cleanPref.isEmpty() && !m_pinned && !m_exhaustedIds.contains(cleanPref))
    {
        for (const Candidate &c : m_candidates)
        {
            if (c.id == cleanPref && c.weight > 0)
            {
                return c.id;
            }
        }
    }
    return pickNext();
}

QString VideoGeneratorRouter::failOverFrom(const QString &failedGeneratorId,
                                           const QDateTime &resetAtUtc)
{
    markQuotaExceeded(failedGeneratorId, resetAtUtc);
    return pickNext();
}

void VideoGeneratorRouter::markQuotaExceeded(const QString &generatorId,
                                             const QDateTime &resetAtUtc)
{
    if (!generatorId.isEmpty())
    {
        m_exhaustedIds.insert(generatorId);
        if (resetAtUtc.isValid())
        {
            m_resetAtById.insert(generatorId, resetAtUtc.toUTC());
        }
        else
        {
            m_resetAtById.remove(generatorId);
        }
    }
}

QStringList VideoGeneratorRouter::refreshAvailable(const QDateTime &nowUtc)
{
    const QDateTime refNow = nowUtc.isValid() ? nowUtc.toUTC() : QDateTime::currentDateTimeUtc();
    QStringList recovered;
    for (auto it = m_resetAtById.begin(); it != m_resetAtById.end();)
    {
        if (it.value().isValid() && it.value() <= refNow)
        {
            const QString id = it.key();
            if (m_exhaustedIds.remove(id))
            {
                recovered << id;
            }
            it = m_resetAtById.erase(it);
        }
        else
        {
            ++it;
        }
    }
    return recovered;
}

bool VideoGeneratorRouter::isExhausted(const QString &generatorId) const
{
    return m_exhaustedIds.contains(generatorId);
}

bool VideoGeneratorRouter::hasAvailable(const QDateTime &nowUtc) const
{
    const QDateTime refNow = nowUtc.isValid() ? nowUtc.toUTC() : QDateTime::currentDateTimeUtc();
    for (const Candidate &c : m_candidates)
    {
        if (c.weight <= 0)
        {
            continue;
        }
        if (!m_exhaustedIds.contains(c.id))
        {
            return true;
        }
        const QDateTime resetAt = m_resetAtById.value(c.id);
        if (resetAt.isValid() && resetAt <= refNow)
        {
            return true;
        }
    }
    return false;
}

QDateTime VideoGeneratorRouter::resetTimeFor(const QString &generatorId) const
{
    return m_resetAtById.value(generatorId);
}

QDateTime VideoGeneratorRouter::earliestResetAt(QString *outGeneratorId) const
{
    QDateTime best;
    QString bestId;
    for (const Candidate &c : m_candidates)
    {
        if (!m_exhaustedIds.contains(c.id))
        {
            continue;
        }
        const QDateTime dt = m_resetAtById.value(c.id);
        if (!dt.isValid())
        {
            continue;
        }
        if (!best.isValid() || dt < best)
        {
            best = dt;
            bestId = c.id;
        }
    }
    if (outGeneratorId)
    {
        *outGeneratorId = bestId;
    }
    return best;
}

QStringList VideoGeneratorRouter::activeGeneratorIds() const
{
    QStringList ids;
    for (const Candidate &c : m_candidates)
    {
        ids << c.id;
    }
    return ids;
}

QStringList VideoGeneratorRouter::remainingGeneratorIds() const
{
    QStringList ids;
    for (const Candidate &c : m_candidates)
    {
        if (!m_exhaustedIds.contains(c.id))
        {
            ids << c.id;
        }
    }
    return ids;
}

QStringList VideoGeneratorRouter::exhaustedGeneratorIds() const
{
    return m_exhaustedIds.values();
}

void VideoGeneratorRouter::releaseOtherWorkersIfNeeded(
    const QString &nextGeneratorId,
    const TableGenerationSettings *settings)
{
    Q_UNUSED(settings);
    // Also stop any browser-backed image generator (e.g. Gemini Web Ultra) that
    // shares ~/.cache/quantumsocial/gemini-profile before launching a video browser.
    AbstractImageGenerator::stopAllWorkers();
    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    for (auto it = allGens.cbegin(); it != allGens.cend(); ++it)
    {
        if (it.key() == nextGeneratorId || !it.value() || !it.value()->isWorkerRunning())
        {
            continue;
        }
        // Stop any other running browser worker before switching so shared
        // Chrome profiles (default Chrome or ~/.cache/quantumsocial/gemini-profile)
        // never collide on their profile lock.
        it.value()->stopWorker();
    }
}
