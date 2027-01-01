#include "WinnerVideoSelector.h"

#include "../videos/TableVideos.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>

namespace {

struct DiskCreativeInfo
{
    QString videoPath;
    QJsonObject dna;
};

QHash<QString, DiskCreativeInfo> indexDiskCreativesByShortCode(const QString &workingDir)
{
    QHash<QString, DiskCreativeInfo> index;
    const QString gensRoot = QDir(workingDir).filePath(QStringLiteral("projects/generations"));
    if (!QDir(gensRoot).exists())
    {
        return index;
    }

    // Layout: projects/generations/<slug>/<shortCode>/...
    QDir rootDir(gensRoot);
    for (const QFileInfo &projEntry : rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        QDir projDir(projEntry.absoluteFilePath());
        for (const QFileInfo &codeEntry : projDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        {
            const QString code = codeEntry.fileName().trimmed().toUpper();
            if (code.isEmpty()) continue;

            QDir genDir(codeEntry.absoluteFilePath());
            // Find top-level MP4/MOV/WEBM file
            const QStringList videos = genDir.entryList(
                {QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")},
                QDir::Files, QDir::Name);
            if (videos.isEmpty()) continue;

            DiskCreativeInfo info;
            info.videoPath = genDir.filePath(videos.first());

            // Locate creative_dna.json inside genDir or its project-UUID subfolder
            const QString directDna = genDir.filePath(QStringLiteral("creative_dna.json"));
            QString dnaPath;
            if (QFileInfo::exists(directDna))
            {
                dnaPath = directDna;
            }
            else
            {
                for (const QFileInfo &sub : genDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
                {
                    const QString cand = QDir(sub.absoluteFilePath()).filePath(QStringLiteral("creative_dna.json"));
                    if (QFileInfo::exists(cand))
                    {
                        dnaPath = cand;
                        break;
                    }
                }
            }
            if (!dnaPath.isEmpty())
            {
                QFile f(dnaPath);
                if (f.open(QIODevice::ReadOnly))
                {
                    info.dna = QJsonDocument::fromJson(f.readAll()).object();
                }
            }
            index.insert(code, info);
        }
    }
    return index;
}

QString inferCategoryFromDna(const QJsonObject &dna)
{
    const QString explicitCat = dna.value(QStringLiteral("productCategory")).toString().trimmed().toLower();
    if (!explicitCat.isEmpty() && explicitCat != QLatin1String("all"))
    {
        return explicitCat;
    }
    const QString text = (dna.value(QStringLiteral("productName")).toString() + QLatin1Char(' ')
                          + dna.value(QStringLiteral("productSummary")).toString() + QLatin1Char(' ')
                          + dna.value(QStringLiteral("productTitle")).toString()).toLower();
    if (text.contains(QLatin1String("boot"))) return QStringLiteral("boots");
    if (text.contains(QLatin1String("sandal"))) return QStringLiteral("sandals");
    if (text.contains(QLatin1String("pump")) || text.contains(QLatin1String("stiletto"))
        || text.contains(QLatin1String("heel"))) return QStringLiteral("pumps");
    if (text.contains(QLatin1String("dress")) || text.contains(QLatin1String("gown")))
        return QStringLiteral("dresses");
    if (text.contains(QLatin1String("coat"))) return QStringLiteral("coats");
    return QStringLiteral("pumps");
}

QString inferColorHint(const QJsonObject &dna)
{
    const QString text = (dna.value(QStringLiteral("productColor")).toString() + QLatin1Char(' ')
                          + dna.value(QStringLiteral("productName")).toString() + QLatin1Char(' ')
                          + dna.value(QStringLiteral("productSummary")).toString()).toLower();
    for (const QString &c : {QStringLiteral("black"), QStringLiteral("red"), QStringLiteral("nude"),
                             QStringLiteral("beige"), QStringLiteral("white"), QStringLiteral("ivory"),
                             QStringLiteral("silver"), QStringLiteral("gold"), QStringLiteral("brown"),
                             QStringLiteral("burgundy"), QStringLiteral("leopard"), QStringLiteral("cheetah")})
    {
        if (text.contains(c)) return c;
    }
    return QStringLiteral("neutral");
}

int closenessScore(const WinnerVideoSelector::WinnerCandidate &a,
                   const WinnerVideoSelector::WinnerCandidate &b)
{
    int score = 0;
    if (!a.productCategory.isEmpty() && a.productCategory == b.productCategory) score += 10;
    if (!a.colorHint.isEmpty() && a.colorHint == b.colorHint) score += 4;
    if (!a.strategyCardId.isEmpty() && a.strategyCardId == b.strategyCardId) score += 3;
    if (!a.productName.isEmpty() && a.productName == b.productName) score += 2;
    return score;
}

} // namespace

QString WinnerVideoSelector::makeCombinationKey(const QStringList &shortCodes)
{
    QStringList norm;
    for (const QString &sc : shortCodes)
    {
        const QString up = sc.trimmed().toUpper();
        if (!up.isEmpty()) norm.append(up);
    }
    norm.sort();
    return norm.join(QLatin1Char('+'));
}

QSet<QString> WinnerVideoSelector::collectUsedCombinationKeys(const QString &workingDir)
{
    QSet<QString> keys;
    const QString gensRoot = QDir(workingDir).filePath(QStringLiteral("projects/generations"));
    if (!QDir(gensRoot).exists())
    {
        return keys;
    }
    QDirIterator it(gensRoot, {QStringLiteral("creative_dna.json")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject dna = QJsonDocument::fromJson(f.readAll()).object();
        const QString key = dna.value(QStringLiteral("winnerCombinationKey")).toString().trimmed().toUpper();
        if (!key.isEmpty())
        {
            keys.insert(key);
        }
        QStringList codes;
        for (const QJsonValue &v : dna.value(QStringLiteral("sourceWinnerShortCodes")).toArray())
        {
            const QString s = v.toString().trimmed().toUpper();
            if (!s.isEmpty()) codes.append(s);
        }
        if (codes.size() >= 2)
        {
            keys.insert(makeCombinationKey(codes));
        }
    }
    return keys;
}

QList<WinnerVideoSelector::WinnerCandidate> WinnerVideoSelector::findEligibleWinners(
    const TableVideos *videos,
    const QString &workingDir,
    const Criteria &criteria)
{
    QList<WinnerCandidate> out;
    if (!videos || workingDir.trimmed().isEmpty())
    {
        return out;
    }
    const auto diskIdx = indexDiskCreativesByShortCode(workingDir);
    const int n = videos->rowCount();
    for (int row = 0; row < n; ++row)
    {
        const auto *rec = videos->recordAt(row);
        if (!rec || rec->publications.isEmpty()) continue;

        // Avoid recursive grid-of-grids
        if (rec->derivation == QLatin1String("compilation")) continue;

        const QString code = rec->shortCode.trimmed().toUpper();
        const auto diskIt = diskIdx.constFind(code);
        if (diskIt == diskIdx.constEnd() || diskIt->videoPath.isEmpty())
        {
            continue;
        }
        const QJsonObject &dna = diskIt->dna;
        const QString execFmt = dna.value(QStringLiteral("executionFormat")).toString().trimmed();
        if (execFmt == QLatin1String("winner_grid_2x2"))
        {
            continue;
        }

        // Compute best measured stats across publications
        qint64 bestViews = 0;
        qint64 bestSaves = 0;
        qint64 bestFollows = 0;
        double bestFemale = -1.0;
        for (const auto &pub : rec->publications)
        {
            const auto st = TableVideos::mergedLatestStats(pub);
            if (st.views > bestViews) bestViews = st.views;
            if (st.saves > bestSaves) bestSaves = st.saves;
            if (st.followsFromVideo > bestFollows) bestFollows = st.followsFromVideo;
            if (st.femalePercent >= 0.0)
            {
                bestFemale = qMax(bestFemale, st.femalePercent);
            }
        }

        if (bestViews < criteria.minViews) continue;
        if (bestFemale < criteria.minFemalePercent) continue;

        WinnerCandidate c;
        c.videoId = rec->id;
        c.projectId = rec->projectId;
        c.shortCode = code;
        c.videoFilePath = diskIt->videoPath;
        c.productCategory = inferCategoryFromDna(dna);
        c.productName = dna.value(QStringLiteral("productName")).toString(
            dna.value(QStringLiteral("productTitle")).toString());
        c.strategyCardId = dna.value(QStringLiteral("strategyCardId")).toString();
        c.executionFormat = execFmt;
        c.colorHint = inferColorHint(dna);
        c.views = bestViews;
        c.femalePercent = bestFemale;
        c.saveRatePct = bestViews > 0 ? (100.0 * double(bestSaves) / double(bestViews)) : 0.0;
        c.follows = bestFollows;
        c.generatedDate = rec->generatedDate;
        c.dna = dna;
        c.compositeScore = double(bestViews)
            * (0.5 + bestFemale / 100.0)
            * (1.0 + qMin(3.0, c.saveRatePct * 0.4) + qMin(1.5, double(bestFollows) * 0.08));
        out.append(c);
    }

    std::sort(out.begin(), out.end(), [](const WinnerCandidate &a, const WinnerCandidate &b) {
        return a.compositeScore > b.compositeScore;
    });
    return out;
}

WinnerVideoSelector::QuadSelection WinnerVideoSelector::selectCloseWinnerQuad(
    const TableVideos *videos,
    const QString &workingDir,
    const QString &preferredCategory,
    int slotSeed,
    const Criteria &criteria)
{
    QuadSelection res;
    const auto pool = findEligibleWinners(videos, workingDir, criteria);
    if (pool.size() < 4)
    {
        res.error = QStringLiteral("Need at least 4 eligible winner videos (>=%1 views & >=%2% women); found %3.")
                        .arg(criteria.minViews)
                        .arg(QString::number(criteria.minFemalePercent, 'f', 0))
                        .arg(pool.size());
        return res;
    }

    const QSet<QString> usedKeys = collectUsedCombinationKeys(workingDir);
    const QString prefCat = preferredCategory.trimmed().toLower();

    // Group by category first so we prioritize 4 visually close videos (e.g. 4 Pumps or 4 Boots).
    QHash<QString, QList<WinnerCandidate>> byCat;
    for (const auto &c : pool)
    {
        byCat[c.productCategory].append(c);
    }

    QList<QList<WinnerCandidate>> candidateGroups;
    if (!prefCat.isEmpty() && prefCat != QLatin1String("all") && byCat.value(prefCat).size() >= 4)
    {
        candidateGroups.append(byCat.value(prefCat));
    }
    for (auto it = byCat.constBegin(); it != byCat.constEnd(); ++it)
    {
        if (it.key() != prefCat && it.value().size() >= 4)
        {
            candidateGroups.append(it.value());
        }
    }
    candidateGroups.append(pool); // Fallback across all categories if no single category has 4

    for (const auto &group : candidateGroups)
    {
        const int sz = group.size();
        const int anchorCount = qMin(sz, 8);
        for (int shift = 0; shift < anchorCount; ++shift)
        {
            const int anchorIdx = (qAbs(slotSeed) + shift) % sz;
            const WinnerCandidate &anchor = group.at(anchorIdx);

            // Rank remaining items in this group by closeness to anchor + compositeScore
            QList<WinnerCandidate> others;
            for (int j = 0; j < sz; ++j)
            {
                if (j != anchorIdx) others.append(group.at(j));
            }
            std::sort(others.begin(), others.end(), [&](const WinnerCandidate &x, const WinnerCandidate &y) {
                const int cx = closenessScore(anchor, x);
                const int cy = closenessScore(anchor, y);
                if (cx != cy) return cx > cy;
                return x.compositeScore > y.compositeScore;
            });

            // Try top window combinations to find a fresh unused quad
            const int maxPick = qMin(others.size(), 6);
            for (int a = 0; a < maxPick; ++a)
            {
                for (int b = a + 1; b < maxPick; ++b)
                {
                    for (int c = b + 1; c < maxPick; ++c)
                    {
                        QList<WinnerCandidate> quad{anchor, others[a], others[b], others[c]};
                        QStringList codes{quad[0].shortCode, quad[1].shortCode, quad[2].shortCode, quad[3].shortCode};
                        const QString key = makeCombinationKey(codes);
                        if (!usedKeys.contains(key))
                        {
                            res.winners = quad;
                            res.groupCategory = anchor.productCategory;
                            res.combinationKey = key;
                            return res;
                        }
                    }
                }
            }
        }
    }

    // All distinct quads already tried — fall back to rotated top 4
    const int offset = qAbs(slotSeed) % qMax(1, pool.size() - 3);
    res.winners = pool.mid(offset, 4);
    res.groupCategory = res.winners.first().productCategory;
    res.combinationKey = makeCombinationKey({
        res.winners[0].shortCode, res.winners[1].shortCode,
        res.winners[2].shortCode, res.winners[3].shortCode
    });
    return res;
}

WinnerVideoSelector::RemixSelection WinnerVideoSelector::selectRemixSource(
    const TableVideos *videos,
    const QString &workingDir,
    const QString &preferredCategory,
    int slotSeed,
    const Criteria &criteria)
{
    RemixSelection res;
    const auto pool = findEligibleWinners(videos, workingDir, criteria);
    if (pool.isEmpty())
    {
        res.error = QStringLiteral("No eligible winner videos found (>=%1 views & >=%2% women).")
                        .arg(criteria.minViews)
                        .arg(QString::number(criteria.minFemalePercent, 'f', 0));
        return res;
    }

    const QString prefCat = preferredCategory.trimmed().toLower();
    QList<WinnerCandidate> filtered;
    if (!prefCat.isEmpty() && prefCat != QLatin1String("all"))
    {
        for (const auto &c : pool)
        {
            if (c.productCategory == prefCat) filtered.append(c);
        }
    }
    const auto &activePool = filtered.isEmpty() ? pool : filtered;
    const int pickIdx = qAbs(slotSeed) % activePool.size();
    res.primary = activePool.at(pickIdx);
    res.remixMode = ((qAbs(slotSeed) % 2) == 0)
        ? QStringLiteral("proven_hook_fresh_payoff")
        : QStringLiteral("fresh_hook_proven_body");

    // Pick closest companion winner for optional dual-winner splice
    int bestClose = -1;
    for (int i = 0; i < activePool.size(); ++i)
    {
        if (i == pickIdx) continue;
        const int cs = closenessScore(res.primary, activePool.at(i));
        if (!res.hasSecondary || cs > bestClose)
        {
            bestClose = cs;
            res.secondary = activePool.at(i);
            res.hasSecondary = true;
        }
    }
    return res;
}
