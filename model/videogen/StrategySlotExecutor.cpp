// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1.
#pragma GCC optimize("O1")

#include "StrategySlotExecutor.h"

#include "UpgradeOverlayComposer.h"
#include "VideoClipProcessing.h"
#include "../research/InspirationAdaptationMethod.h"
#include "../research/ResearchStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>

namespace {

void logMsg(const StrategySlotExecutor::Context &ctx, const QString &msg)
{
    if (ctx.logProgress)
    {
        ctx.logProgress(QStringLiteral("[%1] %2").arg(ctx.slotTag, msg));
    }
}

bool cancelled(const StrategySlotExecutor::Context &ctx)
{
    return ctx.isCancelled && ctx.isCancelled();
}

QString productLocalImage(const QJsonObject &prod)
{
    for (const QString &key : {QStringLiteral("localImagePath"), QStringLiteral("localImage"),
                               QStringLiteral("imagePath"), QStringLiteral("image")})
    {
        const QString p = prod.value(key).toString().trimmed();
        if (!p.isEmpty() && QFileInfo::exists(p)) return p;
    }
    for (const QJsonValue &iv : prod.value(QStringLiteral("images")).toArray())
    {
        const QString p = iv.toString().trimmed();
        if (!p.isEmpty() && QFileInfo::exists(p)) return p;
    }
    return {};
}

QString stageCopyToDir(const QString &srcPath, const QString &destDir, const QString &fileName)
{
    if (srcPath.trimmed().isEmpty() || !QFileInfo::exists(srcPath))
    {
        return {};
    }
    QDir().mkpath(destDir);
    const QString dst = QDir(destDir).filePath(fileName);
    if (QFileInfo::exists(dst))
    {
        QFile::remove(dst);
    }
    if (QFile::copy(srcPath, dst))
    {
        return dst;
    }
    return srcPath;
}

QString shortTagForProduct(const QJsonObject &prod)
{
    const QString existing = prod.value(QStringLiteral("shortTag2Words")).toString().trimmed();
    if (!existing.isEmpty()) return existing;
    const QString title = prod.value(QStringLiteral("title")).toString(
        prod.value(QStringLiteral("name")).toString());
    const QString ptype = prod.value(QStringLiteral("productType")).toString(
        prod.value(QStringLiteral("category")).toString());
    return McpCatalogClient::makeTwoWordProductTag(title, ptype);
}

QString summaryForProduct(const QJsonObject &prod)
{
    const QString brand = prod.value(QStringLiteral("brand")).toString(QStringLiteral("Pradize"));
    const QString title = prod.value(QStringLiteral("title")).toString(
        prod.value(QStringLiteral("name")).toString());
    const QString color = prod.value(QStringLiteral("color")).toString();
    QStringList parts;
    if (!brand.isEmpty() && !title.startsWith(brand, Qt::CaseInsensitive)) parts << brand;
    if (!color.isEmpty() && !title.contains(color, Qt::CaseInsensitive)) parts << color;
    if (!title.isEmpty()) parts << title;
    return parts.join(QStringLiteral(" · "));
}

QCoro::Task<QList<QJsonObject>> resolveProductGroup(const StrategySlotExecutor::Context &ctx,
                                                    int wantCount,
                                                    bool sameTypeGroup,
                                                    bool preferWorn,
                                                    QList<int> *outMcpIds)
{
    QList<QJsonObject> products;
    if (ctx.mcpEnabled && !ctx.mcpConfig.endpoint.trimmed().isEmpty())
    {
        McpCatalogClient::SlotSelectionRequest req;
        req.count = wantCount;
        req.sameProductTypeGroup = sameTypeGroup;
        req.allowAllProductTypes = ctx.card.allowAllProductTypes;
        req.targetCategory = ctx.card.targetCategory;
        req.slotSeed = ctx.slotSeed;
        req.preferWornImage = preferWorn;
        req.requireWornOnModelImage = preferWorn && sameTypeGroup;
        const QSet<int> used = McpCatalogClient::collectPreviouslyUsedMcpIds(ctx.workingDir);
        req.excludeMcpIds = used.values();
        const auto fetched = co_await McpCatalogClient::fetchProductsForSlot(ctx.mcpConfig, req);
        if (!fetched.products.isEmpty())
        {
            products = fetched.products;
            if (outMcpIds) *outMcpIds = fetched.mcpIds;
        }
        else if (!fetched.error.isEmpty())
        {
            logMsg(ctx, QStringLiteral("MCP group fetch fallback (%1)").arg(fetched.error));
        }
    }

    // Lock footwear silhouette family when sameTypeGroup is requested so topping up from
    // primaryProduct / extraProducts NEVER mixes Pumps into an Ankle Boots showcase!
    QString lockedFamily;
    if (sameTypeGroup && !products.isEmpty())
    {
        const QJsonObject &first = products.first();
        lockedFamily = McpCatalogClient::footwearGroupKey(
            first.value(QStringLiteral("productType")).toString(first.value(QStringLiteral("category")).toString()),
            first.value(QStringLiteral("title")).toString(first.value(QStringLiteral("name")).toString()));
    }

    // Top up / fallback from primaryProduct + extraProducts
    auto addUnique = [&](const QJsonObject &p) {
        if (p.isEmpty()) return;
        const QString id = p.value(QStringLiteral("id")).toString();
        for (const auto &ex : products)
        {
            if (!id.isEmpty() && ex.value(QStringLiteral("id")).toString() == id) return;
        }
        if (sameTypeGroup && !lockedFamily.isEmpty() && lockedFamily != QLatin1String("other"))
        {
            const QString candFamily = McpCatalogClient::footwearGroupKey(
                p.value(QStringLiteral("productType")).toString(p.value(QStringLiteral("category")).toString()),
                p.value(QStringLiteral("title")).toString(p.value(QStringLiteral("name")).toString()));
            if (candFamily != QLatin1String("other") && candFamily != lockedFamily)
            {
                return;
            }
        }
        if (!productLocalImage(p).isEmpty())
        {
            products.append(p);
        }
    };
    if (products.size() < wantCount) addUnique(ctx.primaryProduct);
    for (const auto &ep : ctx.extraProducts)
    {
        if (products.size() >= wantCount) break;
        addUnique(ep);
    }
    co_return products;
}

InspirationAdaptationMethod::PromptContext makePromptCtx(const StrategySlotExecutor::Context &ctx,
                                                         const QString &outputFile = {},
                                                         const QString &prodFile = {},
                                                         const QString &prodSum = {})
{
    InspirationAdaptationMethod::PromptContext pc;
    pc.productImageFile = prodFile.isEmpty() ? ctx.stagedProdName : prodFile;
    pc.productSummary = prodSum.isEmpty() ? ctx.productSummary : prodSum;
    pc.videoFormatLabel = ctx.videoFormatLabel;
    pc.outputImageFile = outputFile;
    pc.propertyFragments = ctx.variantDirection;
    pc.seasonalGuidance = ctx.productSeasonRule;
    return pc;
}

// ---------------------------------------------------------------------------
// 1A / 1B: 10 Pradize Products in 10s (Photo Beats OR AI-Animated Beats)
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execTenProducts10s(const StrategySlotExecutor::Context &ctx,
                                                             bool aiAnimated)
{
    StrategySlotExecutor::Result res;
    logMsg(ctx, aiAnimated
        ? QStringLiteral("10-Product 10s Showcase (AI-Animated Beats) — fetching 10 distinct Pradize models...")
        : QStringLiteral("10-Product 10s Showcase (Fast Photo Beats) — fetching 10 distinct Pradize models..."));

    QList<QJsonObject> products = co_await resolveProductGroup(ctx, 10, true, true, &res.usedMcpIds);
    if (products.isEmpty())
    {
        res.error = QStringLiteral("No products with local images available for 10-product showcase.");
        co_return res;
    }

    QStringList stagedImages;
    QStringList tags;
    for (int i = 0; i < products.size() && i < 10; ++i)
    {
        const QString img = productLocalImage(products.at(i));
        if (img.isEmpty()) continue;
        const QString copied = stageCopyToDir(img, ctx.slotStagingDir,
            QStringLiteral("showcase_prod_%1.%2").arg(i + 1, 2, 10, QLatin1Char('0')).arg(
                QFileInfo(img).suffix().isEmpty() ? QStringLiteral("jpg") : QFileInfo(img).suffix()));
        stagedImages.append(copied);
        tags.append(shortTagForProduct(products.at(i)));
    }
    if (stagedImages.isEmpty())
    {
        res.error = QStringLiteral("Could not stage any product images for 10-product showcase.");
        co_return res;
    }
    res.twoWordProductTags = tags;

    const double beatSec = qBound(0.8, 10.0 / double(stagedImages.size()), 2.0);
    const QString rawMergedPath = QDir(ctx.slotStagingDir).filePath(QStringLiteral("ten_products_raw.mp4"));

    if (!aiAnimated || !ctx.generateVideoClip)
    {
        const auto showRes = co_await VideoClipProcessing::createRapidShowcaseFromImages(
            stagedImages, rawMergedPath, beatSec, 720, 1280);
        if (!showRes.error.isEmpty() || showRes.path.isEmpty())
        {
            res.error = showRes.error;
            co_return res;
        }
    }
    else
    {
        QStringList beatClips;
        for (int i = 0; i < stagedImages.size() && !cancelled(ctx); ++i)
        {
            const QString tag = tags.value(i);
            const QString sum = summaryForProduct(products.at(i));
            const QString beatDir = QDir(ctx.slotStagingDir).filePath(QStringLiteral("ai_prod_%1").arg(i + 1, 2, 10, QLatin1Char('0')));
            QDir().mkpath(beatDir);

            StrategySlotExecutor::ClipGenRequest creq;
            creq.prompt = QStringLiteral(
                "Crisp 1-second 9:16 luxury editorial fashion showcase beat featuring OUR EXACT REAL "
                "PRADIZE PRODUCT (%1): full-frame view showing BOTH heels completely from pointed toe "
                "to heel without cropping either shoe, smooth dynamic glide and subtle movement from "
                "frame 0 (zero static freeze frames). Clean upper margin for 'pradize.com' title. "
                "Zero baked text or watermarks. Audio: crisp high-heel footsteps and subtle ambience "
                "ONLY — strictly NO spoken voice, NO dialogue, NO music.").arg(sum);
            creq.imagePath = stagedImages.at(i);
            creq.outputDir = beatDir;
            creq.stepLabel = QStringLiteral("10-product AI beat %1/%2 (%3)").arg(i + 1).arg(stagedImages.size()).arg(tag);
            creq.contextSummary = sum;
            creq.durationSec = 4;
            const auto cres = co_await ctx.generateVideoClip(creq);
            if (cres.quotaExhausted)
            {
                res.hitHardStopError = true;
                res.hardStopReason = cres.error;
                co_return res;
            }
            if (!cres.videoPath.isEmpty() && QFileInfo::exists(cres.videoPath))
            {
                res.usedVideoGeneratorId = cres.usedGeneratorId;
                const auto trimmed = co_await VideoClipProcessing::trimHead(cres.videoPath, beatSec);
                beatClips.append(trimmed.error.isEmpty() && !trimmed.path.isEmpty() ? trimmed.path : cres.videoPath);
            }
            else
            {
                // Graceful per-beat fallback so 1 failed beat never throws away 9 good beats
                const QString kbOut = QDir(beatDir).filePath(QStringLiteral("fallback_kb.mp4"));
                const auto kb = co_await VideoClipProcessing::createKenBurnsVideoFromImage(
                    stagedImages.at(i), kbOut, beatSec, 720, 1280, i % 3);
                if (kb.error.isEmpty() && !kb.path.isEmpty())
                {
                    beatClips.append(kb.path);
                }
            }
        }
        if (beatClips.isEmpty())
        {
            res.error = QStringLiteral("No beats generated for AI 10-product showcase.");
            co_return res;
        }
        const auto mRes = co_await VideoClipProcessing::merge(beatClips, rawMergedPath);
        if (!mRes.error.isEmpty() || mRes.path.isEmpty())
        {
            res.error = mRes.error;
            co_return res;
        }
    }

    // Apply pinned "pradize.com" header + crisp 2-word tag synchronized to the ACTUAL merged duration
    // so every product label switches in exact lockstep with its product cut.
    const QString finalOut = QDir(ctx.slotStagingDir).filePath(QStringLiteral("ten_products_10s.mp4"));
    const double probedDur = co_await VideoClipProcessing::durationSeconds(rawMergedPath);
    const double totalDur = (probedDur > 0.5) ? probedDur : (beatSec * stagedImages.size());
    const double syncedBeatSec = totalDur / double(qMax(1, int(tags.size())));
    UpgradeOverlayComposer::ComposeRequest comp;
    comp.inputVideoPath = rawMergedPath;
    comp.outputVideoPath = finalOut;
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        QStringLiteral("pradize.com"), 0.0, totalDur, QStringLiteral("brand_top")
    });
    const QString tagPlacement = (!aiAnimated || !ctx.generateVideoClip)
        ? QStringLiteral("gaming_tag_lower")
        : QStringLiteral("gaming_tag");
    for (int i = 0; i < tags.size(); ++i)
    {
        const double st = i * syncedBeatSec;
        const double en = qMin(totalDur, (i + 1) * syncedBeatSec - 0.04);
        if (en > st + 0.15)
        {
            comp.textCues.append(UpgradeOverlayComposer::TextCue{
                QStringLiteral("%1. %2").arg(i + 1).arg(tags.at(i)), st, en, tagPlacement
            });
        }
    }
    const auto compRes = co_await UpgradeOverlayComposer::compose(comp);
    res.outputVideoPath = (compRes.error.isEmpty() && !compRes.outputPath.isEmpty())
        ? compRes.outputPath
        : rawMergedPath;
    res.hook = QStringLiteral("%1 Pradize pairs in 10 seconds — which # is yours?").arg(tags.size());
    res.description = QStringLiteral("Pause on your favorite pair at pradize.com (%1).")
                          .arg(tags.mid(0, 4).join(QStringLiteral(" · ")));
    co_return res;
}

// ---------------------------------------------------------------------------
// 2: High-Status Handsome Man (2s) -> Woman Enters at His Side Wearing Pradize
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execDelayedManReveal(const StrategySlotExecutor::Context &ctx)
{
    StrategySlotExecutor::Result res;
    if (!ctx.generateImageFrame || !ctx.generateVideoClip)
    {
        res.error = QStringLiteral("Missing image/video generators for high_status_man_delayed_reveal.");
        co_return res;
    }

    logMsg(ctx, QStringLiteral("High-Status Man Delayed Reveal — Beat 1/2 (2s solo man opener)..."));
    const QString f1Name = QStringLiteral("man_opener_b1.png");
    const auto pc1 = makePromptCtx(ctx, f1Name);
    const bool ok1 = co_await ctx.generateImageFrame(
        f1Name, InspirationAdaptationMethod::buildDelayedManRevealBeat1FramePrompt(pc1, false));
    if (!ok1 || cancelled(ctx))
    {
        res.error = QStringLiteral("Could not generate Beat 1 solo man frame.");
        co_return res;
    }

    const QString f2Name = QStringLiteral("couple_reveal_b2.png");
    const auto pc2 = makePromptCtx(ctx, f2Name);
    const bool ok2 = co_await ctx.generateImageFrame(
        f2Name, InspirationAdaptationMethod::buildDelayedManRevealBeat2FramePrompt(pc2, f1Name));
    if (!ok2 || cancelled(ctx))
    {
        res.error = QStringLiteral("Could not generate Beat 2 couple reveal frame.");
        co_return res;
    }

    QStringList clips;
    {
        const QString b1Dir = QDir(ctx.slotStagingDir).filePath(QStringLiteral("man_b1"));
        QDir().mkpath(b1Dir);
        StrategySlotExecutor::ClipGenRequest r1;
        r1.prompt = InspirationAdaptationMethod::buildDelayedManRevealBeat1VideoPrompt(pc1, false);
        r1.imagePath = QDir(ctx.slotStagingDir).filePath(f1Name);
        r1.outputDir = b1Dir;
        r1.stepLabel = QStringLiteral("delayed reveal Beat 1/2 (solo man)");
        r1.contextSummary = ctx.productSummary;
        r1.durationSec = 4;
        const auto c1 = co_await ctx.generateVideoClip(r1);
        if (c1.quotaExhausted) { res.hitHardStopError = true; res.hardStopReason = c1.error; co_return res; }
        if (c1.videoPath.isEmpty()) { res.error = c1.error; co_return res; }
        res.usedVideoGeneratorId = c1.usedGeneratorId;
        const auto tr1 = co_await VideoClipProcessing::trimHead(c1.videoPath, 2.0);
        clips.append(tr1.error.isEmpty() ? tr1.path : c1.videoPath);
    }
    if (!cancelled(ctx))
    {
        const QString b2Dir = QDir(ctx.slotStagingDir).filePath(QStringLiteral("couple_b2"));
        QDir().mkpath(b2Dir);
        StrategySlotExecutor::ClipGenRequest r2;
        r2.prompt = InspirationAdaptationMethod::buildDelayedManRevealBeat2VideoPrompt(pc2);
        r2.imagePath = QDir(ctx.slotStagingDir).filePath(f2Name);
        r2.outputDir = b2Dir;
        r2.stepLabel = QStringLiteral("delayed reveal Beat 2/2 (woman enters in Pradize)");
        r2.contextSummary = ctx.productSummary;
        r2.durationSec = 6;
        r2.strictStartFrameContinuity = true;
        const auto c2 = co_await ctx.generateVideoClip(r2);
        if (c2.quotaExhausted) { res.hitHardStopError = true; res.hardStopReason = c2.error; co_return res; }
        if (c2.videoPath.isEmpty()) { res.error = c2.error; co_return res; }
        res.usedVideoGeneratorId = c2.usedGeneratorId;
        clips.append(c2.videoPath);
    }

    const QString merged = QDir(ctx.slotStagingDir).filePath(QStringLiteral("delayed_reveal_merged.mp4"));
    const auto mRes = co_await VideoClipProcessing::merge(clips, merged);
    if (!mRes.error.isEmpty() || mRes.path.isEmpty())
    {
        res.error = mRes.error;
        co_return res;
    }

    // Keep 0.0s..2.0s completely text-free (solo handsome man filters out male viewers),
    // then fade in an editorial Georgia Serif quote right at t=2.0s as the woman steps in beside him!
    const QStringList quotes = StrategyEvolution::delayedRevealQuoteBank();
    const quint32 prodMix = qHash(ctx.productSummary);
    const QString quote = quotes.isEmpty()
        ? QStringLiteral("This is how you dress to attract a great man.")
        : quotes.at(int((quint32(qAbs(ctx.slotSeed)) + prodMix) % quint32(quotes.size())));
    const QString finalOut = QDir(ctx.slotStagingDir).filePath(QStringLiteral("delayed_reveal_final.mp4"));
    const double dur = co_await VideoClipProcessing::durationSeconds(merged);
    UpgradeOverlayComposer::ComposeRequest comp;
    comp.inputVideoPath = merged;
    comp.outputVideoPath = finalOut;
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        quote, 2.0, qMax(4.0, (dur > 2.5 ? dur : 8.0) - 0.15), QStringLiteral("elegance_quote")
    });
    const auto compRes = co_await UpgradeOverlayComposer::compose(comp);
    res.outputVideoPath = (compRes.error.isEmpty() && !compRes.outputPath.isEmpty()) ? compRes.outputPath : merged;
    res.hook = quote;
    res.description = QStringLiteral("%1 Featuring %2 from pradize.com.")
                          .arg(quote, shortTagForProduct(ctx.primaryProduct));
    co_return res;
}

// ---------------------------------------------------------------------------
// 3: High-Status Man (2 Views) -> Underdressed Arrival -> Surprise -> Gaming Glow-Up
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execGamingGlowUp(const StrategySlotExecutor::Context &ctx)
{
    StrategySlotExecutor::Result res;
    if (!ctx.generateImageFrame || !ctx.generateVideoClip)
    {
        res.error = QStringLiteral("Missing image/video generators for high_status_man_gaming_glowup.");
        co_return res;
    }

    // Fetch a coordinated luxury Pradize outfit (garment + optional matching bag) via MCP
    // so the top-model glow-up wears up to 3 real Pradize pieces (Outfit + Heels + Bag)
    // and unlocks sequential RPG gaming cards for EACH equipped item!
    QString outfitFileName;
    QString outfitSummary;
    QJsonObject outfitProduct;
    QString bagFileName;
    QString bagSummary;
    QJsonObject bagProduct;
    QJsonObject heelsProduct = ctx.primaryProduct;
    if (ctx.mcpEnabled && !ctx.mcpConfig.endpoint.trimmed().isEmpty())
    {
        McpCatalogClient::OutfitSelectionRequest oreq;
        oreq.outfitCount = 1;
        oreq.primaryCategories = {QStringLiteral("dress"), QStringLiteral("coat"), QStringLiteral("set")};
        oreq.includeBag = true;
        oreq.slotSeed = ctx.slotSeed;
        const QSet<int> used = McpCatalogClient::collectPreviouslyUsedMcpIds(ctx.workingDir);
        oreq.excludeMcpIds = used.values();
        const auto ofRes = co_await McpCatalogClient::fetchOutfitsForSlot(ctx.mcpConfig, oreq);
        if (!ofRes.outfits.isEmpty())
        {
            for (const auto &it : ofRes.outfits.first().items)
            {
                const QString img = productLocalImage(it.product);
                if (img.isEmpty()) continue;
                const int pid = it.product.value(QStringLiteral("mcpProductId")).toInt(0);
                if (it.role == QLatin1String("primary") && outfitFileName.isEmpty())
                {
                    const QString copied = stageCopyToDir(img, ctx.slotStagingDir, QStringLiteral("glowup_outfit.jpg"));
                    outfitFileName = QFileInfo(copied).fileName();
                    outfitSummary = summaryForProduct(it.product);
                    outfitProduct = it.product;
                    if (pid > 0) res.usedMcpIds.append(pid);
                }
                else if (it.role == QLatin1String("bag") && bagFileName.isEmpty())
                {
                    const QString copied = stageCopyToDir(img, ctx.slotStagingDir, QStringLiteral("glowup_bag.jpg"));
                    bagFileName = QFileInfo(copied).fileName();
                    bagSummary = summaryForProduct(it.product);
                    bagProduct = it.product;
                    if (pid > 0) res.usedMcpIds.append(pid);
                }
            }
        }
    }

    logMsg(ctx, QStringLiteral("Gaming Glow-Up — Generating 3 story beats (2-view man -> underdressed surprise -> top-model glow-up with %1 Pradize item(s))...")
                    .arg(1 + (outfitProduct.isEmpty() ? 0 : 1) + (bagProduct.isEmpty() ? 0 : 1)));
    const QString f1 = QStringLiteral("glowup_b1_man.png");
    const QString f2 = QStringLiteral("glowup_b2_casual.png");
    const QString f3 = QStringLiteral("glowup_b3_topmodel.png");
    const auto pc1 = makePromptCtx(ctx, f1);
    const auto pc2 = makePromptCtx(ctx, f2);
    const auto pc3 = makePromptCtx(ctx, f3);

    if (!(co_await ctx.generateImageFrame(f1, InspirationAdaptationMethod::buildDelayedManRevealBeat1FramePrompt(pc1, true)))
        || cancelled(ctx))
    {
        res.error = QStringLiteral("Failed to generate Beat 1 (man 2-view) frame.");
        co_return res;
    }
    if (!(co_await ctx.generateImageFrame(f2, InspirationAdaptationMethod::buildGamingGlowUpUnderdressedFramePrompt(pc2, f1)))
        || cancelled(ctx))
    {
        res.error = QStringLiteral("Failed to generate Beat 2 (underdressed arrival) frame.");
        co_return res;
    }
    if (!(co_await ctx.generateImageFrame(
            f3, InspirationAdaptationMethod::buildGamingGlowUpTopModelFramePrompt(
                    pc3, f2, outfitFileName, outfitSummary, bagFileName, bagSummary)))
        || cancelled(ctx))
    {
        res.error = QStringLiteral("Failed to generate Beat 3 (top-model glow-up) frame.");
        co_return res;
    }

    struct BeatSpec { QString dirName; QString frame; QString prompt; double trimSec; int durReq; QString label; };
    const QList<BeatSpec> beats{
        {QStringLiteral("gu_b1"), f1, InspirationAdaptationMethod::buildDelayedManRevealBeat1VideoPrompt(pc1, true), 2.0, 4, QStringLiteral("Beat 1/3 (man 2 views)")},
        {QStringLiteral("gu_b2"), f2, InspirationAdaptationMethod::buildGamingGlowUpUnderdressedVideoPrompt(pc2), 2.0, 4, QStringLiteral("Beat 2/3 (underdressed surprise)")},
        {QStringLiteral("gu_b3"), f3, InspirationAdaptationMethod::buildGamingGlowUpTopModelVideoPrompt(pc3), 5.0, 6, QStringLiteral("Beat 3/3 (top-model glow-up)")}
    };

    QStringList clipPaths;
    for (const auto &b : beats)
    {
        if (cancelled(ctx)) break;
        const QString bDir = QDir(ctx.slotStagingDir).filePath(b.dirName);
        QDir().mkpath(bDir);
        StrategySlotExecutor::ClipGenRequest req;
        req.prompt = b.prompt;
        req.imagePath = QDir(ctx.slotStagingDir).filePath(b.frame);
        req.outputDir = bDir;
        req.stepLabel = b.label;
        req.contextSummary = ctx.productSummary;
        req.durationSec = b.durReq;
        req.strictStartFrameContinuity = true;
        const auto cres = co_await ctx.generateVideoClip(req);
        if (cres.quotaExhausted) { res.hitHardStopError = true; res.hardStopReason = cres.error; co_return res; }
        if (cres.videoPath.isEmpty()) { res.error = cres.error; co_return res; }
        res.usedVideoGeneratorId = cres.usedGeneratorId;
        const auto trimmed = co_await VideoClipProcessing::trimHead(cres.videoPath, b.trimSec);
        clipPaths.append(trimmed.error.isEmpty() ? trimmed.path : cres.videoPath);
    }

    const QString merged = QDir(ctx.slotStagingDir).filePath(QStringLiteral("glowup_merged.mp4"));
    const auto mRes = co_await VideoClipProcessing::merge(clipPaths, merged);
    if (!mRes.error.isEmpty() || mRes.path.isEmpty())
    {
        res.error = mRes.error;
        co_return res;
    }

    // Apply sequential RPG gaming transformation cards for EACH equipped Pradize product
    // (Outfit -> Heels -> Bag) cleanly spaced across Beat 3 (t=3.85s..end) with crisp SFX!
    const QString finalOut = QDir(ctx.slotStagingDir).filePath(QStringLiteral("glowup_final.mp4"));
    const double mergedDur = co_await VideoClipProcessing::durationSeconds(merged);
    const double beat3Start = 3.85;
    const double beat3End = qMax(beat3Start + 3.0, (mergedDur > 4.5 ? mergedDur : 9.0) - 0.12);

    struct EquippedEntry
    {
        QJsonObject prod;
        QString eyebrowLabel;
        QString rarity;
        QString sfxId;
        QString fallbackThumb;
    };
    QList<EquippedEntry> equipped;
    if (!outfitProduct.isEmpty())
    {
        equipped.append({outfitProduct, QStringLiteral("OUTFIT"), QStringLiteral("Epic"),
                         QStringLiteral("rpg_levelup_01"),
                         outfitFileName.isEmpty() ? QString{} : QDir(ctx.slotStagingDir).filePath(outfitFileName)});
    }
    if (!heelsProduct.isEmpty())
    {
        equipped.append({heelsProduct, QStringLiteral("HEELS"), QStringLiteral("Legendary"),
                         equipped.isEmpty() ? QStringLiteral("rpg_levelup_01") : QStringLiteral("pradize_unlock_01"),
                         ctx.stagedProdPath});
    }
    if (!bagProduct.isEmpty())
    {
        equipped.append({bagProduct, QStringLiteral("BAG"), QStringLiteral("Rare"),
                         QStringLiteral("luxury_chime_01"),
                         bagFileName.isEmpty() ? QString{} : QDir(ctx.slotStagingDir).filePath(bagFileName)});
    }

    UpgradeOverlayComposer::ComposeRequest comp;
    comp.inputVideoPath = merged;
    comp.outputVideoPath = finalOut;

    const int nCards = qMax(1, int(equipped.size()));
    const double slotSpan = (beat3End - beat3Start) / double(nCards);
    for (int i = 0; i < equipped.size(); ++i)
    {
        const auto &eq = equipped.at(i);
        const QString tag2 = shortTagForProduct(eq.prod);
        res.twoWordProductTags.append(tag2);

        UpgradeOverlayComposer::UpgradeOverlaySpec card = UpgradeOverlayComposer::UpgradeOverlaySpec::fromProduct(
            eq.prod, QStringLiteral("gaming_rpg"), false);
        card.enabled = true;
        card.eyebrow = QStringLiteral("%1/%2 • %3").arg(i + 1).arg(nCards).arg(eq.eyebrowLabel);
        card.brandName = QStringLiteral("PRADIZE");
        card.productName = tag2;
        card.productType.clear(); // tag2 already includes concise type (e.g. "Élianne Coat", "Émeraude Pumps")
        card.websiteDomain = QStringLiteral("pradize.com");
        card.classification = eq.rarity;
        card.statusLabel = (i + 1 == nCards) ? QStringLiteral("TOP MODEL") : QStringLiteral("EQUIPPED");
        QString thumb = productLocalImage(eq.prod);
        if (thumb.isEmpty() && !eq.fallbackThumb.isEmpty() && QFileInfo::exists(eq.fallbackThumb))
        {
            thumb = eq.fallbackThumb;
        }
        if (!thumb.isEmpty()) card.thumbnailPath = thumb;
        card.triggerTimeSec = beat3Start + i * slotSpan;
        card.durationSec = qMax(1.1, slotSpan - 0.10);
        card.soundEffectId = eq.sfxId;
        card.sfxVolume = 0.85;
        comp.upgradeOverlays.append(card);
    }

    // PRADIZE + PRADIZE.COM are already displayed cleanly inside every RPG card below —
    // omit the top brand_top pill so both of their smiling faces stay 100% unobstructed.
    const auto compRes = co_await UpgradeOverlayComposer::compose(comp);
    res.outputVideoPath = (compRes.error.isEmpty() && !compRes.outputPath.isEmpty()) ? compRes.outputPath : merged;
    res.hook = QStringLiteral("Wait for the pradize.com glow-up…");
    res.description = QStringLiteral("From underdressed to instant top-model energy (%1) at pradize.com.")
                          .arg(res.twoWordProductTags.join(QStringLiteral(" + ")));
    co_return res;
}

// ---------------------------------------------------------------------------
// 4: Two Women Together + Sisterhood Quotes
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execTwoWomenSisterhood(const StrategySlotExecutor::Context &ctx)
{
    StrategySlotExecutor::Result res;
    if (!ctx.generateImageFrame || !ctx.generateVideoClip)
    {
        res.error = QStringLiteral("Missing image/video generators for two_women_sisterhood_quotes.");
        co_return res;
    }

    QList<QJsonObject> pair = co_await resolveProductGroup(ctx, 2, true, false, &res.usedMcpIds);
    QString secondFileName;
    QString secondSummary;
    if (pair.size() >= 2)
    {
        const QString img2 = productLocalImage(pair.at(1));
        if (!img2.isEmpty())
        {
            const QString copied = stageCopyToDir(img2, ctx.slotStagingDir, QStringLiteral("sisterhood_prod_2.jpg"));
            secondFileName = QFileInfo(copied).fileName();
            secondSummary = summaryForProduct(pair.at(1));
        }
    }

    const QString fName = QStringLiteral("sisterhood_start.png");
    const auto pc = makePromptCtx(ctx, fName);
    logMsg(ctx, QStringLiteral("2 Women Sisterhood Quote — Generating dual-woman editorial starting frame..."));
    if (!(co_await ctx.generateImageFrame(
            fName, InspirationAdaptationMethod::buildTwoWomenSisterhoodFramePrompt(pc, secondFileName, secondSummary)))
        || cancelled(ctx))
    {
        res.error = QStringLiteral("Failed to generate 2-women sisterhood frame.");
        co_return res;
    }

    StrategySlotExecutor::ClipGenRequest req;
    req.prompt = InspirationAdaptationMethod::buildTwoWomenSisterhoodVideoPrompt(pc);
    req.imagePath = QDir(ctx.slotStagingDir).filePath(fName);
    req.outputDir = ctx.slotStagingDir;
    req.stepLabel = QStringLiteral("2 women sisterhood video");
    req.contextSummary = ctx.productSummary;
    req.durationSec = 6;
    const auto cres = co_await ctx.generateVideoClip(req);
    if (cres.quotaExhausted) { res.hitHardStopError = true; res.hardStopReason = cres.error; co_return res; }
    if (cres.videoPath.isEmpty()) { res.error = cres.error; co_return res; }
    res.usedVideoGeneratorId = cres.usedGeneratorId;

    const QStringList quotes = StrategyEvolution::sisterhoodQuoteBank();
    const QString quote = quotes.value(qAbs(ctx.slotSeed) % qMax(1, quotes.size()));
    const double dur = co_await VideoClipProcessing::durationSeconds(cres.videoPath);
    const QString finalOut = QDir(ctx.slotStagingDir).filePath(QStringLiteral("sisterhood_final.mp4"));

    UpgradeOverlayComposer::ComposeRequest comp;
    comp.inputVideoPath = cres.videoPath;
    comp.outputVideoPath = finalOut;
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        quote, 0.25, qMax(3.0, dur - 0.15), QStringLiteral("hook")
    });
    const auto compRes = co_await UpgradeOverlayComposer::compose(comp);
    res.outputVideoPath = (compRes.error.isEmpty() && !compRes.outputPath.isEmpty()) ? compRes.outputPath : cres.videoPath;
    res.hook = quote;
    res.description = QStringLiteral("%1 Send this to your best friend. #sisterhood #pradize").arg(quote);
    co_return res;
}

// ---------------------------------------------------------------------------
// 5: Woman Walking in Pradize Outfits/Heels + Gaming 2-Word Product Tag (2s / Outfit)
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execWalkingGamingTags(const StrategySlotExecutor::Context &ctx)
{
    StrategySlotExecutor::Result res;
    if (!ctx.generateImageFrame || !ctx.generateVideoClip)
    {
        res.error = QStringLiteral("Missing image/video generators for walking_gaming_product_tags.");
        co_return res;
    }

    constexpr int kBeats = 4;
    QList<McpCatalogClient::OutfitBundle> outfits;
    if (ctx.mcpEnabled && !ctx.mcpConfig.endpoint.trimmed().isEmpty())
    {
        McpCatalogClient::OutfitSelectionRequest oreq;
        oreq.outfitCount = kBeats;
        oreq.primaryCategories = {QStringLiteral("coat"), QStringLiteral("dress"), QStringLiteral("set"), QStringLiteral("coat")};
        oreq.includeBag = false;
        oreq.slotSeed = ctx.slotSeed;
        const QSet<int> used = McpCatalogClient::collectPreviouslyUsedMcpIds(ctx.workingDir);
        oreq.excludeMcpIds = used.values();
        const auto ofRes = co_await McpCatalogClient::fetchOutfitsForSlot(ctx.mcpConfig, oreq);
        outfits = ofRes.outfits;
        res.usedMcpIds.append(ofRes.allMcpIds);
    }

    QList<QJsonObject> fallbackProducts = co_await resolveProductGroup(ctx, kBeats, false, false, nullptr);

    struct WalkBeat { QString frameName; QString prodFile; QString prodSummary; QString twoWordTag; QString action; };
    QList<WalkBeat> beats;
    const QStringList defaultActions{
        QStringLiteral("Tailored camel wool coat, chic knit & sleek trousers walking confidently forward"),
        QStringLiteral("Sleek obsidian tailored midi dress walking smoothly forward on marble"),
        QStringLiteral("Chic structured ivory blazer & skirt set striding effortlessly forward"),
        QStringLiteral("Statement burgundy or espresso evening coat look striding confidently forward")
    };

    for (int i = 0; i < kBeats; ++i)
    {
        WalkBeat wb;
        wb.frameName = QStringLiteral("gametag_walk_%1.png").arg(i + 1);
        wb.prodFile = ctx.stagedProdName;
        wb.prodSummary = ctx.productSummary;
        wb.action = defaultActions.value(i);
        wb.twoWordTag = shortTagForProduct(ctx.primaryProduct);

        if (i < outfits.size() && !outfits.at(i).items.isEmpty())
        {
            QStringList tagParts;
            for (const auto &oi : outfits.at(i).items)
            {
                if (oi.role == QLatin1String("footwear"))
                {
                    const QString img = productLocalImage(oi.product);
                    if (!img.isEmpty())
                    {
                        const QString copied = stageCopyToDir(img, ctx.slotStagingDir, QStringLiteral("gt_shoe_%1.jpg").arg(i + 1));
                        wb.prodFile = QFileInfo(copied).fileName();
                        wb.prodSummary = summaryForProduct(oi.product);
                    }
                    if (!oi.shortTag.isEmpty()) wb.twoWordTag = oi.shortTag;
                }
                else if (oi.role == QLatin1String("primary"))
                {
                    wb.action = QStringLiteral("Wearing the exact Pradize %1 (%2) walking confidently mid-stride")
                                    .arg(oi.shortTag, summaryForProduct(oi.product));
                    if (wb.twoWordTag.isEmpty() || (i % 2 == 1))
                    {
                        // Alternate highlighting the garment name ("Évelyne Dress") & footwear ("Frida Boots")
                        wb.twoWordTag = oi.shortTag;
                    }
                }
                if (!oi.shortTag.isEmpty()) tagParts << oi.shortTag;
            }
        }
        else if (i < fallbackProducts.size())
        {
            const auto &fp = fallbackProducts.at(i);
            const QString img = productLocalImage(fp);
            if (!img.isEmpty())
            {
                const QString copied = stageCopyToDir(img, ctx.slotStagingDir, QStringLiteral("gt_shoe_%1.jpg").arg(i + 1));
                wb.prodFile = QFileInfo(copied).fileName();
                wb.prodSummary = summaryForProduct(fp);
            }
            wb.twoWordTag = shortTagForProduct(fp);
        }
        beats.append(wb);
        res.twoWordProductTags.append(wb.twoWordTag);
    }

    logMsg(ctx, QStringLiteral("Walking Gaming Product Tags — Generating %1 chained 2.0s beats (%2)...")
                    .arg(beats.size()).arg(res.twoWordProductTags.join(QStringLiteral(", "))));

    QString prevFrame;
    QStringList clipPaths;
    for (int i = 0; i < beats.size() && !cancelled(ctx); ++i)
    {
        const auto &b = beats.at(i);
        const auto pc = makePromptCtx(ctx, b.frameName, b.prodFile, b.prodSummary);
        const QString fPrompt = InspirationAdaptationMethod::buildWalkingOutfitUpgradeFramePrompt(
            pc, i + 1, beats.size(), prevFrame, b.action);
        if (!(co_await ctx.generateImageFrame(b.frameName, fPrompt)))
        {
            if (i == 0) { res.error = QStringLiteral("Could not generate Beat 1 frame."); co_return res; }
            break;
        }
        prevFrame = b.frameName;

        const QString bDir = QDir(ctx.slotStagingDir).filePath(QStringLiteral("gt_clip_%1").arg(i + 1));
        QDir().mkpath(bDir);
        StrategySlotExecutor::ClipGenRequest creq;
        creq.prompt = InspirationAdaptationMethod::buildWalkingOutfitUpgradeVideoPrompt(pc, i + 1, beats.size(), b.action);
        creq.imagePath = QDir(ctx.slotStagingDir).filePath(b.frameName);
        creq.outputDir = bDir;
        creq.stepLabel = QStringLiteral("gaming-tag walk %1/%2 (%3)").arg(i + 1).arg(beats.size()).arg(b.twoWordTag);
        creq.contextSummary = b.prodSummary;
        creq.durationSec = 4;
        creq.strictStartFrameContinuity = true;
        const auto cres = co_await ctx.generateVideoClip(creq);
        if (cres.quotaExhausted) { res.hitHardStopError = true; res.hardStopReason = cres.error; co_return res; }
        if (!cres.videoPath.isEmpty())
        {
            res.usedVideoGeneratorId = cres.usedGeneratorId;
            const auto tr = co_await VideoClipProcessing::trimHead(cres.videoPath, 2.0);
            clipPaths.append(tr.error.isEmpty() ? tr.path : cres.videoPath);
        }
    }

    if (clipPaths.isEmpty())
    {
        res.error = QStringLiteral("No walking clips generated for walking_gaming_product_tags.");
        co_return res;
    }

    const QString merged = QDir(ctx.slotStagingDir).filePath(QStringLiteral("gametag_walk_merged.mp4"));
    const auto mRes = co_await VideoClipProcessing::merge(clipPaths, merged);
    if (!mRes.error.isEmpty() || mRes.path.isEmpty())
    {
        res.error = mRes.error;
        co_return res;
    }

    // Apply synchronized 2-word gaming HUD tags every 2.0s + unlock chime on beat transitions
    const QString finalOut = QDir(ctx.slotStagingDir).filePath(QStringLiteral("gametag_walk_final.mp4"));
    UpgradeOverlayComposer::ComposeRequest comp;
    comp.inputVideoPath = merged;
    comp.outputVideoPath = finalOut;
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        QStringLiteral("pradize.com"), 0.0, clipPaths.size() * 2.0, QStringLiteral("brand_top")
    });
    for (int i = 0; i < clipPaths.size() && i < beats.size(); ++i)
    {
        const double st = i * 2.0;
        const double en = (i + 1) * 2.0 - 0.06;
        comp.textCues.append(UpgradeOverlayComposer::TextCue{
            beats.at(i).twoWordTag, st, en, QStringLiteral("gaming_tag")
        });
    }
    const auto compRes = co_await UpgradeOverlayComposer::compose(comp);
    res.outputVideoPath = (compRes.error.isEmpty() && !compRes.outputPath.isEmpty()) ? compRes.outputPath : merged;
    res.hook = QStringLiteral("Which Pradize item are you equipping first?");
    res.description = QStringLiteral("Instant 2s outfit upgrades: %1 — shop at pradize.com.")
                          .arg(res.twoWordProductTags.join(QStringLiteral(" · ")));
    co_return res;
}

// ---------------------------------------------------------------------------
// 6: Woman Talking/Presenting + pradize.com Title + High-Status Job Title Every 2s
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execWomanTalkCareerOutfits(const StrategySlotExecutor::Context &ctx)
{
    StrategySlotExecutor::Result res;
    if (!ctx.generateImageFrame || !ctx.generateVideoClip)
    {
        res.error = QStringLiteral("Missing image/video generators for woman_talk_career_outfits.");
        co_return res;
    }

    const auto allCareers = StrategyEvolution::highStatusCareerBank();
    constexpr int kBeats = 5; // 5 × 2.0s = 10.0s
    QList<QPair<QString, QString>> pickedCareers;
    for (int i = 0; i < kBeats && !allCareers.isEmpty(); ++i)
    {
        pickedCareers.append(allCareers.at((qAbs(ctx.slotSeed) * 2 + i) % allCareers.size()));
    }

    // Optionally pull real Pradize outfits (sets/coats/dresses + heels) via MCP
    QList<McpCatalogClient::OutfitBundle> outfits;
    if (ctx.mcpEnabled && !ctx.mcpConfig.endpoint.trimmed().isEmpty())
    {
        McpCatalogClient::OutfitSelectionRequest oreq;
        oreq.outfitCount = kBeats;
        oreq.primaryCategories = {QStringLiteral("set"), QStringLiteral("coat"), QStringLiteral("dress"),
                                  QStringLiteral("set"), QStringLiteral("coat")};
        oreq.slotSeed = ctx.slotSeed;
        const QSet<int> used = McpCatalogClient::collectPreviouslyUsedMcpIds(ctx.workingDir);
        oreq.excludeMcpIds = used.values();
        const auto ofRes = co_await McpCatalogClient::fetchOutfitsForSlot(ctx.mcpConfig, oreq);
        outfits = ofRes.outfits;
        res.usedMcpIds.append(ofRes.allMcpIds);
    }

    QStringList jobTitles;
    for (const auto &c : pickedCareers) jobTitles << c.first;
    logMsg(ctx, QStringLiteral("High-Status Career Outfits (2s/job) — %1").arg(jobTitles.join(QStringLiteral(" → "))));

    QString prevFrame;
    QStringList clipPaths;
    for (int i = 0; i < pickedCareers.size() && !cancelled(ctx); ++i)
    {
        const QString job = pickedCareers.at(i).first;
        const QString brief = pickedCareers.at(i).second;
        const QString frameName = QStringLiteral("career_beat_%1.png").arg(i + 1);
        QString shoeFile = ctx.stagedProdName;
        QString shoeSum = ctx.productSummary;
        QString garmentFile;
        QString garmentSum;

        if (i < outfits.size())
        {
            for (const auto &oi : outfits.at(i).items)
            {
                const QString img = productLocalImage(oi.product);
                if (img.isEmpty()) continue;
                if (oi.role == QLatin1String("footwear"))
                {
                    const QString cp = stageCopyToDir(img, ctx.slotStagingDir, QStringLiteral("car_shoe_%1.jpg").arg(i + 1));
                    shoeFile = QFileInfo(cp).fileName();
                    shoeSum = summaryForProduct(oi.product);
                }
                else if (oi.role == QLatin1String("primary"))
                {
                    const QString cp = stageCopyToDir(img, ctx.slotStagingDir, QStringLiteral("car_garm_%1.jpg").arg(i + 1));
                    garmentFile = QFileInfo(cp).fileName();
                    garmentSum = summaryForProduct(oi.product);
                }
            }
        }

        const auto pc = makePromptCtx(ctx, frameName, shoeFile, shoeSum);
        const QString fPrompt = InspirationAdaptationMethod::buildCareerTalkBeatFramePrompt(
            pc, i + 1, pickedCareers.size(), job, brief, prevFrame, garmentFile, garmentSum);
        if (!(co_await ctx.generateImageFrame(frameName, fPrompt)))
        {
            if (i == 0) { res.error = QStringLiteral("Could not generate Career Beat 1 frame."); co_return res; }
            break;
        }
        prevFrame = frameName;

        const QString bDir = QDir(ctx.slotStagingDir).filePath(QStringLiteral("career_clip_%1").arg(i + 1));
        QDir().mkpath(bDir);
        StrategySlotExecutor::ClipGenRequest creq;
        creq.prompt = InspirationAdaptationMethod::buildCareerTalkBeatVideoPrompt(pc, job, true);
        creq.imagePath = QDir(ctx.slotStagingDir).filePath(frameName);
        creq.outputDir = bDir;
        creq.stepLabel = QStringLiteral("career beat %1/%2 (%3)").arg(i + 1).arg(pickedCareers.size()).arg(job);
        creq.contextSummary = QStringLiteral("%1 — %2").arg(job, shoeSum);
        creq.durationSec = 4;
        creq.strictStartFrameContinuity = true;
        const auto cres = co_await ctx.generateVideoClip(creq);
        if (cres.quotaExhausted) { res.hitHardStopError = true; res.hardStopReason = cres.error; co_return res; }
        if (!cres.videoPath.isEmpty())
        {
            res.usedVideoGeneratorId = cres.usedGeneratorId;
            const auto tr = co_await VideoClipProcessing::trimHead(cres.videoPath, 2.0);
            clipPaths.append(tr.error.isEmpty() ? tr.path : cres.videoPath);
        }
    }

    if (clipPaths.isEmpty())
    {
        res.error = QStringLiteral("No career clips generated.");
        co_return res;
    }

    const QString merged = QDir(ctx.slotStagingDir).filePath(QStringLiteral("career_outfits_merged.mp4"));
    const auto mRes = co_await VideoClipProcessing::merge(clipPaths, merged);
    if (!mRes.error.isEmpty() || mRes.path.isEmpty())
    {
        res.error = mRes.error;
        co_return res;
    }

    // Pinned "pradize.com" top header + changing Job Title directly underneath every 2.0s
    const QString finalOut = QDir(ctx.slotStagingDir).filePath(QStringLiteral("career_outfits_final.mp4"));
    const double totalDur = clipPaths.size() * 2.0;
    UpgradeOverlayComposer::ComposeRequest comp;
    comp.inputVideoPath = merged;
    comp.outputVideoPath = finalOut;
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        QStringLiteral("pradize.com"), 0.0, totalDur, QStringLiteral("brand_top")
    });
    for (int i = 0; i < clipPaths.size() && i < pickedCareers.size(); ++i)
    {
        comp.textCues.append(UpgradeOverlayComposer::TextCue{
            pickedCareers.at(i).first, i * 2.0, (i + 1) * 2.0 - 0.05, QStringLiteral("job_sub")
        });
    }
    const auto compRes = co_await UpgradeOverlayComposer::compose(comp);
    res.outputVideoPath = (compRes.error.isEmpty() && !compRes.outputPath.isEmpty()) ? compRes.outputPath : merged;
    res.hook = QStringLiteral("Which career outfit wins? %1").arg(jobTitles.mid(0, 3).join(QStringLiteral(" / ")));
    res.description = QStringLiteral("High-status career looks every 2 seconds (%1) — pradize.com.")
                          .arg(jobTitles.join(QStringLiteral(", ")));
    co_return res;
}

// ---------------------------------------------------------------------------
// 7A: Winner Reuse — 4 Close Successful Videos Playing in a 2×2 Grid
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execWinnerGrid2x2(const StrategySlotExecutor::Context &ctx)
{
    StrategySlotExecutor::Result res;
    res.derivation = QStringLiteral("compilation");

    const auto quad = WinnerVideoSelector::selectCloseWinnerQuad(
        ctx.videosModel, ctx.workingDir, ctx.preferredCategory, ctx.slotSeed, ctx.winnerCriteria);
    if (quad.winners.size() < 4)
    {
        res.error = quad.error.isEmpty()
            ? QStringLiteral("Not enough winner videos (>=55% women & >=650 views) for 2x2 grid.")
            : quad.error;
        co_return res;
    }

    QStringList clipPaths;
    for (const auto &w : quad.winners)
    {
        clipPaths.append(w.videoFilePath);
        res.sourceVideoIds.append(w.videoId);
        res.sourceWinnerShortCodes.append(w.shortCode);
    }
    res.winnerCombinationKey = quad.combinationKey;

    logMsg(ctx, QStringLiteral("Winner 2×2 Grid — Merging 4 close top videos (%1, cat=%2, zero AI video quota)...")
                    .arg(res.sourceWinnerShortCodes.join(QStringLiteral(", ")), quad.groupCategory));

    const QString rawGrid = QDir(ctx.slotStagingDir).filePath(QStringLiteral("winner_grid_raw.mp4"));
    const auto gRes = co_await VideoClipProcessing::composeGrid2x2(clipPaths, rawGrid, 7.0, 720, 1280);
    if (!gRes.error.isEmpty() || gRes.path.isEmpty())
    {
        res.error = gRes.error;
        co_return res;
    }

    const QString finalOut = QDir(ctx.slotStagingDir).filePath(QStringLiteral("winner_grid_2x2.mp4"));
    UpgradeOverlayComposer::ComposeRequest comp;
    comp.inputVideoPath = rawGrid;
    comp.outputVideoPath = finalOut;
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        QStringLiteral("1-4"), 0.0, 7.0, QStringLiteral("quadrant_grid")
    });
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        QStringLiteral("pradize.com"), 0.0, 7.0, QStringLiteral("brand_top")
    });
    comp.textCues.append(UpgradeOverlayComposer::TextCue{
        QStringLiteral("Which look wins: 1, 2, 3 or 4?"), 0.2, 6.8, QStringLiteral("subtitle")
    });
    const auto compRes = co_await UpgradeOverlayComposer::compose(comp);
    res.outputVideoPath = (compRes.error.isEmpty() && !compRes.outputPath.isEmpty()) ? compRes.outputPath : rawGrid;
    res.hook = QStringLiteral("Which look wins: 1, 2, 3 or 4?");
    res.description = QStringLiteral("4 of our top women-loved looks side by side — comment 1, 2, 3 or 4! pradize.com");
    co_return res;
}

// ---------------------------------------------------------------------------
// 7B: Winner Reuse — Hybrid Remix (Keep Strong Winner Cut + Regenerate Fresh Part)
// ---------------------------------------------------------------------------
QCoro::Task<StrategySlotExecutor::Result> execWinnerHybridRemix(const StrategySlotExecutor::Context &ctx)
{
    StrategySlotExecutor::Result res;
    res.derivation = QStringLiteral("remix");

    if (!ctx.generateVideoClip)
    {
        res.error = QStringLiteral("Missing video generator for winner_hybrid_remix.");
        co_return res;
    }

    const auto sel = WinnerVideoSelector::selectRemixSource(
        ctx.videosModel, ctx.workingDir, ctx.preferredCategory, ctx.slotSeed, ctx.winnerCriteria);
    if (sel.primary.videoFilePath.isEmpty())
    {
        res.error = sel.error.isEmpty()
            ? QStringLiteral("No eligible winner video (>=55% women & >=650 views) for hybrid remix.")
            : sel.error;
        co_return res;
    }

    res.sourceVideoIds.append(sel.primary.videoId);
    res.sourceWinnerShortCodes.append(sel.primary.shortCode);
    res.remixMode = sel.remixMode;

    logMsg(ctx, QStringLiteral("Winner Hybrid Remix (%1) — Reusing %2 (%3 views, %4% women) + regenerating fresh segment...")
                    .arg(sel.remixMode, sel.primary.shortCode)
                    .arg(sel.primary.views)
                    .arg(QString::number(sel.primary.femalePercent, 'f', 0)));

    const auto cuts = co_await VideoClipProcessing::detectCameraCuts(sel.primary.videoFilePath);
    const double totalDur = cuts.metadata.durationSec > 0.5
        ? cuts.metadata.durationSec
        : (co_await VideoClipProcessing::durationSeconds(sel.primary.videoFilePath));
    if (totalDur < 2.0)
    {
        res.error = QStringLiteral("Winner video %1 too short to remix (%2s).").arg(sel.primary.shortCode).arg(totalDur);
        co_return res;
    }

    // Choose split point near natural camera cut around 35%-45% of duration (or 2.4s default)
    double splitSec = qBound(1.8, totalDur * 0.40, qMin(3.2, totalDur - 1.5));
    for (const auto &seg : cuts.shots)
    {
        if (seg.endSec >= 1.8 && seg.endSec <= qMin(3.4, totalDur - 1.5))
        {
            splitSec = seg.endSec;
            break;
        }
    }

    const QString keptSlicePath = QDir(ctx.slotStagingDir).filePath(QStringLiteral("winner_kept_slice.mp4"));
    const QString boundaryFramePath = QDir(ctx.slotStagingDir).filePath(QStringLiteral("winner_boundary.jpg"));

    const bool keepOpening = (sel.remixMode == QLatin1String("proven_hook_fresh_payoff"));
    const double sliceStart = keepOpening ? 0.0 : splitSec;
    const double sliceEnd = keepOpening ? splitSec : totalDur;
    const double frameTs = keepOpening ? qMax(0.0, splitSec - 0.08) : qMin(totalDur - 0.1, splitSec + 0.04);

    const auto sliceRes = co_await VideoClipProcessing::sliceClip(
        sel.primary.videoFilePath, sliceStart, sliceEnd, keptSlicePath);
    if (!sliceRes.error.isEmpty() || sliceRes.path.isEmpty())
    {
        res.error = sliceRes.error;
        co_return res;
    }
    const auto frameRes = co_await VideoClipProcessing::extractFrame(
        sel.primary.videoFilePath, frameTs, boundaryFramePath, 1080);
    if (!frameRes.error.isEmpty() || frameRes.path.isEmpty())
    {
        res.error = frameRes.error;
        co_return res;
    }

    const auto pc = makePromptCtx(ctx);
    const QString regenDir = QDir(ctx.slotStagingDir).filePath(QStringLiteral("remix_regen"));
    QDir().mkpath(regenDir);
    StrategySlotExecutor::ClipGenRequest creq;
    creq.prompt = InspirationAdaptationMethod::buildWinnerHybridRemixVideoPrompt(
        pc, sel.remixMode, sel.primary.productName);
    creq.imagePath = frameRes.path;
    creq.outputDir = regenDir;
    creq.stepLabel = QStringLiteral("hybrid remix fresh %1").arg(keepOpening ? QStringLiteral("payoff") : QStringLiteral("hook"));
    creq.contextSummary = sel.primary.productName.isEmpty() ? ctx.productSummary : sel.primary.productName;
    creq.durationSec = keepOpening ? 5 : 4;
    creq.strictStartFrameContinuity = true;
    const auto cres = co_await ctx.generateVideoClip(creq);
    if (cres.quotaExhausted) { res.hitHardStopError = true; res.hardStopReason = cres.error; co_return res; }
    if (cres.videoPath.isEmpty()) { res.error = cres.error; co_return res; }
    res.usedVideoGeneratorId = cres.usedGeneratorId;

    QString freshClip = cres.videoPath;
    if (!keepOpening)
    {
        const auto tr = co_await VideoClipProcessing::trimHead(freshClip, 2.5);
        if (tr.error.isEmpty() && !tr.path.isEmpty()) freshClip = tr.path;
    }
    else
    {
        const auto tr = co_await VideoClipProcessing::trimHead(freshClip, 4.5);
        if (tr.error.isEmpty() && !tr.path.isEmpty()) freshClip = tr.path;
    }

    const QStringList order = keepOpening ? QStringList{sliceRes.path, freshClip}
                                          : QStringList{freshClip, sliceRes.path};
    const QString merged = QDir(ctx.slotStagingDir).filePath(QStringLiteral("winner_remix_final.mp4"));
    const auto mRes = co_await VideoClipProcessing::merge(order, merged);
    if (!mRes.error.isEmpty() || mRes.path.isEmpty())
    {
        res.error = mRes.error;
        co_return res;
    }

    const QStringList quotes = StrategyEvolution::womenQuoteBank();
    const quint32 mix = qHash(sel.primary.shortCode + QLatin1Char('|') + ctx.productSummary);
    const QString quote = quotes.isEmpty()
        ? QStringLiteral("Quiet luxury is walking in like you already belong in the room.")
        : quotes.at(int((quint32(qAbs(ctx.slotSeed)) + mix) % quint32(quotes.size())));
    res.outputVideoPath = mRes.path;
    res.hook = quote;
    res.description = QStringLiteral("%1 Inspired by our women-favorite look (%2) — pradize.com.")
                          .arg(quote, sel.primary.shortCode);
    co_return res;
}

} // namespace

bool StrategySlotExecutor::handlesExecutionFormat(const QString &executionFormat)
{
    static const QSet<QString> kHandled{
        QStringLiteral("ten_products_10s_photo"),
        QStringLiteral("ten_products_10s_ai"),
        QStringLiteral("high_status_man_delayed_reveal"),
        QStringLiteral("high_status_man_gaming_glowup"),
        QStringLiteral("two_women_sisterhood_quotes"),
        QStringLiteral("walking_gaming_product_tags"),
        QStringLiteral("woman_talk_career_outfits"),
        QStringLiteral("winner_grid_2x2"),
        QStringLiteral("winner_hybrid_remix")
    };
    return kHandled.contains(executionFormat.trimmed());
}

QCoro::Task<StrategySlotExecutor::Result> StrategySlotExecutor::execute(Context ctx)
{
    const QString fmt = ctx.card.executionFormat.trimmed();
    if (fmt == QLatin1String("ten_products_10s_photo"))
        co_return co_await execTenProducts10s(ctx, false);
    if (fmt == QLatin1String("ten_products_10s_ai"))
        co_return co_await execTenProducts10s(ctx, true);
    if (fmt == QLatin1String("high_status_man_delayed_reveal"))
        co_return co_await execDelayedManReveal(ctx);
    if (fmt == QLatin1String("high_status_man_gaming_glowup"))
        co_return co_await execGamingGlowUp(ctx);
    if (fmt == QLatin1String("two_women_sisterhood_quotes"))
        co_return co_await execTwoWomenSisterhood(ctx);
    if (fmt == QLatin1String("walking_gaming_product_tags"))
        co_return co_await execWalkingGamingTags(ctx);
    if (fmt == QLatin1String("woman_talk_career_outfits"))
        co_return co_await execWomanTalkCareerOutfits(ctx);
    if (fmt == QLatin1String("winner_grid_2x2"))
        co_return co_await execWinnerGrid2x2(ctx);
    if (fmt == QLatin1String("winner_hybrid_remix"))
        co_return co_await execWinnerHybridRemix(ctx);

    Result err;
    err.error = QStringLiteral("Unsupported StrategySlotExecutor executionFormat: %1").arg(fmt);
    co_return err;
}
