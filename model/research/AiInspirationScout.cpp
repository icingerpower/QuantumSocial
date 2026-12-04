// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "AiInspirationScout.h"

#include "AbstractCli.h"
#include "InspirationAdaptationMethod.h"
#include "ResearchStore.h"
#include "gui/panes/PaneResearch.h"
#include "model/accounts/AbstractSocialAccount.h"
#include "model/videos/SocialStatistics.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <algorithm>

namespace
{
QString jsonStr(const QJsonObject &obj, const char *key)
{
    return obj.value(QLatin1String(key)).toString();
}

bool isVideoFile(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("mp4") || ext == QLatin1String("mov") || ext == QLatin1String("webm");
}

QString extractFirstFrameToPng(const QString &videoPath, const QDir &targetDir, const QString &outName)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty() || !QFileInfo::exists(videoPath))
    {
        return {};
    }
    const QString outPath = targetDir.filePath(outName);
    QProcess proc;
    proc.start(ffmpeg, {
        QStringLiteral("-y"),
        QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-ss"), QStringLiteral("0.2"),
        QStringLiteral("-i"), videoPath,
        QStringLiteral("-frames:v"), QStringLiteral("1"),
        outPath
    });
    if (proc.waitForFinished(10000) && proc.exitCode() == 0 && QFileInfo::exists(outPath))
    {
        return outPath;
    }
    return {};
}

QJsonObject parseLooseJsonObject(const QString &rawOutput)
{
    QString cleaned = rawOutput.trimmed();
    if (cleaned.startsWith(QLatin1String("```")))
    {
        const int nl = cleaned.indexOf(QLatin1Char('\n'));
        if (nl >= 0)
        {
            cleaned = cleaned.mid(nl + 1).trimmed();
        }
        if (cleaned.endsWith(QLatin1String("```")))
        {
            cleaned.chop(3);
            cleaned = cleaned.trimmed();
        }
    }
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(cleaned.toUtf8(), &err);
    if (err.error == QJsonParseError::NoError && doc.isObject())
    {
        return doc.object();
    }
    const int firstBrace = cleaned.indexOf(QLatin1Char('{'));
    const int lastBrace = cleaned.lastIndexOf(QLatin1Char('}'));
    if (firstBrace >= 0 && lastBrace > firstBrace)
    {
        const QByteArray sub = cleaned.mid(firstBrace, lastBrace - firstBrace + 1).toUtf8();
        doc = QJsonDocument::fromJson(sub, &err);
        if (err.error == QJsonParseError::NoError && doc.isObject())
        {
            return doc.object();
        }
    }
    return {};
}
} // namespace

AiInspirationScout::Config AiInspirationScout::Config::fromProfile(const QJsonObject &profile)
{
    Config cfg;
    const QJsonObject obj = profile.value(QStringLiteral("aiScout")).toObject();
    if (obj.isEmpty())
    {
        return cfg;
    }
    cfg.enabled = obj.value(QStringLiteral("enabled")).toBool(false);
    cfg.browsePinterest = obj.value(QStringLiteral("browsePinterest")).toBool(true);
    cfg.browseTikTok = obj.value(QStringLiteral("browseTikTok")).toBool(true);
    cfg.browseKeywords = obj.value(QStringLiteral("browseKeywords")).toBool(true);
    cfg.browseRegisteredAccounts = obj.value(QStringLiteral("browseRegisteredAccounts")).toBool(true);
    cfg.allowAiPostProcess = obj.value(QStringLiteral("allowAiPostProcess")).toBool(true);
    cfg.splitMode = obj.value(QStringLiteral("splitMode")).toString(QStringLiteral("auto"));
    if (cfg.splitMode != QLatin1String("manual"))
    {
        cfg.splitMode = QStringLiteral("auto");
    }
    cfg.manualAiSharePct = qBound(0, obj.value(QStringLiteral("manualAiSharePct")).toInt(50), 100);
    cfg.minActiveAiPool = qBound(1, obj.value(QStringLiteral("minActiveAiPool")).toInt(8), 100);
    cfg.maxCandidatesPerRun = qBound(2, obj.value(QStringLiteral("maxCandidatesPerRun")).toInt(10), 40);
    cfg.maxPicksPerRun = qBound(1, obj.value(QStringLiteral("maxPicksPerRun")).toInt(4), 20);
    cfg.customStyleGuidance = obj.value(QStringLiteral("customStyleGuidance")).toString().trimmed();
    return cfg;
}

void AiInspirationScout::Config::writeToProfile(QJsonObject &profile) const
{
    QJsonObject obj = profile.value(QStringLiteral("aiScout")).toObject();
    obj.insert(QStringLiteral("enabled"), enabled);
    obj.insert(QStringLiteral("browsePinterest"), browsePinterest);
    obj.insert(QStringLiteral("browseTikTok"), browseTikTok);
    obj.insert(QStringLiteral("browseKeywords"), browseKeywords);
    obj.insert(QStringLiteral("browseRegisteredAccounts"), browseRegisteredAccounts);
    obj.insert(QStringLiteral("allowAiPostProcess"), allowAiPostProcess);
    obj.insert(QStringLiteral("splitMode"), splitMode == QLatin1String("manual") ? QStringLiteral("manual") : QStringLiteral("auto"));
    obj.insert(QStringLiteral("manualAiSharePct"), qBound(0, manualAiSharePct, 100));
    obj.insert(QStringLiteral("minActiveAiPool"), qBound(1, minActiveAiPool, 100));
    obj.insert(QStringLiteral("maxCandidatesPerRun"), qBound(2, maxCandidatesPerRun, 40));
    obj.insert(QStringLiteral("maxPicksPerRun"), qBound(1, maxPicksPerRun, 20));
    obj.insert(QStringLiteral("customStyleGuidance"), customStyleGuidance.trimmed());
    profile.insert(QStringLiteral("aiScout"), obj);
}

int AiInspirationScout::activeAiReferenceCount(const ResearchStore *store, const QString &accountId)
{
    if (!store || accountId.isEmpty())
    {
        return 0;
    }
    int count = 0;
    for (const QJsonValue &v : store->references())
    {
        const QJsonObject r = v.toObject();
        if (jsonStr(r, "accountId") == accountId && jsonStr(r, "status") == QLatin1String("ai_approved"))
        {
            ++count;
        }
    }
    return count;
}

int AiInspirationScout::effectiveAiSharePct(const Config &config, const TableVideos *videos)
{
    if (!config.enabled)
    {
        return 0;
    }
    if (config.splitMode == QLatin1String("manual"))
    {
        return qBound(0, config.manualAiSharePct, 100);
    }
    if (!videos)
    {
        return 50;
    }
    return SocialStatistics::summarizeReferenceExperiment(videos).recommendedAiSharePct;
}

QString AiInspirationScout::riskyReferenceReason(const QString &title,
                                                 const QString &author,
                                                 const QString &url)
{
    const QString lowerTitle = title.trimmed().toLower();
    const QString lowerAuthor = author.trimmed().toLower();
    const QString lowerUrl = url.trimmed().toLower();
    const QString combined = lowerTitle + QLatin1Char(' ') + lowerAuthor + QLatin1Char(' ') + lowerUrl;

    // Known male-gaze / shoe-fetish accounts and keywords proven to skew interactions male with near-zero saves
    static const QStringList kMaleGazeHandles = {
        QStringLiteral("missheels077"),
        QStringLiteral("shoes_of_hollywood"),
        QStringLiteral("sexyheelsx"),
        QStringLiteral("pinknovacat"),
        QStringLiteral("toohotdoll"),
        QStringLiteral("vicentenadal"),
        QStringLiteral("blondematurebeauty"),
        QStringLiteral("emmasirusinheels")
    };
    for (const QString &handle : kMaleGazeHandles)
    {
        if (lowerAuthor.contains(handle) || lowerUrl.contains(handle))
        {
            return QStringLiteral("male_gaze_account: @%1").arg(handle);
        }
    }

    static const QStringList kMaleGazeKeywords = {
        QStringLiteral("trample"),
        QStringLiteral("shoeplay"),
        QStringLiteral("footfetish"),
        QStringLiteral("foot fetish"),
        QStringLiteral("heel fetish"),
        QStringLiteral("dangling"),
        QStringLiteral("uber driver"),
        QStringLiteral("just playing around with my favorite heels")
    };
    for (const QString &kw : kMaleGazeKeywords)
    {
        if (combined.contains(kw))
        {
            return QStringLiteral("male_gaze_keyword: \"%1\"").arg(kw);
        }
    }

    // Pure luxury brand-dependent unboxings / reseller spam cannot be reproduced with our own brand
    if (lowerTitle.contains(QLatin1String("unboxing"))
        || lowerTitle.contains(QLatin1String("dm me for the order"))
        || lowerTitle.contains(QLatin1String("available in sizes")))
    {
        return QStringLiteral("brand_dependent_or_reseller: \"%1\"").arg(title.left(60));
    }

    return QString{};
}

AiInspirationScout::BrowseTarget AiInspirationScout::selectNextBrowseTarget(
    const ResearchStore *store,
    const QString &accountId,
    const QStringList &checkedProductIds,
    const Config &config,
    int rotationCursor)
{
    BrowseTarget out;
    if (!store || accountId.isEmpty())
    {
        return out;
    }

    QStringList platforms;
    if (config.browsePinterest) platforms << QStringLiteral("pinterest");
    if (config.browseTikTok) platforms << QStringLiteral("tiktok");
    if (platforms.isEmpty())
    {
        platforms << QStringLiteral("pinterest");
    }

    // Build candidate list alternating between Registered Accounts and Product Keywords across platforms
    QList<BrowseTarget> accountTargets;
    if (config.browseRegisteredAccounts)
    {
        for (const QString &plat : platforms)
        {
            QList<QJsonObject> infs;
            for (const QJsonValue &v : store->influencers(accountId, plat))
            {
                infs.append(v.toObject());
            }
            // Prioritize never-checked / oldest-checked registered accounts first
            std::stable_sort(infs.begin(), infs.end(), [](const QJsonObject &a, const QJsonObject &b) {
                const QString ca = jsonStr(a, "lastCheckedAt");
                const QString cb = jsonStr(b, "lastCheckedAt");
                if (ca.isEmpty() != cb.isEmpty())
                {
                    return ca.isEmpty();
                }
                return ca < cb;
            });
            for (const QJsonObject &inf : infs)
            {
                const QString url = jsonStr(inf, "url").trimmed();
                if (url.isEmpty()) continue;
                BrowseTarget bt;
                bt.platformId = plat;
                bt.queryOrUrl = url;
                bt.influencerId = jsonStr(inf, "id");
                bt.description = QObject::tr("%1 account %2").arg(plat, jsonStr(inf, "handle"));
                accountTargets.append(bt);
            }
        }
    }

    QList<BrowseTarget> keywordTargets;
    if (config.browseKeywords)
    {
        const QJsonObject profile = store->profile(accountId);
        QList<QJsonObject> candidateProducts;
        for (const QString &pid : checkedProductIds)
        {
            const QJsonObject p = store->product(pid);
            if (!p.isEmpty() && ResearchStore::productRestriction(p, profile).isEmpty())
            {
                candidateProducts.append(p);
            }
        }
        if (candidateProducts.isEmpty())
        {
            for (const QJsonValue &v : store->products())
            {
                const QJsonObject p = v.toObject();
                if (ResearchStore::productRestriction(p, profile).isEmpty())
                {
                    candidateProducts.append(p);
                }
            }
        }
        for (int i = 0; i < candidateProducts.size(); ++i)
        {
            const QJsonObject &prod = candidateProducts.at(i);
            const QString query = PaneResearch::defaultSpyQueryForProduct(prod);
            if (query.isEmpty()) continue;
            const QString plat = platforms.at(i % platforms.size());
            BrowseTarget bt;
            bt.platformId = plat;
            bt.queryOrUrl = query;
            bt.productId = jsonStr(prod, "id");
            bt.description = QObject::tr("%1 search \"%2\"").arg(plat, query);
            keywordTargets.append(bt);
        }
    }

    QList<BrowseTarget> interleaved;
    const int maxLen = qMax(accountTargets.size(), keywordTargets.size());
    for (int i = 0; i < maxLen; ++i)
    {
        if (i < accountTargets.size()) interleaved.append(accountTargets.at(i));
        if (i < keywordTargets.size()) interleaved.append(keywordTargets.at(i));
    }

    if (interleaved.isEmpty())
    {
        return out;
    }
    out = interleaved.at(qMax(0, rotationCursor) % interleaved.size());
    if (!config.spyUrlOverride.trimmed().isEmpty())
    {
        out.queryOrUrl = config.spyUrlOverride.trimmed();
    }
    return out;
}

QCoro::Task<AiInspirationScout::ScoutRunResult> AiInspirationScout::runScoutPass(
    ResearchStore *store,
    const QString &accountId,
    const QStringList &checkedProductIds,
    const Config &config,
    AbstractCli *promptCli,
    AbstractCli *imageCli,
    const TableVideos *videos,
    std::function<void(const QString &)> logCallback,
    std::shared_ptr<bool> cancelToken)
{
    ScoutRunResult res;
    const auto emitLog = [&](const QString &msg) {
        if (logCallback)
        {
            logCallback(msg);
        }
    };

    if (!store || accountId.isEmpty() || !promptCli)
    {
        res.errorMessage = QObject::tr("Missing ResearchStore, account, or Content CLI for AI Scout.");
        co_return res;
    }

    // Advance & persist scouting cursor in profile so each pass explores the next account/keyword!
    QJsonObject profile = store->profile(accountId);
    const int cursor = profile.value(QStringLiteral("aiScoutCursor")).toInt(0);
    const BrowseTarget target = selectNextBrowseTarget(store, accountId, checkedProductIds, config, cursor);
    if (target.platformId.isEmpty() || target.queryOrUrl.isEmpty())
    {
        res.errorMessage = QObject::tr("No eligible products or registered social accounts configured for AI Scout.");
        co_return res;
    }

    const auto *platform = AbstractSocialAccount::ALL_SOCIAL_ACCOUNTS().value(target.platformId, nullptr);
    if (!platform || !platform->supportsSpyScrollAndSave())
    {
        res.errorMessage = QObject::tr("Platform %1 does not support scouting.").arg(target.platformId);
        co_return res;
    }

    profile.insert(QStringLiteral("aiScoutCursor"), cursor + 1);
    store->setProfile(accountId, profile);

    res.attempted = true;
    res.platformId = target.platformId;
    res.targetDescription = target.description;

    emitLog(QObject::tr("🤖 AI Scout: browsing %1 (up to %2 candidate(s))…")
                .arg(target.description)
                .arg(config.maxCandidatesPerRun));

    const QString downloadDir = store->directory().filePath(QStringLiteral("spy_downloads"));
    QDir().mkpath(downloadDir);
    const QJsonObject spyContext = store->spyContextPayload(accountId, target.platformId);

    // Copy all coroutine locals explicitly before co_await.
    // Pass minEngagement=0 and maxDaysOld=0 so grid cards missing inline DOM stat/date badges
    // (common on Pinterest/TikTok search grids) are harvested for the Vision AI Jury to inspect visually!
    const QString targetQueryCopy = target.queryOrUrl;
    const QString targetPlatCopy = target.platformId;
    const QString targetInfCopy = target.influencerId;
    const QString targetProdCopy = target.productId;
    const int maxCandCopy = config.maxCandidatesPerRun;

    const AbstractSocialAccount::SpyResult spyRes = co_await platform->spyScrollAndSaveMode(
        targetQueryCopy,
        downloadDir,
        maxCandCopy,
        AbstractSocialAccount::SpyMode::AutoScroll,
        0,
        spyContext,
        0);

    if (cancelToken && *cancelToken)
    {
        res.errorMessage = QObject::tr("Cancelled.");
        co_return res;
    }

    res.browsedCount = qMax(spyRes.browsedCount, int(spyRes.posts.size()) + spyRes.rejectedCount);
    if (!targetInfCopy.isEmpty())
    {
        store->recordInfluencerActivity(targetInfCopy, true, false, 0);
    }

    if (spyRes.posts.isEmpty())
    {
        res.errorMessage = spyRes.errorMessage.isEmpty()
            ? QObject::tr("0 new candidate posts found on %1.").arg(target.description)
            : spyRes.errorMessage;
        emitLog(QObject::tr("🤖 AI Scout: %1").arg(res.errorMessage));
        co_return res;
    }

    // Filter out any already-saved or rejected URLs and stage visual frames for the Vision AI Jury
    QTemporaryDir evalTmp;
    const QDir evalDir(evalTmp.path());

    struct StagedCandidate
    {
        AbstractSocialAccount::SpyPost post;
        QString stagedFrameFile;
        bool isVideo = false;
    };
    QList<StagedCandidate> staged;
    for (const auto &p : spyRes.posts)
    {
        if (p.localMediaPath.isEmpty() || !QFileInfo::exists(p.localMediaPath))
        {
            continue;
        }
        if (!p.postUrl.isEmpty() && store->isRejectedUrl(accountId, p.postUrl))
        {
            continue;
        }
        const int idx = staged.size() + 1;
        StagedCandidate sc;
        sc.post = p;
        sc.isVideo = isVideoFile(p.localMediaPath);
        if (sc.isVideo)
        {
            const QString frameName = QStringLiteral("candidate_%1.png").arg(idx, 2, 10, QLatin1Char('0'));
            const QString extracted = extractFirstFrameToPng(p.localMediaPath, evalDir, frameName);
            if (extracted.isEmpty())
            {
                continue;
            }
            sc.stagedFrameFile = frameName;
        }
        else
        {
            const QString ext = QFileInfo(p.localMediaPath).suffix().isEmpty()
                ? QStringLiteral("jpg")
                : QFileInfo(p.localMediaPath).suffix().toLower();
            const QString frameName = QStringLiteral("candidate_%1.%2").arg(idx, 2, 10, QLatin1Char('0')).arg(ext);
            if (!QFile::copy(p.localMediaPath, evalDir.filePath(frameName)))
            {
                continue;
            }
            sc.stagedFrameFile = frameName;
        }
        staged.append(sc);
        if (staged.size() >= 12)
        {
            break;
        }
    }

    if (staged.isEmpty())
    {
        res.errorMessage = QObject::tr("Downloaded candidates had no readable visual frames.");
        co_return res;
    }

    res.evaluatedCount = staged.size();

    // Stage up to 3 representative product photos so the AI visually matches our catalog
    QStringList productSummaryLines;
    QList<QJsonObject> sampleProducts;
    for (const QString &pid : checkedProductIds)
    {
        const QJsonObject p = store->product(pid);
        if (!p.isEmpty() && QFileInfo::exists(jsonStr(p, "localImage")))
        {
            sampleProducts.append(p);
            if (sampleProducts.size() >= 3) break;
        }
    }
    if (sampleProducts.isEmpty())
    {
        for (const QJsonValue &v : store->products())
        {
            const QJsonObject p = v.toObject();
            if (ResearchStore::productRestriction(p, profile).isEmpty()
                && QFileInfo::exists(jsonStr(p, "localImage")))
            {
                sampleProducts.append(p);
                if (sampleProducts.size() >= 3) break;
            }
        }
    }
    for (int i = 0; i < sampleProducts.size(); ++i)
    {
        const QJsonObject &p = sampleProducts.at(i);
        const QString img = jsonStr(p, "localImage");
        const QString ext = QFileInfo(img).suffix().isEmpty() ? QStringLiteral("jpg") : QFileInfo(img).suffix().toLower();
        const QString prodFileName = QStringLiteral("our_product_%1.%2").arg(i + 1).arg(ext);
        QFile::copy(img, evalDir.filePath(prodFileName));
        productSummaryLines << QStringLiteral("  - %1: %2 (%3)")
                                   .arg(prodFileName, jsonStr(p, "title"), jsonStr(p, "color"));
    }

    // Gather account performance learning signals (what beat the benchmark vs what flopped)
    QString learningBlock;
    if (videos)
    {
        const auto exp = SocialStatistics::summarizeReferenceExperiment(videos);
        QStringList winners;
        QStringList flops;
        for (const auto &rp : exp.references)
        {
            const QJsonObject rObj = store->reference(rp.referenceId);
            const QString title = jsonStr(rObj, "title");
            if (rp.isWinner && winners.size() < 3)
            {
                winners << QStringLiteral("  - WINNER (%1 avg views, pickedBy=%2): \"%3\"")
                               .arg(qRound64(rp.avgViews))
                               .arg(rp.referenceOrigin, title);
            }
            else if (rp.isRetired && flops.size() < 3)
            {
                flops << QStringLiteral("  - FLOP (%1 flops across %2 products): \"%3\"")
                             .arg(rp.lowPerformerCount)
                             .arg(rp.distinctProductCount)
                             .arg(title);
            }
        }
        if (!winners.isEmpty() || !flops.isEmpty())
        {
            learningBlock = QStringLiteral("\nHistorical performance on our social account:\n")
                + winners.join(QLatin1Char('\n'))
                + (winners.isEmpty() ? QString{} : QStringLiteral("\n"))
                + flops.join(QLatin1Char('\n')) + QLatin1Char('\n');
        }
    }

    QStringList candLines;
    const QString primaryProdTitle = sampleProducts.isEmpty()
        ? QStringLiteral("women's fashion footwear")
        : jsonStr(sampleProducts.first(), "title");
    const QString seasonRule = InspirationAdaptationMethod::seasonalGuardrailInstruction(primaryProdTitle);

    for (int i = 0; i < staged.size(); ++i)
    {
        const auto &sc = staged.at(i);
        candLines << QStringLiteral("  - index=%1, file=%2, mediaType=%3, title=\"%4\", views=%5, likes=%6, shares=%7")
                         .arg(i + 1)
                         .arg(sc.stagedFrameFile)
                         .arg(sc.isVideo ? QStringLiteral("video") : QStringLiteral("image"))
                         .arg(sc.post.title.left(100))
                         .arg(sc.post.views)
                         .arg(sc.post.likes)
                         .arg(sc.post.shares);
    }

    const QString customGuideLine = config.customStyleGuidance.isEmpty()
        ? QString{}
        : QStringLiteral("\nBrand aesthetic preference: %1\n").arg(config.customStyleGuidance);

    const QString juryPrompt = QStringLiteral(
        "You are an elite luxury women's fashion creative director and conversion analyst.\n"
        "Visually inspect the candidate social media files in the current directory AND compare them against our product files:\n"
        "%1\n"
        "Candidates to inspect visually:\n"
        "%2\n"
        "Seasonal & weather rule:\n%3\n"
        "%4%5"
        "Do NOT judge solely by raw views/likes. Visually analyze each candidate image on 5 dimensions:\n"
        "  1. productMatch (0-10): Are the shoes/legs/product area clearly visible at a flattering, natural camera angle where we can swap in our footwear seamlessly?\n"
        "  2. femaleAppeal (0-10): Would stylish women SAVE this for outfit/shopping inspiration (e.g., boutique jeans try-on, winter coat & tights street style, chic lounge midi dress), rather than passive male-gaze scrolling?\n"
        "  3. productSpotlight (0-10): Does the visual composition naturally draw the eye to the footwear/product rather than hiding it in clutter?\n"
        "  4. seasonalClash (true/false): True if snow/winter gear in summer, beachwear in winter, or summer sandals in snow.\n"
        "  5. triageVerdict (MANDATORY Brand-Dependency & Male-Gaze Gate):\n"
        "     - \"pure_inspiration\": 100% of appeal comes from wearable styling, boutique try-on, color harmony, or venue mood with zero brand-flex or male-gaze bait.\n"
        "     - \"reproducible_via_elements\": A luxury brand appears, BUT the true viral driver is transferable (setting, try_on_action, camera_angle, lighting, outfit_pairing) — list those in \"reproducibleDrivers\" and strip brand logos/packaging.\n"
        "     - \"reject_brand_dependent\": Virality depends mainly on luxury unboxing, red-sole/logo clout, or designer prestige (skip!).\n"
        "     - \"reject_male_gaze\": Fetish/shoeplay framing, trampling, car-pedal POV, bare-buttock micro-dress rear shots in empty rooms, or worm's-eye under-hem angles (skip!).\n\n"
        "STYLE-DNA EXTRACTION & AUTONOMOUS POST-PROCESSING:\n"
        "For any candidate worth picking (triageVerdict in [\"pure_inspiration\", \"reproducible_via_elements\"], overallScore >= 7.2, productMatch >= 7, femaleAppeal >= 7, productSpotlight >= 7, seasonalClash == false):\n"
        "  - Populate \"styleDna\" capturing reusable non-trademark visual DNA: lightingMood, cameraFraming, outfitFormula, venueSetting, actionGesture.\n"
        "  - Set \"needsPostProcess\": true ONLY if changing/refining something will materially improve consistency or quality — "
        "for example: removing overlaid TikTok/Pinterest caption text or watermarks, replacing an awkward/cropped/distracting model face "
        "with a poised consistent editorial female model face, cleaning up a messy background, or unifying lighting.\n"
        "  - If the image is already clean and cohesive, set \"needsPostProcess\": false.\n\n"
        "Return ONLY valid JSON (no markdown commentary) with this exact schema:\n"
        "{\n"
        "  \"evaluations\": [\n"
        "    {\n"
        "      \"index\": 1,\n"
        "      \"verdict\": \"pick\" | \"skip\",\n"
        "      \"triageVerdict\": \"pure_inspiration\" | \"reproducible_via_elements\" | \"reject_brand_dependent\" | \"reject_male_gaze\",\n"
        "      \"reproducibleDrivers\": [\"try_on_action\", \"outfit_pairing\", \"lighting\"],\n"
        "      \"detectedBrands\": [],\n"
        "      \"styleDna\": {\"lightingMood\": \"...\", \"cameraFraming\": \"...\", \"outfitFormula\": \"...\", \"venueSetting\": \"...\", \"actionGesture\": \"...\"},\n"
        "      \"productMatch\": 8.5,\n"
        "      \"femaleAppeal\": 9.0,\n"
        "      \"productSpotlight\": 8.5,\n"
        "      \"seasonalClash\": false,\n"
        "      \"overallScore\": 8.7,\n"
        "      \"reason\": \"Short concrete visual justification\",\n"
        "      \"adaptationNotes\": \"How to adapt camera angle, styling, and motion for our product\",\n"
        "      \"needsPostProcess\": true,\n"
        "      \"postProcessActions\": [\"remove_text\", \"change_face\", \"refine_background\"],\n"
        "      \"postProcessInstruction\": \"Exact image-editing instruction preserving pose, camera angle, and leg/shoe placement\"\n"
        "    }\n"
        "  ]\n"
        "}")
        .arg(productSummaryLines.join(QLatin1Char('\n')),
             candLines.join(QLatin1Char('\n')),
             seasonRule,
             customGuideLine,
             learningBlock);

    emitLog(QObject::tr("🤖 AI Scout: Vision Jury inspecting %1 candidate image(s) for product match, female appeal & product spotlight…")
                .arg(staged.size()));

    const QString evalDirPath = evalDir.absolutePath();
    CliRunResult juryReply;
    juryReply = co_await promptCli->runPrompt(juryPrompt, evalDirPath);
    if (cancelToken && *cancelToken)
    {
        res.errorMessage = QObject::tr("Cancelled.");
        co_return res;
    }

    const QJsonObject juryJson = parseLooseJsonObject(juryReply.output);
    const QJsonArray evalArr = juryJson.value(QStringLiteral("evaluations")).toArray();
    if (evalArr.isEmpty())
    {
        res.errorMessage = QObject::tr("Vision Jury returned no valid JSON evaluations.");
        emitLog(QObject::tr("⚠ AI Scout: %1").arg(res.errorMessage));
        co_return res;
    }

    QList<CandidateVerdict> winners;
    QStringList skippedUrls;
    for (const QJsonValue &evVal : evalArr)
    {
        const QJsonObject eo = evVal.toObject();
        const int idx = eo.value(QStringLiteral("index")).toInt(0);
        if (idx < 1 || idx > staged.size())
        {
            continue;
        }
        CandidateVerdict cv;
        cv.index = idx;
        cv.productMatch = eo.value(QStringLiteral("productMatch")).toDouble(0.0);
        cv.femaleAppeal = eo.value(QStringLiteral("femaleAppeal")).toDouble(0.0);
        cv.productSpotlight = eo.value(QStringLiteral("productSpotlight")).toDouble(0.0);
        cv.seasonalClash = eo.value(QStringLiteral("seasonalClash")).toBool(false);
        cv.overallScore = eo.value(QStringLiteral("overallScore")).toDouble(
            (cv.productMatch + cv.femaleAppeal + cv.productSpotlight) / 3.0);
        cv.triageVerdict = eo.value(QStringLiteral("triageVerdict")).toString().trimmed().toLower();
        for (const QJsonValue &dv : eo.value(QStringLiteral("reproducibleDrivers")).toArray())
        {
            if (!dv.toString().trimmed().isEmpty())
            {
                cv.reproducibleDrivers << dv.toString().trimmed();
            }
        }
        for (const QJsonValue &bv : eo.value(QStringLiteral("detectedBrands")).toArray())
        {
            if (!bv.toString().trimmed().isEmpty())
            {
                cv.detectedBrands << bv.toString().trimmed();
            }
        }
        cv.styleDna = eo.value(QStringLiteral("styleDna")).toObject();
        cv.reason = eo.value(QStringLiteral("reason")).toString().trimmed();
        cv.adaptationNotes = eo.value(QStringLiteral("adaptationNotes")).toString().trimmed();
        cv.needsPostProcess = eo.value(QStringLiteral("needsPostProcess")).toBool(false);
        for (const QJsonValue &act : eo.value(QStringLiteral("postProcessActions")).toArray())
        {
            if (!act.toString().trimmed().isEmpty())
            {
                cv.postProcessActions << act.toString().trimmed();
            }
        }
        cv.postProcessInstruction = eo.value(QStringLiteral("postProcessInstruction")).toString().trimmed();
        const QString verdictStr = eo.value(QStringLiteral("verdict")).toString().trimmed().toLower();
        const bool triageRejected = (cv.triageVerdict == QLatin1String("reject_brand_dependent")
                                     || cv.triageVerdict == QLatin1String("reject_male_gaze"));
        const QString riskyWhy = riskyReferenceReason(
            staged.at(idx - 1).post.title,
            staged.at(idx - 1).post.author,
            staged.at(idx - 1).post.postUrl);
        cv.pick = (verdictStr == QLatin1String("pick")
                   && !cv.seasonalClash
                   && !triageRejected
                   && riskyWhy.isEmpty()
                   && cv.overallScore >= 7.2
                   && cv.productMatch >= 7.0
                   && cv.femaleAppeal >= 7.0
                   && cv.productSpotlight >= 7.0);

        if (cv.pick)
        {
            winners.append(cv);
        }
        else
        {
            const QString u = staged.at(idx - 1).post.postUrl;
            if (!u.isEmpty())
            {
                skippedUrls << u;
            }
        }
    }

    std::sort(winners.begin(), winners.end(), [](const CandidateVerdict &a, const CandidateVerdict &b) {
        return a.overallScore > b.overallScore;
    });
    while (winners.size() > config.maxPicksPerRun)
    {
        const QString overflowUrl = staged.at(winners.last().index - 1).post.postUrl;
        if (!overflowUrl.isEmpty())
        {
            skippedUrls << overflowUrl;
        }
        winners.removeLast();
    }

    if (!skippedUrls.isEmpty())
    {
        store->recordAiSkippedUrls(accountId, skippedUrls);
        res.skippedCount = skippedUrls.size();
    }

    // Stage 3: Save winners as ai_approved and run autonomous AI post-processing whenever requested!
    for (int wIdx = 0; wIdx < winners.size(); ++wIdx)
    {
        if (cancelToken && *cancelToken)
        {
            break;
        }
        const CandidateVerdict cv = winners.at(wIdx);
        const StagedCandidate sc = staged.at(cv.index - 1);
        const QString title = sc.post.title.trimmed().isEmpty()
            ? QStringLiteral("AI Pick (%1)").arg(targetPlatCopy)
            : sc.post.title.trimmed();

        const QString refId = store->addReference(accountId, sc.post.postUrl, title, sc.post.localMediaPath);
        if (refId.isEmpty())
        {
            continue;
        }

        QJsonObject statsObj;
        if (sc.post.views >= 0) statsObj.insert(QStringLiteral("views"), sc.post.views);
        if (sc.post.likes >= 0) statsObj.insert(QStringLiteral("likes"), sc.post.likes);
        if (sc.post.comments >= 0) statsObj.insert(QStringLiteral("comments"), sc.post.comments);
        if (sc.post.shares >= 0)
        {
            statsObj.insert(QStringLiteral("shares"), sc.post.shares);
            if (targetPlatCopy == QLatin1String("pinterest"))
            {
                statsObj.insert(QStringLiteral("saves"), sc.post.shares);
            }
        }
        if (!sc.post.author.isEmpty()) statsObj.insert(QStringLiteral("author"), sc.post.author);
        if (!sc.post.publishedAt.isEmpty()) statsObj.insert(QStringLiteral("publishedAt"), sc.post.publishedAt);

        QJsonObject patch;
        if (!statsObj.isEmpty()) patch.insert(QStringLiteral("stats"), statsObj);
        if (!cv.adaptationNotes.isEmpty()) patch.insert(QStringLiteral("notes"), cv.adaptationNotes);
        if (!targetProdCopy.isEmpty()) patch.insert(QStringLiteral("productId"), targetProdCopy);
        if (!patch.isEmpty())
        {
            store->updateReference(refId, patch);
        }

        QJsonObject aiMeta;
        aiMeta.insert(QStringLiteral("overallScore"), cv.overallScore);
        aiMeta.insert(QStringLiteral("productMatch"), cv.productMatch);
        aiMeta.insert(QStringLiteral("femaleAppeal"), cv.femaleAppeal);
        aiMeta.insert(QStringLiteral("productSpotlight"), cv.productSpotlight);
        if (!cv.triageVerdict.isEmpty()) aiMeta.insert(QStringLiteral("triageVerdict"), cv.triageVerdict);
        if (!cv.reproducibleDrivers.isEmpty()) aiMeta.insert(QStringLiteral("reproducibleDrivers"), QJsonArray::fromStringList(cv.reproducibleDrivers));
        if (!cv.detectedBrands.isEmpty()) aiMeta.insert(QStringLiteral("detectedBrands"), QJsonArray::fromStringList(cv.detectedBrands));
        if (!cv.styleDna.isEmpty()) aiMeta.insert(QStringLiteral("styleDna"), cv.styleDna);
        aiMeta.insert(QStringLiteral("reason"), cv.reason);
        aiMeta.insert(QStringLiteral("needsPostProcess"), cv.needsPostProcess);
        aiMeta.insert(QStringLiteral("postProcessActions"), QJsonArray::fromStringList(cv.postProcessActions));
        aiMeta.insert(QStringLiteral("postProcessInstruction"), cv.postProcessInstruction);
        aiMeta.insert(QStringLiteral("sourcePlatform"), targetPlatCopy);
        aiMeta.insert(QStringLiteral("sourceQuery"), targetQueryCopy);
        aiMeta.insert(QStringLiteral("sourceKind"), targetInfCopy.isEmpty() ? QStringLiteral("keyword") : QStringLiteral("account"));
        aiMeta.insert(QStringLiteral("postProcessed"), false);

        const QString reasonLine = QObject::tr("AI Pick (%1/10 · match=%2, appeal=%3, spotlight=%4): %5")
            .arg(QString::number(cv.overallScore, 'f', 1))
            .arg(QString::number(cv.productMatch, 'f', 1))
            .arg(QString::number(cv.femaleAppeal, 'f', 1))
            .arg(QString::number(cv.productSpotlight, 'f', 1))
            .arg(cv.reason);

        if (!store->aiApproveReference(refId, aiMeta, reasonLine))
        {
            continue;
        }

        ++res.pickedCount;
        res.pickedReferenceIds << refId;
        store->recordInfluencerPickByAuthorOrUrl(accountId, targetPlatCopy, sc.post.author, sc.post.postUrl);

        // Run autonomous source image post-processing if the AI decided it needs cleaning/uniformizing!
        if (config.allowAiPostProcess
            && cv.needsPostProcess
            && !cv.postProcessInstruction.isEmpty()
            && imageCli
            && imageCli->canGenImages())
        {
            QTemporaryDir ppTmp;
            const QDir ppDir(ppTmp.path());
            const QString srcFramePath = evalDir.filePath(sc.stagedFrameFile);
            const QString srcExt = QFileInfo(srcFramePath).suffix().isEmpty()
                ? QStringLiteral("png")
                : QFileInfo(srcFramePath).suffix().toLower();
            const QString inName = QStringLiteral("source_reference.") + srcExt;
            const QString outName = QStringLiteral("post_processed_reference.png");
            if (QFile::copy(srcFramePath, ppDir.filePath(inName)))
            {
                emitLog(QObject::tr("✨ AI Post-Process [%1]: %2 (%3)…")
                            .arg(title.left(36),
                                 cv.postProcessActions.join(QStringLiteral(", ")),
                                 cv.postProcessInstruction.left(90)));
                const QString ppPrompt = QStringLiteral(
                    "Edit image %1 and write the improved result to %2 in the current directory.\n"
                    "STRICT PRESERVATION: Keep the exact camera angle, leg/foot framing, body posture, and footwear placement from %1.\n"
                    "POST-PROCESSING INSTRUCTION: %3\n"
                    "%4"
                    "Output a clean, high-resolution, photorealistic editorial vertical image at %2 with zero text overlays or watermarks.")
                    .arg(inName,
                         outName,
                         cv.postProcessInstruction,
                         seasonRule.isEmpty() ? QString{} : (seasonRule + QLatin1Char('\n')));

                const QString ppDirPath = ppDir.absolutePath();
                CliRunResult ppReply;
                ppReply = co_await imageCli->runPrompt(ppPrompt, ppDirPath);
                Q_UNUSED(ppReply);
                const QString producedPath = ppDir.filePath(outName);
                QImageReader reader(producedPath);
                const QSize sz = reader.size();
                if (QFileInfo::exists(producedPath) && sz.isValid() && qMax(sz.width(), sz.height()) >= 120)
                {
                    if (store->attachPostProcessedMedia(refId, producedPath, cv.postProcessInstruction))
                    {
                        ++res.postProcessedCount;
                    }
                }
            }
        }
    }

    if (!targetInfCopy.isEmpty() && res.pickedCount > 0)
    {
        store->recordInfluencerActivity(targetInfCopy, true, true, res.pickedCount);
    }

    store->recordSpySession(accountId, QJsonObject{
        {QStringLiteral("platform"), platform->getName()},
        {QStringLiteral("platformId"), targetPlatCopy},
        {QStringLiteral("query"), targetQueryCopy},
        {QStringLiteral("mode"), QStringLiteral("ai_scout")},
        {QStringLiteral("browsedCount"), res.browsedCount},
        {QStringLiteral("savedCount"), res.pickedCount},
        {QStringLiteral("rejectedCount"), res.skippedCount}
    });

    emitLog(QObject::tr("✓ AI Scout finished on %1: inspected %2, picked %3 (%4 post-processed, %5 skipped).")
                .arg(target.description)
                .arg(res.evaluatedCount)
                .arg(res.pickedCount)
                .arg(res.postProcessedCount)
                .arg(res.skippedCount));
    co_return res;
}
