// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "AutopilotCommand.h"
#include "AiInspirationScout.h"
#include "ResearchStore.h"
#include "StrategyEvolution.h"

#include "../../../common/workingdirectory/WorkingDirectoryManager.h"
#include "../FavoriteHooks.h"
#include "../PreferredHashtags.h"
#include "../TableAccounts.h"
#include "../TableProjects.h"
#include "../accounts/AbstractSocialAccount.h"
#include "../properties/TreeProperties.h"
#include "../videos/SocialStatistics.h"
#include "../videos/TableVideos.h"

#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>

#include <algorithm>

namespace {

QString normalizePrefixForDedup(QString s)
{
    s = s.trimmed().toLower();
    s.remove(QRegularExpression{QStringLiteral("[^a-z0-9]+")});
    return s;
}

QString codeTagFromShortCodeAp(const QString &shortCode)
{
    QString clean = shortCode.trimmed().toLower();
    clean.remove(QLatin1Char('-'));
    clean.remove(QLatin1Char('#'));
    clean.remove(QLatin1Char(' '));
    return clean;
}

QString readDeduplicatedCaption(const QDir &genDir, const QString &shortCode, QString *outHook = nullptr)
{
    QString hook;
    QString desc;
    QFile f{genDir.filePath(QStringLiteral("hook-description.txt"))};
    if (f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        const QString content = QString::fromUtf8(f.readAll()).trimmed();
        const int nl = content.indexOf(QLatin1Char('\n'));
        if (nl >= 0)
        {
            hook = content.left(nl).trimmed();
            desc = content.mid(nl + 1).trimmed();
        }
        else
        {
            desc = content;
        }
    }
    if (outHook)
    {
        *outHook = hook;
    }
    QString combined;
    if (!hook.isEmpty() && !desc.isEmpty())
    {
        const QString nh = normalizePrefixForDedup(hook);
        const QString nd = normalizePrefixForDedup(desc);
        combined = (!nh.isEmpty() && nd.startsWith(nh))
            ? desc
            : (hook + QStringLiteral(" — ") + desc);
    }
    else
    {
        combined = !desc.isEmpty() ? desc : hook;
    }
    const QString tag = codeTagFromShortCodeAp(shortCode);
    if (!tag.isEmpty()
        && AbstractSocialAccount::extractShortCode(combined).compare(shortCode, Qt::CaseInsensitive) != 0
        && !combined.contains(tag, Qt::CaseInsensitive))
    {
        combined = (combined.isEmpty() ? QString{} : combined + QLatin1Char(' ')) + tag;
    }
    return combined.trimmed();
}

bool sendThrottledTelegramAlert(const QString &workspace, const QString &message, int maxPerDay = 2)
{
    const QString token = qEnvironmentVariable("QS_TELEGRAM_BOT_TOKEN").trimmed();
    const QString chatId = qEnvironmentVariable("QS_TELEGRAM_CHAT_ID").trimmed();
    if (token.isEmpty() || chatId.isEmpty() || message.trimmed().isEmpty())
    {
        return false;
    }

    const QString statePath = QDir{workspace}.filePath(QStringLiteral("autopilot_telegram_state.json"));
    const QString todayStr = QDateTime::currentDateTimeUtc().date().toString(Qt::ISODate);
    QJsonObject state;
    {
        QFile sf{statePath};
        if (sf.open(QIODevice::ReadOnly))
        {
            state = QJsonDocument::fromJson(sf.readAll()).object();
        }
    }
    int sentToday = (state.value(QStringLiteral("date")).toString() == todayStr)
        ? state.value(QStringLiteral("sentToday")).toInt(0)
        : 0;
    if (sentToday >= maxPerDay)
    {
        return false;
    }

    const QString curl = QStandardPaths::findExecutable(QStringLiteral("curl"));
    if (curl.isEmpty())
    {
        return false;
    }
    QProcess proc;
    proc.start(curl, {
        QStringLiteral("-sS"),
        QStringLiteral("--max-time"), QStringLiteral("10"),
        QStringLiteral("-X"), QStringLiteral("POST"),
        QStringLiteral("https://api.telegram.org/bot%1/sendMessage").arg(token),
        QStringLiteral("-d"), QStringLiteral("chat_id=%1").arg(chatId),
        QStringLiteral("--data-urlencode"), QStringLiteral("text=%1").arg(message)
    });
    if (!proc.waitForFinished(12000) || proc.exitCode() != 0)
    {
        return false;
    }

    state.insert(QStringLiteral("date"), todayStr);
    state.insert(QStringLiteral("sentToday"), sentToday + 1);
    state.insert(QStringLiteral("lastSentAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    QSaveFile out{statePath};
    if (out.open(QIODevice::WriteOnly))
    {
        out.write(QJsonDocument{state}.toJson(QJsonDocument::Indented));
        out.commit();
    }
    return true;
}

QJsonObject runHygieneAudit(const QString &workspace, bool applyFixes)
{
    ResearchStore store(workspace);
    QJsonArray flaggedRefs;
    QStringList refIdsToReject;
    for (const QJsonValue &rv : store.references())
    {
        const QJsonObject ro = rv.toObject();
        const QString status = ro.value(QStringLiteral("status")).toString();
        if (status != QLatin1String("approved") && status != QLatin1String("ai_approved"))
        {
            continue;
        }
        const QString title = ro.value(QStringLiteral("title")).toString();
        const QString author = ro.value(QStringLiteral("stats")).toObject().value(QStringLiteral("author")).toString();
        const QString url = ro.value(QStringLiteral("url")).toString();
        const QString reason = AiInspirationScout::riskyReferenceReason(title, author, url);
        if (!reason.isEmpty())
        {
            const QString rid = ro.value(QStringLiteral("id")).toString();
            flaggedRefs.append(QJsonObject{
                {QStringLiteral("id"), rid},
                {QStringLiteral("author"), author},
                {QStringLiteral("title"), title.left(80)},
                {QStringLiteral("url"), url},
                {QStringLiteral("reason"), reason}
            });
            refIdsToReject << rid;
        }
    }

    QJsonArray flaggedInfluencers;
    QStringList infIdsToRemove;
    TableAccounts accounts(workspace);
    for (int r = 0; r < accounts.rowCount(); ++r)
    {
        const QString accId = accounts.accountId(r).toString(QUuid::WithoutBraces);
        for (const QJsonValue &iv : store.influencers(accId))
        {
            const QJsonObject io = iv.toObject();
            const QString handle = io.value(QStringLiteral("handle")).toString();
            const QString url = io.value(QStringLiteral("url")).toString();
            const QString notes = io.value(QStringLiteral("notes")).toString();
            const QString reason = AiInspirationScout::riskyReferenceReason(notes, handle, url);
            if (!reason.isEmpty())
            {
                const QString iid = io.value(QStringLiteral("id")).toString();
                flaggedInfluencers.append(QJsonObject{
                    {QStringLiteral("id"), iid},
                    {QStringLiteral("handle"), handle},
                    {QStringLiteral("url"), url},
                    {QStringLiteral("reason"), reason}
                });
                infIdsToRemove << iid;
            }
        }
    }

    QJsonArray flaggedProperties;
    TreeProperties activeProps(QDir{workspace}.filePath(QStringLiteral("properties.json")));
    TreeProperties archiveProps(QDir{workspace}.filePath(QStringLiteral("properties_archive.json")));
    QList<QUuid> propValueIdsToArchive;
    for (auto *prop : activeProps.topLevelNodes())
    {
        for (auto *val : prop->children)
        {
            const QString lowName = val->name.trimmed().toLower();
            const QString lowFrag = val->promptFragment.trimmed().toLower();
            if (lowName == QLatin1String("no outfit")
                || lowFrag.contains(QLatin1String("don't highlight any outfit"))
                || lowFrag.contains(QLatin1String("no outfit")))
            {
                flaggedProperties.append(QJsonObject{
                    {QStringLiteral("id"), val->id.toString(QUuid::WithoutBraces)},
                    {QStringLiteral("property"), prop->name},
                    {QStringLiteral("name"), val->name},
                    {QStringLiteral("reason"), QStringLiteral("removes female-saveable outfit context")}
                });
                propValueIdsToArchive << val->id;
            }
        }
    }

    int appliedRejectedRefs = 0;
    int appliedRemovedInfs = 0;
    int appliedArchivedProps = 0;
    if (applyFixes)
    {
        if (!refIdsToReject.isEmpty())
        {
            if (store.review(refIdsToReject, QStringLiteral("rejected"),
                             QStringLiteral("Autopilot hygiene: male-gaze/fetish or brand-dependent unboxing")))
            {
                appliedRejectedRefs = refIdsToReject.size();
            }
        }
        for (const QString &iid : infIdsToRemove)
        {
            if (store.removeInfluencer(iid))
            {
                ++appliedRemovedInfs;
            }
        }
        for (const QUuid &vid : propValueIdsToArchive)
        {
            if (auto *node = activeProps.nodeFromId(vid))
            {
                const QModelIndex idx = activeProps.indexFromNode(node);
                if (idx.isValid())
                {
                    activeProps.archiveTo(archiveProps, idx);
                    ++appliedArchivedProps;
                }
            }
        }
    }

    return QJsonObject{
        {QStringLiteral("applied"), applyFixes},
        {QStringLiteral("flaggedReferenceCount"), flaggedRefs.size()},
        {QStringLiteral("flaggedReferences"), flaggedRefs},
        {QStringLiteral("flaggedInfluencerCount"), flaggedInfluencers.size()},
        {QStringLiteral("flaggedInfluencers"), flaggedInfluencers},
        {QStringLiteral("flaggedPropertyCount"), flaggedProperties.size()},
        {QStringLiteral("flaggedProperties"), flaggedProperties},
        {QStringLiteral("appliedRejectedReferences"), appliedRejectedRefs},
        {QStringLiteral("appliedRemovedInfluencers"), appliedRemovedInfs},
        {QStringLiteral("appliedArchivedProperties"), appliedArchivedProps}
    };
}

QJsonObject runStatsSyncStep(const QString &workspace,
                             bool includeAnalytics = true,
                             bool allowInteractiveLogin = false,
                             const QString &analyticsUrlOverride = {})
{
    TableAccounts accounts(workspace);
    TableVideos videos(workspace);
    PreferredHashtags hashtags(workspace);
    FavoriteHooks hooks(workspace);
    ResearchStore store(workspace);

    SocialStatistics::RetrieveSummary syncSummary;
    QEventLoop loop;
    QCoro::connect(
        SocialStatistics::retrieveFromAccounts(
            &accounts,
            &videos,
            nullptr,
            &hashtags,
            &hooks,
            &store,
            includeAnalytics,
            allowInteractiveLogin,
            {},
            {},
            analyticsUrlOverride,
            {},
            &syncSummary),
        &loop,
        [&loop]() { loop.quit(); });
    loop.exec();

    if (syncSummary.analyticsLoginRequired)
    {
        sendThrottledTelegramAlert(
            workspace,
            QStringLiteral("QuantumSocial Autopilot: TikTok Creator Studio login expired (Step-2 analytics skipped). "
                           "Run `QuantumSocial autopilot stats-sync --workspace \"%1\" --interactive-login` once to refresh cookies.")
                .arg(workspace));
    }

    const auto refExp = SocialStatistics::summarizeReferenceExperiment(&videos);
    const auto vtExp = SocialStatistics::summarizeVideoTextExperiment(&videos, &hooks);
    return QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("lastRetrievedAt"), SocialStatistics::lastStatisticsRetrievalUtc(&videos).toString(Qt::ISODate)},
        {QStringLiteral("matchedVideos"), syncSummary.matchedVideos},
        {QStringLiteral("analyticsEnriched"), syncSummary.analyticsEnriched},
        {QStringLiteral("analyticsLoginRequired"), syncSummary.analyticsLoginRequired},
        {QStringLiteral("analyticsCancelled"), syncSummary.analyticsCancelled},
        {QStringLiteral("autoDiscardedReferences"), syncSummary.autoDiscardedReferences},
        {QStringLiteral("harvestedHashtags"), syncSummary.harvestedHashtags},
        {QStringLiteral("harvestedHooks"), syncSummary.harvestedHooks},
        {QStringLiteral("referenceExperiment"), refExp.toJson()},
        {QStringLiteral("videoTextExperiment"), vtExp.toJson()}
    };
}

QJsonObject runPlanQueueStep(const QString &workspace,
                             int postsPerDay,
                             int maxDaysOld,
                             int maxPostsToAdd,
                             bool forceDuringCooldown)
{
    TableAccounts accounts(workspace);
    TableProjects projects(workspace);
    TableVideos videos(workspace);
    FavoriteHooks hooks(workspace);

    const auto refExp = SocialStatistics::summarizeReferenceExperiment(&videos);
    if (refExp.reachHealth.isReachDropDetected && !forceDuringCooldown)
    {
        return QJsonObject{
            {QStringLiteral("ok"), true},
            {QStringLiteral("pausedForReachDrop"), true},
            {QStringLiteral("reachHealth"), refExp.toJson().value(QStringLiteral("reachHealth"))},
            {QStringLiteral("addedCount"), 0}
        };
    }

    QString targetPlatformId = QStringLiteral("tiktok");
    QString targetPlatformName = QStringLiteral("TikTok");
    QString targetAccountUrl;
    qint64 targetFollowers = -1;
    for (int r = 0; r < accounts.rowCount(); ++r)
    {
        const QString typeStr = accounts.data(accounts.index(r, TableAccounts::IND_TYPE)).toString().trimmed();
        const QString urlStr = accounts.data(accounts.index(r, TableAccounts::IND_URL)).toString().trimmed();
        if (auto *acc = SocialStatistics::resolveSocialAccount(typeStr); acc && acc->supportsAutoPublish() && !urlStr.isEmpty())
        {
            targetPlatformId = acc->getId();
            targetPlatformName = acc->getName();
            targetAccountUrl = urlStr;
            targetFollowers = accounts.data(accounts.index(r, TableAccounts::IND_FOLLOWERS)).toLongLong();
            break;
        }
    }
    if (targetAccountUrl.isEmpty())
    {
        return QJsonObject{
            {QStringLiteral("ok"), false},
            {QStringLiteral("error"), QStringLiteral("No auto-publishable account found in social_accounts.csv.")}
        };
    }

    const QString queuePath = QDir{workspace}.filePath(QStringLiteral("publish_queue.json"));
    QJsonObject queueRoot;
    {
        QFile qf{queuePath};
        if (qf.open(QIODevice::ReadOnly))
        {
            queueRoot = QJsonDocument::fromJson(qf.readAll()).object();
        }
    }
    QJsonArray existingItems = queueRoot.value(QStringLiteral("items")).toArray();
    QSet<QString> alreadyQueuedCodes;
    QDateTime lastScheduledUtc;
    for (const QJsonValue &iv : existingItems)
    {
        const QJsonObject io = iv.toObject();
        const QString status = io.value(QStringLiteral("status")).toString();
        const QString code = io.value(QStringLiteral("shortCode")).toString().trimmed().toUpper();
        if (status == QLatin1String("Queued") || status == QLatin1String("Uploading"))
        {
            alreadyQueuedCodes.insert(code);
            const QDateTime dt = QDateTime::fromString(io.value(QStringLiteral("scheduledAt")).toString(), Qt::ISODate).toUTC();
            if (dt.isValid() && (!lastScheduledUtc.isValid() || dt > lastScheduledUtc))
            {
                lastScheduledUtc = dt;
            }
        }
    }

    // Build 14-day (productId, referenceId) cooldown set from published videos
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    const QDateTime cooldownCutoff = nowUtc.addDays(-14);
    QSet<QString> recentProdRefPairs;
    for (int r = 0; r < videos.rowCount(); ++r)
    {
        const auto *rec = videos.recordAt(r);
        if (!rec || !rec->published) continue;
        bool recentPub = false;
        for (const auto &pub : rec->publications)
        {
            if (pub.publishDate.isValid() && pub.publishDate.toUTC() >= cooldownCutoff)
            {
                recentPub = true;
                break;
            }
        }
        if (!recentPub) continue;
        const int pRow = projects.rowOfId(rec->projectId);
        if (pRow < 0) continue;
        QFile df{projects.generationDir(pRow, rec->shortCode, false).filePath(QStringLiteral("creative_dna.json"))};
        if (df.open(QIODevice::ReadOnly))
        {
            const QJsonObject dna = QJsonDocument::fromJson(df.readAll()).object();
            const QString pid = dna.value(QStringLiteral("productId")).toString().trimmed();
            const QString rid = dna.value(QStringLiteral("referenceId")).toString().trimmed();
            if (!pid.isEmpty() && !rid.isEmpty())
            {
                recentProdRefPairs.insert(pid + QLatin1Char('|') + rid);
            }
        }
    }

    // Cross-reference Step-2 Creator Studio % women & ResearchStore rejection state so
    // male-skewed (<38% women) or retired backlog creatives are skipped and proven female-audience
    // creatives are prioritized first.
    QSet<QString> blockedRefIds;
    QSet<QString> blockedRefUrls;
    QHash<QString, int> femaleTierByRefId;
    QHash<QString, int> femaleTierByRefUrl;
    for (const auto &rp : refExp.references)
    {
        const bool maleSkewed = (rp.femaleMeasuredCount >= 2 && rp.avgFemalePercent >= 0.0 && rp.avgFemalePercent < 38.0);
        if (rp.isRetired || maleSkewed)
        {
            if (!rp.referenceId.isEmpty()) blockedRefIds.insert(rp.referenceId);
            if (!rp.referenceUrl.isEmpty()) blockedRefUrls.insert(rp.referenceUrl);
            continue;
        }
        int tier = 0;
        if (rp.isWinner && (rp.avgFemalePercent < 0.0 || rp.avgFemalePercent >= 55.0))
        {
            tier = 2;
        }
        else if (rp.avgFemalePercent >= 50.0)
        {
            tier = 1;
        }
        else if (rp.femaleMeasuredCount >= 1 && rp.avgFemalePercent >= 0.0 && rp.avgFemalePercent < 45.0)
        {
            tier = -1;
        }
        if (!rp.referenceId.isEmpty()) femaleTierByRefId.insert(rp.referenceId, tier);
        if (!rp.referenceUrl.isEmpty()) femaleTierByRefUrl.insert(rp.referenceUrl, tier);
    }
    if (QFileInfo::exists(QDir{workspace}.filePath(QStringLiteral("research/research.json"))))
    {
        ResearchStore store(workspace);
        for (const QJsonValue &v : store.references())
        {
            const QJsonObject ro = v.toObject();
            if (ro.value(QStringLiteral("status")).toString() == QLatin1String("rejected"))
            {
                const QString rid = ro.value(QStringLiteral("id")).toString().trimmed();
                const QString rurl = ro.value(QStringLiteral("url")).toString().trimmed();
                if (!rid.isEmpty()) blockedRefIds.insert(rid);
                if (!rurl.isEmpty()) blockedRefUrls.insert(rurl);
            }
        }
    }

    struct Cand
    {
        QString shortCode;
        QString productId;
        QString productSummary;
        QString referenceId;
        QString referenceUrl;
        QString hook;
        QString overlayPolicy;
        int ageDays = 0;
        int qualityScore = -1;
        int femaleTier = 0;
    };
    QList<Cand> candidates;
    int skippedMaleSkewOrRetired = 0;
    for (int r = 0; r < videos.rowCount(); ++r)
    {
        const auto *rec = videos.recordAt(r);
        if (!rec || rec->published || !rec->publications.isEmpty()) continue;
        const QString codeUpper = rec->shortCode.trimmed().toUpper();
        if (alreadyQueuedCodes.contains(codeUpper)) continue;
        const int pRow = projects.rowOfId(rec->projectId);
        if (pRow < 0) continue;
        const QDir genDir = projects.generationDir(pRow, rec->shortCode, false);
        const bool hasVideo = genDir.exists(QStringLiteral("final_video.mp4"))
            || !genDir.entryList({QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")}, QDir::Files).isEmpty();
        if (!hasVideo) continue;
        const int ageDays = int(qMax<qint64>(0, rec->generatedDate.toUTC().secsTo(nowUtc)) / 86400);
        if (maxDaysOld > 0 && ageDays > maxDaysOld) continue;

        Cand c;
        c.shortCode = rec->shortCode;
        c.ageDays = ageDays;
        readDeduplicatedCaption(genDir, rec->shortCode, &c.hook);
        QFile df{genDir.filePath(QStringLiteral("creative_dna.json"))};
        if (df.open(QIODevice::ReadOnly))
        {
            const QJsonObject dna = QJsonDocument::fromJson(df.readAll()).object();
            c.productId = dna.value(QStringLiteral("productId")).toString().trimmed();
            c.productSummary = dna.value(QStringLiteral("productTitle")).toString().trimmed();
            c.referenceId = dna.value(QStringLiteral("referenceId")).toString().trimmed();
            c.referenceUrl = dna.value(QStringLiteral("referenceUrl")).toString().trimmed();
            c.overlayPolicy = dna.value(QStringLiteral("overlayPolicy")).toString().trimmed().toLower();
            c.qualityScore = dna.value(QStringLiteral("outcomeQualityScore")).toInt(-1);
            if (c.hook.isEmpty()) c.hook = dna.value(QStringLiteral("hook")).toString().trimmed();
        }
        if ((!c.referenceId.isEmpty() && blockedRefIds.contains(c.referenceId))
            || (!c.referenceUrl.isEmpty() && blockedRefUrls.contains(c.referenceUrl)))
        {
            ++skippedMaleSkewOrRetired;
            continue;
        }
        if (!c.referenceId.isEmpty() && femaleTierByRefId.contains(c.referenceId))
        {
            c.femaleTier = femaleTierByRefId.value(c.referenceId);
        }
        else if (!c.referenceUrl.isEmpty() && femaleTierByRefUrl.contains(c.referenceUrl))
        {
            c.femaleTier = femaleTierByRefUrl.value(c.referenceUrl);
        }
        candidates.append(c);
    }

    std::stable_sort(candidates.begin(), candidates.end(), [](const Cand &a, const Cand &b) {
        if (a.femaleTier != b.femaleTier) return a.femaleTier > b.femaleTier;
        if (a.qualityScore != b.qualityScore) return a.qualityScore > b.qualityScore;
        return a.ageDays > b.ageDays;
    });

    const auto vtExp = SocialStatistics::summarizeVideoTextExperiment(&videos, &hooks);
    const int capPerDay = qBound(1, postsPerDay, 10);
    const int baseIntervalMins = qMax(30, 660 / capPerDay); // spread across ~11h daytime window (07:30-18:30 UTC)
    const int targetAdd = qMin(qMax(1, maxPostsToAdd), int(candidates.size()));

    QDateTime cursorUtc = lastScheduledUtc.isValid() && lastScheduledUtc > nowUtc
        ? lastScheduledUtc
        : nowUtc;
    QString prevProd;
    QString prevRef;
    QJsonArray addedCodes;
    int added = 0;

    while (added < targetAdd && !candidates.isEmpty())
    {
        int pickIdx = -1;
        for (int i = 0; i < candidates.size(); ++i)
        {
            const auto &c = candidates[i];
            const QString pair = c.productId + QLatin1Char('|') + c.referenceId;
            const bool pairOk = c.productId.isEmpty() || c.referenceId.isEmpty() || !recentProdRefPairs.contains(pair);
            const bool diffProd = prevProd.isEmpty() || c.productId != prevProd;
            const bool diffRef = prevRef.isEmpty() || c.referenceId.isEmpty() || c.referenceId != prevRef;
            if (pairOk && diffProd && diffRef)
            {
                pickIdx = i;
                break;
            }
        }
        if (pickIdx < 0)
        {
            for (int i = 0; i < candidates.size(); ++i)
            {
                if (prevProd.isEmpty() || candidates[i].productId != prevProd)
                {
                    pickIdx = i;
                    break;
                }
            }
        }
        if (pickIdx < 0) pickIdx = 0;
        const Cand picked = candidates.takeAt(pickIdx);

        QDateTime slotUtc;
        if (added == 0 && (!lastScheduledUtc.isValid() || lastScheduledUtc <= nowUtc))
        {
            slotUtc = nowUtc;
        }
        else
        {
            const int maxJitter = qMin(24, qMax(4, baseIntervalMins / 4));
            const int jitter = int(qHash(picked.shortCode) % uint(2 * maxJitter + 1)) - maxJitter;
            slotUtc = cursorUtc.addSecs(qint64(qMax(20, baseIntervalMins + jitter)) * 60);
            // Keep scheduled slots out of dead overnight hours (19:00-07:29 UTC -> roll to 07:30 UTC + jitter)
            const int hourUtc = slotUtc.time().hour();
            if (hourUtc >= 19 || hourUtc < 7)
            {
                QDate nextDate = (hourUtc >= 19) ? slotUtc.date().addDays(1) : slotUtc.date();
                const int morningJitter = int(qHash(picked.shortCode + QStringLiteral("am")) % 35);
                slotUtc = QDateTime(nextDate, QTime(7, 20), QTimeZone::UTC).addSecs(morningJitter * 60);
            }
        }
        const int delayMins = (added == 0 && !lastScheduledUtc.isValid())
            ? 0
            : qMax(1, int(cursorUtc.secsTo(slotUtc) / 60));
        cursorUtc = slotUtc;

        bool addText = (vtExp.recommendation == QLatin1String("prefer_text"))
            ? ((added % 4) != 3)
            : ((vtExp.recommendation == QLatin1String("prefer_clean")) ? ((added % 4) == 3) : ((added % 2) == 0));
        QString style = !vtExp.winningStyle.isEmpty() ? vtExp.winningStyle : QStringLiteral("classic_black_pill");
        if (picked.overlayPolicy == QLatin1String("clean"))
        {
            addText = false;
        }
        else if (!picked.overlayPolicy.isEmpty() && picked.overlayPolicy != QLatin1String("auto"))
        {
            addText = true;
            style = picked.overlayPolicy;
        }

        existingItems.append(QJsonObject{
            {QStringLiteral("accountUrl"), targetAccountUrl},
            {QStringLiteral("platformId"), targetPlatformId},
            {QStringLiteral("platformName"), targetPlatformName},
            {QStringLiteral("followers"), targetFollowers},
            {QStringLiteral("shortCode"), picked.shortCode},
            {QStringLiteral("scheduledAt"), slotUtc.toString(Qt::ISODate)},
            {QStringLiteral("delayMinutesFromPrevious"), delayMins},
            {QStringLiteral("addVideoText"), addText},
            {QStringLiteral("aiSuggestedVideoText"), addText},
            {QStringLiteral("videoOverlayText"), picked.hook},
            {QStringLiteral("videoTextStyle"), style},
            {QStringLiteral("aiReason"), QStringLiteral("Autopilot daytime jitter + cooldown diversity")},
            {QStringLiteral("status"), QStringLiteral("Queued")}
        });

        if (!picked.productId.isEmpty() && !picked.referenceId.isEmpty())
        {
            recentProdRefPairs.insert(picked.productId + QLatin1Char('|') + picked.referenceId);
        }
        prevProd = picked.productId;
        prevRef = picked.referenceId;
        addedCodes.append(picked.shortCode);
        ++added;
    }

    if (added > 0)
    {
        queueRoot.insert(QStringLiteral("schemaVersion"), 1);
        queueRoot.insert(QStringLiteral("armed"), true);
        queueRoot.insert(QStringLiteral("jobActive"), true);
        queueRoot.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        queueRoot.insert(QStringLiteral("items"), existingItems);
        QSaveFile qf{queuePath};
        if (qf.open(QIODevice::WriteOnly))
        {
            qf.write(QJsonDocument{queueRoot}.toJson(QJsonDocument::Indented));
            qf.commit();
        }
    }

    return QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("pausedForReachDrop"), false},
        {QStringLiteral("addedCount"), added},
        {QStringLiteral("addedShortCodes"), addedCodes},
        {QStringLiteral("skippedMaleSkewOrRetiredCount"), skippedMaleSkewOrRetired},
        {QStringLiteral("eligibleRemaining"), int(candidates.size())}
    };
}

QJsonObject runPublishDueStep(const QString &workspace,
                              bool dryRun,
                              int maxPosts,
                              const QString &uploadUrlOverride)
{
    const QString queuePath = QDir{workspace}.filePath(QStringLiteral("publish_queue.json"));
    QJsonObject queueRoot;
    {
        QFile qf{queuePath};
        if (!qf.open(QIODevice::ReadOnly))
        {
            return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("publishedCount"), 0}, {QStringLiteral("note"), QStringLiteral("No publish_queue.json yet.")}};
        }
        queueRoot = QJsonDocument::fromJson(qf.readAll()).object();
    }

    TableProjects projects(workspace);
    TableVideos videos(workspace);
    QJsonArray items = queueRoot.value(QStringLiteral("items")).toArray();
    const QJsonObject cfgObj = queueRoot.value(QStringLiteral("config")).toObject();
    const bool useSuggestedSound = cfgObj.value(QStringLiteral("useSuggestedSound")).toBool(true);
    const bool muteOrig = cfgObj.value(QStringLiteral("muteOriginalAudio")).toBool(true);
    const bool useChrome = cfgObj.value(QStringLiteral("useSystemChromeProfile")).toBool(true);
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();

    int attempted = 0;
    int succeeded = 0;
    int failed = 0;
    bool hitFatal = false;
    QString fatalMsg;
    QJsonArray processedCodes;

    for (int i = 0; i < items.size() && attempted < maxPosts && !hitFatal; ++i)
    {
        QJsonObject io = items[i].toObject();
        if (io.value(QStringLiteral("status")).toString() != QLatin1String("Queued"))
        {
            continue;
        }
        const QDateTime schedUtc = QDateTime::fromString(io.value(QStringLiteral("scheduledAt")).toString(), Qt::ISODate).toUTC();
        if (schedUtc.isValid() && schedUtc > nowUtc)
        {
            continue;
        }

        const QString shortCode = io.value(QStringLiteral("shortCode")).toString().trimmed();
        const auto *rec = videos.recordFromShortCode(shortCode);
        if (!rec)
        {
            io.insert(QStringLiteral("status"), QStringLiteral("Failed"));
            io.insert(QStringLiteral("aiReason"), QStringLiteral("Record not found in videos.json"));
            items[i] = io;
            ++failed;
            continue;
        }
        if (rec->published && !dryRun)
        {
            io.insert(QStringLiteral("status"), QStringLiteral("Published"));
            io.insert(QStringLiteral("aiReason"), QStringLiteral("Already published (crash-recovery skip)"));
            items[i] = io;
            continue;
        }
        const int pRow = projects.rowOfId(rec->projectId);
        if (pRow < 0)
        {
            continue;
        }
        const QDir genDir = projects.generationDir(pRow, rec->shortCode, false);
        QStringList mediaPaths;
        if (genDir.exists(QStringLiteral("final_video.mp4")))
        {
            mediaPaths << genDir.filePath(QStringLiteral("final_video.mp4"));
        }
        else
        {
            for (const QString &f : genDir.entryList({QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")}, QDir::Files))
            {
                mediaPaths << genDir.filePath(f);
            }
        }
        if (mediaPaths.isEmpty())
        {
            io.insert(QStringLiteral("status"), QStringLiteral("Failed"));
            io.insert(QStringLiteral("aiReason"), QStringLiteral("No media file found"));
            items[i] = io;
            ++failed;
            continue;
        }

        const QString platformId = io.value(QStringLiteral("platformId")).toString(QStringLiteral("tiktok"));
        AbstractSocialAccount *account = SocialStatistics::resolveSocialAccount(platformId);
        if (!account || !account->supportsAutoPublish())
        {
            continue;
        }

        AbstractSocialAccount::PublishRequest req;
        req.accountUrl = io.value(QStringLiteral("accountUrl")).toString();
        req.mediaPaths = mediaPaths;
        req.caption = readDeduplicatedCaption(genDir, rec->shortCode);
        req.shortCode = rec->shortCode;
        req.useSystemChromeProfile = useChrome;
        req.muteOriginalAudio = muteOrig;
        req.useSuggestedSound = useSuggestedSound;
        req.dryRun = dryRun;
        req.uploadUrlOverride = uploadUrlOverride;
        if (io.value(QStringLiteral("addVideoText")).toBool(false))
        {
            req.videoOverlayText = io.value(QStringLiteral("videoOverlayText")).toString().trimmed();
            req.videoTextStyle = io.value(QStringLiteral("videoTextStyle")).toString().trimmed();
        }

        ++attempted;
        AbstractSocialAccount::PublishResult pubRes;
        QEventLoop loop;
        QCoro::connect(
            account->publishCreative(req),
            &loop,
            [&pubRes, &loop](AbstractSocialAccount::PublishResult r) {
                pubRes = std::move(r);
                loop.quit();
            });
        loop.exec();

        if (pubRes.published || pubRes.dryRun)
        {
            ++succeeded;
            io.insert(QStringLiteral("status"), dryRun ? QStringLiteral("Dry-run OK") : QStringLiteral("Published"));
            io.insert(QStringLiteral("aiReason"), dryRun
                ? QStringLiteral("Autopilot dry-run OK")
                : QStringLiteral("Published via Autopilot CLI"));
            if (!dryRun)
            {
                const QString postUrl = !pubRes.postUrl.isEmpty()
                    ? pubRes.postUrl
                    : QStringLiteral("%1#%2").arg(req.accountUrl, rec->shortCode);
                videos.addPublication(rec->id, account->getId(), postUrl,
                                      QDateTime::currentDateTimeUtc(),
                                      io.value(QStringLiteral("followers")).toInteger(-1));
                videos.setPublished(rec->id, true);
            }
            processedCodes.append(rec->shortCode);
        }
        else
        {
            ++failed;
            io.insert(QStringLiteral("status"), QStringLiteral("Failed"));
            io.insert(QStringLiteral("aiReason"), pubRes.errorMessage.left(180));
            if (pubRes.fatal)
            {
                hitFatal = true;
                fatalMsg = pubRes.errorMessage;
                sendThrottledTelegramAlert(
                    workspace,
                    QStringLiteral("QuantumSocial Autopilot paused on %1: %2").arg(rec->shortCode, fatalMsg.left(240)));
            }
        }
        items[i] = io;
    }

    if (attempted > 0 || failed > 0)
    {
        queueRoot.insert(QStringLiteral("items"), items);
        queueRoot.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        QSaveFile qf{queuePath};
        if (qf.open(QIODevice::WriteOnly))
        {
            qf.write(QJsonDocument{queueRoot}.toJson(QJsonDocument::Indented));
            qf.commit();
        }
    }

    return QJsonObject{
        {QStringLiteral("ok"), !hitFatal},
        {QStringLiteral("dryRun"), dryRun},
        {QStringLiteral("attemptedCount"), attempted},
        {QStringLiteral("publishedCount"), succeeded},
        {QStringLiteral("failedCount"), failed},
        {QStringLiteral("processedShortCodes"), processedCodes},
        {QStringLiteral("fatalError"), fatalMsg}
    };
}

} // namespace

QJsonObject AutopilotCommand::runAction(const QStringList &arguments, int *outExitCode)
{
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("QuantumSocial headless daily autopilot harness."));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("autopilot"), QStringLiteral("Autopilot command group."));
    parser.addPositionalArgument(QStringLiteral("action"),
        QStringLiteral("status, audit-hygiene, stats-sync, evolve, plan-queue, publish-due, or daily-run"));
    parser.addOption({QStringLiteral("workspace"), QStringLiteral("Existing QuantumSocial working directory."), QStringLiteral("directory")});
    parser.addOption({QStringLiteral("apply"), QStringLiteral("Apply hygiene fixes (for audit-hygiene).")});
    parser.addOption({QStringLiteral("dry-run"), QStringLiteral("Dry-run publishing without submitting live posts.")});
    parser.addOption({QStringLiteral("posts-per-day"), QStringLiteral("Daily post cap when planning queue."), QStringLiteral("count"), QStringLiteral("5")});
    parser.addOption({QStringLiteral("max-days-old"), QStringLiteral("Max creative age in days for plan-queue."), QStringLiteral("days"), QStringLiteral("10")});
    parser.addOption({QStringLiteral("max-posts"), QStringLiteral("Max posts to add or publish in one invocation."), QStringLiteral("count"), QStringLiteral("6")});
    parser.addOption({QStringLiteral("force-during-cooldown"), QStringLiteral("Ignore reach-drop cooldown pause during plan-queue.")});
    parser.addOption({QStringLiteral("skip-stats-sync"), QStringLiteral("Skip network stats sync during daily-run.")});
    parser.addOption({QStringLiteral("skip-analytics"), QStringLiteral("Skip Step-2 logged-in creator analytics enrichment during stats-sync/daily-run.")});
    parser.addOption({QStringLiteral("interactive-login"), QStringLiteral("Allow Step-2 creator analytics to open visible Chrome and pause for login if needed.")});
    parser.addOption({QStringLiteral("analytics-url-override"), QStringLiteral("Optional offline fixture URL for Step-2 creator analytics tests."), QStringLiteral("url")});
    parser.addOption({QStringLiteral("upload-url-override"), QStringLiteral("Optional offline fixture URL for publish-due tests."), QStringLiteral("url")});

    const auto fail = [&](const QString &msg) {
        if (outExitCode) *outExitCode = 1;
        return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), msg}};
    };

    if (!parser.parse(arguments))
    {
        return fail(parser.errorText());
    }
    if (parser.isSet(QStringLiteral("help")))
    {
        if (outExitCode) *outExitCode = 0;
        return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("help"), parser.helpText()}};
    }
    const QStringList pos = parser.positionalArguments();
    if (pos.size() != 2 || pos[0] != QLatin1String("autopilot"))
    {
        return fail(QStringLiteral("Usage: QuantumSocial autopilot <status|audit-hygiene|stats-sync|evolve|plan-queue|publish-due|daily-run> --workspace <dir>"));
    }
    const QString action = pos[1].trimmed().toLower();
    static const QStringList kValidActions = {
        QStringLiteral("status"),
        QStringLiteral("audit-hygiene"),
        QStringLiteral("stats-sync"),
        QStringLiteral("evolve"),
        QStringLiteral("plan-queue"),
        QStringLiteral("publish-due"),
        QStringLiteral("daily-run")
    };
    if (!kValidActions.contains(action))
    {
        return fail(QStringLiteral("Unknown autopilot action: ") + action);
    }

    const QString workspace = QFileInfo(parser.value(QStringLiteral("workspace"))).canonicalFilePath();
    if (!parser.isSet(QStringLiteral("workspace")) || workspace.isEmpty() || !QFileInfo(workspace).isDir())
    {
        return fail(QStringLiteral("--workspace must name an existing directory."));
    }

    struct WorkingDirGuard
    {
        QString previousDir;
        explicit WorkingDirGuard(const QString &nextDir)
            : previousDir(WorkingDirectoryManager::instance()->workingDir().absolutePath())
        {
            WorkingDirectoryManager::instance()->setWorkingDir(nextDir);
        }
        ~WorkingDirGuard()
        {
            if (!previousDir.isEmpty() && QFileInfo(previousDir).isDir())
            {
                WorkingDirectoryManager::instance()->setWorkingDir(previousDir);
            }
        }
    };
    const WorkingDirGuard wdGuard(workspace);
    if (outExitCode) *outExitCode = 0;

    if (action == QLatin1String("status"))
    {
        TableAccounts accounts(workspace);
        TableVideos videos(workspace);
        FavoriteHooks hooks(workspace);

        QJsonArray accArr;
        for (int r = 0; r < accounts.rowCount(); ++r)
        {
            accArr.append(QJsonObject{
                {QStringLiteral("id"), accounts.accountId(r).toString(QUuid::WithoutBraces)},
                {QStringLiteral("platform"), accounts.data(accounts.index(r, TableAccounts::IND_TYPE)).toString()},
                {QStringLiteral("url"), accounts.data(accounts.index(r, TableAccounts::IND_URL)).toString()},
                {QStringLiteral("followers"), accounts.data(accounts.index(r, TableAccounts::IND_FOLLOWERS)).toLongLong()},
                {QStringLiteral("views"), accounts.data(accounts.index(r, TableAccounts::IND_VIEW)).toLongLong()},
                {QStringLiteral("likes"), accounts.data(accounts.index(r, TableAccounts::IND_LIKES)).toLongLong()}
            });
        }

        const auto refExp = SocialStatistics::summarizeReferenceExperiment(&videos);
        const auto vtExp = SocialStatistics::summarizeVideoTextExperiment(&videos, &hooks);
        const auto stratState = StrategyEvolution::loadOrSeed(workspace);
        const QJsonObject hygiene = runHygieneAudit(workspace, false);

        int queuedCount = 0;
        QString nextDueAt;
        {
            QFile qf{QDir{workspace}.filePath(QStringLiteral("publish_queue.json"))};
            if (qf.open(QIODevice::ReadOnly))
            {
                const QJsonObject qo = QJsonDocument::fromJson(qf.readAll()).object();
                for (const QJsonValue &iv : qo.value(QStringLiteral("items")).toArray())
                {
                    const QJsonObject io = iv.toObject();
                    if (io.value(QStringLiteral("status")).toString() == QLatin1String("Queued"))
                    {
                        ++queuedCount;
                        const QString sa = io.value(QStringLiteral("scheduledAt")).toString();
                        if (nextDueAt.isEmpty() || sa < nextDueAt) nextDueAt = sa;
                    }
                }
            }
        }
        int unpublishedVideos = 0;
        for (int r = 0; r < videos.rowCount(); ++r)
        {
            if (const auto *rec = videos.recordAt(r); rec && !rec->published && rec->publications.isEmpty())
            {
                ++unpublishedVideos;
            }
        }

        return QJsonObject{
            {QStringLiteral("ok"), true},
            {QStringLiteral("workspace"), workspace},
            {QStringLiteral("accounts"), accArr},
            {QStringLiteral("lastStatsSyncUtc"), SocialStatistics::lastStatisticsRetrievalUtc(&videos).toString(Qt::ISODate)},
            {QStringLiteral("unpublishedVideos"), unpublishedVideos},
            {QStringLiteral("queuedPublishCount"), queuedCount},
            {QStringLiteral("nextPublishDueAt"), nextDueAt},
            {QStringLiteral("referenceExperiment"), refExp.toJson()},
            {QStringLiteral("videoTextExperiment"), vtExp.toJson()},
            {QStringLiteral("strategyEvolution"), stratState.toJson()},
            {QStringLiteral("hygieneAudit"), hygiene}
        };
    }

    if (action == QLatin1String("audit-hygiene") && !parser.isSet(QStringLiteral("apply")))
    {
        QJsonObject res = runHygieneAudit(workspace, false);
        res.insert(QStringLiteral("ok"), true);
        return res;
    }

    // Mutating actions acquire an exclusive workspace lock so CLI cron never clobbers the GUI or another run.
    QLockFile lock(QDir{workspace}.filePath(QStringLiteral(".autopilot.lock")));
    lock.setStaleLockTime(30 * 60 * 1000);
    if (!lock.tryLock(3000))
    {
        return fail(QStringLiteral("Workspace is locked by another autopilot process (.autopilot.lock)."));
    }

    if (action == QLatin1String("audit-hygiene"))
    {
        QJsonObject res = runHygieneAudit(workspace, true);
        res.insert(QStringLiteral("ok"), true);
        return res;
    }
    if (action == QLatin1String("stats-sync"))
    {
        return runStatsSyncStep(
            workspace,
            !parser.isSet(QStringLiteral("skip-analytics")),
            parser.isSet(QStringLiteral("interactive-login")),
            parser.value(QStringLiteral("analytics-url-override")));
    }
    if (action == QLatin1String("evolve"))
    {
        TableVideos videos(workspace);
        const auto refExp = SocialStatistics::summarizeReferenceExperiment(&videos);
        const auto ev = StrategyEvolution::evaluateAndEvolve(workspace, refExp, true);
        return QJsonObject{
            {QStringLiteral("ok"), true},
            {QStringLiteral("promotedWinners"), ev.promotedWinners},
            {QStringLiteral("discardedTrials"), ev.discardedTrials},
            {QStringLiteral("spawnedCards"), ev.spawnedCards},
            {QStringLiteral("spawnedCardIds"), QJsonArray::fromStringList(ev.spawnedCardIds)},
            {QStringLiteral("nextReplacementMode"), ev.nextReplacementMode},
            {QStringLiteral("summary"), ev.summaryLine},
            {QStringLiteral("state"), ev.state.toJson()}
        };
    }
    if (action == QLatin1String("plan-queue"))
    {
        const int ppd = qMax(1, parser.value(QStringLiteral("posts-per-day")).toInt());
        const int maxAge = qMax(0, parser.value(QStringLiteral("max-days-old")).toInt());
        const int maxPosts = qMax(1, parser.value(QStringLiteral("max-posts")).toInt());
        return runPlanQueueStep(workspace, ppd, maxAge, maxPosts, parser.isSet(QStringLiteral("force-during-cooldown")));
    }
    if (action == QLatin1String("publish-due"))
    {
        const bool dryRun = parser.isSet(QStringLiteral("dry-run"));
        const int maxPosts = qMax(1, parser.value(QStringLiteral("max-posts")).toInt());
        return runPublishDueStep(workspace, dryRun, maxPosts, parser.value(QStringLiteral("upload-url-override")));
    }

    // action == "daily-run"
    QJsonObject report{{QStringLiteral("ok"), true}, {QStringLiteral("workspace"), workspace}};
    if (!parser.isSet(QStringLiteral("skip-stats-sync")))
    {
        report.insert(
            QStringLiteral("statsSync"),
            runStatsSyncStep(
                workspace,
                !parser.isSet(QStringLiteral("skip-analytics")),
                parser.isSet(QStringLiteral("interactive-login")),
                parser.value(QStringLiteral("analytics-url-override"))));
    }
    {
        TableVideos videos(workspace);
        const auto refExp = SocialStatistics::summarizeReferenceExperiment(&videos);
        const auto ev = StrategyEvolution::evaluateAndEvolve(workspace, refExp, true);
        report.insert(QStringLiteral("evolution"), QJsonObject{
            {QStringLiteral("promotedWinners"), ev.promotedWinners},
            {QStringLiteral("discardedTrials"), ev.discardedTrials},
            {QStringLiteral("spawnedCards"), ev.spawnedCards},
            {QStringLiteral("spawnedCardIds"), QJsonArray::fromStringList(ev.spawnedCardIds)},
            {QStringLiteral("nextReplacementMode"), ev.nextReplacementMode},
            {QStringLiteral("summary"), ev.summaryLine}
        });
    }
    const int ppd = qMax(1, parser.value(QStringLiteral("posts-per-day")).toInt());
    const int maxAge = qMax(0, parser.value(QStringLiteral("max-days-old")).toInt());
    const int maxPosts = qMax(1, parser.value(QStringLiteral("max-posts")).toInt());
    const QJsonObject planRes = runPlanQueueStep(
        workspace, ppd, maxAge, maxPosts, parser.isSet(QStringLiteral("force-during-cooldown")));
    report.insert(QStringLiteral("planQueue"), planRes);

    if (!planRes.value(QStringLiteral("pausedForReachDrop")).toBool(false))
    {
        const QJsonObject pubRes = runPublishDueStep(
            workspace,
            parser.isSet(QStringLiteral("dry-run")),
            maxPosts,
            parser.value(QStringLiteral("upload-url-override")));
        report.insert(QStringLiteral("publishDue"), pubRes);
        if (!pubRes.value(QStringLiteral("ok")).toBool(true))
        {
            report.insert(QStringLiteral("ok"), false);
            if (outExitCode) *outExitCode = 1;
        }
    }
    return report;
}

int AutopilotCommand::run(const QStringList &arguments)
{
    int exitCode = 0;
    const QJsonObject result = runAction(arguments, &exitCode);
    if (result.contains(QStringLiteral("help")))
    {
        QTextStream(stdout) << result.value(QStringLiteral("help")).toString();
        return exitCode;
    }
    QTextStream(stdout) << QJsonDocument(result).toJson(QJsonDocument::Compact) << '\n';
    return exitCode;
}
