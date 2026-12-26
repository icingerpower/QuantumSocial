// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "SocialStatistics.h"
#include "model/research/InspirationAdaptationMethod.h"
#include "model/research/ResearchStore.h"
#include "model/research/StrategyEvolution.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>
#include <QWidget>

#include <algorithm>
#include <cmath>

#include "../../../common/workingdirectory/WorkingDirectoryManager.h"

#include "../FavoriteHooks.h"
#include "../PreferredHashtags.h"
#include "../TableAccounts.h"

namespace {

struct ColumnInfo
{
    SocialStatistics::StatColumn column;
    const char *header;
    int defaultWidth;
};

constexpr ColumnInfo STAT_COLUMNS[] = {
    {SocialStatistics::StatColumn::Views, "Views", 75},
    {SocialStatistics::StatColumn::Likes, "Likes", 70},
    {SocialStatistics::StatColumn::Comments, "Comments", 80},
    {SocialStatistics::StatColumn::Shares, "Shares/Saves", 95},
    {SocialStatistics::StatColumn::Follows, "+Follows", 75},
    {SocialStatistics::StatColumn::FemalePct, "Women %", 78},
    {SocialStatistics::StatColumn::AvgWatch, "Avg Watch", 82},
    {SocialStatistics::StatColumn::FullWatch, "Full Watch", 82},
    {SocialStatistics::StatColumn::ForYouPct, "For You %", 82},
    {SocialStatistics::StatColumn::NormViews, "Views/Follower", 105},
    {SocialStatistics::StatColumn::Engagement, "Engagement", 90},
};

QString primaryRetrieveStatsLogPath()
{
    const QDir workDir = WorkingDirectoryManager::instance()->workingDir();
    if (workDir.exists())
    {
        QDir logsDir(workDir.filePath(QStringLiteral("logs")));
        if (!logsDir.exists())
        {
            QDir().mkpath(logsDir.absolutePath());
        }
        return logsDir.filePath(QStringLiteral("retrieve_statistics.log"));
    }
    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    QDir cacheDir(cacheRoot.isEmpty() ? QDir::homePath() + QStringLiteral("/.cache/quantumsocial")
                                      : cacheRoot + QStringLiteral("/quantumsocial"));
    if (!cacheDir.exists())
    {
        QDir().mkpath(cacheDir.absolutePath());
    }
    return cacheDir.filePath(QStringLiteral("retrieve_statistics.log"));
}

void appendRetrieveStatsLog(const QString &message)
{
    const QString timestamp = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    const QString line = QStringLiteral("[%1] %2\n").arg(timestamp, message);
    qInfo().noquote() << "[RetrieveStatistics]" << message;

    QStringList paths;
    const QDir workDir = WorkingDirectoryManager::instance()->workingDir();
    if (workDir.exists())
    {
        QDir logsDir(workDir.filePath(QStringLiteral("logs")));
        if (!logsDir.exists())
        {
            QDir().mkpath(logsDir.absolutePath());
        }
        paths << logsDir.filePath(QStringLiteral("retrieve_statistics.log"));
    }
    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    QDir cacheDir(cacheRoot.isEmpty() ? QDir::homePath() + QStringLiteral("/.cache/quantumsocial")
                                      : cacheRoot + QStringLiteral("/quantumsocial"));
    if (!cacheDir.exists())
    {
        QDir().mkpath(cacheDir.absolutePath());
    }
    const QString cacheLogPath = cacheDir.filePath(QStringLiteral("retrieve_statistics.log"));
    if (!paths.contains(cacheLogPath))
    {
        paths << cacheLogPath;
    }

    for (const QString &path : paths)
    {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        {
            QTextStream stream(&file);
            stream << line;
        }
    }
}

} // namespace

QString SocialStatistics::header(int statColumnIndex)
{
    if (statColumnIndex < 0 || statColumnIndex >= columnCount())
    {
        return QString{};
    }
    return QString::fromLatin1(STAT_COLUMNS[statColumnIndex].header);
}

QStringList SocialStatistics::headers()
{
    QStringList list;
    list.reserve(columnCount());
    for (int i = 0; i < columnCount(); ++i)
    {
        list << header(i);
    }
    return list;
}

int SocialStatistics::defaultColumnWidth(int statColumnIndex)
{
    if (statColumnIndex < 0 || statColumnIndex >= columnCount())
    {
        return 80;
    }
    return STAT_COLUMNS[statColumnIndex].defaultWidth;
}

void SocialStatistics::applyColumnWidths(QHeaderView *headerView, int firstStatColumnIndex)
{
    if (!headerView)
    {
        return;
    }
    for (int i = 0; i < columnCount(); ++i)
    {
        headerView->resizeSection(firstStatColumnIndex + i, defaultColumnWidth(i));
    }
}

QVariant SocialStatistics::displayValue(const TableVideos::AggregateStats &stats,
                                        int statColumnIndex)
{
    if (statColumnIndex < 0 || statColumnIndex >= columnCount())
    {
        return QVariant{};
    }
    switch (static_cast<StatColumn>(statColumnIndex))
    {
    case StatColumn::Views:
        return stats.totalViews >= 0 ? QVariant{stats.totalViews} : QVariant{};
    case StatColumn::Likes:
        return stats.totalLikes >= 0 ? QVariant{stats.totalLikes} : QVariant{};
    case StatColumn::Comments:
        return stats.totalComments >= 0 ? QVariant{stats.totalComments} : QVariant{};
    case StatColumn::Shares:
        return stats.totalShares >= 0 ? QVariant{stats.totalShares} : QVariant{};
    case StatColumn::Follows:
        return stats.totalFollows >= 0 ? QVariant{stats.totalFollows} : QVariant{};
    case StatColumn::FemalePct:
        return stats.medianFemalePercent >= 0.0
            ? QVariant{QStringLiteral("%1 %").arg(QString::number(stats.medianFemalePercent, 'f', 0))}
            : QVariant{};
    case StatColumn::AvgWatch:
        return stats.medianAvgWatchSeconds >= 0.0
            ? QVariant{QStringLiteral("%1 s").arg(QString::number(stats.medianAvgWatchSeconds, 'f', 1))}
            : QVariant{};
    case StatColumn::FullWatch:
        return stats.medianFullWatchPercent >= 0.0
            ? QVariant{QStringLiteral("%1 %").arg(QString::number(stats.medianFullWatchPercent, 'f', 1))}
            : QVariant{};
    case StatColumn::ForYouPct:
        return stats.medianForYouPercent >= 0.0
            ? QVariant{QStringLiteral("%1 %").arg(QString::number(stats.medianForYouPercent, 'f', 0))}
            : QVariant{};
    case StatColumn::NormViews:
        return stats.medianNormViews >= 0.0
            ? QVariant{QString::number(stats.medianNormViews, 'f', 2)}
            : QVariant{};
    case StatColumn::Engagement:
        return stats.medianEngagement >= 0.0
            ? QVariant{QStringLiteral("%1 %")
                  .arg(QString::number(stats.medianEngagement * 100.0, 'f', 1))}
            : QVariant{};
    case StatColumn::Count:
        break;
    }
    return QVariant{};
}

QString SocialStatistics::tooltipValue(const TableVideos::AggregateStats &stats,
                                       int statColumnIndex)
{
    if (statColumnIndex < 0 || statColumnIndex >= columnCount())
    {
        return QString{};
    }
    switch (static_cast<StatColumn>(statColumnIndex))
    {
    case StatColumn::FemalePct:
        if (stats.medianFemalePercent >= 0.0)
        {
            const double malePct = stats.medianMalePercent >= 0.0
                ? stats.medianMalePercent
                : std::max(0.0, 100.0 - stats.medianFemalePercent);
            return QObject::tr("Women: %1% | Men: %2% (from logged-in creator analytics)")
                .arg(QString::number(stats.medianFemalePercent, 'f', 1),
                     QString::number(malePct, 'f', 1));
        }
        return QString{};
    case StatColumn::AvgWatch:
        if (stats.medianAvgWatchSeconds >= 0.0)
        {
            if (stats.totalWatchTimeSeconds >= 0)
            {
                const qint64 mins = stats.totalWatchTimeSeconds / 60;
                const qint64 secs = stats.totalWatchTimeSeconds % 60;
                return QObject::tr("Average watch time: %1s | Total play time: %2m %3s")
                    .arg(QString::number(stats.medianAvgWatchSeconds, 'f', 2))
                    .arg(mins)
                    .arg(secs);
            }
            return QObject::tr("Average watch time: %1s")
                .arg(QString::number(stats.medianAvgWatchSeconds, 'f', 2));
        }
        return QString{};
    case StatColumn::Follows:
        if (stats.totalFollows >= 0)
        {
            return QObject::tr("New followers / subscribers attributed to this post (creator analytics)");
        }
        return QString{};
    case StatColumn::FullWatch:
        if (stats.medianFullWatchPercent >= 0.0)
        {
            return QObject::tr("Watched full video: %1%").arg(QString::number(stats.medianFullWatchPercent, 'f', 2));
        }
        return QString{};
    case StatColumn::ForYouPct:
        if (stats.medianForYouPercent >= 0.0)
        {
            return QObject::tr("For You algorithmic feed traffic: %1%")
                .arg(QString::number(stats.medianForYouPercent, 'f', 1));
        }
        return QString{};
    default:
        return QString{};
    }
}

double SocialStatistics::numericSortValue(const TableVideos::AggregateStats &stats,
                                          int statColumnIndex)
{
    if (statColumnIndex < 0 || statColumnIndex >= columnCount())
    {
        return -1.0;
    }
    switch (static_cast<StatColumn>(statColumnIndex))
    {
    case StatColumn::Views:
        return static_cast<double>(stats.totalViews);
    case StatColumn::Likes:
        return static_cast<double>(stats.totalLikes);
    case StatColumn::Comments:
        return static_cast<double>(stats.totalComments);
    case StatColumn::Shares:
        return static_cast<double>(stats.totalShares);
    case StatColumn::Follows:
        return static_cast<double>(stats.totalFollows);
    case StatColumn::FemalePct:
        return stats.medianFemalePercent;
    case StatColumn::AvgWatch:
        return stats.medianAvgWatchSeconds;
    case StatColumn::FullWatch:
        return stats.medianFullWatchPercent;
    case StatColumn::ForYouPct:
        return stats.medianForYouPercent;
    case StatColumn::NormViews:
        return stats.medianNormViews;
    case StatColumn::Engagement:
        return stats.medianEngagement;
    case StatColumn::Count:
        break;
    }
    return -1.0;
}

bool SocialStatistics::hasAnyVideoStat(const AbstractSocialAccount::VideoStatistics &stats)
{
    return stats.views >= 0 || stats.likes >= 0 || stats.comments >= 0
        || stats.shares >= 0 || stats.saves >= 0 || stats.impressions >= 0
        || stats.watchTimeSeconds >= 0 || stats.avgWatchSeconds >= 0.0
        || stats.avgWatchPercent >= 0.0 || stats.followsFromVideo >= 0
        || stats.uniqueViewers >= 0 || stats.femalePercent >= 0.0
        || stats.malePercent >= 0.0 || stats.newViewerPercent >= 0.0
        || stats.forYouPercent >= 0.0 || stats.searchPercent >= 0.0;
}

double SocialStatistics::computeFemaleIntentScore(
    const AbstractSocialAccount::VideoStatistics &stats,
    qint64 followersAtPublish)
{
    if (stats.views < 0)
    {
        return -1.0;
    }
    const double views = double(qMax<qint64>(0, stats.views));
    const double likes = double(qMax<qint64>(0, stats.likes));
    const double comments = double(qMax<qint64>(0, stats.comments));
    const double follows = stats.followsFromVideo > 0 ? double(stats.followsFromVideo) : 0.0;
    const double denom = followersAtPublish > 0 ? double(followersAtPublish) : 1000.0;

    double rawScore = 0.0;
    if (stats.saves >= 0)
    {
        const double saves = double(qMax<qint64>(0, stats.saves));
        const double shares = double(qMax<qint64>(0, stats.shares));
        // Zero-save high-like posts are often passive male-gaze scrolling rather than female wishlist saves.
        const double likeWeight = (saves <= 0.0 && views >= 200.0) ? 0.10 : 0.25;
        rawScore = (0.30 * views + 6.0 * saves + 8.0 * shares + 2.5 * comments
                    + 15.0 * follows + likeWeight * likes) / denom;
    }
    else
    {
        // Legacy snapshot fallback where `shares` combined shareCount + collectCount.
        const double savesShares = double(qMax<qint64>(0, stats.shares));
        const double likeWeight = (savesShares <= 0.0 && views >= 200.0) ? 0.10 : 0.25;
        rawScore = (0.30 * views + 5.0 * savesShares + 2.5 * comments
                    + 15.0 * follows + likeWeight * likes) / denom;
    }

    // When Step-2 logged-in creator analytics measured the real Women % audience split,
    // scale the score directly by demographic fit (50% women -> 1.0x, 70% -> 1.30x, 20% -> 0.55x).
    if (stats.femalePercent >= 0.0)
    {
        const double femaleMult = std::clamp(0.25 + 1.50 * (stats.femalePercent / 100.0), 0.35, 1.75);
        rawScore *= femaleMult;
    }

    // Gentle retention bonus when full-video completion % is measured from creator analytics.
    if (stats.avgWatchPercent >= 0.0)
    {
        const double retentionMult = 1.0 + std::clamp((stats.avgWatchPercent - 2.0) / 40.0, -0.10, 0.25);
        rawScore *= retentionMult;
    }

    return rawScore;
}

QString SocialStatistics::inferProductCategory(const QString &productTitle, const QString &productCategory)
{
    const QString text = (productCategory + QLatin1Char(' ') + productTitle).toLower();
    if (text.contains(QLatin1String("thigh"))
        || text.contains(QLatin1String("over-the-knee"))
        || text.contains(QLatin1String("knee-high"))
        || text.contains(QLatin1String("ankle boot"))
        || text.contains(QLatin1String("boot")))
    {
        return QStringLiteral("boots");
    }
    if (text.contains(QLatin1String("sandal"))
        || text.contains(QLatin1String("strappy"))
        || text.contains(QLatin1String("mule"))
        || text.contains(QLatin1String("open toe"))
        || text.contains(QLatin1String("open-toe")))
    {
        return QStringLiteral("sandals");
    }
    if (text.contains(QLatin1String("pump"))
        || text.contains(QLatin1String("stiletto"))
        || text.contains(QLatin1String("slingback"))
        || text.contains(QLatin1String("heel"))
        || text.contains(QLatin1String("shoe")))
    {
        return QStringLiteral("pumps");
    }
    return QStringLiteral("other");
}

QString SocialStatistics::extractComparisonPairKey(const QString &hook,
                                                   const QString &explicitAxis,
                                                   const QString &explicitPair)
{
    const QString cleanExplicit = explicitPair.trimmed().toLower()
        .replace(QRegularExpression(QStringLiteral("[^a-z0-9_]+")), QStringLiteral("_"))
        .remove(QRegularExpression(QStringLiteral("^_+|_+$")));
    if (!cleanExplicit.isEmpty())
    {
        return cleanExplicit;
    }
    const QString h = hook.trimmed().toLower();
    if (h.isEmpty())
    {
        return QString{};
    }
    if (h.contains(QLatin1String("jeans")) || h.contains(QLatin1String("denim")))
    {
        return QStringLiteral("heels_with_jeans");
    }
    if (h.contains(QLatin1String("trench")) || h.contains(QLatin1String("fur coat")) || h.contains(QLatin1String("coat")))
    {
        return QStringLiteral("outerwear_pairing");
    }
    if (h.contains(QLatin1String("kitten")) || h.contains(QLatin1String("flat")) || h.contains(QLatin1String("chunky")) || h.contains(QLatin1String("sneaker")))
    {
        return QStringLiteral("stiletto_vs_low_flat");
    }
    if (h.contains(QLatin1String("block heel")) || h.contains(QLatin1String("platform")))
    {
        return QStringLiteral("stiletto_vs_platform_block");
    }
    if (h.contains(QLatin1String("square toe")) || h.contains(QLatin1String("pointed")))
    {
        return QStringLiteral("toe_shape_debate");
    }
    if (h.contains(QLatin1String("matte")) && h.contains(QLatin1String("patent")))
    {
        return QStringLiteral("patent_vs_matte");
    }
    if (h.contains(QLatin1String("ankle boot")) && (h.contains(QLatin1String("knee")) || h.contains(QLatin1String("thigh"))))
    {
        return QStringLiteral("ankle_vs_tall_boots");
    }
    if (h.contains(QLatin1String(" or ")) && h.contains(QLatin1String("black")))
    {
        return QStringLiteral("statement_color_vs_classic_black");
    }
    if (h.contains(QLatin1String("tall")) && (h.contains(QLatin1String("girl")) || h.contains(QLatin1String("height")) || h.contains(QLatin1String("women"))))
    {
        return QStringLiteral("tall_girl_confidence");
    }
    if (h.contains(QLatin1String(" or ")) || h.contains(QLatin1Char('?')))
    {
        return explicitAxis.trimmed().isEmpty() ? QStringLiteral("style_question_other") : explicitAxis.trimmed().toLower();
    }
    return QString{};
}

AbstractSocialAccount *SocialStatistics::resolveSocialAccount(const QString &typeOrId)
{
    const QString trimmed = typeOrId.trimmed();
    if (trimmed.isEmpty())
    {
        return nullptr;
    }
    const auto &allAccounts = AbstractSocialAccount::ALL_SOCIAL_ACCOUNTS();
    if (AbstractSocialAccount *byId = allAccounts.value(trimmed.toLower(), nullptr))
    {
        return byId;
    }
    for (AbstractSocialAccount *candidate : allAccounts)
    {
        if (candidate->getName().compare(trimmed, Qt::CaseInsensitive) == 0
            || candidate->getId().compare(trimmed, Qt::CaseInsensitive) == 0)
        {
            return candidate;
        }
    }
    return nullptr;
}

const TableVideos::VideoRecord *SocialStatistics::matchVideoRecord(
    const TableVideos *videos,
    const AbstractSocialAccount::AccountPostStatistics &post)
{
    if (!videos)
    {
        return nullptr;
    }
    if (!post.shortCode.isEmpty())
    {
        if (const auto *record = videos->recordFromShortCode(post.shortCode))
        {
            return record;
        }
    }
    if (!post.caption.isEmpty())
    {
        static const QRegularExpression pattern(
            QStringLiteral(R"((?:#\s*qs[-_]?|\bqs[-_]?)([0-9a-hjkmnp-tv-z]{4,})\b)"),
            QRegularExpression::CaseInsensitiveOption);
        auto it = pattern.globalMatch(post.caption);
        while (it.hasNext())
        {
            const QRegularExpressionMatch match = it.next();
            if (const auto *record = videos->recordFromShortCode(match.captured(0)))
            {
                return record;
            }
        }
    }
    if (!post.postUrl.isEmpty())
    {
        if (const auto *record = videos->recordFromPostUrl(post.postUrl))
        {
            return record;
        }
    }
    return nullptr;
}

QJsonObject SocialStatistics::VideoTextExperimentSummary::toJson() const
{
    QJsonArray winnersArr;
    for (const auto &w : winningTexts)
    {
        winnersArr.append(QJsonObject{
            {QStringLiteral("shortCode"), w.shortCode},
            {QStringLiteral("text"), w.text},
            {QStringLiteral("style"), w.styleId},
            {QStringLiteral("views"), w.views},
            {QStringLiteral("likes"), w.likes}
        });
    }
    QJsonArray stylesArr;
    for (const auto &st : styleBreakdown)
    {
        stylesArr.append(QJsonObject{
            {QStringLiteral("style"), st.styleId},
            {QStringLiteral("count"), st.count},
            {QStringLiteral("avgViews"), st.avgViews},
            {QStringLiteral("avgEngagementPct"), st.avgEngagementPct},
            {QStringLiteral("bestViews"), st.bestViews}
        });
    }
    return QJsonObject{
        {QStringLiteral("withTextCount"), withTextCount},
        {QStringLiteral("withTextAvgViews"), withTextAvgViews},
        {QStringLiteral("withTextAvgEngagementPct"), withTextAvgEngagementPct},
        {QStringLiteral("withTextBestViews"), withTextBestViews},
        {QStringLiteral("withoutTextCount"), withoutTextCount},
        {QStringLiteral("withoutTextAvgViews"), withoutTextAvgViews},
        {QStringLiteral("withoutTextAvgEngagementPct"), withoutTextAvgEngagementPct},
        {QStringLiteral("withoutTextBestViews"), withoutTextBestViews},
        {QStringLiteral("recommendation"), recommendation},
        {QStringLiteral("winningStyle"), winningStyle},
        {QStringLiteral("styleBreakdown"), stylesArr},
        {QStringLiteral("winningTexts"), winnersArr}
    };
}

QString SocialStatistics::VideoTextExperimentSummary::humanSummary() const
{
    if (withTextCount == 0 && withoutTextCount == 0)
    {
        return QObject::tr("Video Text A/B: 0 measured videos yet — exploring ~50/50 With vs Without native TikTok text and rotating 4 curated styles.");
    }
    QString verdict;
    if (recommendation == QLatin1String("prefer_text"))
    {
        verdict = QObject::tr("Native TikTok text is outperforming -> favoring text overlays (~75%) while keeping ~25% clean holdout");
    }
    else if (recommendation == QLatin1String("prefer_clean"))
    {
        verdict = QObject::tr("Clean unobstructed video is outperforming -> favoring clean video (~75%) while testing fresh hooks (~25%)");
    }
    else if (recommendation == QLatin1String("balanced"))
    {
        verdict = QObject::tr("Both perform similarly -> alternating ~50/50 by creative fit");
    }
    else
    {
        verdict = QObject::tr("Gathering baseline A/B sample -> alternating ~50/50");
    }
    const QString styleNote = !winningStyle.isEmpty()
        ? QObject::tr(" | Top style: %1").arg(winningStyle)
        : (!styleBreakdown.isEmpty()
               ? QObject::tr(" | Styles tested: %1").arg(styleBreakdown.size())
               : QString{});
    return QObject::tr("Video Text A/B: With text=%1 video(s) (avg %2 views, %3% eng) vs Clean=%4 video(s) (avg %5 views, %6% eng)%8 — %7.")
        .arg(withTextCount)
        .arg(qRound64(withTextAvgViews))
        .arg(QString::number(withTextAvgEngagementPct, 'f', 1))
        .arg(withoutTextCount)
        .arg(qRound64(withoutTextAvgViews))
        .arg(QString::number(withoutTextAvgEngagementPct, 'f', 1))
        .arg(verdict, styleNote);
}

QString SocialStatistics::VideoTextExperimentSummary::plannerPromptAddendum() const
{
    QString out = QStringLiteral("\nMeasured TikTok Native Video Text ('Aa Texte') A/B Performance on this account:\n");
    out += QStringLiteral("- Videos WITH native TikTok text overlay: %1 measured | avg views=%2 | best views=%3 | avg engagement=%4%\n")
        .arg(withTextCount)
        .arg(qRound64(withTextAvgViews))
        .arg(withTextBestViews)
        .arg(QString::number(withTextAvgEngagementPct, 'f', 2));
    out += QStringLiteral("- Videos WITHOUT text overlay (clean video): %1 measured | avg views=%2 | best views=%3 | avg engagement=%4%\n")
        .arg(withoutTextCount)
        .arg(qRound64(withoutTextAvgViews))
        .arg(withoutTextBestViews)
        .arg(QString::number(withoutTextAvgEngagementPct, 'f', 2));

    out += QStringLiteral("- Available curated fashion-safe \"videoTextStyle\" options (choose the best visual fit + A/B test over time):\n"
                          "  1. \"classic_black_pill\"   — Bold white Classic text on rounded black pill (high contrast, great on bright marble/daylight)\n"
                          "  2. \"classic_white_pill\"   — Bold black Classic text on crisp white pill (trendy OOTD/fashion creator look, great on dark evening scenes)\n"
                          "  3. \"elegance_serif\"       — Editorial Serif white text with subtle dark stroke+shadow, no box (luxury Vogue vibe)\n"
                          "  4. \"classic_clean_stroke\" — Bold white Classic text with clean dark outline, no box (minimal footprint over dress/heels)\n");

    if (!styleBreakdown.isEmpty())
    {
        out += QStringLiteral("- Measured performance by videoTextStyle so far:\n");
        for (const auto &st : styleBreakdown)
        {
            out += QStringLiteral("  * %1: %2 video(s) | avg views=%3 | best=%4 | eng=%5%\n")
                .arg(st.styleId)
                .arg(st.count)
                .arg(qRound64(st.avgViews))
                .arg(st.bestViews)
                .arg(QString::number(st.avgEngagementPct, 'f', 2));
        }
        if (!winningStyle.isEmpty())
        {
            out += QStringLiteral("  -> Leading style: \"%1\" (use ~60-70% of the time when adding text, while rotating the other 3 styles ~30-40% to keep testing).\n")
                .arg(winningStyle);
        }
        else
        {
            out += QStringLiteral("  -> Rotate across all 4 styles based on scene brightness/mood so each style accumulates measured data.\n");
        }
    }

    if (!winningTexts.isEmpty())
    {
        out += QStringLiteral("- Highest-performing video overlay texts measured so far (imitate their brevity/curiosity style, never copy verbatim):\n");
        for (int i = 0; i < qMin<int>(5, winningTexts.size()); ++i)
        {
            const auto &w = winningTexts[i];
            out += QStringLiteral("  * \"%1\" [style=%2] (%3 views, %4 likes)\n")
                .arg(w.text, w.styleId).arg(w.views).arg(w.likes);
        }
    }

    if (recommendation == QLatin1String("prefer_text"))
    {
        out += QStringLiteral("- Strategy directive: Native TikTok text overlays are winning! Set \"addVideoText\": true on ~75-80% of VIDEO items (using a punchy 4-8 word curiosity/story \"videoOverlayText\"), and false on ~20-25% as a clean control.\n");
    }
    else if (recommendation == QLatin1String("prefer_clean"))
    {
        out += QStringLiteral("- Strategy directive: Clean unobstructed videos currently get more views! Set \"addVideoText\": false on ~75-80% of VIDEO items, and test \"addVideoText\": true on ~20-25% with a sharper, shorter 4-7 word hook to see if it beats the baseline.\n");
    }
    else
    {
        out += QStringLiteral("- Strategy directive: Alternate ~50/50 between \"addVideoText\": true and \"addVideoText\": false across VIDEO items so we measure and improve what works best on this account. Always still provide a concise 4-8 word \"videoOverlayText\" suggestion even when \"addVideoText\" is false so the user can toggle it on if desired.\n");
    }
    return out;
}

SocialStatistics::VideoTextExperimentSummary SocialStatistics::summarizeVideoTextExperiment(
    const TableVideos *videos,
    FavoriteHooks *favoriteHooksToPromote)
{
    VideoTextExperimentSummary summary;
    summary.recommendation = QStringLiteral("explore");
    if (!videos)
    {
        return summary;
    }

    // Build fast shortCode -> generation directory lookup across both current
    // (projects/generations/<folder>/<shortCode>) and legacy (projects/<id>/generations/<shortCode>) layouts
    QHash<QString, QString> genDirByCode;
    const auto indexGenerationsInDir = [&](const QDir &gensDir) {
        if (!gensDir.exists())
        {
            return;
        }
        const QStringList genEntries = gensDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &ge : genEntries)
        {
            const QString fullPath = gensDir.filePath(ge);
            const QString extracted = AbstractSocialAccount::extractShortCode(ge);
            if (!extracted.isEmpty())
            {
                genDirByCode.insert(extracted.toUpper(), fullPath);
            }
            else
            {
                genDirByCode.insert(ge.toUpper(), fullPath);
            }
        }
    };

    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    const QDir projectsRoot{wd.filePath(QStringLiteral("projects"))};
    if (projectsRoot.exists())
    {
        const QDir currentGensRoot{projectsRoot.filePath(QStringLiteral("generations"))};
        if (currentGensRoot.exists())
        {
            const QStringList projGenFolders = currentGensRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QString &pgf : projGenFolders)
            {
                indexGenerationsInDir(QDir{currentGensRoot.filePath(pgf)});
            }
        }
        const QStringList projDirs = projectsRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &pd : projDirs)
        {
            if (pd == QLatin1String("generations"))
            {
                continue;
            }
            indexGenerationsInDir(QDir{projectsRoot.filePath(pd + QStringLiteral("/generations"))});
        }
    }

    struct StyleAccum
    {
        int count = 0;
        double viewsSum = 0.0;
        double engSum = 0.0;
        qint64 bestViews = 0;
    };
    struct VideoTextSample
    {
        QString shortCode;
        qint64 views = 0;
        qint64 likes = 0;
        double engPct = 0.0;
        bool hasVideoText = false;
        bool hasExplicitFlag = false;
        QString overlayText;
        QString overlayStyle;
        QDateTime eventUtc;
    };
    QList<VideoTextSample> allSamples;
    QDateTime earliestExplicitUtc;

    for (int r = 0; r < videos->rowCount(); ++r)
    {
        const auto *rec = videos->recordAt(r);
        if (!rec || (!rec->published && rec->publications.isEmpty()))
        {
            continue;
        }

        // Find highest measured views + likes/comments/shares across snapshots of this record
        qint64 bestViews = -1;
        qint64 bestLikes = 0;
        qint64 bestComments = 0;
        qint64 bestShares = 0;
        QDateTime latestPubUtc;
        for (const auto &pub : rec->publications)
        {
            if (pub.publishDate.isValid())
            {
                const QDateTime pubUtc = pub.publishDate.toUTC();
                if (!latestPubUtc.isValid() || pubUtc > latestPubUtc)
                {
                    latestPubUtc = pubUtc;
                }
            }
            for (const auto &snap : pub.snapshots)
            {
                if (snap.stats.views >= 0 && snap.stats.views >= bestViews)
                {
                    bestViews = snap.stats.views;
                    bestLikes = qMax<qint64>(0, snap.stats.likes);
                    bestComments = qMax<qint64>(0, snap.stats.comments);
                    bestShares = qMax<qint64>(0, snap.stats.shares) + qMax<qint64>(0, snap.stats.saves);
                }
            }
        }
        if (bestViews < 0)
        {
            continue;
        }

        const QString gPath = genDirByCode.value(rec->shortCode.toUpper());
        if (gPath.isEmpty())
        {
            continue;
        }
        const QDir gDir{gPath};
        const bool hasMp4 = gDir.exists(QStringLiteral("final_video.mp4"))
            || !gDir.entryList({QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")}, QDir::Files).isEmpty();
        if (!hasMp4)
        {
            continue; // Exclude photo carousels / static images so video-text A/B compares videos fairly
        }

        bool hasVideoText = false;
        bool hasExplicitFlag = false;
        QString overlayText;
        QString overlayStyle;
        QFile dnaFile{gDir.filePath(QStringLiteral("creative_dna.json"))};
        if (dnaFile.open(QIODevice::ReadOnly))
        {
            const QJsonObject dna = QJsonDocument::fromJson(dnaFile.readAll()).object();
            hasExplicitFlag = dna.contains(QStringLiteral("tiktokVideoTextAdded"));
            hasVideoText = dna.value(QStringLiteral("tiktokVideoTextAdded")).toBool(false);
            overlayText = dna.value(QStringLiteral("tiktokVideoText")).toString().trimmed();
            overlayStyle = dna.value(QStringLiteral("tiktokVideoTextStyle")).toString().trimmed();
        }
        if (hasVideoText && overlayStyle.isEmpty())
        {
            overlayStyle = QStringLiteral("classic_black_pill");
        }

        const double engPct = bestViews > 0
            ? (100.0 * double(bestLikes + bestComments + bestShares) / double(bestViews))
            : 0.0;
        const QDateTime eventUtc = latestPubUtc.isValid()
            ? latestPubUtc
            : (rec->generatedDate.isValid() ? rec->generatedDate.toUTC() : QDateTime{});

        if ((hasExplicitFlag || hasVideoText) && eventUtc.isValid())
        {
            if (!earliestExplicitUtc.isValid() || eventUtc < earliestExplicitUtc)
            {
                earliestExplicitUtc = eventUtc;
            }
        }
        allSamples.append(VideoTextSample{
            rec->shortCode,
            bestViews,
            bestLikes,
            engPct,
            hasVideoText,
            hasExplicitFlag,
            overlayText,
            overlayStyle,
            eventUtc
        });
    }

    // Eliminate Simpson's Paradox:
    // 1. Exclude legacy pre-experiment videos (without explicit tiktokVideoTextAdded) published
    //    >24h before the video-text A/B experiment started (older low-follower/low-cadence era).
    // 2. When the recent 14-day concurrent cohort has >=4 posts on BOTH sides, evaluate the A/B
    //    test on that recent window so old regime shifts cannot flip today's recommendation.
    QList<VideoTextSample> concurrentSamples;
    QDateTime latestEventUtc;
    for (const auto &s : allSamples)
    {
        if (earliestExplicitUtc.isValid()
            && !s.hasExplicitFlag
            && s.eventUtc.isValid()
            && s.eventUtc < earliestExplicitUtc.addSecs(-24 * 3600))
        {
            continue;
        }
        concurrentSamples.append(s);
        if (s.eventUtc.isValid() && (!latestEventUtc.isValid() || s.eventUtc > latestEventUtc))
        {
            latestEventUtc = s.eventUtc;
        }
    }

    QList<VideoTextSample> activeSamples = concurrentSamples;
    if (latestEventUtc.isValid())
    {
        QList<VideoTextSample> recent14d;
        int recentWith = 0;
        int recentWithout = 0;
        const QDateTime cutoff14d = latestEventUtc.addDays(-14);
        for (const auto &s : concurrentSamples)
        {
            if (s.eventUtc.isValid() && s.eventUtc >= cutoff14d)
            {
                recent14d.append(s);
                if (s.hasVideoText) ++recentWith;
                else ++recentWithout;
            }
        }
        if (recentWith >= 4 && recentWithout >= 4)
        {
            activeSamples = recent14d;
        }
    }

    QHash<QString, StyleAccum> styleAccums;
    double withViewsSum = 0.0;
    double withEngSum = 0.0;
    double withoutViewsSum = 0.0;
    double withoutEngSum = 0.0;
    QList<double> withViewsList;
    QList<double> withoutViewsList;

    for (const auto &s : activeSamples)
    {
        if (s.hasVideoText)
        {
            ++summary.withTextCount;
            withViewsSum += double(s.views);
            withEngSum += s.engPct;
            withViewsList.append(double(s.views));
            summary.withTextBestViews = qMax(summary.withTextBestViews, s.views);

            auto &sa = styleAccums[s.overlayStyle];
            ++sa.count;
            sa.viewsSum += double(s.views);
            sa.engSum += s.engPct;
            sa.bestViews = qMax(sa.bestViews, s.views);

            if (!s.overlayText.isEmpty())
            {
                summary.winningTexts.append(WinningVideoTextEntry{
                    s.shortCode, s.overlayText, s.overlayStyle, s.views, s.likes
                });
            }
        }
        else
        {
            ++summary.withoutTextCount;
            withoutViewsSum += double(s.views);
            withoutEngSum += s.engPct;
            withoutViewsList.append(double(s.views));
            summary.withoutTextBestViews = qMax(summary.withoutTextBestViews, s.views);
        }
    }

    for (auto it = styleAccums.constBegin(); it != styleAccums.constEnd(); ++it)
    {
        const StyleAccum &sa = it.value();
        if (sa.count <= 0)
        {
            continue;
        }
        summary.styleBreakdown.append(VideoTextStyleStats{
            it.key(),
            sa.count,
            sa.viewsSum / double(sa.count),
            sa.engSum / double(sa.count),
            sa.bestViews
        });
    }
    std::sort(summary.styleBreakdown.begin(), summary.styleBreakdown.end(),
              [](const VideoTextStyleStats &a, const VideoTextStyleStats &b) {
                  if (a.avgViews != b.avgViews) return a.avgViews > b.avgViews;
                  return a.bestViews > b.bestViews;
              });
    if (summary.styleBreakdown.size() >= 2
        && summary.styleBreakdown[0].count >= 1
        && summary.styleBreakdown[0].avgViews >= summary.styleBreakdown[1].avgViews * 1.10)
    {
        summary.winningStyle = summary.styleBreakdown[0].styleId;
    }

    if (summary.withTextCount > 0)
    {
        summary.withTextAvgViews = withViewsSum / double(summary.withTextCount);
        summary.withTextAvgEngagementPct = withEngSum / double(summary.withTextCount);
    }
    if (summary.withoutTextCount > 0)
    {
        summary.withoutTextAvgViews = withoutViewsSum / double(summary.withoutTextCount);
        summary.withoutTextAvgEngagementPct = withoutEngSum / double(summary.withoutTextCount);
    }

    std::sort(summary.winningTexts.begin(), summary.winningTexts.end(),
              [](const WinningVideoTextEntry &a, const WinningVideoTextEntry &b) {
                  if (a.views != b.views) return a.views > b.views;
                  return a.likes > b.likes;
              });
    if (summary.winningTexts.size() > 8)
    {
        summary.winningTexts.resize(8);
    }

    const auto computeMedian = [](QList<double> vals) -> double {
        if (vals.isEmpty()) return 0.0;
        std::sort(vals.begin(), vals.end());
        const int n = vals.size();
        return (n % 2 == 1) ? vals[n / 2] : 0.5 * (vals[n / 2 - 1] + vals[n / 2]);
    };

    if (summary.withTextCount >= 2 && summary.withoutTextCount >= 2)
    {
        // Compare MEDIAN views within the concurrent window so a single viral outlier
        // cannot invert the recommendation for typical posts.
        const double withMed = computeMedian(withViewsList);
        const double withoutMed = computeMedian(withoutViewsList);
        if (withMed >= withoutMed * 1.10)
        {
            summary.recommendation = QStringLiteral("prefer_text");
        }
        else if (withoutMed > withMed * 1.10)
        {
            summary.recommendation = QStringLiteral("prefer_clean");
        }
        else
        {
            summary.recommendation = QStringLiteral("balanced");
        }
    }
    else
    {
        summary.recommendation = QStringLiteral("explore");
    }

    if (favoriteHooksToPromote && !summary.winningTexts.isEmpty())
    {
        const double baselineViews = qMax(25.0, qMax(summary.withTextAvgViews, summary.withoutTextAvgViews));
        for (int i = 0; i < qMin<int>(3, summary.winningTexts.size()); ++i)
        {
            if (double(summary.winningTexts[i].views) >= baselineViews)
            {
                favoriteHooksToPromote->addHook(summary.winningTexts[i].text, FavoriteHooks::SOURCE_AI);
            }
        }
    }

    return summary;
}

namespace
{
double medianOfDoubles(QList<double> vals)
{
    if (vals.isEmpty())
    {
        return 0.0;
    }
    std::sort(vals.begin(), vals.end());
    const int n = vals.size();
    return (n % 2 == 1) ? vals[n / 2] : 0.5 * (vals[n / 2 - 1] + vals[n / 2]);
}

QHash<QString, QString> indexAllGenerationDirsInWorkingDir()
{
    QHash<QString, QString> genDirByCode;
    const auto indexGenerationsInDir = [&](const QDir &gensDir) {
        if (!gensDir.exists())
        {
            return;
        }
        const QStringList genEntries = gensDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &ge : genEntries)
        {
            const QString fullPath = gensDir.filePath(ge);
            const QString extracted = AbstractSocialAccount::extractShortCode(ge);
            if (!extracted.isEmpty())
            {
                genDirByCode.insert(extracted.toUpper(), fullPath);
            }
            else
            {
                genDirByCode.insert(ge.toUpper(), fullPath);
            }
        }
    };

    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    const QDir projectsRoot{wd.filePath(QStringLiteral("projects"))};
    if (projectsRoot.exists())
    {
        const QDir currentGensRoot{projectsRoot.filePath(QStringLiteral("generations"))};
        if (currentGensRoot.exists())
        {
            const QStringList projGenFolders = currentGensRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QString &pgf : projGenFolders)
            {
                indexGenerationsInDir(QDir{currentGensRoot.filePath(pgf)});
            }
        }
        const QStringList projDirs = projectsRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &pd : projDirs)
        {
            if (pd == QLatin1String("generations"))
            {
                continue;
            }
            indexGenerationsInDir(QDir{projectsRoot.filePath(pd + QStringLiteral("/generations"))});
        }
    }
    return genDirByCode;
}
} // namespace

QJsonObject SocialStatistics::ReferenceExperimentSummary::toJson() const
{
    QJsonArray stratArr;
    for (const auto &s : strategyBreakdown)
    {
        stratArr.append(QJsonObject{
            {QStringLiteral("strategyId"), s.strategyId},
            {QStringLiteral("count"), s.count},
            {QStringLiteral("generatedCount"), s.generatedCount},
            {QStringLiteral("roundGeneratedCount"), s.roundGeneratedCount},
            {QStringLiteral("testRound"), s.testRound},
            {QStringLiteral("roundCount"), s.roundCount},
            {QStringLiteral("calibrationTarget"), s.calibrationTarget},
            {QStringLiteral("winCount"), s.winCount},
            {QStringLiteral("lowPerformerCount"), s.lowPerformerCount},
            {QStringLiteral("failedProductCount"), s.failedProductCount},
            {QStringLiteral("mature24hCount"), s.mature24hCount},
            {QStringLiteral("matureTop10HitCount"), s.matureTop10HitCount},
            {QStringLiteral("matureMeanScore"), s.matureMeanScore},
            {QStringLiteral("matureAvgViews"), s.matureAvgViews},
            {QStringLiteral("matureBestViews"), s.matureBestViews},
            {QStringLiteral("inCalibration"), s.inCalibration},
            {QStringLiteral("isEarlyStopped"), s.isEarlyStopped},
            {QStringLiteral("isArchived"), s.isArchived},
            {QStringLiteral("isAutoArchiveCandidate"), s.isAutoArchiveCandidate},
            {QStringLiteral("archiveReason"), s.archiveReason},
            {QStringLiteral("archivedAt"), s.archivedAtUtc.isValid() ? s.archivedAtUtc.toUTC().toString(Qt::ISODate) : QString{}},
            {QStringLiteral("medianScore"), s.medianScore},
            {QStringLiteral("avgViews"), s.avgViews},
            {QStringLiteral("avgEngagementPct"), s.avgEngagementPct},
            {QStringLiteral("bestViews"), s.bestViews},
            {QStringLiteral("totalFollows"), s.totalFollows},
            {QStringLiteral("femaleMeasuredCount"), s.femaleMeasuredCount},
            {QStringLiteral("avgFemalePercent"), s.avgFemalePercent},
            {QStringLiteral("avgWatchSeconds"), s.avgWatchSeconds},
            {QStringLiteral("avgFullWatchPercent"), s.avgFullWatchPercent},
            {QStringLiteral("avgForYouPercent"), s.avgForYouPercent}
        });
    }
    QJsonArray refArr;
    for (const auto &r : references)
    {
        refArr.append(QJsonObject{
            {QStringLiteral("referenceId"), r.referenceId},
            {QStringLiteral("referenceUrl"), r.referenceUrl},
            {QStringLiteral("referenceOrigin"), r.referenceOrigin},
            {QStringLiteral("publishedCount"), r.publishedCount},
            {QStringLiteral("successCount"), r.successCount},
            {QStringLiteral("lowPerformerCount"), r.lowPerformerCount},
            {QStringLiteral("distinctProductCount"), r.distinctProductCount},
            {QStringLiteral("failedProductCount"), r.failedProductCount},
            {QStringLiteral("medianScore"), r.medianScore},
            {QStringLiteral("avgViews"), r.avgViews},
            {QStringLiteral("bestViews"), r.bestViews},
            {QStringLiteral("totalFollows"), r.totalFollows},
            {QStringLiteral("femaleMeasuredCount"), r.femaleMeasuredCount},
            {QStringLiteral("avgFemalePercent"), r.avgFemalePercent},
            {QStringLiteral("swapCount"), r.swapCount},
            {QStringLiteral("swapMedianScore"), r.swapMedianScore},
            {QStringLiteral("variantCount"), r.variantCount},
            {QStringLiteral("variantMedianScore"), r.variantMedianScore},
            {QStringLiteral("bestStrategy"), r.bestStrategy},
            {QStringLiteral("isWinner"), r.isWinner},
            {QStringLiteral("isMaleSkewedDiscard"), r.isMaleSkewedDiscard},
            {QStringLiteral("isAutoDiscardCandidate"), r.isAutoDiscardCandidate},
            {QStringLiteral("isRetired"), r.isRetired}
        });
    }
    const auto originObj = [](const OriginLeagueStats &o) {
        return QJsonObject{
            {QStringLiteral("origin"), o.origin},
            {QStringLiteral("postCount"), o.postCount},
            {QStringLiteral("winCount"), o.winCount},
            {QStringLiteral("lowPerformerCount"), o.lowPerformerCount},
            {QStringLiteral("winRatePct"), o.winRatePct},
            {QStringLiteral("medianScore"), o.medianScore},
            {QStringLiteral("avgViews"), o.avgViews},
            {QStringLiteral("bestViews"), o.bestViews}
        };
    };
    QJsonArray catArr;
    for (const auto &c : categoryBreakdown)
    {
        catArr.append(QJsonObject{
            {QStringLiteral("category"), c.category},
            {QStringLiteral("postCount"), c.postCount},
            {QStringLiteral("winCount"), c.winCount},
            {QStringLiteral("medianScore"), c.medianScore},
            {QStringLiteral("avgViews"), c.avgViews},
            {QStringLiteral("avgSaveRatePct"), c.avgSaveRatePct},
            {QStringLiteral("bestViews"), c.bestViews},
            {QStringLiteral("totalFollows"), c.totalFollows},
            {QStringLiteral("avgFemalePercent"), c.avgFemalePercent},
            {QStringLiteral("topStrategy"), c.topStrategy},
            {QStringLiteral("topReferenceUrl"), c.topReferenceUrl}
        });
    }
    QJsonArray pairArr;
    for (const auto &cp : comparisonPairBreakdown)
    {
        pairArr.append(QJsonObject{
            {QStringLiteral("pairKey"), cp.pairKey},
            {QStringLiteral("axis"), cp.axis},
            {QStringLiteral("sampleHook"), cp.sampleHook},
            {QStringLiteral("postCount"), cp.postCount},
            {QStringLiteral("winCount"), cp.winCount},
            {QStringLiteral("medianScore"), cp.medianScore},
            {QStringLiteral("avgViews"), cp.avgViews},
            {QStringLiteral("avgSaveRatePct"), cp.avgSaveRatePct},
            {QStringLiteral("avgComments"), cp.avgComments},
            {QStringLiteral("bestViews"), cp.bestViews},
            {QStringLiteral("totalFollows"), cp.totalFollows},
            {QStringLiteral("avgFemalePercent"), cp.avgFemalePercent}
        });
    }
    QJsonArray genArr;
    for (const auto &gp : generatorBreakdown)
    {
        genArr.append(QJsonObject{
            {QStringLiteral("generatorId"), gp.generatorId},
            {QStringLiteral("postCount"), gp.postCount},
            {QStringLiteral("winCount"), gp.winCount},
            {QStringLiteral("medianScore"), gp.medianScore},
            {QStringLiteral("avgViews"), gp.avgViews},
            {QStringLiteral("bestViews"), gp.bestViews},
            {QStringLiteral("totalFollows"), gp.totalFollows},
            {QStringLiteral("femaleMeasuredCount"), gp.femaleMeasuredCount},
            {QStringLiteral("avgFemalePercent"), gp.avgFemalePercent},
            {QStringLiteral("avgWatchSeconds"), gp.avgWatchSeconds},
            {QStringLiteral("avgFullWatchPercent"), gp.avgFullWatchPercent},
            {QStringLiteral("avgForYouPercent"), gp.avgForYouPercent}
        });
    }
    QJsonArray cardArr;
    for (const auto &sc : strategyCardBreakdown)
    {
        cardArr.append(QJsonObject{
            {QStringLiteral("cardId"), sc.cardId},
            {QStringLiteral("postCount"), sc.postCount},
            {QStringLiteral("winCount"), sc.winCount},
            {QStringLiteral("medianScore"), sc.medianScore},
            {QStringLiteral("avgViews"), sc.avgViews},
            {QStringLiteral("avgSaveRatePct"), sc.avgSaveRatePct},
            {QStringLiteral("bestViews"), sc.bestViews},
            {QStringLiteral("totalFollows"), sc.totalFollows},
            {QStringLiteral("femaleMeasuredCount"), sc.femaleMeasuredCount},
            {QStringLiteral("avgFemalePercent"), sc.avgFemalePercent},
            {QStringLiteral("avgFullWatchPercent"), sc.avgFullWatchPercent}
        });
    }
    const QJsonObject reachObj{
        {QStringLiteral("recentSampleCount"), reachHealth.recentSampleCount},
        {QStringLiteral("baselineSampleCount"), reachHealth.baselineSampleCount},
        {QStringLiteral("recentAvgViews"), reachHealth.recentAvgViews},
        {QStringLiteral("baselineAvgViews"), reachHealth.baselineAvgViews},
        {QStringLiteral("reachRatioPct"), reachHealth.reachRatioPct},
        {QStringLiteral("recentAvgForYouPercent"), reachHealth.recentAvgForYouPercent},
        {QStringLiteral("baselineAvgForYouPercent"), reachHealth.baselineAvgForYouPercent},
        {QStringLiteral("isReachDropDetected"), reachHealth.isReachDropDetected},
        {QStringLiteral("recommendedCooldownDays"), reachHealth.recommendedCooldownDays},
        {QStringLiteral("recoveryRateFactor"), reachHealth.recoveryRateFactor}
    };
    return QJsonObject{
        {QStringLiteral("totalMeasuredPosts"), totalMeasuredPosts},
        {QStringLiteral("totalMature24hPosts"), totalMature24hPosts},
        {QStringLiteral("analyticsMeasuredPosts"), analyticsMeasuredPosts},
        {QStringLiteral("totalNewFollowers"), totalNewFollowers},
        {QStringLiteral("accountAvgFemalePercent"), accountAvgFemalePercent},
        {QStringLiteral("accountAvgWatchSeconds"), accountAvgWatchSeconds},
        {QStringLiteral("accountAvgFullWatchPercent"), accountAvgFullWatchPercent},
        {QStringLiteral("accountAvgForYouPercent"), accountAvgForYouPercent},
        {QStringLiteral("accountMedianScore"), accountMedianScore},
        {QStringLiteral("accountMeanScore"), accountMeanScore},
        {QStringLiteral("accountMature24hMeanScore"), accountMature24hMeanScore},
        {QStringLiteral("accountMature24hMeanViews"), accountMature24hMeanViews},
        {QStringLiteral("accountTop10PctScoreThreshold"), accountTop10PctScoreThreshold},
        {QStringLiteral("accountTop10PctViewsThreshold"), accountTop10PctViewsThreshold},
        {QStringLiteral("benchmarkScore"), benchmarkScore},
        {QStringLiteral("winningStrategy"), winningStrategy},
        {QStringLiteral("calibratingStrategies"), QJsonArray::fromStringList(calibratingStrategies)},
        {QStringLiteral("earlyStoppedStrategies"), QJsonArray::fromStringList(earlyStoppedStrategies)},
        {QStringLiteral("archivedStrategies"), QJsonArray::fromStringList(archivedStrategies)},
        {QStringLiteral("recommendedAiSharePct"), recommendedAiSharePct},
        {QStringLiteral("humanOriginStats"), originObj(humanOriginStats)},
        {QStringLiteral("aiOriginStats"), originObj(aiOriginStats)},
        {QStringLiteral("strategyBreakdown"), stratArr},
        {QStringLiteral("references"), refArr},
        {QStringLiteral("categoryBreakdown"), catArr},
        {QStringLiteral("comparisonPairBreakdown"), pairArr},
        {QStringLiteral("generatorBreakdown"), genArr},
        {QStringLiteral("strategyCardBreakdown"), cardArr},
        {QStringLiteral("reachHealth"), reachObj}
    };
}

QString SocialStatistics::ReferenceExperimentSummary::originLeagueSummary() const
{
    if (humanOriginStats.postCount <= 0 && aiOriginStats.postCount <= 0)
    {
        return QStringLiteral("Human vs AI League: 0 measured posts yet — starting at 50% AI / 50% Human.");
    }
    const bool meritActive = humanOriginStats.postCount >= kMinPostsPerSideForAutoScale
        && aiOriginStats.postCount >= kMinPostsPerSideForAutoScale;
    return QStringLiteral("🧑 Human: %1 avg views (%2% win, n=%3) vs 🤖 AI: %4 avg views (%5% win, n=%6) → Auto split: %7% AI / %8% Human%9")
        .arg(qRound64(humanOriginStats.avgViews))
        .arg(QString::number(humanOriginStats.winRatePct, 'f', 0))
        .arg(humanOriginStats.postCount)
        .arg(qRound64(aiOriginStats.avgViews))
        .arg(QString::number(aiOriginStats.winRatePct, 'f', 0))
        .arg(aiOriginStats.postCount)
        .arg(recommendedAiSharePct)
        .arg(100 - recommendedAiSharePct)
        .arg(meritActive
                 ? QString{}
                 : QStringLiteral(" (learning until ≥%1 posts each)").arg(kMinPostsPerSideForAutoScale));
}

QString SocialStatistics::ReferenceExperimentSummary::humanSummary() const
{
    if (totalMeasuredPosts <= 0)
    {
        return QStringLiteral("Reference & Variant A/B: 0 measured posts yet (will compare strict product swap vs scene/style variants).");
    }
    QStringList parts;
    for (const auto &s : strategyBreakdown)
    {
        parts << QStringLiteral("%1=%2 avg views (n=%3)")
                     .arg(s.strategyId)
                     .arg(qRound64(s.avgViews))
                     .arg(s.count);
    }
    int winnersCount = 0;
    int retiredCount = 0;
    for (const auto &r : references)
    {
        if (r.isWinner) ++winnersCount;
        if (r.isRetired) ++retiredCount;
    }
    const QString retiredNote = retiredCount > 0
        ? QStringLiteral(" · %1 source(s) auto-discarded (≥4 flops across ≥2 products)").arg(retiredCount)
        : QString{};
    const QString calibNote = !calibratingStrategies.isEmpty()
        ? QStringLiteral(" · calibrating=[%1]").arg(calibratingStrategies.join(QStringLiteral(", ")))
        : QString{};
    const QString earlyStopNote = !earlyStoppedStrategies.isEmpty()
        ? QStringLiteral(" · early-stopped=[%1]").arg(earlyStoppedStrategies.join(QStringLiteral(", ")))
        : QString{};
    const QString archivedNote = !archivedStrategies.isEmpty()
        ? QStringLiteral(" · archived=[%1]").arg(archivedStrategies.join(QStringLiteral(", ")))
        : QString{};
    const QString leagueNote = (humanOriginStats.postCount > 0 || aiOriginStats.postCount > 0)
        ? QStringLiteral(" · ") + originLeagueSummary()
        : QString{};
    QString analyticsNote;
    if (analyticsMeasuredPosts > 0)
    {
        QStringList aParts;
        if (accountAvgFemalePercent >= 0.0)
        {
            aParts << QStringLiteral("%1% women").arg(QString::number(accountAvgFemalePercent, 'f', 0));
        }
        aParts << QStringLiteral("+%1 follows").arg(totalNewFollowers);
        if (accountAvgWatchSeconds >= 0.0)
        {
            aParts << QStringLiteral("%1s avg watch").arg(QString::number(accountAvgWatchSeconds, 'f', 1));
        }
        analyticsNote = QStringLiteral(" · Studio analytics (%1 posts): %2")
            .arg(analyticsMeasuredPosts)
            .arg(aParts.join(QStringLiteral(", ")));
    }
    return QStringLiteral("Reference & Variant A/B (%1 measured): %2 · %3 winning source reference(s)%4%5%6%7%8%9%10.")
        .arg(totalMeasuredPosts)
        .arg(parts.join(QStringLiteral(", ")))
        .arg(winnersCount)
        .arg(retiredNote)
        .arg(winningStrategy.isEmpty() ? QString{} : QStringLiteral(" · leader=%1").arg(winningStrategy))
        .arg(calibNote)
        .arg(earlyStopNote)
        .arg(archivedNote)
        .arg(analyticsNote)
        .arg(leagueNote);
}

QString SocialStatistics::ReferenceExperimentSummary::plannerPromptAddendum() const
{
    if (totalMeasuredPosts <= 0)
    {
        return QString{};
    }
    QString out = QStringLiteral(
        "\nSOURCE VIDEO & ADAPTATION MODE LEARNING (%1 measured published post(s)):\n")
        .arg(totalMeasuredPosts);
    if (analyticsMeasuredPosts > 0)
    {
        out += QStringLiteral("  - Logged-in Creator Studio audience telemetry (%1 post(s)): ")
            .arg(analyticsMeasuredPosts);
        QStringList tParts;
        if (accountAvgFemalePercent >= 0.0)
        {
            tParts << QStringLiteral("avg Women=%1% / Men=%2%")
                          .arg(QString::number(accountAvgFemalePercent, 'f', 0),
                               QString::number(std::max(0.0, 100.0 - accountAvgFemalePercent), 'f', 0));
        }
        tParts << QStringLiteral("total new followers=+%1").arg(totalNewFollowers);
        if (accountAvgWatchSeconds >= 0.0)
        {
            tParts << QStringLiteral("avg watch=%1s").arg(QString::number(accountAvgWatchSeconds, 'f', 1));
        }
        if (accountAvgFullWatchPercent >= 0.0)
        {
            tParts << QStringLiteral("full watch=%1%").arg(QString::number(accountAvgFullWatchPercent, 'f', 1));
        }
        if (accountAvgForYouPercent >= 0.0)
        {
            tParts << QStringLiteral("For You traffic=%1%").arg(QString::number(accountAvgForYouPercent, 'f', 0));
        }
        out += tParts.join(QStringLiteral(" | ")) + QStringLiteral("\n");
        out += QStringLiteral(
            "  - AUDIENCE OPTIMIZATION RULE: Prioritize strategies, hooks, and source references that achieve >=55% Women viewers, "
            "generate real +Follows (subscribers), and hold watch time; avoid repeating angles that skew male (<40% Women).\n");
    }
    for (const auto &s : strategyBreakdown)
    {
        const auto *method = InspirationAdaptationMethod::all().value(s.strategyId, nullptr);
        const QString label = method
            ? QStringLiteral("%1 (%2)").arg(s.strategyId, method->name())
            : s.strategyId;
        QString extraAnalytics;
        if (s.avgFemalePercent >= 0.0)
        {
            extraAnalytics += QStringLiteral(", women=%1%").arg(QString::number(s.avgFemalePercent, 'f', 0));
        }
        if (s.totalFollows > 0)
        {
            extraAnalytics += QStringLiteral(", +%1 follows").arg(s.totalFollows);
        }
        if (s.avgWatchSeconds >= 0.0)
        {
            extraAnalytics += QStringLiteral(", avgWatch=%1s").arg(QString::number(s.avgWatchSeconds, 'f', 1));
        }
        if (s.avgForYouPercent >= 0.0)
        {
            extraAnalytics += QStringLiteral(", FYP=%1%").arg(QString::number(s.avgForYouPercent, 'f', 0));
        }
        out += QStringLiteral("  - %1: n=%2, avg views=%3, best views=%4, avg engagement=%5%%6\n")
            .arg(label)
            .arg(s.count)
            .arg(qRound64(s.avgViews))
            .arg(s.bestViews)
            .arg(QString::number(s.avgEngagementPct, 'f', 1), extraAnalytics);
    }
    if (!winningStrategy.isEmpty())
    {
        out += QStringLiteral("  - Winning adaptation strategy so far: %1 (favor this ~70% while continuing ~30% variant exploration).\n")
            .arg(winningStrategy);
    }
    int listed = 0;
    for (const auto &r : references)
    {
        if (!r.isWinner || listed >= 5)
        {
            continue;
        }
        ++listed;
        QString refExtra;
        if (r.avgFemalePercent >= 0.0)
        {
            refExtra += QStringLiteral(", women=%1%").arg(QString::number(r.avgFemalePercent, 'f', 0));
        }
        if (r.totalFollows > 0)
        {
            refExtra += QStringLiteral(", +%1 follows").arg(r.totalFollows);
        }
        out += QStringLiteral("  - Proven winning source %1: avg views=%2 (wins=%3/%4, best mode=%5%6) — PRIVILEGE THIS SOURCE.\n")
            .arg(r.referenceUrl.isEmpty() ? r.referenceId : r.referenceUrl)
            .arg(qRound64(r.avgViews))
            .arg(r.successCount)
            .arg(r.publishedCount)
            .arg(r.bestStrategy.isEmpty() ? QStringLiteral("reference_swap") : r.bestStrategy,
                 refExtra);
    }
    int retiredListed = 0;
    for (const auto &r : references)
    {
        if (!r.isRetired || retiredListed >= 5)
        {
            continue;
        }
        ++retiredListed;
        out += QStringLiteral("  - Retired low-performing source %1: avg views=%2 (%3 low-performing posts out of %4) — AVOID scheduling if better candidates exist.\n")
            .arg(r.referenceUrl.isEmpty() ? r.referenceId : r.referenceUrl)
            .arg(qRound64(r.avgViews))
            .arg(r.lowPerformerCount)
            .arg(r.publishedCount);
    }
    if (!categoryBreakdown.isEmpty())
    {
        out += QStringLiteral("  - Per-category Save-First leaders:\n");
        for (const auto &c : categoryBreakdown)
        {
            QString catExtra;
            if (c.avgFemalePercent >= 0.0)
            {
                catExtra += QStringLiteral(", women=%1%").arg(QString::number(c.avgFemalePercent, 'f', 0));
            }
            if (c.totalFollows > 0)
            {
                catExtra += QStringLiteral(", +%1 follows").arg(c.totalFollows);
            }
            out += QStringLiteral("    * %1: n=%2, wins=%3, avg views=%4, save rate=%5%%7, topStrategy=%6\n")
                .arg(c.category)
                .arg(c.postCount)
                .arg(c.winCount)
                .arg(qRound64(c.avgViews))
                .arg(QString::number(c.avgSaveRatePct, 'f', 2))
                .arg(c.topStrategy.isEmpty() ? QStringLiteral("n/a") : c.topStrategy,
                     catExtra);
        }
    }
    if (!comparisonPairBreakdown.isEmpty())
    {
        out += QStringLiteral("  - Measured female-debate hook comparison pairs (double down on high-save/high-comment/high-women pairs, drop weak ones):\n");
        for (int i = 0; i < qMin<int>(5, comparisonPairBreakdown.size()); ++i)
        {
            const auto &cp = comparisonPairBreakdown[i];
            QString cpExtra;
            if (cp.avgFemalePercent >= 0.0)
            {
                cpExtra += QStringLiteral(", women=%1%").arg(QString::number(cp.avgFemalePercent, 'f', 0));
            }
            if (cp.totalFollows > 0)
            {
                cpExtra += QStringLiteral(", +%1 follows").arg(cp.totalFollows);
            }
            out += QStringLiteral("    * %1 (n=%2, avg views=%3, save rate=%4%, avg comments=%5%7, e.g. \"%6\")\n")
                .arg(cp.pairKey)
                .arg(cp.postCount)
                .arg(qRound64(cp.avgViews))
                .arg(QString::number(cp.avgSaveRatePct, 'f', 2))
                .arg(QString::number(cp.avgComments, 'f', 1))
                .arg(cp.sampleHook.left(60), cpExtra);
        }
    }
    if (reachHealth.isReachDropDetected)
    {
        out += QStringLiteral("  - REACH HEALTH ALERT: trailing %1 mature posts average %2 views vs %3 baseline (%4%) — recommend %5-day cooldown break and 50% cadence recovery.\n")
            .arg(reachHealth.recentSampleCount)
            .arg(qRound64(reachHealth.recentAvgViews))
            .arg(qRound64(reachHealth.baselineAvgViews))
            .arg(QString::number(reachHealth.reachRatioPct, 'f', 0))
            .arg(reachHealth.recommendedCooldownDays);
    }
    return out;
}

namespace
{
QHash<QString, int> countGeneratedCreativesByStrategyWithIndex(
    const TableVideos *videos,
    const QHash<QString, QString> &genDirByCode,
    QHash<QString, QStringList> *outShortCodesByStrategy)
{
    QHash<QString, int> counts;
    if (outShortCodesByStrategy)
    {
        outShortCodesByStrategy->clear();
    }
    if (!videos)
    {
        return counts;
    }
    for (int r = 0; r < videos->rowCount(); ++r)
    {
        const auto *rec = videos->recordAt(r);
        if (!rec)
        {
            continue;
        }
        const QString codeUpper = rec->shortCode.trimmed().toUpper();
        const QString gPath = genDirByCode.value(codeUpper);
        if (gPath.isEmpty())
        {
            continue;
        }
        const QDir gDir{gPath};
        QJsonObject dna;
        {
            QFile dnaFile{gDir.filePath(QStringLiteral("creative_dna.json"))};
            if (dnaFile.open(QIODevice::ReadOnly))
            {
                dna = QJsonDocument::fromJson(dnaFile.readAll()).object();
            }
        }
        QString strategy = dna.value(QStringLiteral("strategy")).toString().trimmed();
        if (strategy.isEmpty())
        {
            QJsonObject resCtx;
            QFile ctxFile{gDir.filePath(QStringLiteral("research_context.json"))};
            if (ctxFile.open(QIODevice::ReadOnly))
            {
                resCtx = QJsonDocument::fromJson(ctxFile.readAll()).object();
            }
            if (dna.isEmpty() && resCtx.isEmpty())
            {
                continue;
            }
            const QString refId = !dna.value(QStringLiteral("referenceId")).toString().trimmed().isEmpty()
                ? dna.value(QStringLiteral("referenceId")).toString().trimmed()
                : resCtx.value(QStringLiteral("reference")).toObject().value(QStringLiteral("id")).toString().trimmed();
            strategy = refId.isEmpty() ? QStringLiteral("editorial_ab") : QStringLiteral("reference_swap");
        }
        counts[strategy] = counts.value(strategy, 0) + 1;
        if (outShortCodesByStrategy && !codeUpper.isEmpty())
        {
            (*outShortCodesByStrategy)[strategy].append(codeUpper);
        }
    }
    return counts;
}
} // namespace

QHash<QString, int> SocialStatistics::countGeneratedCreativesByStrategy(
    const TableVideos *videos,
    QHash<QString, QStringList> *outShortCodesByStrategy)
{
    if (!videos)
    {
        if (outShortCodesByStrategy)
        {
            outShortCodesByStrategy->clear();
        }
        return {};
    }
    return countGeneratedCreativesByStrategyWithIndex(
        videos, indexAllGenerationDirsInWorkingDir(), outShortCodesByStrategy);
}

namespace
{
QJsonObject readStrategyExperimentsRoot(const QString &path)
{
    QFile f{path};
    if (!f.open(QIODevice::ReadOnly))
    {
        return QJsonObject{};
    }
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeStrategyExperimentsRoot(const QString &path, QJsonObject root)
{
    if (path.isEmpty())
    {
        return false;
    }
    root.insert(QStringLiteral("schemaVersion"), 1);
    root.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    QSaveFile sf{path};
    if (!sf.open(QIODevice::WriteOnly))
    {
        return false;
    }
    sf.write(QJsonDocument{root}.toJson(QJsonDocument::Indented));
    return sf.commit();
}
} // namespace

QString SocialStatistics::strategyExperimentsFilePath()
{
    return WorkingDirectoryManager::instance()->workingDir().filePath(
        QStringLiteral("strategy_experiments.json"));
}

bool SocialStatistics::isAutoArchiveStrategiesEnabled()
{
    const QJsonObject root = readStrategyExperimentsRoot(strategyExperimentsFilePath());
    if (!root.contains(QStringLiteral("autoArchiveEnabled")))
    {
        return true; // Checked by default!
    }
    return root.value(QStringLiteral("autoArchiveEnabled")).toBool(true);
}

void SocialStatistics::setAutoArchiveStrategiesEnabled(bool enabled)
{
    const QString path = strategyExperimentsFilePath();
    QJsonObject root = readStrategyExperimentsRoot(path);
    root.insert(QStringLiteral("autoArchiveEnabled"), enabled);
    writeStrategyExperimentsRoot(path, root);
}

QHash<QString, SocialStatistics::StrategyExperimentState> SocialStatistics::loadStrategyExperimentStates()
{
    QHash<QString, StrategyExperimentState> out;
    const QJsonObject root = readStrategyExperimentsRoot(strategyExperimentsFilePath());
    const QJsonObject stratsObj = root.value(QStringLiteral("strategies")).toObject();
    for (auto it = stratsObj.begin(); it != stratsObj.end(); ++it)
    {
        const QJsonObject so = it.value().toObject();
        StrategyExperimentState st;
        st.strategyId = it.key();
        st.archived = so.value(QStringLiteral("archived")).toBool(false);
        st.archivedAtUtc = QDateTime::fromString(
            so.value(QStringLiteral("archivedAt")).toString(), Qt::ISODate).toUTC();
        st.archiveReason = so.value(QStringLiteral("archiveReason")).toString();
        st.testRound = qMax(1, so.value(QStringLiteral("testRound")).toInt(1));
        st.retestStartedAtUtc = QDateTime::fromString(
            so.value(QStringLiteral("retestStartedAt")).toString(), Qt::ISODate).toUTC();
        st.baselineGeneratedCount = qMax(0, so.value(QStringLiteral("baselineGeneratedCount")).toInt(0));
        for (const QJsonValue &cv : so.value(QStringLiteral("priorShortCodes")).toArray())
        {
            const QString code = cv.toString().trimmed().toUpper();
            if (!code.isEmpty())
            {
                st.priorShortCodes.append(code);
            }
        }
        out.insert(st.strategyId, st);
    }
    return out;
}

void SocialStatistics::saveStrategyExperimentStates(
    const QHash<QString, StrategyExperimentState> &states)
{
    const QString path = strategyExperimentsFilePath();
    QJsonObject root = readStrategyExperimentsRoot(path);
    if (!root.contains(QStringLiteral("autoArchiveEnabled")))
    {
        root.insert(QStringLiteral("autoArchiveEnabled"), true);
    }
    QJsonObject stratsObj;
    for (auto it = states.cbegin(); it != states.cend(); ++it)
    {
        const StrategyExperimentState &st = it.value();
        if (st.strategyId.trimmed().isEmpty())
        {
            continue;
        }
        stratsObj.insert(st.strategyId, QJsonObject{
            {QStringLiteral("archived"), st.archived},
            {QStringLiteral("archivedAt"), st.archivedAtUtc.isValid() ? st.archivedAtUtc.toUTC().toString(Qt::ISODate) : QString{}},
            {QStringLiteral("archiveReason"), st.archiveReason},
            {QStringLiteral("testRound"), qMax(1, st.testRound)},
            {QStringLiteral("retestStartedAt"), st.retestStartedAtUtc.isValid() ? st.retestStartedAtUtc.toUTC().toString(Qt::ISODate) : QString{}},
            {QStringLiteral("baselineGeneratedCount"), qMax(0, st.baselineGeneratedCount)},
            {QStringLiteral("priorShortCodes"), QJsonArray::fromStringList(st.priorShortCodes)}
        });
    }
    root.insert(QStringLiteral("strategies"), stratsObj);
    writeStrategyExperimentsRoot(path, root);
}

QHash<QString, int> SocialStatistics::countRoundGeneratedCreativesByStrategy(
    const TableVideos *videos)
{
    QHash<QString, int> totalCounts = countGeneratedCreativesByStrategy(videos);
    const QHash<QString, StrategyExperimentState> states = loadStrategyExperimentStates();
    QHash<QString, int> roundCounts;
    for (auto it = totalCounts.cbegin(); it != totalCounts.cend(); ++it)
    {
        const int baseline = states.contains(it.key())
            ? qMax(0, states.value(it.key()).baselineGeneratedCount)
            : 0;
        roundCounts.insert(it.key(), qMax(0, it.value() - baseline));
    }
    return roundCounts;
}

int SocialStatistics::applyAutoArchiveStrategiesFromExperiment(
    const ReferenceExperimentSummary &summary)
{
    if (!isAutoArchiveStrategiesEnabled() || summary.strategyBreakdown.isEmpty())
    {
        return 0;
    }
    QHash<QString, StrategyExperimentState> states = loadStrategyExperimentStates();
    int newlyArchived = 0;
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    for (const auto &s : summary.strategyBreakdown)
    {
        if (!s.isAutoArchiveCandidate || s.isArchived || s.strategyId.isEmpty())
        {
            continue;
        }
        StrategyExperimentState st = states.value(s.strategyId);
        st.strategyId = s.strategyId;
        st.archived = true;
        st.archivedAtUtc = nowUtc;
        st.testRound = qMax(1, s.testRound);
        const double acctAvgViews = summary.accountMature24hMeanViews > 0.0
            ? summary.accountMature24hMeanViews
            : s.avgViews;
        st.archiveReason = QObject::tr(
            "Auto-archived after %1/%2 mature (≥24h) test(s) in Round #%3: "
            "avg %4 views vs %5 account ≥24h avg, 0 top-10% hits (best %6 views, top-10% cutoff %7 views).")
            .arg(s.mature24hCount)
            .arg(s.calibrationTarget)
            .arg(st.testRound)
            .arg(qRound64(s.matureAvgViews))
            .arg(qRound64(acctAvgViews))
            .arg(s.matureBestViews)
            .arg(summary.accountTop10PctViewsThreshold);
        states.insert(st.strategyId, st);
        ++newlyArchived;
    }
    if (newlyArchived > 0)
    {
        saveStrategyExperimentStates(states);
    }
    return newlyArchived;
}

bool SocialStatistics::putStrategyInTestAgain(
    const QString &strategyId,
    const TableVideos *videos)
{
    const QString sid = strategyId.trimmed();
    if (sid.isEmpty())
    {
        return false;
    }
    QHash<QString, QStringList> codesByStrat;
    const QHash<QString, int> diskCounts = countGeneratedCreativesByStrategy(videos, &codesByStrat);
    QHash<QString, StrategyExperimentState> states = loadStrategyExperimentStates();
    StrategyExperimentState st = states.value(sid);
    st.strategyId = sid;
    st.archived = false;
    st.archiveReason.clear();
    st.archivedAtUtc = QDateTime{};
    st.testRound = qMax(1, st.testRound) + 1;
    st.retestStartedAtUtc = QDateTime::currentDateTimeUtc();
    st.baselineGeneratedCount = diskCounts.value(sid, 0);
    QSet<QString> mergedCodes;
    for (const QString &c : st.priorShortCodes)
    {
        if (!c.trimmed().isEmpty())
        {
            mergedCodes.insert(c.trimmed().toUpper());
        }
    }
    for (const QString &c : codesByStrat.value(sid))
    {
        if (!c.trimmed().isEmpty())
        {
            mergedCodes.insert(c.trimmed().toUpper());
        }
    }
    st.priorShortCodes = mergedCodes.values();
    st.priorShortCodes.sort();
    states.insert(sid, st);
    saveStrategyExperimentStates(states);
    return true;
}

bool SocialStatistics::setStrategyArchivedManual(
    const QString &strategyId,
    bool archived,
    const QString &reason)
{
    const QString sid = strategyId.trimmed();
    if (sid.isEmpty())
    {
        return false;
    }
    QHash<QString, StrategyExperimentState> states = loadStrategyExperimentStates();
    StrategyExperimentState st = states.value(sid);
    st.strategyId = sid;
    st.archived = archived;
    if (archived)
    {
        st.archivedAtUtc = QDateTime::currentDateTimeUtc();
        st.archiveReason = reason.trimmed().isEmpty()
            ? QObject::tr("Manually archived by user.")
            : reason.trimmed();
    }
    else
    {
        st.archivedAtUtc = QDateTime{};
        st.archiveReason.clear();
    }
    states.insert(sid, st);
    saveStrategyExperimentStates(states);
    return true;
}

SocialStatistics::ReferenceExperimentSummary SocialStatistics::summarizeReferenceExperiment(
    const TableVideos *videos)
{
    ReferenceExperimentSummary summary;
    if (!videos)
    {
        return summary;
    }

    const QHash<QString, QString> genDirByCode = indexAllGenerationDirsInWorkingDir();
    const QHash<QString, int> generatedByStrategy =
        countGeneratedCreativesByStrategyWithIndex(videos, genDirByCode, nullptr);
    summary.generatedCountByStrategy = generatedByStrategy;
    const QHash<QString, StrategyExperimentState> strategyStates = loadStrategyExperimentStates();

    // Load reference origins ("human" vs "ai") from research.json so older posts without
    // creative_dna.json["referenceOrigin"] are still accurately attributed!
    QHash<QString, QString> storeOriginByRefId;
    {
        const QDir wd = WorkingDirectoryManager::instance()->workingDir();
        QFile rf{wd.filePath(QStringLiteral("research/research.json"))};
        if (rf.open(QIODevice::ReadOnly))
        {
            const QJsonArray refs = QJsonDocument::fromJson(rf.readAll()).object().value(QStringLiteral("references")).toArray();
            for (const QJsonValue &rv : refs)
            {
                const QJsonObject ro = rv.toObject();
                const QString rid = ro.value(QStringLiteral("id")).toString();
                if (rid.isEmpty())
                {
                    continue;
                }
                const bool isAi = (ro.value(QStringLiteral("pickedBy")).toString() == QLatin1String("ai")
                                   || ro.value(QStringLiteral("status")).toString() == QLatin1String("ai_approved"));
                storeOriginByRefId.insert(rid, isAi ? QStringLiteral("ai") : QStringLiteral("human"));
            }
        }
    }

    struct StratPostEntry
    {
        QString shortCode;
        double score = 0.0;
        qint64 views = 0;
        bool isMature24h = false;
        double matureScore = -1.0;
        qint64 matureViews = -1;
        QString productKey;
    };
    struct StratAccum
    {
        QList<double> scores;
        QList<StratPostEntry> postEntries;
        double viewsSum = 0.0;
        double engPctSum = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double femalePctSum = 0.0;
        int femalePctCount = 0;
        double watchSecSum = 0.0;
        int watchSecCount = 0;
        double fullWatchPctSum = 0.0;
        int fullWatchPctCount = 0;
        double forYouPctSum = 0.0;
        int forYouPctCount = 0;
    };
    struct OriginPostAccum
    {
        QList<double> scores;
        double viewsSum = 0.0;
        qint64 bestViews = 0;
    };
    struct RefPostEntry
    {
        double score = 0.0;
        QString productKey;
    };
    struct RefAccum
    {
        QString referenceUrl;
        QString referenceOrigin;
        QList<double> allScores;
        QList<RefPostEntry> postEntries;
        QSet<QString> allProducts;
        QHash<QString, QList<double>> scoresByMethod;
        double viewsSum = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double femalePctSum = 0.0;
        int femalePctCount = 0;
    };

    struct CatAccum
    {
        QList<double> scores;
        double viewsSum = 0.0;
        double saveRateSum = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double femalePctSum = 0.0;
        int femalePctCount = 0;
        QHash<QString, QList<double>> scoresByStrat;
        QHash<QString, QList<double>> scoresByRef;
    };
    struct PairAccum
    {
        QString axis;
        QString sampleHook;
        QList<double> scores;
        double viewsSum = 0.0;
        double saveRateSum = 0.0;
        double commentsSum = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double femalePctSum = 0.0;
        int femalePctCount = 0;
    };
    struct GenAccum
    {
        QList<double> scores;
        double viewsSum = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double femalePctSum = 0.0;
        int femalePctCount = 0;
        double watchSecSum = 0.0;
        int watchSecCount = 0;
        double fullWatchPctSum = 0.0;
        int fullWatchPctCount = 0;
        double forYouPctSum = 0.0;
        int forYouPctCount = 0;
    };
    struct CardAccum
    {
        QList<double> scores;
        double viewsSum = 0.0;
        double saveRateSum = 0.0;
        qint64 bestViews = 0;
        qint64 totalFollows = 0;
        double femalePctSum = 0.0;
        int femalePctCount = 0;
        double fullWatchPctSum = 0.0;
        int fullWatchPctCount = 0;
    };
    struct TimedMaturePost
    {
        QDateTime pubUtc;
        qint64 views = 0;
        double forYouPct = -1.0;
    };

    QHash<QString, StratAccum> stratMap;
    QHash<QString, RefAccum> refMap;
    QHash<QString, CatAccum> catMap;
    QHash<QString, PairAccum> pairMap;
    QHash<QString, GenAccum> genMap;
    QHash<QString, CardAccum> cardMap;
    QList<TimedMaturePost> timedMaturePosts;
    OriginPostAccum humanAccum;
    OriginPostAccum aiAccum;
    QList<double> allAccountScores;
    QList<qint64> allAccountViews;
    QList<double> allMature24hScores;
    QList<qint64> allMature24hViews;
    double accountFemalePctSum = 0.0;
    int accountFemalePctCount = 0;
    double accountWatchSecSum = 0.0;
    int accountWatchSecCount = 0;
    double accountFullWatchSum = 0.0;
    int accountFullWatchCount = 0;
    double accountForYouSum = 0.0;
    int accountForYouCount = 0;
    QJsonArray storyObservations;

    for (int r = 0; r < videos->rowCount(); ++r)
    {
        const auto *rec = videos->recordAt(r);
        if (!rec || (!rec->published && rec->publications.isEmpty()))
        {
            continue;
        }

        double bestNormScore = -1.0;
        qint64 bestViews = -1;
        qint64 bestLikes = 0;
        qint64 bestComments = 0;
        qint64 bestShares = 0;
        qint64 bestSaves = -1;
        qint64 bestFollows = -1;
        double bestFemalePct = -1.0;
        double bestAvgWatchSec = -1.0;
        double bestFullWatchPct = -1.0;
        double bestForYouPct = -1.0;
        double bestMature24hScore = -1.0;
        qint64 bestMature24hViews = -1;
        QDateTime bestPubUtc;
        for (const auto &pub : rec->publications)
        {
            const QDateTime pubUtc = pub.publishDate.isValid()
                ? pub.publishDate.toUTC()
                : (rec->generatedDate.isValid() ? rec->generatedDate.toUTC() : QDateTime{});

            // Combine PublicView + Step-2 Creator Analytics snapshots for this publication
            // so scoring and summaries use the full merged telemetry.
            const auto merged = TableVideos::mergedLatestStats(pub);
            if (merged.views >= 0)
            {
                const double mergedScore = computeFemaleIntentScore(merged, pub.followersAtPublish);
                if (mergedScore > bestNormScore)
                {
                    bestNormScore = mergedScore;
                }
                if (merged.views >= bestViews)
                {
                    bestViews = merged.views;
                    bestLikes = qMax<qint64>(0, merged.likes);
                    bestComments = qMax<qint64>(0, merged.comments);
                    bestShares = qMax<qint64>(0, merged.shares);
                    bestSaves = merged.saves;
                    bestPubUtc = pubUtc;
                }
            }
            if (merged.followsFromVideo >= 0)
            {
                bestFollows = qMax<qint64>(0, bestFollows) + merged.followsFromVideo;
            }
            if (merged.femalePercent >= 0.0 && bestFemalePct < 0.0)
            {
                bestFemalePct = merged.femalePercent;
            }
            if (merged.avgWatchSeconds >= 0.0 && bestAvgWatchSec < 0.0)
            {
                bestAvgWatchSec = merged.avgWatchSeconds;
            }
            if (merged.avgWatchPercent >= 0.0 && bestFullWatchPct < 0.0)
            {
                bestFullWatchPct = merged.avgWatchPercent;
            }
            if (merged.forYouPercent >= 0.0 && bestForYouPct < 0.0)
            {
                bestForYouPct = merged.forYouPercent;
            }

            for (const auto &snap : pub.snapshots)
            {
                if (snap.stats.views < 0)
                {
                    continue;
                }
                // Enrich each snapshot with the publication's latest creator analytics
                // (gender %, follows, completion %) when scoring mature >=24h windows.
                auto enrichedSnap = snap.stats;
                if (enrichedSnap.femalePercent < 0.0) enrichedSnap.femalePercent = merged.femalePercent;
                if (enrichedSnap.followsFromVideo < 0) enrichedSnap.followsFromVideo = merged.followsFromVideo;
                if (enrichedSnap.avgWatchPercent < 0.0) enrichedSnap.avgWatchPercent = merged.avgWatchPercent;

                const double score = computeFemaleIntentScore(enrichedSnap, pub.followersAtPublish);
                if (score > bestNormScore)
                {
                    bestNormScore = score;
                }
                const QDateTime snapUtc = snap.fetchDate.isValid()
                    ? snap.fetchDate.toUTC()
                    : QDateTime::currentDateTimeUtc();
                if (pubUtc.isValid() && pubUtc.secsTo(snapUtc) >= 24 * 3600)
                {
                    if (score > bestMature24hScore)
                    {
                        bestMature24hScore = score;
                    }
                    if (snap.stats.views > bestMature24hViews)
                    {
                        bestMature24hViews = snap.stats.views;
                        bestPubUtc = pubUtc;
                    }
                }
            }
        }
        if (bestNormScore < 0.0 || bestViews < 0)
        {
            continue;
        }

        const bool hasPostAnalytics = (bestFollows >= 0 || bestFemalePct >= 0.0
                                       || bestAvgWatchSec >= 0.0 || bestFullWatchPct >= 0.0
                                       || bestForYouPct >= 0.0);
        if (hasPostAnalytics)
        {
            ++summary.analyticsMeasuredPosts;
        }
        if (bestFollows > 0)
        {
            summary.totalNewFollowers += bestFollows;
        }
        if (bestFemalePct >= 0.0)
        {
            accountFemalePctSum += bestFemalePct;
            ++accountFemalePctCount;
        }
        if (bestAvgWatchSec >= 0.0)
        {
            accountWatchSecSum += bestAvgWatchSec;
            ++accountWatchSecCount;
        }
        if (bestFullWatchPct >= 0.0)
        {
            accountFullWatchSum += bestFullWatchPct;
            ++accountFullWatchCount;
        }
        if (bestForYouPct >= 0.0)
        {
            accountForYouSum += bestForYouPct;
            ++accountForYouCount;
        }

        const QString gPath = genDirByCode.value(rec->shortCode.toUpper());
        if (gPath.isEmpty())
        {
            continue;
        }
        const QDir gDir{gPath};
        QJsonObject dna;
        {
            QFile dnaFile{gDir.filePath(QStringLiteral("creative_dna.json"))};
            if (dnaFile.open(QIODevice::ReadOnly))
            {
                dna = QJsonDocument::fromJson(dnaFile.readAll()).object();
            }
        }
        QJsonObject resCtx;
        if (dna.isEmpty() || dna.value(QStringLiteral("referenceId")).toString().trimmed().isEmpty()
            || dna.value(QStringLiteral("productId")).toString().trimmed().isEmpty())
        {
            QFile ctxFile{gDir.filePath(QStringLiteral("research_context.json"))};
            if (ctxFile.open(QIODevice::ReadOnly))
            {
                resCtx = QJsonDocument::fromJson(ctxFile.readAll()).object();
            }
        }
        if (dna.isEmpty() && resCtx.isEmpty())
        {
            continue;
        }

        QString refId = dna.value(QStringLiteral("referenceId")).toString().trimmed();
        if (refId.isEmpty())
        {
            refId = resCtx.value(QStringLiteral("reference")).toObject().value(QStringLiteral("id")).toString().trimmed();
        }
        QString refUrl = dna.value(QStringLiteral("referenceUrl")).toString().trimmed();
        if (refUrl.isEmpty())
        {
            refUrl = resCtx.value(QStringLiteral("reference")).toObject().value(QStringLiteral("url")).toString().trimmed();
        }
        QString productId = dna.value(QStringLiteral("productId")).toString().trimmed();
        if (productId.isEmpty())
        {
            productId = resCtx.value(QStringLiteral("product")).toObject().value(QStringLiteral("id")).toString().trimmed();
        }
        if (productId.isEmpty() && !rec->projectId.isNull())
        {
            productId = QStringLiteral("proj:") + rec->projectId.toString(QUuid::WithoutBraces);
        }

        QString strategy = dna.value(QStringLiteral("strategy")).toString().trimmed();
        if (strategy.isEmpty())
        {
            strategy = refId.isEmpty() ? QStringLiteral("editorial_ab") : QStringLiteral("reference_swap");
        }

        const qint64 effectiveSavesForRate = (bestSaves >= 0) ? bestSaves : bestShares;
        const double saveRatePct = bestViews > 0
            ? (100.0 * double(qMax<qint64>(0, effectiveSavesForRate)) / double(bestViews))
            : 0.0;
        const double engPct = bestViews > 0
            ? (100.0 * double(bestLikes + bestComments + bestShares + qMax<qint64>(0, bestSaves)) / double(bestViews))
            : 0.0;

        // Keep outcomes paired to the same publication, never combine a different
        // platform's views with TikTok completion. Only share creative fields.
        if (dna.value("strategy") == "storytelling_studio")
        {
            for (const auto &pub : rec->publications)
            {
                const auto stats = TableVideos::mergedLatestStats(pub);
                if (stats.views <= 0 || (stats.avgWatchPercent < 0 && stats.avgWatchSeconds < 0)) continue;
                QJsonObject sample;
                for (auto k : {"storyPart", "cutSeconds", "hook", "proposedCuriosity", "proposedPayoff",
                               "revealSeconds", "predictedExit", "emotionalTerritory"})
                    if (dna.contains(QLatin1String(k))) sample.insert(QLatin1String(k), dna.value(QLatin1String(k)));
                sample.insert("platform", pub.platformId);
                sample.insert("views", stats.views);
                if (stats.avgWatchPercent >= 0) sample.insert("averageWatchedPct", stats.avgWatchPercent);
                if (stats.avgWatchSeconds >= 0) sample.insert("meanSeconds", stats.avgWatchSeconds);
                if (stats.shares >= 0) sample.insert("sharesPerThousand", 1000.0 * stats.shares / stats.views);
                if (stats.followsFromVideo >= 0) sample.insert("followsPerThousand", 1000.0 * stats.followsFromVideo / stats.views);
                if (storyObservations.size() < 24) storyObservations.append(sample);
            }
        }
        ++summary.totalMeasuredPosts;
        allAccountScores.append(bestNormScore);
        allAccountViews.append(bestViews);
        if (bestMature24hScore >= 0.0)
        {
            ++summary.totalMature24hPosts;
            allMature24hScores.append(bestMature24hScore);
            allMature24hViews.append(bestMature24hViews);
            if (bestPubUtc.isValid())
            {
                timedMaturePosts.append(TimedMaturePost{bestPubUtc, bestMature24hViews, bestForYouPct});
            }
        }

        const QString videoGenId = dna.value(QStringLiteral("videoGeneratorId")).toString().trimmed();
        if (!videoGenId.isEmpty())
        {
            auto &ga = genMap[videoGenId];
            ga.scores.append(bestNormScore);
            ga.viewsSum += double(bestViews);
            ga.bestViews = qMax(ga.bestViews, bestViews);
            if (bestFollows > 0) ga.totalFollows += bestFollows;
            if (bestFemalePct >= 0.0)
            {
                ga.femalePctSum += bestFemalePct;
                ++ga.femalePctCount;
            }
            if (bestAvgWatchSec >= 0.0)
            {
                ga.watchSecSum += bestAvgWatchSec;
                ++ga.watchSecCount;
            }
            if (bestFullWatchPct >= 0.0)
            {
                ga.fullWatchPctSum += bestFullWatchPct;
                ++ga.fullWatchPctCount;
            }
            if (bestForYouPct >= 0.0)
            {
                ga.forYouPctSum += bestForYouPct;
                ++ga.forYouPctCount;
            }
        }

        const QString strategyCardId = dna.value(QStringLiteral("strategyCardId")).toString().trimmed();
        if (!strategyCardId.isEmpty())
        {
            auto &sca = cardMap[strategyCardId];
            sca.scores.append(bestNormScore);
            sca.viewsSum += double(bestViews);
            sca.saveRateSum += saveRatePct;
            sca.bestViews = qMax(sca.bestViews, bestViews);
            if (bestFollows > 0) sca.totalFollows += bestFollows;
            if (bestFemalePct >= 0.0)
            {
                sca.femalePctSum += bestFemalePct;
                ++sca.femalePctCount;
            }
            if (bestFullWatchPct >= 0.0)
            {
                sca.fullWatchPctSum += bestFullWatchPct;
                ++sca.fullWatchPctCount;
            }
        }

        const QString productTitle = dna.value(QStringLiteral("productTitle")).toString();
        const QString explicitCat = dna.value(QStringLiteral("productCategory")).toString();
        const QString catKey = inferProductCategory(productTitle, explicitCat);
        auto &ca = catMap[catKey];
        ca.scores.append(bestNormScore);
        ca.viewsSum += double(bestViews);
        ca.saveRateSum += saveRatePct;
        ca.bestViews = qMax(ca.bestViews, bestViews);
        if (bestFollows > 0) ca.totalFollows += bestFollows;
        if (bestFemalePct >= 0.0)
        {
            ca.femalePctSum += bestFemalePct;
            ++ca.femalePctCount;
        }
        ca.scoresByStrat[strategy].append(bestNormScore);
        if (!refUrl.isEmpty())
        {
            ca.scoresByRef[refUrl].append(bestNormScore);
        }

        const QString hookStr = dna.value(QStringLiteral("hook")).toString().trimmed();
        const QString compAxis = dna.value(QStringLiteral("comparisonAxis")).toString().trimmed();
        const QString compPair = dna.value(QStringLiteral("comparisonPair")).toString().trimmed();
        const QString pairKey = extractComparisonPairKey(hookStr, compAxis, compPair);
        if (!pairKey.isEmpty())
        {
            auto &pa = pairMap[pairKey];
            if (pa.axis.isEmpty())
            {
                pa.axis = compAxis.isEmpty() ? QStringLiteral("style_debate") : compAxis;
            }
            if (bestViews >= pa.bestViews && !hookStr.isEmpty())
            {
                pa.sampleHook = hookStr;
            }
            pa.scores.append(bestNormScore);
            pa.viewsSum += double(bestViews);
            pa.saveRateSum += saveRatePct;
            pa.commentsSum += double(bestComments);
            pa.bestViews = qMax(pa.bestViews, bestViews);
            if (bestFollows > 0) pa.totalFollows += bestFollows;
            if (bestFemalePct >= 0.0)
            {
                pa.femalePctSum += bestFemalePct;
                ++pa.femalePctCount;
            }
        }

        auto &sa = stratMap[strategy];
        sa.scores.append(bestNormScore);
        sa.postEntries.append(StratPostEntry{
            rec->shortCode.trimmed().toUpper(),
            bestNormScore,
            bestViews,
            bestMature24hScore >= 0.0,
            bestMature24hScore,
            bestMature24hViews,
            productId
        });
        sa.viewsSum += double(bestViews);
        sa.engPctSum += engPct;
        sa.bestViews = qMax(sa.bestViews, bestViews);
        if (bestFollows > 0) sa.totalFollows += bestFollows;
        if (bestFemalePct >= 0.0)
        {
            sa.femalePctSum += bestFemalePct;
            ++sa.femalePctCount;
        }
        if (bestAvgWatchSec >= 0.0)
        {
            sa.watchSecSum += bestAvgWatchSec;
            ++sa.watchSecCount;
        }
        if (bestFullWatchPct >= 0.0)
        {
            sa.fullWatchPctSum += bestFullWatchPct;
            ++sa.fullWatchPctCount;
        }
        if (bestForYouPct >= 0.0)
        {
            sa.forYouPctSum += bestForYouPct;
            ++sa.forYouPctCount;
        }

        if (!refId.isEmpty())
        {
            QString refOrigin = dna.value(QStringLiteral("referenceOrigin")).toString().trimmed().toLower();
            if (refOrigin != QLatin1String("ai") && refOrigin != QLatin1String("human"))
            {
                const QJsonObject ctxRef = resCtx.value(QStringLiteral("reference")).toObject();
                if (ctxRef.value(QStringLiteral("pickedBy")).toString() == QLatin1String("ai")
                    || ctxRef.value(QStringLiteral("status")).toString() == QLatin1String("ai_approved"))
                {
                    refOrigin = QStringLiteral("ai");
                }
                else
                {
                    refOrigin = storeOriginByRefId.value(refId, QStringLiteral("human"));
                }
            }

            auto &ra = refMap[refId];
            if (ra.referenceUrl.isEmpty() && !refUrl.isEmpty())
            {
                ra.referenceUrl = refUrl;
            }
            if (ra.referenceOrigin.isEmpty())
            {
                ra.referenceOrigin = refOrigin;
            }
            ra.allScores.append(bestNormScore);
            ra.postEntries.append(RefPostEntry{bestNormScore, productId});
            if (!productId.isEmpty())
            {
                ra.allProducts.insert(productId);
            }
            ra.scoresByMethod[strategy].append(bestNormScore);
            ra.viewsSum += double(bestViews);
            ra.bestViews = qMax(ra.bestViews, bestViews);
            if (bestFollows > 0) ra.totalFollows += bestFollows;
            if (bestFemalePct >= 0.0)
            {
                ra.femalePctSum += bestFemalePct;
                ++ra.femalePctCount;
            }

            OriginPostAccum &oa = (refOrigin == QLatin1String("ai")) ? aiAccum : humanAccum;
            oa.scores.append(bestNormScore);
            oa.viewsSum += double(bestViews);
            oa.bestViews = qMax(oa.bestViews, bestViews);
        }
    }

    if (!storyObservations.isEmpty())
    {
        QSaveFile file(WorkingDirectoryManager::instance()->workingDir().filePath("story_performance.json"));
        if (file.open(QIODevice::WriteOnly))
        {
            file.write(QJsonDocument(QJsonObject{{"observations", storyObservations}}).toJson());
            file.commit();
        }
    }
    if (accountFemalePctCount > 0)
    {
        summary.accountAvgFemalePercent = accountFemalePctSum / double(accountFemalePctCount);
    }
    if (accountWatchSecCount > 0)
    {
        summary.accountAvgWatchSeconds = accountWatchSecSum / double(accountWatchSecCount);
    }
    if (accountFullWatchCount > 0)
    {
        summary.accountAvgFullWatchPercent = accountFullWatchSum / double(accountFullWatchCount);
    }
    if (accountForYouCount > 0)
    {
        summary.accountAvgForYouPercent = accountForYouSum / double(accountForYouCount);
    }

    summary.accountMedianScore = medianOfDoubles(allAccountScores);
    double scoreSum = 0.0;
    for (double sc : allAccountScores)
    {
        scoreSum += sc;
    }
    summary.accountMeanScore = allAccountScores.isEmpty()
        ? 0.0
        : (scoreSum / double(allAccountScores.size()));
    if (allAccountScores.size() >= 2)
    {
        // Using max(median, 0.55 * mean) prevents 2 low-view flops + 1 viral hit from
        // lowering the median to the flop level: the hit is recognized from its 1st post,
        // and both flops are properly counted as low performers.
        summary.benchmarkScore = qMax(summary.accountMedianScore, summary.accountMeanScore * 0.55);
    }
    else if (allAccountScores.size() == 1)
    {
        summary.benchmarkScore = 0.045; // ~100 views per 1,000 followers baseline when n=1
    }

    if (!allMature24hScores.isEmpty())
    {
        double mScoreSum = 0.0;
        for (double ms : allMature24hScores)
        {
            mScoreSum += ms;
        }
        summary.accountMature24hMeanScore = mScoreSum / double(allMature24hScores.size());

        double mViewsSum = 0.0;
        for (qint64 mv : allMature24hViews)
        {
            mViewsSum += double(mv);
        }
        summary.accountMature24hMeanViews = mViewsSum / double(allMature24hViews.size());

        QList<double> sortedMatureScores = allMature24hScores;
        std::sort(sortedMatureScores.begin(), sortedMatureScores.end(), std::greater<double>());
        const int top10K = qMax(1, int(std::ceil(0.10 * double(sortedMatureScores.size()))));
        summary.accountTop10PctScoreThreshold = sortedMatureScores[qMin<int>(top10K - 1, sortedMatureScores.size() - 1)];

        QList<qint64> sortedMatureViews = allMature24hViews;
        std::sort(sortedMatureViews.begin(), sortedMatureViews.end(), std::greater<qint64>());
        const int top10KV = qMax(1, int(std::ceil(0.10 * double(sortedMatureViews.size()))));
        summary.accountTop10PctViewsThreshold = sortedMatureViews[qMin<int>(top10KV - 1, sortedMatureViews.size() - 1)];
    }

    double accountAllMeanViews = 0.0;
    if (!allAccountViews.isEmpty())
    {
        double vSum = 0.0;
        for (qint64 v : allAccountViews) vSum += double(v);
        accountAllMeanViews = vSum / double(allAccountViews.size());
    }
    double fallbackTop10Score = 0.0;
    qint64 fallbackTop10Views = 0;
    if (!allAccountScores.isEmpty())
    {
        QList<double> sortedAllScores = allAccountScores;
        std::sort(sortedAllScores.begin(), sortedAllScores.end(), std::greater<double>());
        const int kAll = qMax(1, int(std::ceil(0.10 * double(sortedAllScores.size()))));
        fallbackTop10Score = sortedAllScores[qMin<int>(kAll - 1, sortedAllScores.size() - 1)];

        QList<qint64> sortedAllViews = allAccountViews;
        std::sort(sortedAllViews.begin(), sortedAllViews.end(), std::greater<qint64>());
        fallbackTop10Views = sortedAllViews[qMin<int>(kAll - 1, sortedAllViews.size() - 1)];
    }

    bool anyEstablishedStrategy = false;
    for (auto it = generatedByStrategy.cbegin(); it != generatedByStrategy.cend(); ++it)
    {
        const StrategyExperimentState stState = strategyStates.value(it.key());
        if (stState.archived)
        {
            continue;
        }
        const auto *m = InspirationAdaptationMethod::all().value(it.key(), nullptr);
        const int target = m ? m->calibrationTargetCount() : 8;
        const int roundGen = qMax(0, it.value() - qMax(0, stState.baselineGeneratedCount));
        if (target > 0 && roundGen >= target)
        {
            anyEstablishedStrategy = true;
            break;
        }
    }

    QSet<QString> allStratIds;
    for (auto it = stratMap.cbegin(); it != stratMap.cend(); ++it)
    {
        allStratIds.insert(it.key());
    }
    for (auto it = strategyStates.cbegin(); it != strategyStates.cend(); ++it)
    {
        if (it.value().archived)
        {
            allStratIds.insert(it.key());
        }
    }

    for (const QString &sid : allStratIds)
    {
        const auto sa = stratMap.value(sid);
        const StrategyExperimentState stState = strategyStates.value(sid);
        if (sa.scores.isEmpty() && !stState.archived)
        {
            continue;
        }
        AdaptationStrategyStats st;
        st.strategyId = sid;
        st.count = sa.scores.size();
        st.generatedCount = qMax(st.count, generatedByStrategy.value(st.strategyId, 0));
        st.testRound = qMax(1, stState.testRound);
        st.roundGeneratedCount = qMax(0, st.generatedCount - qMax(0, stState.baselineGeneratedCount));
        st.isArchived = stState.archived;
        st.archiveReason = stState.archiveReason;
        st.archivedAtUtc = stState.archivedAtUtc;
        if (const auto *m = InspirationAdaptationMethod::all().value(st.strategyId, nullptr))
        {
            st.calibrationTarget = m->calibrationTargetCount();
        }
        QSet<QString> priorCodes;
        for (const QString &pc : stState.priorShortCodes)
        {
            if (!pc.trimmed().isEmpty())
            {
                priorCodes.insert(pc.trimmed().toUpper());
            }
        }

        const bool useMaturePool = (summary.totalMature24hPosts > 0);
        const double effMeanScore = (summary.totalMature24hPosts > 0 && summary.totalMature24hPosts >= st.count)
            ? summary.accountMature24hMeanScore
            : summary.accountMeanScore;
        const double effMeanViews = (summary.totalMature24hPosts > 0 && summary.totalMature24hPosts >= st.count)
            ? summary.accountMature24hMeanViews
            : accountAllMeanViews;
        const double effTop10Score = (useMaturePool && summary.totalMature24hPosts >= st.count)
            ? summary.accountTop10PctScoreThreshold
            : fallbackTop10Score;
        const qint64 effTop10Views = (useMaturePool && summary.totalMature24hPosts >= st.count)
            ? summary.accountTop10PctViewsThreshold
            : fallbackTop10Views;

        QSet<QString> failedProds;
        double matureScoreSum = 0.0;
        double matureViewsSum = 0.0;
        for (const auto &pe : sa.postEntries)
        {
            if (priorCodes.contains(pe.shortCode))
            {
                continue; // Belongs to an earlier archived round before "Put in test again"
            }
            ++st.roundCount;
            if (pe.score > 0.0 && pe.score >= summary.benchmarkScore)
            {
                ++st.winCount;
            }
            else
            {
                ++st.lowPerformerCount;
                if (!pe.productKey.isEmpty())
                {
                    failedProds.insert(pe.productKey);
                }
            }
            if (pe.isMature24h && pe.matureScore >= 0.0)
            {
                ++st.mature24hCount;
                matureScoreSum += pe.matureScore;
                matureViewsSum += double(pe.matureViews);
                st.matureBestViews = qMax(st.matureBestViews, pe.matureViews);
                const bool scoreTop10 = (effTop10Score > 0.0
                                         && pe.matureScore >= effTop10Score
                                         && pe.matureScore > effMeanScore);
                const bool viewsTop10 = (effTop10Views > 0
                                         && pe.matureViews >= effTop10Views
                                         && double(pe.matureViews) > effMeanViews);
                if (scoreTop10 || viewsTop10)
                {
                    ++st.matureTop10HitCount;
                }
            }
        }
        st.failedProductCount = failedProds.size();
        if (st.mature24hCount > 0)
        {
            st.matureMeanScore = matureScoreSum / double(st.mature24hCount);
            st.matureAvgViews = matureViewsSum / double(st.mature24hCount);
        }
        const double baselineMeanForArchive = (summary.totalMature24hPosts > st.mature24hCount)
            ? summary.accountMature24hMeanScore
            : summary.accountMeanScore;
        st.isEarlyStopped = (!st.isArchived
                             && st.lowPerformerCount >= 4
                             && st.failedProductCount >= 2
                             && st.winCount == 0);
        st.isAutoArchiveCandidate = (!st.isArchived
                                     && st.calibrationTarget > 0
                                     && st.mature24hCount >= st.calibrationTarget
                                     && baselineMeanForArchive > 0.0
                                     && st.matureMeanScore < baselineMeanForArchive
                                     && st.matureTop10HitCount == 0);
        st.inCalibration = (!st.isArchived
                            && !st.isEarlyStopped
                            && st.calibrationTarget > 0
                            && st.roundGeneratedCount < st.calibrationTarget);
        st.medianScore = sa.scores.isEmpty() ? 0.0 : medianOfDoubles(sa.scores);
        st.avgViews = st.count > 0 ? (sa.viewsSum / double(st.count)) : 0.0;
        st.avgEngagementPct = st.count > 0 ? (sa.engPctSum / double(st.count)) : 0.0;
        st.bestViews = sa.bestViews;
        st.totalFollows = sa.totalFollows;
        st.femaleMeasuredCount = sa.femalePctCount;
        st.avgFemalePercent = sa.femalePctCount > 0 ? (sa.femalePctSum / double(sa.femalePctCount)) : -1.0;
        st.avgWatchSeconds = sa.watchSecCount > 0 ? (sa.watchSecSum / double(sa.watchSecCount)) : -1.0;
        st.avgFullWatchPercent = sa.fullWatchPctCount > 0 ? (sa.fullWatchPctSum / double(sa.fullWatchPctCount)) : -1.0;
        st.avgForYouPercent = sa.forYouPctCount > 0 ? (sa.forYouPctSum / double(sa.forYouPctCount)) : -1.0;
        if (st.isArchived)
        {
            summary.archivedStrategies.append(st.strategyId);
        }
        else if (st.isEarlyStopped)
        {
            summary.earlyStoppedStrategies.append(st.strategyId);
        }
        summary.strategyBreakdown.append(st);
    }
    std::sort(summary.strategyBreakdown.begin(), summary.strategyBreakdown.end(),
              [](const AdaptationStrategyStats &a, const AdaptationStrategyStats &b) {
                  if (a.isArchived != b.isArchived)
                  {
                      return !a.isArchived;
                  }
                  if (a.isEarlyStopped != b.isEarlyStopped)
                  {
                      return !a.isEarlyStopped;
                  }
                  if (a.medianScore != b.medianScore)
                  {
                      return a.medianScore > b.medianScore;
                  }
                  return a.avgViews > b.avgViews;
              });

    int activeStrategyCount = 0;
    for (const auto &s : summary.strategyBreakdown)
    {
        if (!s.isArchived && !s.isEarlyStopped && s.count > 0)
        {
            ++activeStrategyCount;
        }
    }
    if (activeStrategyCount >= 2
        && summary.strategyBreakdown.size() >= 2
        && !summary.strategyBreakdown[0].isArchived
        && !summary.strategyBreakdown[0].isEarlyStopped
        && summary.strategyBreakdown[0].count >= 2
        && summary.strategyBreakdown[0].medianScore >= summary.strategyBreakdown[1].medianScore * 1.15)
    {
        summary.winningStrategy = summary.strategyBreakdown[0].strategyId;
    }

    // Populate calibratingStrategies for any registered method still below calibrationTargetCount()
    // in its current test round when at least one established strategy or leader already exists.
    if (anyEstablishedStrategy || !summary.winningStrategy.isEmpty())
    {
        const auto &allMethods = InspirationAdaptationMethod::all();
        for (auto mit = allMethods.cbegin(); mit != allMethods.cend(); ++mit)
        {
            const auto *m = mit.value();
            if (!m
                || summary.earlyStoppedStrategies.contains(m->id())
                || summary.archivedStrategies.contains(m->id()))
            {
                continue;
            }
            const int target = m->calibrationTargetCount();
            const StrategyExperimentState stState = strategyStates.value(m->id());
            const int roundGen = qMax(0, generatedByStrategy.value(m->id(), 0) - qMax(0, stState.baselineGeneratedCount));
            if (target > 0 && roundGen < target)
            {
                summary.calibratingStrategies.append(m->id());
            }
        }
        summary.calibratingStrategies.sort();
    }
    summary.earlyStoppedStrategies.sort();
    summary.archivedStrategies.sort();

    for (auto it = refMap.cbegin(); it != refMap.cend(); ++it)
    {
        const auto &ra = it.value();
        if (ra.allScores.isEmpty()) continue;
        ReferencePerformance rp;
        rp.referenceId = it.key();
        rp.referenceUrl = ra.referenceUrl;
        rp.referenceOrigin = ra.referenceOrigin.isEmpty() ? QStringLiteral("human") : ra.referenceOrigin;
        rp.publishedCount = ra.allScores.size();
        rp.distinctProductCount = ra.allProducts.size();
        QSet<QString> failedProds;
        for (const auto &pe : ra.postEntries)
        {
            if (pe.score > 0.0 && pe.score >= summary.benchmarkScore)
            {
                ++rp.successCount;
            }
            else
            {
                ++rp.lowPerformerCount;
                if (!pe.productKey.isEmpty())
                {
                    failedProds.insert(pe.productKey);
                }
            }
        }
        rp.failedProductCount = failedProds.size();
        rp.failedProductIds = failedProds.values();
        rp.failedProductIds.sort();
        rp.medianScore = medianOfDoubles(ra.allScores);
        rp.avgViews = ra.viewsSum / double(rp.publishedCount);
        rp.bestViews = ra.bestViews;
        rp.totalFollows = ra.totalFollows;
        rp.femaleMeasuredCount = ra.femalePctCount;
        rp.avgFemalePercent = ra.femalePctCount > 0 ? (ra.femalePctSum / double(ra.femalePctCount)) : -1.0;
        const QList<double> swapList = ra.scoresByMethod.value(QStringLiteral("reference_swap"));
        rp.swapCount = swapList.size();
        rp.swapMedianScore = swapList.isEmpty() ? -1.0 : medianOfDoubles(swapList);

        QList<double> nonSwapScores;
        double topModeScore = -1.0;
        for (auto mit = ra.scoresByMethod.cbegin(); mit != ra.scoresByMethod.cend(); ++mit)
        {
            if (mit.value().isEmpty())
            {
                continue;
            }
            const double med = medianOfDoubles(mit.value());
            if (med > topModeScore)
            {
                topModeScore = med;
                rp.bestStrategy = mit.key();
            }
            if (mit.key() != QLatin1String("reference_swap"))
            {
                nonSwapScores.append(mit.value());
            }
        }
        rp.variantCount = nonSwapScores.size();
        rp.variantMedianScore = nonSwapScores.isEmpty() ? -1.0 : medianOfDoubles(nonSwapScores);
        const bool maleSkewedRef = (rp.femaleMeasuredCount >= 2
                                    && rp.avgFemalePercent >= 0.0
                                    && rp.avgFemalePercent < 40.0);
        rp.isMaleSkewedDiscard = (rp.femaleMeasuredCount >= 3
                                  && rp.avgFemalePercent >= 0.0
                                  && rp.avgFemalePercent < 35.0
                                  && (rp.distinctProductCount >= 2 || rp.totalFollows < 2));
        // Never auto-discard a proven >1000-view non-male-skewed background start purely
        // because later posts fell below a follower-inflated benchmark.
        rp.isAutoDiscardCandidate = rp.isMaleSkewedDiscard
            || (rp.bestViews <= 1000
                && rp.lowPerformerCount >= 4
                && rp.distinctProductCount >= 2
                && rp.failedProductCount >= 2
                && rp.lowPerformerCount > rp.successCount);
        rp.isRetired = rp.isAutoDiscardCandidate;
        rp.isWinner = (!rp.isRetired && !maleSkewedRef && rp.successCount >= 1
                       && rp.medianScore > 0.0 && rp.medianScore >= summary.benchmarkScore);
        summary.references.append(rp);
    }
    std::sort(summary.references.begin(), summary.references.end(),
              [](const ReferencePerformance &a, const ReferencePerformance &b) {
                  if (a.medianScore != b.medianScore)
                  {
                      return a.medianScore > b.medianScore;
                  }
                  return a.bestViews > b.bestViews;
              });

    const auto finalizeOriginLeague = [&](const QString &originTag, const OriginPostAccum &acc) {
        OriginLeagueStats st;
        st.origin = originTag;
        st.postCount = acc.scores.size();
        if (st.postCount <= 0)
        {
            return st;
        }
        for (double sc : acc.scores)
        {
            if (sc > 0.0 && sc >= summary.benchmarkScore)
            {
                ++st.winCount;
            }
            else
            {
                ++st.lowPerformerCount;
            }
        }
        st.winRatePct = 100.0 * double(st.winCount) / double(st.postCount);
        st.medianScore = medianOfDoubles(acc.scores);
        st.avgViews = acc.viewsSum / double(st.postCount);
        st.bestViews = acc.bestViews;
        return st;
    };
    summary.humanOriginStats = finalizeOriginLeague(QStringLiteral("human"), humanAccum);
    summary.aiOriginStats = finalizeOriginLeague(QStringLiteral("ai"), aiAccum);

    summary.recommendedAiSharePct = 50;
    if (summary.humanOriginStats.postCount >= ReferenceExperimentSummary::kMinPostsPerSideForAutoScale
        && summary.aiOriginStats.postCount >= ReferenceExperimentSummary::kMinPostsPerSideForAutoScale)
    {
        const double hStrength = qMax(0.001, summary.humanOriginStats.medianScore)
            * (0.70 + 0.60 * (summary.humanOriginStats.winRatePct / 100.0));
        const double aStrength = qMax(0.001, summary.aiOriginStats.medianScore)
            * (0.70 + 0.60 * (summary.aiOriginStats.winRatePct / 100.0));
        const double denom = (aStrength * aStrength) + (hStrength * hStrength);
        if (denom > 0.0)
        {
            const double rawPct = 100.0 * (aStrength * aStrength) / denom;
            summary.recommendedAiSharePct = qBound(20, qRound(rawPct), 80);
        }
    }

    // Finalize per-category Save-First breakdown
    for (auto it = catMap.cbegin(); it != catMap.cend(); ++it)
    {
        const auto &ca = it.value();
        if (ca.scores.isEmpty()) continue;
        CategoryPerformance cp;
        cp.category = it.key();
        cp.postCount = ca.scores.size();
        for (double sc : ca.scores)
        {
            if (sc > 0.0 && sc >= summary.benchmarkScore) ++cp.winCount;
        }
        cp.medianScore = medianOfDoubles(ca.scores);
        cp.avgViews = ca.viewsSum / double(cp.postCount);
        cp.avgSaveRatePct = ca.saveRateSum / double(cp.postCount);
        cp.bestViews = ca.bestViews;
        cp.totalFollows = ca.totalFollows;
        cp.avgFemalePercent = ca.femalePctCount > 0 ? (ca.femalePctSum / double(ca.femalePctCount)) : -1.0;
        double bestStratMed = -1.0;
        for (auto sit = ca.scoresByStrat.cbegin(); sit != ca.scoresByStrat.cend(); ++sit)
        {
            const double med = medianOfDoubles(sit.value());
            if (med > bestStratMed)
            {
                bestStratMed = med;
                cp.topStrategy = sit.key();
            }
        }
        double bestRefMed = -1.0;
        for (auto rit = ca.scoresByRef.cbegin(); rit != ca.scoresByRef.cend(); ++rit)
        {
            const double med = medianOfDoubles(rit.value());
            if (med > bestRefMed)
            {
                bestRefMed = med;
                cp.topReferenceUrl = rit.key();
            }
        }
        summary.categoryBreakdown.append(cp);
    }
    std::sort(summary.categoryBreakdown.begin(), summary.categoryBreakdown.end(),
              [](const CategoryPerformance &a, const CategoryPerformance &b) {
                  if (a.medianScore != b.medianScore) return a.medianScore > b.medianScore;
                  return a.avgViews > b.avgViews;
              });

    // Finalize per comparison-pair / debate-axis breakdown
    for (auto it = pairMap.cbegin(); it != pairMap.cend(); ++it)
    {
        const auto &pa = it.value();
        if (pa.scores.isEmpty()) continue;
        ComparisonPairStats cps;
        cps.pairKey = it.key();
        cps.axis = pa.axis;
        cps.sampleHook = pa.sampleHook;
        cps.postCount = pa.scores.size();
        for (double sc : pa.scores)
        {
            if (sc > 0.0 && sc >= summary.benchmarkScore) ++cps.winCount;
        }
        cps.medianScore = medianOfDoubles(pa.scores);
        cps.avgViews = pa.viewsSum / double(cps.postCount);
        cps.avgSaveRatePct = pa.saveRateSum / double(cps.postCount);
        cps.avgComments = pa.commentsSum / double(cps.postCount);
        cps.bestViews = pa.bestViews;
        cps.totalFollows = pa.totalFollows;
        cps.avgFemalePercent = pa.femalePctCount > 0 ? (pa.femalePctSum / double(pa.femalePctCount)) : -1.0;
        summary.comparisonPairBreakdown.append(cps);
    }
    std::sort(summary.comparisonPairBreakdown.begin(), summary.comparisonPairBreakdown.end(),
              [](const ComparisonPairStats &a, const ComparisonPairStats &b) {
                  if (a.medianScore != b.medianScore) return a.medianScore > b.medianScore;
                  return a.avgSaveRatePct > b.avgSaveRatePct;
              });

    // Finalize per video-generator (e.g. Google Flow vs Gemini) breakdown
    for (auto it = genMap.cbegin(); it != genMap.cend(); ++it)
    {
        const auto &ga = it.value();
        if (ga.scores.isEmpty()) continue;
        GeneratorPerformance gp;
        gp.generatorId = it.key();
        gp.postCount = ga.scores.size();
        for (double sc : ga.scores)
        {
            if (sc > 0.0 && sc >= summary.benchmarkScore) ++gp.winCount;
        }
        gp.medianScore = medianOfDoubles(ga.scores);
        gp.avgViews = ga.viewsSum / double(gp.postCount);
        gp.bestViews = ga.bestViews;
        gp.totalFollows = ga.totalFollows;
        gp.femaleMeasuredCount = ga.femalePctCount;
        gp.avgFemalePercent = ga.femalePctCount > 0 ? (ga.femalePctSum / double(ga.femalePctCount)) : -1.0;
        gp.avgWatchSeconds = ga.watchSecCount > 0 ? (ga.watchSecSum / double(ga.watchSecCount)) : -1.0;
        gp.avgFullWatchPercent = ga.fullWatchPctCount > 0 ? (ga.fullWatchPctSum / double(ga.fullWatchPctCount)) : -1.0;
        gp.avgForYouPercent = ga.forYouPctCount > 0 ? (ga.forYouPctSum / double(ga.forYouPctCount)) : -1.0;
        summary.generatorBreakdown.append(gp);
    }
    std::sort(summary.generatorBreakdown.begin(), summary.generatorBreakdown.end(),
              [](const GeneratorPerformance &a, const GeneratorPerformance &b) {
                  if (a.medianScore != b.medianScore) return a.medianScore > b.medianScore;
                  return a.avgViews > b.avgViews;
              });

    // Finalize per StrategyEvolution Strategy Card breakdown (exact per-card tracking & fast-kill)
    for (auto it = cardMap.cbegin(); it != cardMap.cend(); ++it)
    {
        const auto &sca = it.value();
        if (sca.scores.isEmpty()) continue;
        StrategyCardPerformance scp;
        scp.cardId = it.key();
        scp.postCount = sca.scores.size();
        for (double sc : sca.scores)
        {
            if (sc > 0.0 && sc >= summary.benchmarkScore) ++scp.winCount;
        }
        scp.medianScore = medianOfDoubles(sca.scores);
        scp.avgViews = sca.viewsSum / double(scp.postCount);
        scp.avgSaveRatePct = sca.saveRateSum / double(scp.postCount);
        scp.bestViews = sca.bestViews;
        scp.totalFollows = sca.totalFollows;
        scp.femaleMeasuredCount = sca.femalePctCount;
        scp.avgFemalePercent = sca.femalePctCount > 0 ? (sca.femalePctSum / double(sca.femalePctCount)) : -1.0;
        scp.avgFullWatchPercent = sca.fullWatchPctCount > 0 ? (sca.fullWatchPctSum / double(sca.fullWatchPctCount)) : -1.0;
        summary.strategyCardBreakdown.append(scp);
    }
    std::sort(summary.strategyCardBreakdown.begin(), summary.strategyCardBreakdown.end(),
              [](const StrategyCardPerformance &a, const StrategyCardPerformance &b) {
                  if (a.medianScore != b.medianScore) return a.medianScore > b.medianScore;
                  return a.avgViews > b.avgViews;
              });

    // Rolling reach-drop health check: compare trailing 6 mature (>=24h) posts against earlier mature baseline.
    std::sort(timedMaturePosts.begin(), timedMaturePosts.end(),
              [](const TimedMaturePost &a, const TimedMaturePost &b) {
                  return a.pubUtc < b.pubUtc;
              });
    constexpr int kRecentWindow = 6;
    if (timedMaturePosts.size() >= kRecentWindow * 2)
    {
        const int n = timedMaturePosts.size();
        double recentSum = 0.0;
        double recentFypSum = 0.0;
        int recentFypCnt = 0;
        for (int i = n - kRecentWindow; i < n; ++i)
        {
            recentSum += double(timedMaturePosts[i].views);
            if (timedMaturePosts[i].forYouPct >= 0.0)
            {
                recentFypSum += timedMaturePosts[i].forYouPct;
                ++recentFypCnt;
            }
        }
        double baseSum = 0.0;
        double baseFypSum = 0.0;
        int baseFypCnt = 0;
        const int baseCount = n - kRecentWindow;
        for (int i = 0; i < baseCount; ++i)
        {
            baseSum += double(timedMaturePosts[i].views);
            if (timedMaturePosts[i].forYouPct >= 0.0)
            {
                baseFypSum += timedMaturePosts[i].forYouPct;
                ++baseFypCnt;
            }
        }
        summary.reachHealth.recentSampleCount = kRecentWindow;
        summary.reachHealth.baselineSampleCount = baseCount;
        summary.reachHealth.recentAvgViews = recentSum / double(kRecentWindow);
        summary.reachHealth.baselineAvgViews = baseSum / double(baseCount);
        if (recentFypCnt > 0)
        {
            summary.reachHealth.recentAvgForYouPercent = recentFypSum / double(recentFypCnt);
        }
        if (baseFypCnt > 0)
        {
            summary.reachHealth.baselineAvgForYouPercent = baseFypSum / double(baseFypCnt);
        }
        if (summary.reachHealth.baselineAvgViews > 0.0)
        {
            summary.reachHealth.reachRatioPct =
                100.0 * summary.reachHealth.recentAvgViews / summary.reachHealth.baselineAvgViews;
            if (summary.reachHealth.reachRatioPct < 55.0)
            {
                summary.reachHealth.isReachDropDetected = true;
                summary.reachHealth.recommendedCooldownDays = 3;
                summary.reachHealth.recoveryRateFactor = 0.50;
            }
        }
    }

    return summary;
}

int SocialStatistics::applyAutoDiscardFromExperiment(
    ResearchStore *researchStore,
    const ReferenceExperimentSummary &summary)
{
    if (!researchStore || summary.references.isEmpty())
    {
        return 0;
    }
    QHash<QString, QString> reasonsByRefId;
    for (const auto &rp : summary.references)
    {
        if (!rp.isAutoDiscardCandidate || rp.referenceId.isEmpty())
        {
            continue;
        }
        const QString reason = rp.isMaleSkewedDiscard
            ? QObject::tr("Auto-discarded on statistics sync: male-skewed audience (%1% women across %2 measured post(s), +%3 follows).")
                  .arg(QString::number(rp.avgFemalePercent, 'f', 0))
                  .arg(rp.femaleMeasuredCount)
                  .arg(rp.totalFollows)
            : QObject::tr("Auto-discarded on statistics sync: %1 low-performing post(s) across %2 distinct product(s) "
                          "(avg %3 views, %4 win(s) out of %5 post(s)).")
                  .arg(rp.lowPerformerCount)
                  .arg(rp.distinctProductCount)
                  .arg(qRound64(rp.avgViews))
                  .arg(rp.successCount)
                  .arg(rp.publishedCount);
        reasonsByRefId.insert(rp.referenceId, reason);
    }
    if (reasonsByRefId.isEmpty())
    {
        return 0;
    }
    return researchStore->autoDiscardReferences(reasonsByRefId);
}

QString SocialStatistics::statsSyncStateFilePath()
{
    return WorkingDirectoryManager::instance()->workingDir().filePath(
        QStringLiteral("social_stats_sync_state.json"));
}

QDateTime SocialStatistics::lastStatisticsRetrievalUtc(const TableVideos *fallbackVideos)
{
    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    {
        QFile sf{wd.filePath(QStringLiteral("social_stats_sync_state.json"))};
        if (sf.open(QIODevice::ReadOnly))
        {
            const QJsonObject obj = QJsonDocument::fromJson(sf.readAll()).object();
            const QDateTime dt = QDateTime::fromString(
                obj.value(QStringLiteral("lastRetrievedAt")).toString(), Qt::ISODate).toUTC();
            if (dt.isValid())
            {
                return dt;
            }
        }
    }
    {
        QFile tf{wd.filePath(QStringLiteral("account_top_posts.json"))};
        if (tf.open(QIODevice::ReadOnly))
        {
            const QJsonObject obj = QJsonDocument::fromJson(tf.readAll()).object();
            const QDateTime dt = QDateTime::fromString(
                obj.value(QStringLiteral("updatedAt")).toString(), Qt::ISODate).toUTC();
            if (dt.isValid())
            {
                return dt;
            }
        }
    }
    if (fallbackVideos)
    {
        QDateTime latestSnapUtc;
        for (int r = 0; r < fallbackVideos->rowCount(); ++r)
        {
            const auto *rec = fallbackVideos->recordAt(r);
            if (!rec)
            {
                continue;
            }
            for (const auto &pub : rec->publications)
            {
                for (const auto &snap : pub.snapshots)
                {
                    if (snap.fetchDate.isValid())
                    {
                        const QDateTime fUtc = snap.fetchDate.toUTC();
                        if (!latestSnapUtc.isValid() || fUtc > latestSnapUtc)
                        {
                            latestSnapUtc = fUtc;
                        }
                    }
                }
            }
        }
        if (latestSnapUtc.isValid())
        {
            return latestSnapUtc;
        }
    }
    return QDateTime{};
}

void SocialStatistics::recordStatisticsRetrievalCompleted(int autoDiscardedCount)
{
    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    if (!wd.exists())
    {
        return;
    }
    QSaveFile sf{statsSyncStateFilePath()};
    if (sf.open(QIODevice::WriteOnly))
    {
        sf.write(QJsonDocument{QJsonObject{
            {QStringLiteral("schemaVersion"), 1},
            {QStringLiteral("lastRetrievedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
            {QStringLiteral("autoDiscardedReferences"), autoDiscardedCount}
        }}.toJson(QJsonDocument::Indented));
        sf.commit();
    }
}

bool SocialStatistics::isStatisticsRetrievalDue(const TableAccounts *accounts,
                                                qint64 maxAgeSeconds,
                                                const TableVideos *fallbackVideos)
{
    if (!accounts || accounts->rowCount() == 0)
    {
        return false;
    }
    bool hasSupportedAccount = false;
    for (int r = 0; r < accounts->rowCount(); ++r)
    {
        const QString typeStr = accounts->data(accounts->index(r, TableAccounts::IND_TYPE)).toString().trimmed();
        const QString urlStr = accounts->data(accounts->index(r, TableAccounts::IND_URL)).toString().trimmed();
        AbstractSocialAccount *acc = resolveSocialAccount(typeStr);
        if (acc && acc->supportsAccountVideoStatistics() && !urlStr.isEmpty())
        {
            hasSupportedAccount = true;
            break;
        }
    }
    if (!hasSupportedAccount)
    {
        return false;
    }
    const QDateTime lastUtc = lastStatisticsRetrievalUtc(fallbackVideos);
    if (!lastUtc.isValid())
    {
        return true;
    }
    return lastUtc.secsTo(QDateTime::currentDateTimeUtc()) >= qMax<qint64>(60, maxAgeSeconds);
}

QCoro::Task<void> SocialStatistics::retrieveFromAccounts(TableAccounts *accounts,
                                                         TableVideos *videos,
                                                         QWidget *parentWidget,
                                                         PreferredHashtags *hashtags,
                                                         FavoriteHooks *favoriteHooks,
                                                         ResearchStore *researchStore,
                                                         bool includeAnalyticsStep,
                                                         bool allowInteractiveLogin,
                                                         const std::function<void(const QString &)> &onLog,
                                                         std::shared_ptr<bool> cancelFlag,
                                                         const QString &analyticsUrlOverride,
                                                         const std::function<void(int current, int total, const QString &stage)> &onProgress,
                                                         RetrieveSummary *outSummary)
{
    const auto emitLog = [&](const QString &msg) {
        appendRetrieveStatsLog(msg);
        if (onLog)
        {
            onLog(msg);
        }
    };
    const auto emitProgress = [&](int current, int total, const QString &stage) {
        if (onProgress)
        {
            onProgress(current, total, stage);
        }
    };
    emitLog(QStringLiteral("=== Retrieve statistics started (Step 1: Public, Step 2: Creator Analytics=%1) ===")
                .arg(includeAnalyticsStep ? QStringLiteral("on") : QStringLiteral("off")));
    emitProgress(0, 0, QObject::tr("Step 1/2: Preparing account list…"));
    struct AccountRowInfo
    {
        int row = -1;
        QString typeName;
        QString url;
        qint64 followers = -1;
    };
    QList<AccountRowInfo> accountRows;
    if (accounts)
    {
        for (int row = 0; row < accounts->rowCount(); ++row)
        {
            const QString typeName
                = accounts->data(accounts->index(row, TableAccounts::IND_TYPE)).toString().trimmed();
            const QString url
                = accounts->data(accounts->index(row, TableAccounts::IND_URL)).toString().trimmed();
            const qint64 followers
                = accounts->data(accounts->index(row, TableAccounts::IND_FOLLOWERS)).toLongLong();
            if (!url.isEmpty())
            {
                accountRows << AccountRowInfo{row, typeName, url, followers};
            }
        }
    }

    if (accountRows.isEmpty())
    {
        appendRetrieveStatsLog(QStringLiteral("No accounts registered in TableAccounts; aborting."));
        if (parentWidget)
        {
            QMessageBox::information(parentWidget, QObject::tr("No account"),
                QObject::tr("Add at least one account in the Accounts tab first."));
        }
        co_return;
    }

    QStringList knownShortCodes;
    if (videos)
    {
        for (int row = 0; row < videos->rowCount(); ++row)
        {
            if (const auto *record = videos->recordAt(row))
            {
                if (!record->shortCode.isEmpty())
                {
                    knownShortCodes << record->shortCode;
                }
            }
        }
    }
    appendRetrieveStatsLog(
        QStringLiteral("Accounts to query: %1 | Known video shortCodes in TableVideos: %2")
            .arg(accountRows.size())
            .arg(knownShortCodes.size()));

    const bool disableParentDuringRun = (parentWidget != nullptr && !onProgress && !onLog);
    if (disableParentDuringRun)
    {
        parentWidget->setEnabled(false);
    }
    QStringList unsupportedMessages;
    QStringList errors;
    QSet<QString> refreshedPostUrls;
    QHash<QString, qint64> platformFollowers;
    int totalMatchedVideos = 0;
    QHash<QString, QJsonObject> discoveredTopPostsByUrl;
    {
        const QDir wd = WorkingDirectoryManager::instance()->workingDir();
        QFile existingTop{wd.filePath(QStringLiteral("account_top_posts.json"))};
        if (existingTop.open(QIODevice::ReadOnly))
        {
            for (const QJsonValue &v : QJsonDocument::fromJson(existingTop.readAll()).object().value(QStringLiteral("posts")).toArray())
            {
                const QJsonObject po = v.toObject();
                const QString u = po.value(QStringLiteral("postUrl")).toString();
                if (!u.isEmpty())
                {
                    discoveredTopPostsByUrl.insert(u, po);
                }
            }
        }
    }
    int harvestedHashtags = 0;
    int harvestedHooks = 0;
    int supportedQueriedCount = 0;
    int supportedSucceededCount = 0;
    bool anyAnalyticsLoginRequired = false;
    bool anyAnalyticsCancelled = false;
    QHash<QString, qint64> winnerViewThresholdByAccount;
    QSet<QString> freshStep1Urls;

    for (const AccountRowInfo &entry : accountRows)
    {
        if (cancelFlag && *cancelFlag)
        {
            emitLog(QStringLiteral("Step 1 stopped by user."));
            break;
        }
        AbstractSocialAccount *account = resolveSocialAccount(entry.typeName);
        if (!account)
        {
            const QString msg = QObject::tr("%1: unknown account type \"%2\"")
                .arg(entry.url, entry.typeName);
            emitLog(QStringLiteral("ERROR: ") + msg);
            errors << msg;
            continue;
        }

        if (!account->supportsAccountVideoStatistics())
        {
            const QString msg = QObject::tr("%1 (%2): retrieving published video statistics is not supported yet.")
                .arg(account->getName(), entry.url);
            emitLog(QStringLiteral("UNSUPPORTED: ") + msg);
            unsupportedMessages << msg;
            continue;
        }

        ++supportedQueriedCount;
        emitProgress(0, 0, QObject::tr("Step 1/2: Scanning %1 profile & recent posts…").arg(account->getName()));
        emitLog(QStringLiteral("Step 1/2: Fetching public account video statistics for %1 (%2)...")
                    .arg(account->getName(), entry.url));
        const auto accountResult = co_await account->fetchAccountVideoStatistics(entry.url, knownShortCodes);
        if (accountResult.notSupported)
        {
            --supportedQueriedCount;
            const QString msg = QObject::tr("%1 (%2): %3")
                .arg(account->getName(), entry.url,
                     accountResult.errorMessage.isEmpty()
                         ? QObject::tr("retrieving published video statistics is not supported yet.")
                         : accountResult.errorMessage);
            emitLog(QStringLiteral("UNSUPPORTED: ") + msg);
            unsupportedMessages << msg;
            continue;
        }
        if (accountResult.errorMessage.isEmpty())
        {
            ++supportedSucceededCount;
        }
        emitLog(
            QStringLiteral("Step 1/2 result for %1: followers=%2, views=%3, likes=%4, posts=%5, error=\"%6\"")
                .arg(entry.url)
                .arg(accountResult.followers)
                .arg(accountResult.views)
                .arg(accountResult.likes)
                .arg(accountResult.posts.size())
                .arg(accountResult.errorMessage));

        qint64 followers = entry.followers;
        if (accountResult.followers >= 0 && accounts)
        {
            accounts->setData(accounts->index(entry.row, TableAccounts::IND_FOLLOWERS),
                              accountResult.followers);
            followers = accountResult.followers;
        }
        if (accountResult.views >= 0 && accounts)
        {
            accounts->setData(accounts->index(entry.row, TableAccounts::IND_VIEW),
                              accountResult.views);
        }
        if (accountResult.likes >= 0 && accounts)
        {
            accounts->setData(accounts->index(entry.row, TableAccounts::IND_LIKES),
                              accountResult.likes);
        }
        if (followers > 0)
        {
            platformFollowers.insert(account->getId(), followers);
        }
        if (!accountResult.errorMessage.isEmpty())
        {
            errors << QStringLiteral("%1: %2").arg(entry.url, accountResult.errorMessage);
        }
        else if (accountResult.posts.isEmpty())
        {
            const QString warnMsg = QObject::tr("%1: 0 published videos were returned (see %2 for details).")
                .arg(entry.url, primaryRetrieveStatsLogPath());
            appendRetrieveStatsLog(QStringLiteral("WARNING: ") + warnMsg);
            errors << warnMsg;
        }

        if (!videos)
        {
            appendRetrieveStatsLog(QStringLiteral("WARNING: videos model is null; cannot match posts to videos."));
            continue;
        }

        // Compute median views across this account's returned posts so we automatically
        // harvest proven winning #hashtags & opening hooks into the Inspiration bank!
        QList<qint64> accountViewList;
        for (const auto &p : accountResult.posts)
        {
            if (p.stats.views >= 0)
            {
                accountViewList << p.stats.views;
            }
        }
        std::sort(accountViewList.begin(), accountViewList.end());
        const qint64 medianAccountViews = accountViewList.isEmpty()
            ? 100
            : accountViewList[accountViewList.size() / 2];
        const qint64 winnerViewThreshold = qMax<qint64>(80, medianAccountViews);
        winnerViewThresholdByAccount.insert(entry.url, winnerViewThreshold);

        static const QRegularExpression hashtagExtractRe{QStringLiteral("(#[A-Za-z0-9_]+)")};
        static const QRegularExpression qsTagRe{QStringLiteral("^#?qs[-_]?[0-9a-z]+$"),
                                                 QRegularExpression::CaseInsensitiveOption};

        for (const auto &post : accountResult.posts)
        {
            if (!post.postUrl.isEmpty() && post.stats.views >= 0)
            {
                QString cleanText = post.caption;
                cleanText.remove(QRegularExpression{QStringLiteral("(?:#\\s*)?\\bqs[-_]?[0-9a-z]{4,}\\b"),
                                                    QRegularExpression::CaseInsensitiveOption});
                QStringList postTags;
                auto tagIt = hashtagExtractRe.globalMatch(cleanText);
                while (tagIt.hasNext())
                {
                    const QString t = tagIt.next().captured(1);
                    if (!qsTagRe.match(t).hasMatch()
                        && t.compare(QLatin1String("#milestone"), Qt::CaseInsensitive) != 0)
                    {
                        postTags << t.toLower();
                    }
                }
                QString bodyWithoutTags = cleanText;
                bodyWithoutTags.remove(hashtagExtractRe);
                bodyWithoutTags = bodyWithoutTags.simplified();

                QString openingHook;
                const int qMark = bodyWithoutTags.indexOf(QLatin1Char('?'));
                const int dotPos = bodyWithoutTags.indexOf(QStringLiteral(". "));
                const int dashPos = bodyWithoutTags.indexOf(QStringLiteral(" — "));
                int splitAt = -1;
                for (int cand : {qMark >= 0 ? qMark + 1 : -1, dotPos >= 0 ? dotPos + 1 : -1, dashPos})
                {
                    if (cand >= 14 && (splitAt < 0 || cand < splitAt))
                    {
                        splitAt = cand;
                    }
                }
                openingHook = (splitAt > 0 ? bodyWithoutTags.left(splitAt) : bodyWithoutTags.left(95)).trimmed();

                QJsonObject topEntry{
                    {QStringLiteral("platformId"), account->getId()},
                    {QStringLiteral("accountUrl"), entry.url},
                    {QStringLiteral("postUrl"), post.postUrl},
                    {QStringLiteral("shortCode"), post.shortCode},
                    {QStringLiteral("caption"), post.caption.trimmed()},
                    {QStringLiteral("hook"), openingHook},
                    {QStringLiteral("hashtags"), QJsonArray::fromStringList(postTags)},
                    {QStringLiteral("views"), post.stats.views},
                    {QStringLiteral("likes"), post.stats.likes},
                    {QStringLiteral("comments"), post.stats.comments},
                    {QStringLiteral("shares"), post.stats.shares},
                    {QStringLiteral("saves"), post.stats.saves},
                    {QStringLiteral("followers"), followers},
                    {QStringLiteral("fetchedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}
                };
                // Preserve any previously fetched Step-2 analytics metrics until Step 2 refreshes them.
                const QJsonObject prevEntry = discoveredTopPostsByUrl.value(post.postUrl);
                for (const QString &k : {QStringLiteral("follows"),
                                         QStringLiteral("femalePercent"),
                                         QStringLiteral("malePercent"),
                                         QStringLiteral("avgWatchSeconds"),
                                         QStringLiteral("avgWatchPercent"),
                                         QStringLiteral("watchTimeSeconds"),
                                         QStringLiteral("uniqueViewers"),
                                         QStringLiteral("newViewerPercent"),
                                         QStringLiteral("forYouPercent"),
                                         QStringLiteral("searchPercent")})
                {
                    if (prevEntry.contains(k))
                    {
                        topEntry.insert(k, prevEntry.value(k));
                    }
                }
                discoveredTopPostsByUrl.insert(post.postUrl, topEntry);
                freshStep1Urls.insert(post.postUrl);
            }

            const TableVideos::VideoRecord *record = matchVideoRecord(videos, post);
            if (!record)
            {
                appendRetrieveStatsLog(
                    QStringLiteral("  Post %1 (shortCode=\"%2\") did not match any video in TableVideos.")
                        .arg(post.postUrl, post.shortCode));
                continue;
            }
            const QUuid videoId = record->id;
            const QString postUrl = !post.postUrl.isEmpty()
                ? post.postUrl
                : QStringLiteral("%1#%2").arg(entry.url, record->shortCode);
            const QDateTime publishDate = post.publishDate.isValid()
                ? post.publishDate
                : (record->generatedDate.isValid()
                       ? record->generatedDate
                       : QDateTime::currentDateTimeUtc());

            appendRetrieveStatsLog(
                QStringLiteral("  Matched %1 -> %2 (properties=%3, views=%4, likes=%5, comments=%6, shares=%7, followers=%8)")
                    .arg(record->shortCode, postUrl)
                    .arg(record->propertyValueIds.size())
                    .arg(post.stats.views)
                    .arg(post.stats.likes)
                    .arg(post.stats.comments)
                    .arg(post.stats.shares)
                    .arg(followers));

            videos->addPublication(videoId, account->getId(), postUrl,
                                   publishDate, followers > 0 ? followers : -1);
            if (hasAnyVideoStat(post.stats))
            {
                videos->addSnapshot(videoId, postUrl, post.source, post.stats);
            }
            refreshedPostUrls.insert(postUrl);
            ++totalMatchedVideos;
        }
    }

    // Also refresh any already-attached publication URLs on published videos
    // that were not covered by the profile page scan above.
    if (videos)
    {
        struct ExistingTarget
        {
            QUuid videoId;
            QString platformId;
            QString postUrl;
            QDateTime publishDate;
            qint64 followersAtPublish = -1;
        };
        QList<ExistingTarget> targets;
        for (int row = 0; row < videos->rowCount(); ++row)
        {
            const TableVideos::VideoRecord *record = videos->recordAt(row);
            if (!record)
            {
                continue;
            }
            for (const TableVideos::Publication &pub : record->publications)
            {
                const bool isPostUrl = !pub.postUrl.isEmpty()
                    && !pub.postUrl.contains(QLatin1Char('#'))
                    && (pub.postUrl.contains(QLatin1String("/video/"), Qt::CaseInsensitive)
                        || pub.postUrl.contains(QLatin1String("/photo/"), Qt::CaseInsensitive)
                        || pub.postUrl.contains(QLatin1String("/pin/"), Qt::CaseInsensitive)
                        || pub.postUrl.contains(QLatin1String("/shorts/"), Qt::CaseInsensitive)
                        || pub.postUrl.contains(QLatin1String("/reel/"), Qt::CaseInsensitive)
                        || pub.postUrl.contains(QLatin1String("watch?v="), Qt::CaseInsensitive));
                if (isPostUrl && !refreshedPostUrls.contains(pub.postUrl))
                {
                    targets << ExistingTarget{record->id, pub.platformId, pub.postUrl,
                                              pub.publishDate, pub.followersAtPublish};
                    refreshedPostUrls.insert(pub.postUrl);
                }
            }
        }

        if (!targets.isEmpty() && !(cancelFlag && *cancelFlag))
        {
            emitLog(QStringLiteral("Step 1/2: Refreshing %1 additional published post URL(s) not in profile embed...")
                        .arg(targets.size()));
        }
        for (int tIdx = 0; tIdx < targets.size(); ++tIdx)
        {
            if (cancelFlag && *cancelFlag)
            {
                emitLog(QStringLiteral("Step 1/2: Refresh stopped by user at %1/%2.")
                            .arg(tIdx)
                            .arg(targets.size()));
                break;
            }
            const ExistingTarget &target = targets[tIdx];
            AbstractSocialAccount *account = resolveSocialAccount(target.platformId);
            if (!account)
            {
                continue;
            }
            const qint64 knownFollowers = platformFollowers.value(account->getId(), -1);
            if (target.followersAtPublish <= 0 && knownFollowers > 0)
            {
                videos->addPublication(target.videoId, account->getId(), target.postUrl,
                                       target.publishDate, knownFollowers);
            }
            if (!account->supportedVideoStatSources().contains(
                    AbstractSocialAccount::StatSource::PublicView))
            {
                continue;
            }
            emitProgress(
                tIdx + 1,
                targets.size(),
                QObject::tr("Step 1/2: Refreshing public post %1/%2…").arg(tIdx + 1).arg(targets.size()));
            const auto stats = co_await account->fetchVideoStatistics(
                target.postUrl, AbstractSocialAccount::StatSource::PublicView);
            if (!stats.errorMessage.isEmpty())
            {
                emitLog(QStringLiteral("Step 1/2 [%1/%2] %3 error: %4")
                            .arg(tIdx + 1)
                            .arg(targets.size())
                            .arg(target.postUrl, stats.errorMessage));
                errors << QStringLiteral("%1: %2").arg(target.postUrl, stats.errorMessage);
            }
            if (hasAnyVideoStat(stats))
            {
                videos->addSnapshot(target.videoId, target.postUrl,
                                    AbstractSocialAccount::StatSource::PublicView, stats);
                if (tIdx == 0 || tIdx + 1 == targets.size() || (tIdx + 1) % 10 == 0)
                {
                    emitLog(QStringLiteral("Step 1/2 [%1/%2] %3: views=%4, likes=%5, comments=%6, shares=%7, saves=%8")
                                .arg(tIdx + 1)
                                .arg(targets.size())
                                .arg(target.postUrl.section(QLatin1Char('/'), -1))
                                .arg(stats.views)
                                .arg(stats.likes)
                                .arg(stats.comments)
                                .arg(stats.shares)
                                .arg(stats.saves));
                }
            }
        }
    }

    // ────────────────────────────────────────────────────────────────────────
    // STEP 2: Logged-in Creator Analytics enrichment (demographics Women/Men %,
    // new followers / subscribers, avg watch time, full-watch %, For You %).
    // Runs right after Step 1 if the platform supports it and the job was not
    // cancelled; pauses cleanly in Chrome if login/verification is needed
    // (same system as auto-publish). Any Step-2 skip/cancellation preserves all
    // Step-1 public statistics already saved above.
    // ────────────────────────────────────────────────────────────────────────
    int totalAnalyticsEnriched = 0;
    if (includeAnalyticsStep && !(cancelFlag && *cancelFlag))
    {
        const auto extractHandleLower = [](const QString &url) -> QString {
            static const QRegularExpression handleRe(QStringLiteral("/@([A-Za-z0-9._-]+)"));
            const auto m = handleRe.match(url);
            return m.hasMatch() ? m.captured(1).toLower() : QString{};
        };
        const auto isConcreteUrl = [](const QString &u) {
            return !u.isEmpty()
                && !u.contains(QLatin1Char('#'))
                && (u.contains(QLatin1String("/video/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/photo/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/pin/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/shorts/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("/reel/"), Qt::CaseInsensitive)
                    || u.contains(QLatin1String("watch?v="), Qt::CaseInsensitive));
        };

        for (const AccountRowInfo &entry : accountRows)
        {
            if (cancelFlag && *cancelFlag)
            {
                break;
            }
            AbstractSocialAccount *account = resolveSocialAccount(entry.typeName);
            if (!account || !account->supportsAccountAnalyticsStatistics())
            {
                continue;
            }

            const QString accountHandle = extractHandleLower(entry.url);
            QStringList postUrlsToEnrich;
            QSet<QString> seenUrls;

            // Collect concrete published post URLs for this account from TableVideos
            if (videos)
            {
                for (int row = 0; row < videos->rowCount(); ++row)
                {
                    const auto *rec = videos->recordAt(row);
                    if (!rec)
                    {
                        continue;
                    }
                    for (const auto &pub : rec->publications)
                    {
                        if (pub.platformId.compare(account->getId(), Qt::CaseInsensitive) != 0)
                        {
                            continue;
                        }
                        if (!isConcreteUrl(pub.postUrl) || seenUrls.contains(pub.postUrl))
                        {
                            continue;
                        }
                        const QString postHandle = extractHandleLower(pub.postUrl);
                        if (!accountHandle.isEmpty() && !postHandle.isEmpty() && postHandle != accountHandle)
                        {
                            continue;
                        }
                        seenUrls.insert(pub.postUrl);
                        postUrlsToEnrich << pub.postUrl;
                    }
                }
            }
            // Also include any concrete URLs discovered in Step 1 for this account
            for (auto it = discoveredTopPostsByUrl.cbegin(); it != discoveredTopPostsByUrl.cend(); ++it)
            {
                const QJsonObject &po = it.value();
                if (po.value(QStringLiteral("platformId")).toString().compare(account->getId(), Qt::CaseInsensitive) != 0)
                {
                    continue;
                }
                const QString u = it.key();
                if (!isConcreteUrl(u) || seenUrls.contains(u))
                {
                    continue;
                }
                const QString postHandle = extractHandleLower(u);
                if (!accountHandle.isEmpty() && !postHandle.isEmpty() && postHandle != accountHandle)
                {
                    continue;
                }
                seenUrls.insert(u);
                postUrlsToEnrich << u;
            }

            if (postUrlsToEnrich.isEmpty() && analyticsUrlOverride.isEmpty())
            {
                emitLog(QStringLiteral("Step 2 (%1): no published post URLs to enrich with creator analytics.")
                            .arg(account->getName()));
                continue;
            }

            emitLog(QStringLiteral("Step 2/2 (%1): retrieving logged-in creator analytics for %2 post(s)...")
                        .arg(account->getName())
                        .arg(postUrlsToEnrich.size()));
            emitProgress(
                0,
                0,
                QObject::tr("Step 2/2: Opening %1 Creator Studio (%2 post(s))…")
                    .arg(account->getName())
                    .arg(postUrlsToEnrich.size()));

            AbstractSocialAccount::AccountAnalyticsRequest analyticsReq;
            analyticsReq.profileUrl = entry.url;
            analyticsReq.postUrls = postUrlsToEnrich;
            analyticsReq.allowInteractiveLogin = allowInteractiveLogin;
            analyticsReq.headless = !allowInteractiveLogin;
            analyticsReq.analyticsUrlOverride = analyticsUrlOverride;

            const QString accNameCopy = account->getName();
            const auto onAnalyticsLog = [&](const QString &line) {
                emitLog(line);
                if (line.contains(QLatin1String("[HUMAN-GATE]")) && line.contains(QLatin1String("PAUSED")))
                {
                    emitProgress(0, 0, QObject::tr("Step 2/2 PAUSED (%1): Complete login/verification in Chrome…").arg(accNameCopy));
                    return;
                }
                static const QRegularExpression progRe(QStringLiteral(R"(\[(\d+)/(\d+)\])"));
                const auto m = progRe.match(line);
                if (m.hasMatch())
                {
                    const int cur = m.captured(1).toInt();
                    const int tot = m.captured(2).toInt();
                    if (tot > 0)
                    {
                        emitProgress(
                            cur,
                            tot,
                            QObject::tr("Step 2/2 (%1 Studio Analytics): %2/%3 post(s)…")
                                .arg(accNameCopy)
                                .arg(cur)
                                .arg(tot));
                    }
                }
            };

            const auto analyticsRes = co_await account->fetchAccountAnalyticsStatistics(
                analyticsReq, onAnalyticsLog, cancelFlag);

            if (analyticsRes.notSupported)
            {
                continue;
            }

            int accountEnriched = 0;
            for (const auto &post : analyticsRes.posts)
            {
                if (!hasAnyVideoStat(post.stats))
                {
                    continue;
                }
                if (videos)
                {
                    if (const TableVideos::VideoRecord *record = matchVideoRecord(videos, post))
                    {
                        const QString postUrl = !post.postUrl.isEmpty()
                            ? post.postUrl
                            : QStringLiteral("%1#%2").arg(entry.url, record->shortCode);
                        const QDateTime publishDate = post.publishDate.isValid()
                            ? post.publishDate
                            : (record->generatedDate.isValid()
                                   ? record->generatedDate
                                   : QDateTime::currentDateTimeUtc());
                        const qint64 knownFollowers = platformFollowers.value(account->getId(), entry.followers);
                        videos->addPublication(record->id, account->getId(), postUrl,
                                               publishDate, knownFollowers > 0 ? knownFollowers : -1);
                        videos->addSnapshot(record->id, postUrl,
                                            AbstractSocialAccount::StatSource::Analytics, post.stats);
                        ++accountEnriched;
                    }
                }
                if (!post.postUrl.isEmpty())
                {
                    QJsonObject po = discoveredTopPostsByUrl.value(post.postUrl);
                    if (po.isEmpty())
                    {
                        po.insert(QStringLiteral("platformId"), account->getId());
                        po.insert(QStringLiteral("accountUrl"), entry.url);
                        po.insert(QStringLiteral("postUrl"), post.postUrl);
                        po.insert(QStringLiteral("shortCode"), post.shortCode);
                        po.insert(QStringLiteral("caption"), post.caption.trimmed());
                    }
                    if (post.stats.views >= 0) po.insert(QStringLiteral("views"), post.stats.views);
                    if (post.stats.likes >= 0) po.insert(QStringLiteral("likes"), post.stats.likes);
                    if (post.stats.comments >= 0) po.insert(QStringLiteral("comments"), post.stats.comments);
                    if (post.stats.shares >= 0) po.insert(QStringLiteral("shares"), post.stats.shares);
                    if (post.stats.saves >= 0) po.insert(QStringLiteral("saves"), post.stats.saves);
                    if (post.stats.followsFromVideo >= 0) po.insert(QStringLiteral("follows"), post.stats.followsFromVideo);
                    if (post.stats.femalePercent >= 0.0) po.insert(QStringLiteral("femalePercent"), post.stats.femalePercent);
                    if (post.stats.malePercent >= 0.0) po.insert(QStringLiteral("malePercent"), post.stats.malePercent);
                    if (post.stats.avgWatchSeconds >= 0.0) po.insert(QStringLiteral("avgWatchSeconds"), post.stats.avgWatchSeconds);
                    if (post.stats.avgWatchPercent >= 0.0) po.insert(QStringLiteral("avgWatchPercent"), post.stats.avgWatchPercent);
                    if (post.stats.watchTimeSeconds >= 0) po.insert(QStringLiteral("watchTimeSeconds"), post.stats.watchTimeSeconds);
                    if (post.stats.uniqueViewers >= 0) po.insert(QStringLiteral("uniqueViewers"), post.stats.uniqueViewers);
                    if (post.stats.newViewerPercent >= 0.0) po.insert(QStringLiteral("newViewerPercent"), post.stats.newViewerPercent);
                    if (post.stats.forYouPercent >= 0.0) po.insert(QStringLiteral("forYouPercent"), post.stats.forYouPercent);
                    if (post.stats.searchPercent >= 0.0) po.insert(QStringLiteral("searchPercent"), post.stats.searchPercent);
                    po.insert(QStringLiteral("analyticsFetchedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
                    discoveredTopPostsByUrl.insert(post.postUrl, po);
                }
            }
            totalAnalyticsEnriched += accountEnriched;

            if (analyticsRes.loginRequired)
            {
                anyAnalyticsLoginRequired = true;
                emitLog(QStringLiteral("Step 2 (%1): skipped creator analytics because login is required (%2). Step 1 public stats were saved.")
                            .arg(account->getName(), analyticsRes.errorMessage));
            }
            else if (analyticsRes.cancelled)
            {
                anyAnalyticsCancelled = true;
                emitLog(QStringLiteral("Step 2 (%1): stopped by user after enriching %2 post(s). Step 1 public stats were preserved.")
                            .arg(account->getName())
                            .arg(accountEnriched));
            }
            else if (!analyticsRes.errorMessage.isEmpty())
            {
                emitLog(QStringLiteral("Step 2 (%1) warning: %2").arg(account->getName(), analyticsRes.errorMessage));
                errors << QStringLiteral("%1 (analytics): %2").arg(entry.url, analyticsRes.errorMessage);
            }
            else
            {
                emitLog(QStringLiteral("Step 2 (%1): enriched %2/%3 post(s) with logged-in creator analytics.")
                            .arg(account->getName())
                            .arg(accountEnriched)
                            .arg(postUrlsToEnrich.size()));
            }
        }
    }

    const VideoTextExperimentSummary videoTextExp = summarizeVideoTextExperiment(videos, favoriteHooks);
    appendRetrieveStatsLog(videoTextExp.humanSummary());
    ReferenceExperimentSummary refExp = summarizeReferenceExperiment(videos);
    const int autoArchivedStrats = applyAutoArchiveStrategiesFromExperiment(refExp);
    if (autoArchivedStrats > 0)
    {
        refExp = summarizeReferenceExperiment(videos);
        appendRetrieveStatsLog(
            QStringLiteral("Auto-archived %1 underperforming adaptation strategy(s) after >=8 mature (>=24h) tests with 0 top-10% hits.")
                .arg(autoArchivedStrats));
    }
    appendRetrieveStatsLog(refExp.humanSummary());

    // Keep strategies.json synchronized after every GUI/CLI statistics retrieval (not just Autopilot),
    // so measured per-card stats, fast-kills, and promotions never go stale.
    {
        const QDir wdEvo = WorkingDirectoryManager::instance()->workingDir();
        if (wdEvo.exists() && refExp.totalMeasuredPosts > 0)
        {
            const auto evoRes = StrategyEvolution::evaluateAndEvolve(wdEvo.absolutePath(), refExp, true);
            appendRetrieveStatsLog(evoRes.summaryLine);
        }
    }

    int autoDiscardedCount = 0;
    if (researchStore)
    {
        researchStore->reloadIfChangedOnDisk();
        autoDiscardedCount = applyAutoDiscardFromExperiment(researchStore, refExp);
    }
    else
    {
        const QDir wd = WorkingDirectoryManager::instance()->workingDir();
        if (QFileInfo::exists(wd.filePath(QStringLiteral("research/research.json"))))
        {
            ResearchStore diskStore(wd.absolutePath());
            autoDiscardedCount = applyAutoDiscardFromExperiment(&diskStore, refExp);
        }
    }
    if (autoDiscardedCount > 0)
    {
        appendRetrieveStatsLog(
            QStringLiteral("Auto-discarded %1 underperforming source reference(s) (>=4 low-performing posts across >=2 products).")
                .arg(autoDiscardedCount));
    }

    if (supportedQueriedCount > 0 && supportedSucceededCount > 0)
    {
        recordStatisticsRetrievalCompleted(autoDiscardedCount);
    }

    // Harvest winning #hashtags & opening hooks AFTER Step-2 Creator Studio analytics has enriched
    // posts, so male-skewed (<45% women) or zero-save like-bait posts never pollute the Inspiration bank.
    if ((hashtags || favoriteHooks) && !freshStep1Urls.isEmpty())
    {
        for (const QString &postUrl : freshStep1Urls)
        {
            const QJsonObject po = discoveredTopPostsByUrl.value(postUrl);
            const qint64 views = po.value(QStringLiteral("views")).toInteger(-1);
            const QString accUrl = po.value(QStringLiteral("accountUrl")).toString();
            const qint64 thresh = winnerViewThresholdByAccount.value(accUrl, 80);
            if (views < thresh)
            {
                continue;
            }
            const double femPct = po.value(QStringLiteral("femalePercent")).toDouble(-1.0);
            if (femPct >= 0.0 && femPct < 45.0)
            {
                continue; // Do not harvest hooks/hashtags from male-skewed posts
            }
            const qint64 saves = po.value(QStringLiteral("saves")).toInteger(-1);
            if (saves == 0 && views >= 200 && femPct < 55.0)
            {
                continue; // Skip zero-save like-bait unless verified >=55% women
            }

            if (hashtags)
            {
                const QStringList existingTags = hashtags->hashtags(false);
                for (const QJsonValue &tv : po.value(QStringLiteral("hashtags")).toArray())
                {
                    const QString wt = tv.toString().trimmed();
                    if (wt.isEmpty()) continue;
                    bool known = false;
                    for (const QString &et : existingTags)
                    {
                        if (et.compare(wt, Qt::CaseInsensitive) == 0)
                        {
                            known = true;
                            break;
                        }
                    }
                    if (!known)
                    {
                        hashtags->addHashtag(wt, PreferredHashtags::SOURCE_AI);
                        ++harvestedHashtags;
                    }
                }
            }
            const QString openingHook = po.value(QStringLiteral("hook")).toString().trimmed();
            if (favoriteHooks && openingHook.size() >= 15 && openingHook.size() <= 110)
            {
                const int beforeCnt = favoriteHooks->rowCount();
                favoriteHooks->addHook(openingHook, FavoriteHooks::SOURCE_AI);
                if (favoriteHooks->rowCount() > beforeCnt)
                {
                    ++harvestedHooks;
                }
            }
        }
    }

    if (!discoveredTopPostsByUrl.isEmpty()
        || videoTextExp.withTextCount > 0
        || videoTextExp.withoutTextCount > 0
        || refExp.totalMeasuredPosts > 0)
    {
        const auto postFemaleScore = [](const QJsonObject &po) -> double {
            AbstractSocialAccount::VideoStatistics st;
            st.views = po.value(QStringLiteral("views")).toInteger(-1);
            st.likes = po.value(QStringLiteral("likes")).toInteger(-1);
            st.comments = po.value(QStringLiteral("comments")).toInteger(-1);
            st.shares = po.value(QStringLiteral("shares")).toInteger(-1);
            st.saves = po.value(QStringLiteral("saves")).toInteger(-1);
            st.followsFromVideo = po.value(QStringLiteral("follows")).toInteger(-1);
            st.femalePercent = po.value(QStringLiteral("femalePercent")).toDouble(-1.0);
            st.avgWatchPercent = po.value(QStringLiteral("avgWatchPercent")).toDouble(-1.0);
            const qint64 fol = po.value(QStringLiteral("followers")).toInteger(-1);
            return computeFemaleIntentScore(st, fol);
        };
        QList<QJsonObject> sortedPosts = discoveredTopPostsByUrl.values();
        for (auto &po : sortedPosts)
        {
            po.insert(QStringLiteral("femaleIntentScore"), postFemaleScore(po));
        }
        std::sort(sortedPosts.begin(), sortedPosts.end(),
                  [](const QJsonObject &a, const QJsonObject &b) {
                      const double sa = a.value(QStringLiteral("femaleIntentScore")).toDouble(0.0);
                      const double sb = b.value(QStringLiteral("femaleIntentScore")).toDouble(0.0);
                      if (qAbs(sa - sb) > 1e-6)
                      {
                          return sa > sb;
                      }
                      return a.value(QStringLiteral("views")).toInteger()
                           > b.value(QStringLiteral("views")).toInteger();
                  });
        QJsonArray outArr;
        for (int i = 0; i < qMin<int>(60, sortedPosts.size()); ++i)
        {
            outArr.append(sortedPosts[i]);
        }
        const QDir wd = WorkingDirectoryManager::instance()->workingDir();
        if (wd.exists())
        {
            QSaveFile sf{wd.filePath(QStringLiteral("account_top_posts.json"))};
            if (sf.open(QIODevice::WriteOnly))
            {
                sf.write(QJsonDocument{QJsonObject{
                    {QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                    {QStringLiteral("posts"), outArr},
                    {QStringLiteral("videoTextExperiment"), videoTextExp.toJson()},
                    {QStringLiteral("referenceExperiment"), refExp.toJson()}
                }}.toJson(QJsonDocument::Indented));
                sf.commit();
            }
        }
    }
    if (harvestedHashtags > 0 || harvestedHooks > 0)
    {
        appendRetrieveStatsLog(
            QStringLiteral("Harvested %1 winning hashtag(s) and %2 winning hook(s) into Inspiration bank.")
                .arg(harvestedHashtags)
                .arg(harvestedHooks));
    }

    if (outSummary)
    {
        outSummary->matchedVideos = totalMatchedVideos;
        outSummary->analyticsEnriched = totalAnalyticsEnriched;
        outSummary->analyticsLoginRequired = anyAnalyticsLoginRequired;
        outSummary->analyticsCancelled = anyAnalyticsCancelled;
        outSummary->autoDiscardedReferences = autoDiscardedCount;
        outSummary->harvestedHashtags = harvestedHashtags;
        outSummary->harvestedHooks = harvestedHooks;
        outSummary->errors = errors;
    }

    emitProgress(
        1,
        1,
        QObject::tr("Done — %1 matched, %2 enriched with Creator Analytics.")
            .arg(totalMatchedVideos)
            .arg(totalAnalyticsEnriched));
    emitLog(
        QStringLiteral("=== Retrieve statistics finished: matchedVideos=%1, analyticsEnriched=%2, unsupported=%3, errors=%4 ===")
            .arg(totalMatchedVideos)
            .arg(totalAnalyticsEnriched)
            .arg(unsupportedMessages.size())
            .arg(errors.size()));

    if (disableParentDuringRun)
    {
        parentWidget->setEnabled(true);
    }

    if (parentWidget && !unsupportedMessages.isEmpty())
    {
        QMessageBox::information(parentWidget, QObject::tr("Not supported yet"),
            unsupportedMessages.join(QStringLiteral("\n")));
    }
    if (parentWidget && !errors.isEmpty())
    {
        QMessageBox::warning(parentWidget, QObject::tr("Some statistics could not be retrieved"),
            errors.join(QStringLiteral("\n")));
    }
}
