// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "StoryPlanner.h"
#include "StoryDevelopment.h"
#include "DramaDirection.h"
#include <QSet>

#include "AbstractCli.h"
#include "model/PromptLessons.h"

#include <algorithm>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

namespace Storytelling
{

namespace {

QString resolveWorkspaceDirFromStoryPath(const QString &anyStoryPath)
{
    if (anyStoryPath.isEmpty())
    {
        return {};
    }
    const QFileInfo fi(anyStoryPath);
    QDir dir = fi.isDir() ? QDir(fi.absoluteFilePath()) : fi.dir();
    for (int depth = 0; depth < 6; ++depth)
    {
        if (dir.dirName().compare(QLatin1String("projects"), Qt::CaseInsensitive) == 0)
        {
            if (dir.cdUp())
            {
                return dir.absolutePath();
            }
            break;
        }
        if (dir.exists(QStringLiteral("settings.ini")) || dir.exists(QStringLiteral("prompt_lessons.md")))
        {
            return dir.absolutePath();
        }
        if (!dir.cdUp())
        {
            break;
        }
    }
    return fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
}

QJsonObject extractJsonObject(const QString &raw)
{
    const qsizetype first = raw.indexOf(QLatin1Char('{'));
    const qsizetype last = raw.lastIndexOf(QLatin1Char('}'));
    if (first < 0 || last <= first)
    {
        return {};
    }
    return QJsonDocument::fromJson(raw.mid(first, last - first + 1).toUtf8()).object();
}

QJsonObject readJsonFileOrReply(const QString &filePath, const QString &cliOutput)
{
    QFile f(filePath);
    if (f.open(QIODevice::ReadOnly))
    {
        const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
        if (!obj.isEmpty())
        {
            return obj;
        }
    }
    return extractJsonObject(cliOutput);
}

QString formatSingleProduct(const FeaturedProduct &fp)
{
    QStringList parts;
    if (!fp.displayName.isEmpty()) parts << fp.displayName;
    if (!fp.productType.isEmpty()
        && !fp.displayName.contains(fp.productType, Qt::CaseInsensitive))
    {
        parts << fp.productType;
    }
    QString line = parts.isEmpty() ? QStringLiteral("statement fashion item") : parts.join(QLatin1Char(' '));
    QStringList meta;
    if (!fp.brand.trimmed().isEmpty() && !fp.isInventedProp) meta << QStringLiteral("brand: %1").arg(fp.brand.trimmed());
    if (!fp.productId.isEmpty()) meta << QStringLiteral("id=%1").arg(fp.productId);
    if (!fp.priceText.isEmpty() && !fp.isInventedProp) meta << QStringLiteral("price: %1").arg(fp.priceText);
    if (!fp.imagePaths.isEmpty()) meta << QStringLiteral("photo: '%1'").arg(QFileInfo(fp.imagePaths.first()).fileName());
    if (!meta.isEmpty())
    {
        line += QStringLiteral(" (%1)").arg(meta.join(QStringLiteral(", ")));
    }
    return line;
}

QString formatProductForPrompt(const ProductionBible &bible)
{
    const auto real = bible.effectiveFeaturedProducts();
    if (real.size() > 1)
    {
        QStringList items;
        for (const auto &fp : real)
        {
            items << formatSingleProduct(fp);
        }
        return items.join(QStringLiteral(" + "));
    }
    if (real.size() == 1)
    {
        return formatSingleProduct(real.first());
    }
    return QStringLiteral("Pradize statement heels");
}

QString formatProductsBlockForPrompt(const ProductionBible &bible)
{
    const auto real = bible.effectiveFeaturedProducts();
    if (real.isEmpty())
    {
        return QStringLiteral("- Featured real product: Pradize statement heels (no catalog image attached)\n");
    }
    if (real.size() == 1)
    {
        return QStringLiteral("- Featured real product (1): %1\n").arg(formatSingleProduct(real.first()));
    }
    QString out = QStringLiteral(
        "- Real wardrobe pieces (%1). Use exact product IDs for any scheduled reveals:\n").arg(real.size());
    for (int i = 0; i < real.size(); ++i)
    {
        out += QStringLiteral("  %1. %2\n").arg(i + 1).arg(formatSingleProduct(real[i]));
    }
    return out;
}

bool hasProductCategory(const QList<FeaturedProduct> &products, const QStringList &keywords)
{
    for (const auto &fp : products)
    {
        const QString hay = (fp.productType + QLatin1Char(' ') + fp.displayName).toLower();
        for (const QString &kw : keywords)
        {
            if (hay.contains(kw))
            {
                return true;
            }
        }
    }
    return false;
}

void populateDefaultInventedItemsIfAllowed(ProductionBible &bible)
{
    if (!bible.allowInventedSupportingItems || !bible.inventedSupportingItems.isEmpty())
    {
        return;
    }
    const auto real = bible.effectiveFeaturedProducts();
    int nextIdx = 1;
    if (!hasProductCategory(real, {QStringLiteral("bag"), QStringLiteral("clutch"), QStringLiteral("purse"), QStringLiteral("tote")}))
    {
        FeaturedProduct bag;
        bag.productId = QStringLiteral("invented_%1").arg(nextIdx++);
        bag.displayName = QStringLiteral("Sculpted Black Mini Bag");
        bag.productType = QStringLiteral("Handbag");
        bag.isInventedProp = true;
        bag.visualDescription = QStringLiteral("Compact structured matte-black leather mini handbag with subtle brushed gold clasp (non-Pradize imagined styling prop)");
        bible.inventedSupportingItems.append(bag);
    }
    if (!hasProductCategory(real, {QStringLiteral("jewelry"), QStringLiteral("earring"), QStringLiteral("necklace"), QStringLiteral("bracelet"), QStringLiteral("ring")}))
    {
        FeaturedProduct jewel;
        jewel.productId = QStringLiteral("invented_%1").arg(nextIdx++);
        jewel.displayName = QStringLiteral("Minimalist Gold Hoop Earrings");
        jewel.productType = QStringLiteral("Jewelry");
        jewel.isInventedProp = true;
        jewel.visualDescription = QStringLiteral("Delicate sculptural 18mm brushed gold hoop earrings and a slim gold cuff bracelet (non-Pradize imagined styling prop)");
        bible.inventedSupportingItems.append(jewel);
    }
}

void applyPlanJsonToState(StoryProductionState &state, const QJsonObject &obj)
{
    if (obj.isEmpty())
    {
        return;
    }
    if (!obj.value(QStringLiteral("title")).toString().trimmed().isEmpty())
    {
        state.title = obj.value(QStringLiteral("title")).toString().trimmed();
    }
    if (!obj.value(QStringLiteral("emotionalTerritory")).toString().trimmed().isEmpty())
    {
        state.emotionalTerritory = obj.value(QStringLiteral("emotionalTerritory")).toString().trimmed();
    }
    if (!obj.value(QStringLiteral("primaryTransformation")).toString().trimmed().isEmpty())
    {
        state.primaryTransformation = obj.value(QStringLiteral("primaryTransformation")).toString().trimmed();
    }
    if (!obj.value(QStringLiteral("secondaryTransformation")).toString().trimmed().isEmpty())
    {
        state.secondaryTransformation = obj.value(QStringLiteral("secondaryTransformation")).toString().trimmed();
    }
    if (!obj.value(QStringLiteral("narrativeMechanism")).toString().trimmed().isEmpty())
    {
        state.narrativeMechanism = obj.value(QStringLiteral("narrativeMechanism")).toString().trimmed();
    }
    if (!obj.value(QStringLiteral("hookText")).toString().trimmed().isEmpty())
    {
        state.hookText = obj.value(QStringLiteral("hookText")).toString().trimmed();
    }
    if (!obj.value(QStringLiteral("postDescription")).toString().trimmed().isEmpty())
    {
        state.postDescription = obj.value(QStringLiteral("postDescription")).toString().trimmed();
    }

    const QJsonArray hooksArr = obj.value(QStringLiteral("suggestedHooks")).toArray();
    if (!hooksArr.isEmpty())
    {
        state.suggestedHooks.clear();
        for (const QJsonValue &hv : hooksArr)
        {
            const QJsonObject ho = hv.toObject();
            const QString h = ho.value(QStringLiteral("hook")).toString().trimmed();
            const QString d = ho.value(QStringLiteral("description")).toString().trimmed();
            if (!h.isEmpty())
            {
                state.suggestedHooks.append({h, d});
            }
        }
    }

    const QJsonObject bibleObj = obj.value(QStringLiteral("productionBible")).toObject();
    if (!bibleObj.isEmpty())
    {
        const auto assignIfPresent = [&](QString &dst, const QString &key) {
            const QString v = bibleObj.value(key).toString().trimmed();
            if (!v.isEmpty()) dst = v;
        };
        assignIfPresent(state.bible.characterDescription, QStringLiteral("characterDescription"));
        assignIfPresent(state.bible.locationDescription, QStringLiteral("locationDescription"));
        assignIfPresent(state.bible.beforeOutfitDescription, QStringLiteral("beforeOutfitDescription"));
        assignIfPresent(state.bible.afterOutfitDescription, QStringLiteral("afterOutfitDescription"));
        assignIfPresent(state.bible.lightingStyle, QStringLiteral("lightingStyle"));
        assignIfPresent(state.bible.continuityRules, QStringLiteral("continuityRules"));

        if (state.bible.allowInventedSupportingItems)
        {
            const QJsonArray invArr = bibleObj.value(QStringLiteral("inventedSupportingItems")).toArray();
            if (!invArr.isEmpty())
            {
                state.bible.inventedSupportingItems.clear();
                for (const QJsonValue &iv : invArr)
                {
                    if (!iv.isObject()) continue;
                    FeaturedProduct inv = FeaturedProduct::fromJson(iv.toObject());
                    inv.isInventedProp = true;
                    inv.brand.clear();
                    inv.priceText.clear();
                    inv.productUrl.clear();
                    if (!inv.displayName.isEmpty())
                    {
                        if (inv.productId.isEmpty())
                        {
                            inv.productId = QStringLiteral("invented_%1").arg(state.bible.inventedSupportingItems.size() + 1);
                        }
                        state.bible.inventedSupportingItems.append(inv);
                    }
                }
            }
        }
        else
        {
            state.bible.inventedSupportingItems.clear();
        }

        const QJsonArray castArr = bibleObj.value(QStringLiteral("cast")).toArray();
        if (!castArr.isEmpty())
        {
            state.bible.cast.clear();
            for (const QJsonValue &cv : castArr)
            {
                if (!cv.isObject()) continue;
                StoryCharacter ch = StoryCharacter::fromJson(cv.toObject());
                if (!ch.name.isEmpty() || !ch.characterId.isEmpty())
                {
                    if (ch.characterId.isEmpty())
                    {
                        ch.characterId = QStringLiteral("char_%1").arg(state.bible.cast.size() + 1);
                    }
                    state.bible.cast.append(ch);
                }
            }
        }

        const QJsonArray locArr = bibleObj.value(QStringLiteral("locations")).toArray();
        if (!locArr.isEmpty())
        {
            state.bible.locations.clear();
            for (const QJsonValue &lv : locArr)
            {
                if (!lv.isObject()) continue;
                StoryLocation loc = StoryLocation::fromJson(lv.toObject());
                if (!loc.locationId.isEmpty() || !loc.name.isEmpty() || !loc.visualDescription.isEmpty())
                {
                    if (loc.locationId.isEmpty())
                    {
                        loc.locationId = QStringLiteral("loc_%1").arg(state.bible.locations.size() + 1);
                    }
                    state.bible.locations.append(loc);
                }
            }
            if (state.bible.locationDescription.trimmed().isEmpty() && !state.bible.locations.isEmpty())
            {
                state.bible.locationDescription = state.bible.locations.first().visualDescription;
            }
        }

        const QJsonArray looksArr = bibleObj.value(QStringLiteral("outfitLooks")).toArray();
        if (!looksArr.isEmpty())
        {
            state.bible.outfitLooks.clear();
            for (const QJsonValue &kv : looksArr)
            {
                if (!kv.isObject()) continue;
                StoryOutfitLook lk = StoryOutfitLook::fromJson(kv.toObject());
                if (!lk.lookId.isEmpty() || !lk.outfitDescription.isEmpty())
                {
                    if (lk.lookId.isEmpty())
                    {
                        lk.lookId = QStringLiteral("look_%1").arg(state.bible.outfitLooks.size() + 1);
                    }
                    state.bible.outfitLooks.append(lk);
                }
            }
        }
    }

    // Optional AI-proposed style stats / rarity for the upgrade overlay (only fills blanks
    // so explicit user product overrides are respected).
    const QJsonObject upObj = obj.value(QStringLiteral("upgradeOverlaySuggestion")).toObject();
    if (!upObj.isEmpty())
    {
        if (state.upgradeOverlay.classification.isEmpty())
        {
            state.upgradeOverlay.classification = upObj.value(QStringLiteral("classification")).toString().trimmed();
        }
        if (state.upgradeOverlay.stats.isEmpty())
        {
            for (const QJsonValue &sv : upObj.value(QStringLiteral("stats")).toArray())
            {
                const QJsonObject so = sv.toObject();
                const QString n = so.value(QStringLiteral("name")).toString().trimmed();
                const int val = so.value(QStringLiteral("value")).toInt(0);
                if (!n.isEmpty() && val > 0)
                {
                    state.upgradeOverlay.stats.append({n, val});
                }
            }
        }
    }

    const QJsonArray shotsArr = obj.value(QStringLiteral("shots")).toArray();
    if (!shotsArr.isEmpty())
    {
        state.shots.clear();
        // A whole beat's estimate belongs to a single angle only. For split
        // beats the director distributes that time across the individual cuts.
        QHash<QString, double> beatSeconds;
        if (Direction::enabled(state))
        {
            for (const auto &chapter : state.storyArc.value("chapters").toArray())
                for (const auto &v : chapter.toObject().value("beats").toArray())
                {
                    const auto beat = v.toObject();
                    beatSeconds.insert(beat.value("id").toString(), beat.value("editSec").toDouble());
                }
            QSet<QString> seen;
            for (const auto &v : shotsArr)
            {
                const auto id = v.toObject().value("direction").toObject().value("beat").toString();
                if (seen.contains(id)) beatSeconds.remove(id);
                seen.insert(id);
            }
        }
        int idx = 0;
        int dramaUpgradeCount = 0;
        const bool isShortDramaBox = (state.templateId == QLatin1String("dramabox_voiced_episode"));
        const bool isLongDramaBox = (state.templateId == QLatin1String("dramabox_long_microdrama"));
        const int maxRealUpgrades = isLongDramaBox
            ? qBound(2, int(state.bible.effectiveFeaturedProducts().size()), 6)
            : (isShortDramaBox ? qBound(2, int(state.bible.effectiveFeaturedProducts().size()), 4) : 6);
        for (const QJsonValue &sv : shotsArr)
        {
            if (!sv.isObject()) continue;
            QJsonObject authored = sv.toObject();
            // The writer controls the screenplay only, never paths, approvals or retry budgets.
            for (const auto key : {"videoPath", "trimmedVideoPath", "lastFrameImagePath", "previewWithOverlayPath",
                                   "startFramePath", "endFramePath", "reviews", "humanApproved", "humanFeedbackAction",
                                   "startFrameApproved", "endFrameApproved", "maxAttempts", "attemptsUsed", "creditsUsed"})
                authored.remove(QLatin1String(key));
            if (authored.value("direction").isObject())
            {
                auto direction = authored.value("direction").toObject();
                auto emotions = direction.value("emotions").toObject();
                const auto ids = emotions.keys();
                for (const auto &id : ids)
                    emotions.insert(id, emotions.value(id).toString().replace(QChar(0x2192), "->"));
                direction.insert("emotions", emotions);
                authored.insert("direction", direction);
            }
            ShotContract shot = ShotContract::fromJson(authored);
            ++idx;
            if (shot.shotId.isEmpty() || !shot.shotId.startsWith(QLatin1Char('S')) || shot.shotId.mid(1).toInt() != idx)
            {
                shot.shotId = QStringLiteral("S%1").arg(idx, 2, 10, QLatin1Char('0'));
            }
            if (shot.generationMode != QLatin1String("frames_to_video")
                && shot.generationMode != QLatin1String("start_end_frames")
                && shot.generationMode != QLatin1String("ingredients_to_video")
                && shot.generationMode != QLatin1String("extend_previous")
                && shot.generationMode != QLatin1String("still_beat")
                && shot.generationMode != QLatin1String("website_capture"))
            {
                shot.generationMode = QStringLiteral("frames_to_video");
            }
            if (shot.generationMode == QLatin1String("ingredients_to_video")
                && !shot.startFramePrompt.trimmed().isEmpty())
            {
                // When a composed start keyframe is planned, lock Frame 0 with frames_to_video
                // instead of unanchored ingredients_to_video (prevents raw vendor-photo background bleed).
                shot.generationMode = QStringLiteral("frames_to_video");
            }
            // Normalize shot's featuredProductId / featuredProductName against the bible
            if (!shot.featuredProductId.isEmpty() || !shot.featuredProductName.isEmpty())
            {
                FeaturedProduct matched = state.bible.findProductById(
                    !shot.featuredProductId.isEmpty() ? shot.featuredProductId : shot.featuredProductName);
                if (!matched.displayName.isEmpty() || !matched.productId.isEmpty())
                {
                    shot.featuredProductId = matched.productId;
                    shot.featuredProductName = matched.displayName;
                    if (matched.isInventedProp)
                    {
                        // Never display an upgrade overlay card for an AI-invented unbranded prop
                        shot.triggerUpgradeOverlay = false;
                    }
                }
            }
            if ((isShortDramaBox || isLongDramaBox) && shot.triggerUpgradeOverlay)
            {
                ++dramaUpgradeCount;
                if (state.storyArc.isEmpty() && dramaUpgradeCount > maxRealUpgrades)
                {
                    shot.triggerUpgradeOverlay = false;
                }
                else if (shot.spokenDialogue.trimmed().isEmpty())
                {
                    // Keep silent DramaBox outfit upgrade beats crisp (~5.0s each) so the drama remains front-and-center
                    shot.generationDurationSec = qBound(4, shot.generationDurationSec, 6);
                    shot.targetEditDurationSec = qBound(1.0, shot.targetEditDurationSec, double(shot.generationDurationSec));
                }
            }
            if (state.enableSpokenDialogue && !shot.spokenDialogue.trimmed().isEmpty())
            {
                // Older plans forced all dialogue edits to the source duration.
                // Restore the screenplay baseline without replacing shorter director edits.
                const double estimate = beatSeconds.value(shot.direction.value("beat").toString());
                if (estimate > 0 && shot.targetEditDurationSec >= shot.generationDurationSec)
                    shot.targetEditDurationSec = qMin(estimate, shot.targetEditDurationSec);
                const int wordCount = shot.spokenDialogue.trimmed().split(QStringLiteral(" "), Qt::SkipEmptyParts).size();
                if (wordCount >= 16 && shot.generationDurationSec < 8)
                {
                    shot.generationDurationSec = 8;
                }
                else if (shot.generationDurationSec < 6)
                {
                    shot.generationDurationSec = 6;
                }
                if (!Direction::enabled(state) && shot.targetEditDurationSec < double(shot.generationDurationSec))
                {
                    shot.targetEditDurationSec = double(shot.generationDurationSec);
                }
                if (state.enableSubtitles && shot.subtitleText.trimmed().isEmpty())
                {
                    shot.subtitleText = shot.spokenDialogue.trimmed();
                }
                if (shot.speakerMode == QLatin1String("on_camera")
                    && !shot.speakerId.isEmpty()
                    && !shot.characterIds.contains(shot.speakerId))
                {
                    shot.characterIds.prepend(shot.speakerId);
                }
            }
            const bool shotHasUrl = !state.bible.productUrl.trimmed().isEmpty()
                || (!shot.featuredProductId.isEmpty()
                    && !state.bible.findProductById(shot.featuredProductId).productUrl.trimmed().isEmpty());
            if (shot.generationMode == QLatin1String("website_capture") && !shotHasUrl)
            {
                shot.generationMode = QStringLiteral("frames_to_video");
            }
            shot.state = QStringLiteral("PLANNED");
            if (Direction::enabled(state)) Direction::budget(shot, state.flowModel);
            state.shots.append(shot);
        }
    }
    if (obj.contains(QStringLiteral("teaserStopAfterShotIndex")))
    {
        state.teaserStopAfterShotIndex = obj.value(QStringLiteral("teaserStopAfterShotIndex")).toInt(-1);
    }
}

} // namespace

void StoryPlanner::buildFallbackPlan(StoryProductionState &state)
{
    if (state.storyId.isEmpty())
    {
        state.storyId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    const StoryTemplateInfo tpl = templateById(state.templateId);
    state.emotionalTerritory = tpl.emotionalTerritory;
    state.primaryTransformation = tpl.primaryTransformation;
    state.secondaryTransformation = tpl.secondaryTransformation;
    state.narrativeMechanism = tpl.narrativeMechanism;

    const auto realProducts = state.bible.effectiveFeaturedProducts();
    const bool isMultiProduct = (realProducts.size() >= 2);
    const QString prodLabel = formatProductForPrompt(state.bible);
    const QString shortName = isMultiProduct
        ? state.bible.summaryRealProducts(QStringLiteral(" + "))
        : (state.bible.productDisplayName.isEmpty()
               ? QStringLiteral("Pradize Heels")
               : state.bible.productDisplayName);
    const QString primaryId = !realProducts.isEmpty() ? realProducts.first().productId : state.bible.productId;
    const QString primaryName = !realProducts.isEmpty() ? realProducts.first().displayName : shortName;
    const QString primaryType = (!realProducts.isEmpty() && !realProducts.first().productType.isEmpty())
        ? realProducts.first().productType
        : QStringLiteral("statement piece");

    populateDefaultInventedItemsIfAllowed(state.bible);
    const QString inventedClause = state.bible.inventedSupportingItems.isEmpty()
        ? QString{}
        : QStringLiteral(", accented with tasteful non-Pradize supporting styling items (%1)")
              .arg(state.bible.formatInventedItemsSummary());

    if (state.title.trimmed().isEmpty())
    {
        state.title = QStringLiteral("%1 — %2").arg(shortName, tpl.name.section(QLatin1Char('('), 0, 1).trimmed());
    }
    if (state.bible.protagonistCasting.trimmed().isEmpty())
    {
        state.bible.protagonistCasting = ProductionBible::defaultProtagonistCasting();
    }
    if (state.bible.characterDescription.trimmed().isEmpty())
    {
        state.bible.characterDescription = QStringLiteral(
            "Stylish 27-year-old %1, refined modern confidence, effortless chic silhouette.")
            .arg(state.bible.protagonistCasting);
    }
    if (state.bible.locationDescription.trimmed().isEmpty())
    {
        state.bible.locationDescription = QStringLiteral(
            "Sunlit Parisian apartment dressing mirror transitioning to a warm stone boutique avenue at golden hour.");
    }
    if (state.bible.beforeOutfitDescription.trimmed().isEmpty())
    {
        state.bible.beforeOutfitDescription = QStringLiteral(
            "Plain straight-leg dark trousers, simple charcoal knit sweater, understated plain flat shoes.");
    }
    if (state.bible.afterOutfitDescription.trimmed().isEmpty())
    {
        state.bible.afterOutfitDescription = QStringLiteral(
            "Same woman wearing tailored dark base pieces elevated with our exact featured product(s): %1%2.")
            .arg(prodLabel, inventedClause);
    }
    if (state.bible.lightingStyle.trimmed().isEmpty())
    {
        state.bible.lightingStyle = QStringLiteral("Cinematic natural daylight with soft luxury fashion editorial color grading.");
    }
    if (state.bible.continuityRules.trimmed().isEmpty())
    {
        state.bible.continuityRules = QStringLiteral(
            "Preserve exact protagonist identity, hair, outfit progression, exact visual fidelity of every featured product (shape, color, fabric/material, silhouette)%1.")
            .arg(state.bible.inventedSupportingItems.isEmpty()
                     ? QString{}
                     : QStringLiteral(", plus visual consistency of supporting non-Pradize styling items (%1)")
                           .arg(state.bible.formatInventedItemsSummary()));
    }

    state.shots.clear();

    if (state.templateId == QLatin1String("dramabox_voiced_episode")
        || state.templateId == QLatin1String("dramabox_long_microdrama"))
    {
        const bool isLong3Part = (state.templateId == QLatin1String("dramabox_long_microdrama"));
        // Full 60-120s (or 3-part fallback) DramaBox Voiced Vertical Mini-Drama
        state.enableSpokenDialogue = true;
        state.enableSubtitles = true;
        if (isLong3Part)
        {
            state.deliveryParts = 3;
            state.teaserMode = true;
        }
        if (state.musicPreset.isEmpty() || state.musicPreset == QLatin1String("none"))
        {
            state.musicPreset = QStringLiteral("dramabox_cinematic");
        }
        state.hookText = QStringLiteral("\"Security, remove her — she doesn't belong at my gala.\"");
        state.postDescription = QStringLiteral(
            "She mocked her outfit at the VIP door… she had no idea who actually owned the gala. Featuring %1. #dramabox #shortdrama #plotwist #pradize #outfitupgrade")
            .arg(shortName);

        state.bible.locationDescription = QStringLiteral(
            "Candlelit Manhattan luxury gala ballroom with warm marble pillars, champagne crystal chandeliers, and a private velvet VIP dressing suite just off the main foyer.");
        state.bible.lightingStyle = QStringLiteral(
            "Cinematic high-contrast prestige TV drama lighting: warm golden chandelier highlights, crisp skin tones, shallow bokeh depth of field.");

        StoryCharacter heroine;
        heroine.characterId = QStringLiteral("heroine");
        heroine.name = QStringLiteral("Elena");
        heroine.role = QStringLiteral("protagonist");
        heroine.appearanceDescription = state.bible.characterDescription;
        heroine.voiceProfile = QStringLiteral("Warm, poised mid-low American-Spanish female voice, calm articulate cadence, quiet authority");

        StoryCharacter rival;
        rival.characterId = QStringLiteral("rival");
        rival.name = QStringLiteral("Camille");
        rival.role = QStringLiteral("antagonist");
        rival.appearanceDescription = QStringLiteral(
            "29-year-old sleek blonde American socialite in an ostentatious emerald satin evening gown, diamond chandelier earrings, sharp smug expression");
        rival.voiceProfile = QStringLiteral("Sharp, condescending upper-class American female voice, quick clipped sarcastic cadence");

        StoryCharacter vip;
        vip.characterId = QStringLiteral("vip");
        vip.name = QStringLiteral("Julian");
        vip.role = QStringLiteral("vip");
        vip.appearanceDescription = QStringLiteral(
            "34-year-old distinguished European-American billionaire gala host in a bespoke midnight-navy tuxedo, tailored dark hair, observant composed expression");
        vip.voiceProfile = QStringLiteral("Deep, warm baritone American male voice, measured executive calm");

        state.bible.cast = {heroine, rival, vip};

        auto makeDramaShot = [&](const QString &fn, const QString &summary, const QStringList &chars,
                                 const QString &speaker, const QString &dialogue, const QString &vDir,
                                 const QString &mood, int genDur, double editDur,
                                 const QString &startP, const QString &vidP, const QString &cam,
                                 bool upgradeCard = false, const QString &prodId = {}, const QString &prodName = {}) {
            ShotContract sh;
            sh.shotId = QStringLiteral("S%1").arg(state.shots.size() + 1, 2, 10, QLatin1Char('0'));
            sh.narrativeFunction = fn;
            sh.sceneSummary = summary;
            sh.generationMode = QStringLiteral("frames_to_video");
            sh.generationDurationSec = genDur;
            sh.targetEditDurationSec = editDur;
            sh.characterIds = chars;
            sh.speakerId = speaker;
            sh.spokenDialogue = dialogue;
            sh.voiceDirection = vDir;
            sh.audioMood = mood;
            sh.subtitleText = dialogue;
            sh.startFramePrompt = startP;
            sh.videoPrompt = vidP;
            sh.cameraMotion = cam;
            sh.mustPreserve = QStringLiteral("exact actor faces, voices, wardrobe continuity, marble gala lighting");
            sh.triggerUpgradeOverlay = upgradeCard;
            sh.featuredProductId = prodId;
            sh.featuredProductName = prodName;
            state.shots.append(sh);
        };

        // ACT 1: Public Humiliation Hook (Shots 1-3, ~16s)
        makeDramaShot(
            QStringLiteral("hook"), QStringLiteral("Camille blocks Elena at the gala velvet rope and mocks her plain outfit."),
            {QStringLiteral("rival"), QStringLiteral("heroine")}, QStringLiteral("rival"),
            QStringLiteral("Excuse me — this is a private VIP gala, not a thrift store."),
            QStringLiteral("loud mocking scoff, condescending smirk"), QStringLiteral("tension"), 6, 5.2,
            QStringLiteral("Medium vertical drama two-shot in candlelit marble gala foyer: blonde socialite Camille in emerald satin sneering down at Elena in %1 while guests stare.").arg(state.bible.beforeOutfitDescription),
            QStringLiteral("Camille gestures dismissively up and down at Elena's plain outfit with a cruel laugh while guests turn to watch; Elena keeps her chin steady."),
            QStringLiteral("tense handheld push-in"));

        makeDramaShot(
            QStringLiteral("social_conflict"), QStringLiteral("Elena tries to explain she was invited by the board."),
            {QStringLiteral("heroine"), QStringLiteral("rival")}, QStringLiteral("heroine"),
            QStringLiteral("My name is on the founder's list. I came straight from the airport."),
            QStringLiteral("calm, measured, restraining frustration"), QStringLiteral("humiliation"), 6, 5.2,
            QStringLiteral("Over-the-shoulder close-medium shot on Elena in %1 standing composed in the warm gala foyer, Camille's blurred shoulder in foreground.").arg(state.bible.beforeOutfitDescription),
            QStringLiteral("Elena holds eye contact steadily as she speaks calmly, keeping dignified posture while chandelier light reflects in her hazel eyes."),
            QStringLiteral("subtle slow push-in"));

        makeDramaShot(
            QStringLiteral("social_conflict"), QStringLiteral("Camille laughs and humiliates Elena loudly in front of Julian."),
            {QStringLiteral("rival"), QStringLiteral("vip")}, QStringLiteral("rival"),
            QStringLiteral("Look at those flats! Julian, tell her we have a dress code."),
            QStringLiteral("sharp triumphant mockery, glancing to Julian"), QStringLiteral("humiliation"), 6, 5.2,
            QStringLiteral("Vertical medium shot in the candlelit ballroom entrance: Camille laughing smugly as she looks toward billionaire host Julian in his navy tuxedo."),
            QStringLiteral("Camille points condescendingly toward the floor and turns to Julian expecting him to laugh along; Julian looks intrigued rather than amused."),
            QStringLiteral("crisp lateral pan"));

        // ACT 2: Rising Stakes, Ultimatum & Cliffhanger (Shots 4-7, ~21s — Part 1 ends cleanly at Shot 7!)
        makeDramaShot(
            QStringLiteral("desire_obstacle"), QStringLiteral("Julian studies Elena quietly and issues a veiled challenge."),
            {QStringLiteral("vip")}, QStringLiteral("vip"),
            QStringLiteral("Camille is right about one thing — tonight's donor entrance is in ten minutes."),
            QStringLiteral("deep calm baritone, unreadable intrigued glance"), QStringLiteral("tension"), 6, 5.2,
            QStringLiteral("Close-medium portrait of Julian in bespoke midnight-navy tuxedo under warm chandelier bokeh, holding a crystal glass, looking thoughtfully off-camera."),
            QStringLiteral("Julian tilts his head slightly with a subtle knowing look as he delivers the warning calmly."),
            QStringLiteral("slow cinematic push-in"));

        makeDramaShot(
            QStringLiteral("social_conflict"), QStringLiteral("Camille gives Elena a cruel ultimatum."),
            {QStringLiteral("rival"), QStringLiteral("heroine")}, QStringLiteral("rival"),
            QStringLiteral("Ten minutes, darling. Walk in looking like wealth — or don't come back."),
            QStringLiteral("icy whisper-taunt, smug grin"), QStringLiteral("humiliation"), 6, 5.2,
            QStringLiteral("Tight vertical two-shot in the gala foyer: Camille leaning in smugly toward Elena in %1 under warm dramatic backlighting.").arg(state.bible.beforeOutfitDescription),
            QStringLiteral("Camille taps her champagne flute smugly and leans close to deliver her ultimatum; Elena's eyes narrow with quiet steel."),
            QStringLiteral("steady tight drama framing"));

        makeDramaShot(
            QStringLiteral("desire_obstacle"), QStringLiteral("Elena smiles coldly and checks her phone — revealing her private suite."),
            {QStringLiteral("heroine")}, QStringLiteral("heroine"),
            QStringLiteral("Ten minutes? I only need five."),
            QStringLiteral("cool composed steel, subtle confident half-smile"), QStringLiteral("resolve"), 4, 4.2,
            QStringLiteral("Dramatic close-up of Elena in %1 inside the foyer doorway, warm golden light catching her composed confident half-smile.").arg(state.bible.beforeOutfitDescription),
            QStringLiteral("Elena gives a quiet, fearless half-smile, delivers her line with calm authority, and turns smoothly toward the private VIP elevator."),
            QStringLiteral("crisp cinematic push-in"));

        makeDramaShot(
            QStringLiteral("discovery"), QStringLiteral("Cliffhanger beat: Elena steps into the private penthouse VIP suite where luxury boxes await."),
            {QStringLiteral("heroine")}, QStringLiteral("heroine"),
            QStringLiteral("She wanted to see who owns tonight. Let's show her."),
            QStringLiteral("soft determined resolve, calm power"), QStringLiteral("resolve"), 6, 5.2,
            QStringLiteral("Cinematic vertical shot inside a candlelit private velvet VIP dressing suite: Elena opening sleek dark luxury Pradize boutique boxes illuminated by golden mirror lights."),
            QStringLiteral("Elena lifts the lid of the luxury boutique box with poised fingers, eyes gleaming in the warm mirror glow."),
            QStringLiteral("smooth gliding dolly-in"));

        // ACT 3: 1-2 Crisp ~5.0s Outfit Upgrades (ONLY 5s each — integrated seamlessly into the comeback!)
        const int upgradeBeats = qBound(1, int(realProducts.size()), 2);
        QStringList equippedPieces;
        for (int u = 0; u < upgradeBeats; ++u)
        {
            const auto &fp = realProducts.isEmpty() ? FeaturedProduct{} : realProducts[u];
            const QString pieceLabel = realProducts.isEmpty() ? shortName : formatSingleProduct(fp);
            equippedPieces << pieceLabel;
            makeDramaShot(
                QStringLiteral("upgrade_reveal"),
                QStringLiteral("Crisp 5s Upgrade #%1: Elena equips exact featured %2 (Upgrade Card triggers).").arg(u + 1).arg(fp.displayName.isEmpty() ? shortName : fp.displayName),
                {QStringLiteral("heroine")}, QString{}, QString{}, QString{},
                QStringLiteral("upgrade"), 6, 5.0,
                QStringLiteral("Editorial full-length shot in the golden VIP dressing suite: Elena seamlessly upgraded into %1%2, crisp exact product silhouette and details.")
                    .arg(equippedPieces.join(QStringLiteral(" + ")), (u == upgradeBeats - 1) ? inventedClause : QString{}),
                QStringLiteral("Crisp luxury transformation reveal: Elena adjusts %1 with effortless poise and turns smoothly toward the gilded mirror as golden light sweeps across the exact silhouette.")
                    .arg(pieceLabel),
                QStringLiteral("sleek low-to-high luxury reveal glide"),
                true, fp.productId, fp.displayName);
        }

        // ACT 4: Commanding Return & Status Reversal (Shots 10-14, ~25s)
        makeDramaShot(
            QStringLiteral("status_reversal"), QStringLiteral("Ballroom doors part — Elena makes a showstopping entrance in her full upgraded look."),
            {QStringLiteral("heroine")}, QString{}, QString{}, QString{},
            QStringLiteral("triumph"), 6, 5.2,
            QStringLiteral("Low-angle full-length cinematic frame at the grand marble ballroom archway: Elena stepping through in %1, chandelier light gleaming across her full silhouette.").arg(state.bible.afterOutfitDescription),
            QStringLiteral("Smooth backward low-angle tracking shot as Elena strides majestically across the polished marble floor; blurred gala guests stop mid-conversation and turn in awe."),
            QStringLiteral("commanding low-angle backward tracking"));

        makeDramaShot(
            QStringLiteral("status_reversal"), QStringLiteral("Camille freezes mid-sip, horrified as everyone stares at Elena."),
            {QStringLiteral("rival")}, QStringLiteral("rival"),
            QStringLiteral("Wait… how did she afford THAT look in five minutes?!"),
            QStringLiteral("shocked breathless disbelief, tightening grip on glass"), QStringLiteral("tension"), 6, 5.0,
            QStringLiteral("Close-medium shot in the ballroom: Camille in her emerald satin gown freezing mid-sip, eyes wide in stunned jealousy under golden chandeliers."),
            QStringLiteral("Camille lowers her champagne glass slowly, jaw tensing in stunned disbelief as she stares across the ballroom."),
            QStringLiteral("rapid dramatic push-in"));

        makeDramaShot(
            QStringLiteral("status_reversal"), QStringLiteral("Julian crosses the ballroom and bows slightly to Elena — dropping the plot twist!"),
            {QStringLiteral("vip"), QStringLiteral("heroine")}, QStringLiteral("vip"),
            QStringLiteral("Everyone, welcome Elena Vance — the majority owner of this entire gala."),
            QStringLiteral("warm booming executive pride, announcing to the room"), QStringLiteral("triumph"), 6, 5.5,
            QStringLiteral("Medium vertical two-shot in the grand ballroom: Julian in his navy tuxedo smiling warmly as he steps beside Elena in %1.").arg(state.bible.afterOutfitDescription),
            QStringLiteral("Julian extends his arm graciously toward Elena and addresses the hushed ballroom with unmistakable respect while Elena smiles serenely."),
            QStringLiteral("sweeping cinematic arc"));

        makeDramaShot(
            QStringLiteral("status_reversal"), QStringLiteral("Camille stammers in public humiliation as guests whisper."),
            {QStringLiteral("rival")}, QStringLiteral("rival"),
            QStringLiteral("Owner?! Elena, I— I was only joking about the dress code!"),
            QStringLiteral("flustered panicked stammering, forced nervous laugh"), QStringLiteral("triumph"), 6, 5.2,
            QStringLiteral("Close-medium shot of Camille in her emerald gown looking pale and desperate under the bright ballroom chandeliers while blurred guests whisper behind her."),
            QStringLiteral("Camille steps forward flustered, clasping her hands nervously with a panicked forced smile."),
            QStringLiteral("tight dramatic handheld"));

        // ACT 5: Mic-Drop Payoff & Shareable Ending (Shots 14-15/16, ~11s)
        makeDramaShot(
            QStringLiteral("payoff"), QStringLiteral("Elena delivers the calm devastating final line to Camille."),
            {QStringLiteral("heroine"), QStringLiteral("rival")}, QStringLiteral("heroine"),
            QStringLiteral("Don't worry, Camille. You taught me a valuable lesson about standards."),
            QStringLiteral("silky calm poise, razor-sharp gentle smile"), QStringLiteral("triumph"), 6, 5.4,
            QStringLiteral("Cinematic vertical close-medium shot of Elena in %1 looking serenely down at Camille in the candlelit marble ballroom.").arg(state.bible.afterOutfitDescription),
            QStringLiteral("Elena pauses gracefully, delivers her calm mic-drop line with a knowing smile, and glances effortlessly toward the VIP stage."),
            QStringLiteral("slow triumphant push-in"));

        makeDramaShot(
            QStringLiteral("payoff"), QStringLiteral("Final iconic full-length stride to the VIP table owning the entire room."),
            {QStringLiteral("heroine"), QStringLiteral("vip")}, QStringLiteral("heroine"),
            QStringLiteral("Now, shall we begin the evening?"),
            QStringLiteral("radiant effortless warmth, confident glance back"), QStringLiteral("triumph"), 6, 5.4,
            QStringLiteral("Full-length luxury fashion-editorial frame in the grand candlelit ballroom: Elena in %1 walking confidently beside Julian toward the glowing VIP table, featured pieces crisp and unmistakable.").arg(state.bible.afterOutfitDescription),
            QStringLiteral("Smooth backward tracking shot as Elena glides effortlessly across the marble ballroom, glancing back toward camera with a radiant victorious smile."),
            QStringLiteral("smooth luxury backward tracking"));

        // Natural cliffhanger split: 2-part (Part 1 = shots 1-7) or 3-part (equal thirds)
        state.teaserStopAfterShotIndex = 6;
        if (isLong3Part && state.shots.size() >= 9)
        {
            const int n = int(state.shots.size());
            const int p1End = n / 3;
            const int p2End = (n * 2) / 3;
            for (int si = 0; si < n; ++si)
            {
                state.shots[si].partNumber = (si < p1End) ? 1 : ((si < p2End) ? 2 : 3);
                state.shots[si].outfitLookId = (si < p1End) ? QStringLiteral("before") : QStringLiteral("look_1");
            }
            state.teaserStopAfterShotIndex = qMax(0, p1End - 1);
        }
    }
    else if (isMultiProduct && state.templateId != QLatin1String("underestimated_woman"))
    {
        // Multi-product outfit upgrade progression: Hook -> dedicated upgrade beat per real featured product -> Ensemble Payoff!
        state.hookText = QStringLiteral("Level 1 outfit → full %1-piece upgrade.").arg(realProducts.size());
        state.postDescription = QStringLiteral(
            "Building the full look piece by piece: %1. Which upgrade hits hardest? #pradize #outfitupgrade #fashionstory #styletransformation")
            .arg(shortName);

        ShotContract s1;
        s1.shotId = QStringLiteral("S01");
        s1.narrativeFunction = QStringLiteral("hook");
        s1.sceneSummary = QStringLiteral("Protagonist inspects her plain everyday base outfit in a full-length mirror, sensing the whole look needs an upgrade.");
        s1.generationMode = QStringLiteral("frames_to_video");
        s1.generationDurationSec = 4;
        s1.targetEditDurationSec = 3.5;
        s1.startFramePrompt = QStringLiteral("Full-length vertical fashion-editorial shot in %1: protagonist standing in %2 looking thoughtfully at her reflection.")
            .arg(state.bible.locationDescription, state.bible.beforeOutfitDescription);
        s1.videoPrompt = QStringLiteral("Smooth gentle camera sway as she checks her reflection, tilts her head dissatisfied with her plain everyday base outfit, and decides to level up.");
        s1.cameraMotion = QStringLiteral("subtle handheld mirror framing");
        s1.mustPreserve = QStringLiteral("single woman identity, exact mirror room, plain base outfit");
        s1.subtitleText = QStringLiteral("Level 1 outfit… time to upgrade.");
        state.shots.append(s1);

        QStringList equippedSoFar;
        const int maxSpotlightItems = qMin<int>(4, realProducts.size());
        for (int idx = 0; idx < maxSpotlightItems; ++idx)
        {
            const auto &fp = realProducts[idx];
            const QString itemDesc = formatSingleProduct(fp);
            const QString beforeState = equippedSoFar.isEmpty()
                ? state.bible.beforeOutfitDescription
                : QStringLiteral("Same woman wearing %1, ready to add the next piece").arg(equippedSoFar.join(QStringLiteral(" and ")));
            equippedSoFar << itemDesc;
            const QString afterState = QStringLiteral("Exact same woman in the same mirror room now wearing %1%2")
                .arg(equippedSoFar.join(QStringLiteral(" + ")),
                     (idx == maxSpotlightItems - 1) ? inventedClause : QString{});

            ShotContract up;
            up.shotId = QStringLiteral("S%1").arg(state.shots.size() + 1, 2, 10, QLatin1Char('0'));
            up.narrativeFunction = QStringLiteral("upgrade_reveal");
            up.featuredProductId = fp.productId;
            up.featuredProductName = fp.displayName;
            up.sceneSummary = QStringLiteral("Upgrade beat #%1: equips exact featured %2 (%3) — triggers its Upgrade Card.")
                .arg(idx + 1).arg(fp.displayName, fp.productType.isEmpty() ? QStringLiteral("item") : fp.productType);
            up.generationMode = QStringLiteral("start_end_frames");
            up.generationDurationSec = 4;
            up.targetEditDurationSec = 3.8;
            up.startFramePrompt = QStringLiteral("Full-length mirror shot of the exact same woman: %1.").arg(beforeState);
            up.endFramePrompt = QStringLiteral("%1, crisp exact silhouette, color, and material of %2.")
                .arg(afterState, itemDesc);
            up.videoPrompt = QStringLiteral("Clean fluid editorial upgrade motion: she equips %1 smoothly, posture lifting with growing confidence as the piece locks seamlessly into the outfit.")
                .arg(itemDesc);
            up.cameraMotion = QStringLiteral("locked full-length camera with gentle editorial push-in");
            up.mustPreserve = QStringLiteral("exact same woman, exact room, exact geometry/color/texture of %1").arg(itemDesc);
            up.triggerUpgradeOverlay = true;
            up.subtitleText = QStringLiteral("Upgrade %1/%2: %3").arg(idx + 1).arg(maxSpotlightItems).arg(fp.displayName);
            state.shots.append(up);
        }

        ShotContract payoff;
        payoff.shotId = QStringLiteral("S%1").arg(state.shots.size() + 1, 2, 10, QLatin1Char('0'));
        payoff.narrativeFunction = QStringLiteral("payoff");
        payoff.sceneSummary = QStringLiteral("Confident golden-hour boutique avenue stride showcasing the full multi-piece ensemble (%1).")
            .arg(shortName);
        payoff.generationMode = QStringLiteral("frames_to_video");
        payoff.generationDurationSec = 6;
        payoff.targetEditDurationSec = 5.0;
        payoff.startFramePrompt = QStringLiteral("Full-length fashion-editorial frame on a warm sunlit boutique avenue: the exact same woman in %1 mid-stride with effortless poise.")
            .arg(state.bible.afterOutfitDescription);
        payoff.videoPrompt = QStringLiteral("Smooth steady backward tracking shot as she walks confidently down the sunlit boutique street wearing the complete upgraded ensemble (%1), glancing over her shoulder with a radiant smile.")
            .arg(shortName);
        payoff.cameraMotion = QStringLiteral("smooth backward tracking shot");
        payoff.mustPreserve = QStringLiteral("character identity, full multi-product outfit fidelity (%1)").arg(shortName);
        state.shots.append(payoff);

        state.teaserStopAfterShotIndex = qMin<int>(1, state.shots.size() - 2);
    }
    else if (state.templateId == QLatin1String("underestimated_woman"))
    {
        state.hookText = QStringLiteral("She laughed at my outfit… until I walked back in.");
        state.postDescription = QStringLiteral(
            "Sometimes one bold detail changes the whole room. Featuring %1. #pradize #outfitupgrade #fashionstory #styletransformation")
            .arg(shortName);

        ShotContract s1;
        s1.shotId = QStringLiteral("S01");
        s1.narrativeFunction = QStringLiteral("hook");
        s1.sceneSummary = QStringLiteral("Guest glances dismissively at protagonist's plain outfit at a chic lounge.");
        s1.generationMode = QStringLiteral("frames_to_video");
        s1.generationDurationSec = 4;
        s1.targetEditDurationSec = 3.5;
        s1.startFramePrompt = QStringLiteral("Medium full-length shot in a chic evening lounge: protagonist in %1 while a stylish guest beside her looks down with a subtle dismissive smirk.")
            .arg(state.bible.beforeOutfitDescription);
        s1.videoPrompt = QStringLiteral("Subtle natural camera push-in: the guest glances down at the plain outfit with a brief smirk while the protagonist quietly notices and steadies her gaze.");
        s1.cameraMotion = QStringLiteral("slow push-in");
        s1.mustPreserve = QStringLiteral("character identity, lounge lighting, plain base outfit");
        s1.subtitleText = QStringLiteral("\"Is that really what you're wearing?\"");

        ShotContract s2;
        s2.shotId = QStringLiteral("S02");
        s2.narrativeFunction = QStringLiteral("desire_obstacle");
        s2.sceneSummary = QStringLiteral("Protagonist leaves quietly, determined to elevate her look.");
        s2.generationMode = QStringLiteral("frames_to_video");
        s2.generationDurationSec = 4;
        s2.targetEditDurationSec = 3.5;
        s2.startFramePrompt = QStringLiteral("Protagonist standing before her dressing mirror in %1, thoughtful determined expression, soft warm room light.")
            .arg(state.bible.beforeOutfitDescription);
        s2.videoPrompt = QStringLiteral("She exhales calmly, turns her chin up with quiet resolve, and reaches out of frame toward her luxury boutique box.");
        s2.cameraMotion = QStringLiteral("gentle handheld close-medium");
        s2.mustPreserve = QStringLiteral("character identity, mirror bedroom");

        ShotContract s3;
        s3.shotId = QStringLiteral("S03");
        s3.narrativeFunction = QStringLiteral("discovery");
        s3.featuredProductId = primaryId;
        s3.featuredProductName = primaryName;
        s3.sceneSummary = QStringLiteral("Revealing the exact featured %1 waiting to elevate the look.").arg(primaryName);
        s3.generationMode = QStringLiteral("frames_to_video");
        s3.generationDurationSec = 4;
        s3.targetEditDurationSec = 4.0;
        s3.startFramePrompt = QStringLiteral("Editorial close-up beside a minimalist dark boutique box: our exact featured %1 illuminated by warm directional light.")
            .arg(prodLabel);
        s3.videoPrompt = QStringLiteral("Smooth low-angle macro orbit around the exact featured %1 as soft golden light catches its silhouette and finish.")
            .arg(primaryType);
        s3.cameraMotion = QStringLiteral("slow macro orbit");
        s3.mustPreserve = QStringLiteral("exact featured product geometry, color, material, and details");

        ShotContract s4;
        s4.shotId = QStringLiteral("S04");
        s4.narrativeFunction = QStringLiteral("upgrade_reveal");
        s4.featuredProductId = primaryId;
        s4.featuredProductName = primaryName;
        s4.sceneSummary = QStringLiteral("Controlled transformation from plain base look to exact featured %1 (Upgrade Card trigger).").arg(shortName);
        s4.generationMode = QStringLiteral("start_end_frames");
        s4.generationDurationSec = 4;
        s4.targetEditDurationSec = 4.0;
        s4.startFramePrompt = QStringLiteral("Full-length mirror shot of protagonist in %1 standing straight before transforming.")
            .arg(state.bible.beforeOutfitDescription);
        s4.endFramePrompt = QStringLiteral("Exact same full-length mirror framing of protagonist transformed into %1, poised and luminous.")
            .arg(state.bible.afterOutfitDescription);
        s4.videoPrompt = QStringLiteral("Seamless editorial outfit upgrade transition: posture lifts cleanly as %1 locks into focus with poised confidence.")
            .arg(shortName);
        s4.cameraMotion = QStringLiteral("steady full-length framing");
        s4.mustPreserve = QStringLiteral("character identity, room continuity, exact featured product(s)");
        s4.triggerUpgradeOverlay = true;

        ShotContract s5;
        s5.shotId = QStringLiteral("S05");
        s5.narrativeFunction = QStringLiteral("status_reversal");
        if (isMultiProduct)
        {
            s5.featuredProductId = realProducts[1].productId;
            s5.featuredProductName = realProducts[1].displayName;
            s5.triggerUpgradeOverlay = true;
        }
        s5.sceneSummary = QStringLiteral("Low-angle confident entrance back into the lounge — heads turn.");
        s5.generationMode = QStringLiteral("frames_to_video");
        s5.generationDurationSec = 6;
        s5.targetEditDurationSec = 5.0;
        s5.startFramePrompt = QStringLiteral("Low-angle editorial tracking frame inside the warm chic lounge doorway: protagonist in %1 taking her first commanding step in.")
            .arg(state.bible.afterOutfitDescription);
        s5.videoPrompt = QStringLiteral("Smooth low-angle tracking shot moving backward as she walks confidently across the stone lounge floor in %1; blurred guests in the background turn in admiration.")
            .arg(shortName);
        s5.cameraMotion = QStringLiteral("low-angle tracking backward");
        s5.mustPreserve = QStringLiteral("character identity, exact featured product silhouettes and colors, outfit");

        ShotContract s6;
        s6.shotId = QStringLiteral("S06");
        s6.narrativeFunction = QStringLiteral("payoff");
        s6.sceneSummary = QStringLiteral("The critic gazes in stunned admiration as protagonist smiles calmly.");
        s6.generationMode = QStringLiteral("frames_to_video");
        s6.generationDurationSec = 4;
        s6.targetEditDurationSec = 4.0;
        s6.startFramePrompt = QStringLiteral("Warm cinematic medium two-shot in the lounge: the earlier critic looking surprised and admiring while protagonist stands tall in %1 with an effortless calm smile.")
            .arg(state.bible.afterOutfitDescription);
        s6.videoPrompt = QStringLiteral("The critic leans slightly forward in genuine admiration while the protagonist turns serenely toward the camera with quiet confidence.");
        s6.cameraMotion = QStringLiteral("slow cinematic push-in");
        s6.mustPreserve = QStringLiteral("character identity, lounge lighting, outfit");
        s6.subtitleText = QStringLiteral("\"Wait… where did you get that look?\"");

        state.shots = {s1, s2, s3, s4, s5, s6};
        state.teaserStopAfterShotIndex = 2; // Cliffhanger right after S03 discovery!
    }
    else
    {
        // Default fast 4-shot Gamer-Style Outfit Upgrade (15–20s, ideal first test in PaneGeneration!)
        state.hookText = QStringLiteral("Same outfit. One signature upgrade.");
        state.postDescription = QStringLiteral(
            "Leveling up a basic outfit in one step with %1. Would you equip this? #pradize #outfitupgrade #styleupgrade #fashiontok")
            .arg(shortName);

        ShotContract s1;
        s1.shotId = QStringLiteral("S01");
        s1.narrativeFunction = QStringLiteral("hook");
        s1.sceneSummary = QStringLiteral("Protagonist inspects her basic everyday outfit in a full-length mirror, sensing something is missing.");
        s1.generationMode = QStringLiteral("frames_to_video");
        s1.generationDurationSec = 4;
        s1.targetEditDurationSec = 3.5;
        s1.startFramePrompt = QStringLiteral("Full-length vertical fashion-editorial shot in %1: protagonist standing in %2 looking thoughtfully at her reflection.")
            .arg(state.bible.locationDescription, state.bible.beforeOutfitDescription);
        s1.videoPrompt = QStringLiteral("Smooth gentle camera sway as she checks her reflection, tilts her head slightly dissatisfied with her plain everyday outfit, and decides to upgrade.");
        s1.cameraMotion = QStringLiteral("subtle handheld mirror framing");
        s1.mustPreserve = QStringLiteral("single woman identity, exact mirror room, basic base outfit");
        s1.subtitleText = QStringLiteral("Level 1 outfit… missing something.");

        ShotContract s2;
        s2.shotId = QStringLiteral("S02");
        s2.narrativeFunction = QStringLiteral("discovery");
        s2.featuredProductId = primaryId;
        s2.featuredProductName = primaryName;
        s2.sceneSummary = QStringLiteral("Close-up reveal of the exact featured %1 waiting to be equipped.").arg(primaryName);
        s2.generationMode = QStringLiteral("frames_to_video");
        s2.generationDurationSec = 4;
        s2.targetEditDurationSec = 3.5;
        s2.startFramePrompt = QStringLiteral("Crisp luxury editorial close-up in warm natural window light: our exact featured %1 styled cleanly.")
            .arg(prodLabel);
        s2.videoPrompt = QStringLiteral("Slow cinematic macro dolly glide past the exact featured %1, highlighting its silhouette, material, and finish without altering its design.")
            .arg(primaryType);
        s2.cameraMotion = QStringLiteral("slow macro dolly");
        s2.mustPreserve = QStringLiteral("exact featured product geometry, color, material, and details");

        ShotContract s3;
        s3.shotId = QStringLiteral("S03");
        s3.narrativeFunction = QStringLiteral("upgrade_reveal");
        s3.featuredProductId = primaryId;
        s3.featuredProductName = primaryName;
        s3.sceneSummary = QStringLiteral("Start-to-End outfit upgrade transformation into exact %1 (triggers signature Upgrade Overlay).").arg(primaryName);
        s3.generationMode = QStringLiteral("start_end_frames");
        s3.generationDurationSec = 4;
        s3.targetEditDurationSec = 4.0;
        s3.startFramePrompt = QStringLiteral("Full-length mirror shot of the exact same woman in %1 standing poised, ready for the upgrade.")
            .arg(state.bible.beforeOutfitDescription);
        s3.endFramePrompt = QStringLiteral("Exact same mirror room and woman now upgraded into %1, elongated confident posture, full clear view of the exact featured product.")
            .arg(state.bible.afterOutfitDescription);
        s3.videoPrompt = QStringLiteral("Clean fluid editorial upgrade motion: she equips the exact featured %1 smoothly, straightening her posture with effortless poise.")
            .arg(primaryName);
        s3.cameraMotion = QStringLiteral("locked full-length camera with gentle vertical lift");
        s3.mustPreserve = QStringLiteral("exact same woman, exact room, exact featured product geometry and color");
        s3.triggerUpgradeOverlay = true;

        ShotContract s4;
        s4.shotId = QStringLiteral("S04");
        s4.narrativeFunction = QStringLiteral("payoff");
        s4.featuredProductId = primaryId;
        s4.featuredProductName = primaryName;
        s4.sceneSummary = QStringLiteral("Confident golden-hour boutique street stride showcasing the full look and exact %1.").arg(primaryName);
        s4.generationMode = QStringLiteral("frames_to_video");
        s4.generationDurationSec = 6;
        s4.targetEditDurationSec = 5.0;
        s4.startFramePrompt = QStringLiteral("Full-length fashion-editorial frame on a warm sunlit boutique avenue: the exact same woman in %1 mid-stride with effortless poise, featured piece crisp and prominent.")
            .arg(state.bible.afterOutfitDescription);
        s4.videoPrompt = QStringLiteral("Smooth steady backward tracking shot as she walks confidently down the sunlit boutique street wearing %1, glancing over her shoulder with an authentic radiant smile.")
            .arg(primaryName);
        s4.cameraMotion = QStringLiteral("smooth backward tracking shot");
        s4.mustPreserve = QStringLiteral("character identity, outfit continuity, exact featured product shape and color");

        state.shots = {s1, s2, s3, s4};
        state.teaserStopAfterShotIndex = 1;
    }

    state.suggestedHooks = {
        {state.hookText, state.postDescription},
        {QStringLiteral("When one pair of heels upgrades your entire aura"), state.postDescription},
        {QStringLiteral("Level 1 vs. Level 100 outfit upgrade"), state.postDescription}
    };
    state.scriptScore = {};
    state.scriptScore.verdict = "unreviewed";
    state.storyArc = {};
    state.audienceReviews = {};
    state.assemblyRecords = {};
    state.finalReview = {};
}

void StoryPlanner::applyCatalogAutoSelection(StoryProductionState &state,
                                             const QList<FeaturedProduct> &catalogCandidates,
                                             const QStringList &preferredIds)
{
    if (catalogCandidates.isEmpty())
    {
        return;
    }
    auto findCandidate = [&](const QString &key) -> FeaturedProduct {
        const QString clean = key.trimmed();
        if (clean.isEmpty()) return {};
        for (const auto &c : catalogCandidates)
        {
            if (!c.productId.isEmpty() && c.productId.compare(clean, Qt::CaseInsensitive) == 0)
            {
                return c;
            }
        }
        for (const auto &c : catalogCandidates)
        {
            if (!c.displayName.isEmpty() && c.displayName.compare(clean, Qt::CaseInsensitive) == 0)
            {
                return c;
            }
        }
        for (const auto &c : catalogCandidates)
        {
            if (!c.displayName.isEmpty()
                && (c.displayName.contains(clean, Qt::CaseInsensitive)
                    || clean.contains(c.displayName, Qt::CaseInsensitive)))
            {
                return c;
            }
        }
        return {};
    };

    QList<FeaturedProduct> chosen = state.bible.effectiveFeaturedProducts();
    auto alreadyChosen = [&](const FeaturedProduct &fp) -> bool {
        for (const auto &ex : chosen)
        {
            if (!fp.productId.isEmpty() && ex.productId.compare(fp.productId, Qt::CaseInsensitive) == 0)
                return true;
            if (!fp.displayName.isEmpty() && ex.displayName.compare(fp.displayName, Qt::CaseInsensitive) == 0)
                return true;
        }
        return false;
    };

    // 1. Honor AI-selected product IDs in exact order
    for (const QString &pid : preferredIds)
    {
        const FeaturedProduct matched = findCandidate(pid);
        if ((!matched.productId.isEmpty() || !matched.displayName.isEmpty()) && !alreadyChosen(matched))
        {
            chosen.append(matched);
        }
    }

    // 2. Smart fallback when nothing was explicitly picked yet:
    //    Pick 1 recognizable partner/anchor brand item (e.g. Zara bag) first if present + 2-3 diverse Pradize items!
    if (chosen.isEmpty() || (preferredIds.isEmpty() && state.autoSelectProductsFromCatalog && chosen.size() < 2))
    {
        QList<FeaturedProduct> anchorItems;
        QList<FeaturedProduct> brandItems;
        for (const auto &c : catalogCandidates)
        {
            if (c.isInventedProp || alreadyChosen(c)) continue;
            const QString b = c.brand.trimmed();
            if (!b.isEmpty() && b.compare(QLatin1String("Pradize"), Qt::CaseInsensitive) != 0)
            {
                anchorItems.append(c);
            }
            else
            {
                brandItems.append(c);
            }
        }
        if (!anchorItems.isEmpty() && chosen.size() < 4)
        {
            chosen.prepend(anchorItems.first()); // Anchor brand (e.g. Zara) first for credibility!
        }
        QSet<QString> usedTypes;
        for (const auto &ex : chosen)
        {
            if (!ex.productType.trimmed().isEmpty()) usedTypes.insert(ex.productType.trimmed().toLower());
        }
        const int targetTotal = (state.templateId == QLatin1String("dramabox_long_microdrama") || state.deliveryParts >= 3) ? 4 : 3;
        for (const auto &p : brandItems)
        {
            if (chosen.size() >= targetTotal) break;
            const QString tKey = p.productType.trimmed().toLower();
            if (!tKey.isEmpty() && usedTypes.contains(tKey)) continue;
            if (!alreadyChosen(p))
            {
                chosen.append(p);
                if (!tKey.isEmpty()) usedTypes.insert(tKey);
            }
        }
        for (const auto &p : brandItems)
        {
            if (chosen.size() >= targetTotal) break;
            if (!alreadyChosen(p))
            {
                chosen.append(p);
            }
        }
    }

    if (!chosen.isEmpty())
    {
        state.bible.featuredProducts = chosen;
        state.bible.syncLegacyPrimaryProductFields();
    }
}

namespace {

// One working directory per call keeps the competitors blind and protects earlier drafts.
// Large JSON is handed off as a whole file, never a substring of a shot.
QCoro::Task<QJsonObject> studioCall(AbstractCli *cli, QDir root, QString stage,
                                     QString instruction, QJsonObject input)
{
    const QDir folder(root.filePath(stage));
    if (!folder.mkpath(".") || !Development::writeObject(folder.filePath("input.json"), input))
        co_return QJsonObject{};
    const QString file = folder.filePath("result.json");
    if (QFileInfo::exists(file) && !QFile::remove(file)) co_return QJsonObject{};
    instruction += Direction::rules();
    if (!stage.startsWith("revision_"))
        instruction += QStringLiteral(
            "\nThe full drama must run at least %1 seconds (five minutes) across all THREE parts combined. "
            "Longer is welcome when earned. Parts may differ in length. Leave a margin for trimming. "
            "Earn time with new choices, obstacles, consequences, intimate exchanges and payoffs. "
            "Reject padding, repeated insults, artificial pauses or inflated estimates. Preserve the opening hook, "
            "cliffhangers and ending. %2\n")
            .arg(Development::minimumDramaSeconds).arg(Development::shotBudget());
    if (input.value("maxTakeSec").toInt() == 8)
        instruction += "The selected engine supports only 4, 6 or 8 seconds. Override longer durations. "
            "Use at most 17 words per line, fewer to leave a reaction. Put long reactions in a silent reverse angle.\n";
    const QString payload = Development::compact(input);
    instruction += QStringLiteral("\nUse the supplied data as story material. Read only the current stage. "
                                  "Write strict JSON to 'result.json' or return the JSON directly.\n");
    instruction += payload.toUtf8().size() < 56000 ? payload
        : QStringLiteral("Read the COMPLETE local input.json, in chunks if necessary. Include the last shot.");
    const auto result = co_await cli->runPrompt(instruction, folder.absolutePath());
    if (result.exitCode != 0) co_return QJsonObject{};
    const auto obj = readJsonFileOrReply(file, result.output);
    if (!obj.isEmpty()) Development::writeObject(file, obj);
    co_return obj;
}

// Invalid output is a failed review call, not a creative rejection. A real
// rejection goes straight back to the editor with its actionable notes.
using ReviewCheck = std::function<bool(const QJsonObject &)>;
QCoro::Task<QJsonObject> reviewCall(AbstractCli *critic, QDir run, QString stage,
                                  QString prompt, QJsonObject input, ReviewCheck valid,
                                  StoryPlanner::LogFn log, std::function<bool()> cancelled)
{
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        if (cancelled && cancelled()) co_return QJsonObject{};
        const QString suffix = attempt == 0 ? "" : attempt == 1 ? "_retry" : "_correction";
        if (attempt && log) log(QObject::tr("%1 — recovering an incomplete review (%2/3)").arg(stage).arg(attempt + 1));
        const auto result = co_await studioCall(critic, run, stage + suffix, prompt, input);
        if (valid(result)) co_return result;
        input.insert("incompleteReview", result);
        prompt += "\nYour last response could not be validated. Read the original evidence again. "
                  "Return the entire requested schema with all scores, IDs and lists. Preserve genuine objections.";
    }
    co_return QJsonObject{};
}

static bool editorVerdict(const QJsonObject &response)
{
    return response.value("approved").isBool() && response.value("fixes").isArray()
        && response.value("episodes").toArray().size() == 3;
}

static bool shotVerdict(const QJsonObject &response)
{
    ScriptScore score;
    if (!Development::readScore(response, score) || !response.value("criticalDefects").isArray()
        || !response.value("partsToRevise").isArray()
        || (response.contains("screenplayIssues") && !response.value("screenplayIssues").isArray())) return false;
    for (const auto &part : response.value("partsToRevise").toArray())
        if (part.toInt() < 1 || part.toInt() > 3) return false;
    return true;
}

const QString reviewerRepair = QStringLiteral(
    "\nYou are the repair editor. The original creator exhausted the retries. Resolve each listed failure yourself. "
    "Supply the COMPLETE corrected result in the requested schema, not a critique. Retain every unaffected decision "
    "and the user's brief. The result will be validated and reviewed again.\n");

const QString jurySchema = QStringLiteral(R"JSON(
Return {"openingHook":0,"curiosityRetention":0,"emotionalTransformation":0,"originality":0,
"causality":0,"payoff":0,"productDesirability":0,"shareability":0,"productionFeasibility":0,
"feedback":"specific weakest moment and actionable fixes","partsToRevise":[],"criticalDefects":[]}.
All nine scores must be integers 0–10. Any missing cause, premature reaction, skipped entrance,
unearned payoff or broken handoff is a critical defect. Include the affected shot IDs and part numbers.
Estimate where a viewer would leave, what she expects next, what makes her stay and whether the answer is worth it.
)JSON");

// Keep the creative brief independent of the catalog, production budget, and scoring rubric.
static bool completeStory(const QJsonObject &draft)
{
    const auto text = draft.value("story").toString().trimmed();
    return !draft.value("title").toString().trimmed().isEmpty() && text.size() >= 400 && text.contains('\n');
}

// A first draft has no clips yet. Use a scene-by-scene reading estimate here,
// then independently check the screenplay, actual shot contracts and export.
static double storyEstimate(const QJsonObject &draft)
{
    double seconds = 0;
    for (const auto &v : draft.value("scenes").toArray())
    {
        const auto scene = v.toObject();
        if (scene.value("turn").toString().trimmed().isEmpty()) continue;
        seconds += qMax(0., scene.value("seconds").toDouble());
    }
    return seconds;
}

static bool saveReadingCopy(const QDir &run, const QJsonObject &story)
{
    QSaveFile file(run.filePath("story.md"));
    const auto bytes = ("# " + story.value("title").toString() + "\n\n"
                        + story.value("story").toString().trimmed() + "\n").toUtf8();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

static bool containsLines(const QJsonObject &story, const QJsonArray &lines)
{
    const auto text = story.value("story").toString().simplified();
    for (const auto &line : lines)
    {
        const auto quote = line.toString().simplified();
        if (quote.isEmpty() || !text.contains(quote)) return false;
    }
    return !lines.isEmpty();
}

// Preserve the original IDs and their knowledge/plot links. A second speaker
// needs a separate shot, so permit a short adjacent line within the part budget.
static QJsonObject applyScreenplayRepairs(QJsonObject screenplay, const QJsonArray &repairs)
{
    QHash<QString, QJsonObject> changesByBeat, before, after;
    for (const auto &value : repairs)
    {
        const auto repair = value.toObject();
        const auto id = repair.value("id").toString();
        const auto changes = repair.value("changes").toObject();
        if (id.isEmpty() || changesByBeat.contains(id)
            || (repair.contains("changes") && !repair.value("changes").isObject())) return {};
        for (const QString &side : {QStringLiteral("before"), QStringLiteral("after")})
        {
            if (!repair.contains(side)) continue;
            auto extra = repair.value(side).toObject();
            if (extra.size() != 3 || extra.value("event").toString().trimmed().isEmpty()
                || extra.value("line").toString().trimmed().isEmpty()
                || extra.value("speakerId").toString().trimmed().isEmpty()) return {};
            extra.insert("id", id + "_" + side);
            (side == "before" ? before : after).insert(id, extra);
        }
        if (changes.isEmpty() && !before.contains(id) && !after.contains(id)) return {};
        for (auto it = changes.begin(); it != changes.end(); ++it)
        {
            if (it.key() == "learns" || it.key() == "requires")
            {
                if (!it.value().isArray()) return {};
                for (const auto &entry : it.value().toArray())
                    if (entry.toString().trimmed().isEmpty()) return {};
            }
            else if ((it.key() != "event" && it.key() != "line" && it.key() != "speakerId") || !it.value().isString())
            {
                return {};
            }
        }
        changesByBeat.insert(id, changes);
    }
    if (changesByBeat.isEmpty()) return {};

    bool changed = !before.isEmpty() || !after.isEmpty();
    auto chapters = screenplay.value("chapters").toArray();
    for (int chapterIndex = 0; chapterIndex < chapters.size(); ++chapterIndex)
    {
        auto chapter = chapters.at(chapterIndex).toObject();
        QJsonArray beats;
        for (const auto &oldBeat : chapter.value("beats").toArray())
        {
            auto beat = oldBeat.toObject();
            const auto id = beat.value("id").toString();
            const auto changes = changesByBeat.take(id);
            for (auto it = changes.begin(); it != changes.end(); ++it)
            {
                changed = changed || beat.value(it.key()) != it.value();
                beat.insert(it.key(), it.value());
            }
            if (changes.contains("learns") && beat.contains("learn"))
            {
                beat.remove("learn");
                changed = true;
            }
            if (before.contains(id)) beats.append(before.take(id));
            beats.append(beat);
            if (after.contains(id)) beats.append(after.take(id));
        }
        chapter.insert("beats", beats);
        chapters.replace(chapterIndex, chapter);
    }
    if (!changed || !changesByBeat.isEmpty()) return {};
    screenplay.insert("chapters", chapters);
    return screenplay;
}

static StoryProductionState dramaProductionBase(StoryProductionState base, const QJsonObject &treatment,
                                                const QList<FeaturedProduct> &catalog)
{
    base.deliveryParts = 3;
    base.teaserMode = base.enableSpokenDialogue = base.enableSubtitles = true;
    if (base.musicPreset.isEmpty() || base.musicPreset == "none") base.musicPreset = "dramabox_cinematic";
    if (base.autoSelectProductsFromCatalog && !catalog.isEmpty())
    {
        QStringList ids;
        for (const auto &v : treatment.value("selectedProductIds").toArray()) ids << v.toString();
        StoryPlanner::applyCatalogAutoSelection(base, catalog, ids);
    }
    base.shots.clear();
    base.bible.inventedSupportingItems.clear();
    applyPlanJsonToState(base, treatment);
    // Keep references under application control. Never consume a writer-provided file path.
    for (auto &actor : base.bible.cast) { actor.referenceImagePath.clear(); actor.approved = false; }
    for (auto &loc : base.bible.locations) { loc.referenceImagePath.clear(); loc.approved = false; }

    return base;
}

static QStringList eligibleDramaUpgrades(const StoryProductionState &base)
{
    QStringList eligible;
    if (base.upgradeOverlay.enabled)
    {
        for (const auto &product : base.bible.effectiveFeaturedProducts())
            if (!product.isInventedProp && !product.productId.isEmpty()
                && product.brand.trimmed().compare("Pradize", Qt::CaseInsensitive) == 0)
                eligible << product.productId;
    }
    return eligible;
}

// The screenplay owns the words and speaker. Direction chooses which shot plays a beat's line.
static QStringList bindScreenplayDialogue(QJsonArray &shots, const QJsonObject &chapter)
{
    QHash<QString, QList<int>> shotsByBeat;
    for (int i = 0; i < shots.size(); ++i)
        shotsByBeat[shots.at(i).toObject().value("direction").toObject().value("beat").toString()].append(i);

    QStringList errors;
    for (const auto &value : chapter.value("beats").toArray())
    {
        const auto beat = value.toObject();
        const auto id = beat.value("id").toString();
        const auto indexes = shotsByBeat.value(id);
        const auto line = beat.value("line").toString().trimmed();
        const auto speaker = beat.value("speakerId").toString();
        QList<int> marked, legacyMatches;
        bool hasMarker = false;
        for (const int index : indexes)
        {
            const auto shot = shots.at(index).toObject();
            const auto marker = shot.value("direction").toObject().value("playsLine");
            hasMarker |= marker.isBool();
            if (marker.toBool()) marked << index;
            if (!line.isEmpty() && shot.value("spokenDialogue").toString().simplified() == line.simplified()
                && shot.value("speakerId").toString() == speaker)
                legacyMatches << index;
        }

        int lineShot = -1;
        if (!line.isEmpty())
        {
            if (marked.size() == 1) lineShot = marked.first();
            else if (!hasMarker && legacyMatches.size() == 1) lineShot = legacyMatches.first();
            else if (!hasMarker && indexes.size() == 1
                     && shots.at(indexes.first()).toObject().value("spokenDialogue").toString().isEmpty())
                lineShot = indexes.first();
            else if (!indexes.isEmpty())
                errors << QStringLiteral("Mark exactly one shot with direction.playsLine for %1 (%2): %3")
                              .arg(id, speaker, line);
        }
        for (const int index : indexes)
        {
            auto shot = shots.at(index).toObject();
            const bool deliversLine = index == lineShot;
            shot.insert("speakerId", deliversLine ? speaker : QString{});
            shot.insert("spokenDialogue", deliversLine ? line : QString{});
            shot.insert("subtitleText", deliversLine ? line : QString{});
            if (!deliversLine) shot.remove("voiceDirection");
            shots.replace(index, shot);
        }
    }
    return errors;
}

// A director may put a card and a required reaction on the same silent take.
// Establish the outfit in the starting pose, then play the authored action once.
static bool separateFirstWear(QJsonArray &shots, const QJsonObject &chapter)
{
    const auto emotion = Development::firstWearReaction(chapter);
    if (emotion.isEmpty()) return false;
    const auto beat = chapter.value("firstWearBeat").toString();
    int index = -1;
    for (int i = 0; i < shots.size(); ++i)
    {
        if (shots.at(i).toObject().value("direction").toObject().value("beat") != beat) continue;
        if (index >= 0) return false; // Already covered by multiple angles.
        index = i;
    }
    if (index < 0) return false;
    auto action = shots.at(index).toObject();
    const auto d = action.value("direction").toObject();
    const auto cast = d.value("atStart").toArray();
    if (!action.value("triggerUpgradeOverlay").toBool() || d.value("emotion") != emotion
        || !cast.contains("heroine") || !d.value("enter").toArray().isEmpty()
        || !action.value("spokenDialogue").toString().isEmpty() || d.value("playsLine").toBool()
        || action.value("featuredProductId") != chapter.value("upgradeProductId")) return false;

    QJsonObject expressions;
    for (const auto &actor : cast)
    {
        const auto initial = d.value("emotions").toObject().value(actor.toString()).toString()
                                 .replace(QChar(0x2192), "->").section("->", 0, 0).trimmed();
        if (initial.isEmpty()) return false;
        expressions.insert(actor.toString(), initial + " -> " + initial + ", breathing naturally");
    }
    const QString still = "Hold the opening pose and gaze through one easy breath. Keep hands and props in their initial positions.";
    QJsonObject intro{{"direction", QJsonObject{{"beat", beat}, {"playsLine", false}, {"emotion", "ordinary"},
        {"atStart", cast}, {"enter", QJsonArray{}}, {"emotions", expressions}, {"backgroundMotion", false},
        {"action", still}, {"cause", "First view of the outfit before the next action."},
        {"propStart", d.value("propStart")}, {"propEnd", d.value("propStart")}}},
        {"narrativeFunction", "first wear"}, {"sceneSummary", "Show the new outfit before the emotional cue."},
        {"generationMode", "frames_to_video"}, {"generationDurationSec", 4}, {"targetEditDurationSec", 3.0},
        {"cameraMotion", "static"}, {"triggerUpgradeOverlay", true}, {"videoPrompt", still},
        {"mustPreserve", "Keep the garment visible and the expression unchanged. Leave clear space beside her."}};
    for (const auto key : {"locationId", "outfitLookId", "featuredProductId", "characterIds", "startFramePrompt"})
        intro.insert(key, action.value(key));

    action.insert("triggerUpgradeOverlay", false);
    action.insert("narrativeFunction", "reaction");
    action.insert("audioMood", "Quiet room tone.");
    // Keep prop and performance constraints, but remove any obsolete card timing.
    const auto overlayNote = [](const QString &text) {
        return text.contains("card", Qt::CaseInsensitive) || text.contains("overlay", Qt::CaseInsensitive);
    };
    if (overlayNote(action.value("mustPreserve").toString()))
        action.insert("mustPreserve", QStringLiteral("Continue from the same pose. Start: %1 End: %2")
            .arg(d.value("propStart").toString(), d.value("propEnd").toString()));
    if (overlayNote(action.value("videoPrompt").toString()))
        action.insert("videoPrompt", QStringLiteral("Hold on the listener. %1 Cue: %2 Response: %3")
            .arg(d.value("action").toString(), d.value("trigger").toString(), d.value("change").toString()));
    shots.replace(index, action);
    shots.insert(index, intro);
    return true;
}

// Patch an already validated cut. Replacing entire episodes can lose fixes on
// unrelated shots; never let a staging correction change the screenplay.
static QJsonArray patchDirection(QJsonArray shots, const QJsonArray &patches)
{
    static const QSet<QString> fields{"sceneSummary", "characterIds", "cameraMotion", "direction",
        "audioMood", "speakerMode", "voiceDirection", "startFramePrompt", "endFramePrompt",
        "videoPrompt", "mustPreserve", "locationId", "generationDurationSec", "targetEditDurationSec"};
    QSet<QString> touched;
    for (const auto &v : patches)
    {
        const auto patch = v.toObject();
        const auto id = patch.value("shotId").toString();
        const auto changes = patch.value("changes").toObject();
        if (id.isEmpty() || touched.contains(id) || changes.isEmpty()) return {};
        int i = 0;
        while (i < shots.size() && shots.at(i).toObject().value("shotId") != id) ++i;
        if (i == shots.size()) return {};
        auto shot = shots.at(i).toObject();
        for (auto it = changes.begin(); it != changes.end(); ++it)
        {
            if (!fields.contains(it.key())) return {};
            if (it.key() == "direction")
            {
                auto direction = it.value().toObject();
                const auto old = shot.value("direction").toObject();
                if (direction.value("beat") != old.value("beat")) return {};
                direction.insert("playsLine", !shot.value("spokenDialogue").toString().isEmpty());
                shot.insert("direction", direction);
            }
            else if (it.key() == "characterIds" && it.value().isArray())
                shot.insert(it.key(), it.value());
            else if (it.key() == "generationDurationSec" || it.key() == "targetEditDurationSec")
            {
                const double seconds = it.value().toDouble();
                if (seconds < (it.key() == "generationDurationSec" ? 4. : 1.5) || seconds > 10) return {};
                shot.insert(it.key(), it.value());
            }
            else if (it.key() != "characterIds" && it.value().isString())
                shot.insert(it.key(), it.value());
            else return {};
        }
        if (shot.value("targetEditDurationSec").toDouble() > shot.value("generationDurationSec").toDouble(10)) return {};
        shots.replace(i, shot);
        touched.insert(id);
    }
    return touched.isEmpty() ? QJsonArray{} : shots;
}

QCoro::Task<bool> directDrama(StoryProductionState &state, StoryProductionState base,
                              AbstractCli *writer, AbstractCli *critic, const QDir &dir, const QDir &run,
                              QJsonObject arc, QJsonObject material, QJsonObject checkpoint,
                              StoryPlanner::LogFn log, StoryPlanner::ProgressFn progress, std::function<bool()> cancelled)
{
    using namespace Development;
    const auto treatment = material.value("sourceStory").toObject();
    const auto report = [&](int n, const QString &message) {
        if (log) log(message);
        if (progress) progress(n, 10, message);
    };
    const auto stop = [&](const QString &reason) {
        report(0, QObject::tr("Planning stopped before production. %1 Drafts in %2").arg(reason, run.absolutePath()));
        return false;
    };
    const auto setScreenplay = [&]() {
        material.insert("maxTakeSec", Direction::lite(base.flowModel) ? 8 : 10);
        base.storyArc = arc;
        auto screenplay = arc;
        for (const auto key : {"prose", "readerExperience", "writer", "critic", "runId"})
            screenplay.remove(QLatin1String(key));
        material.insert("screenplay", screenplay);
    };
    setScreenplay();

    base.suggestedHooks.clear();
    for (const auto &v : arc.value("chapters").toArray())
        base.suggestedHooks.append({v.toObject().value("hook").toString(), v.toObject().value("description").toString()});
    base.hookText = base.suggestedHooks.first().first;
    base.postDescription = base.suggestedHooks.first().second;

    const QString director = directing() + R"RULES(
FILM DIRECTOR. Direct only requestedPart. Read the full screenplay, especially the previous ending and next opening.
Keep EVERY beat ID in order. Use additional silent angles as needed. NEVER split beats into sub-second inserts.
Use editSec as the beat's planned time across all of its angles. Preserve the chapter's total meaningful playing time.
Complete the action with real choices and reactions. Count final edit time, never unused source footage.
For each beat with a nonempty line, set direction.playsLine true on exactly one shot. Stage the screenplay speaker on that shot,
using speakerMode on_camera, off_camera or speakerphone. All other shots have playsLine false. The app supplies speakerId, spokenDialogue and subtitles.
The beat's line is the only allowed speech. Keep prompts to staging and timing. Never quote words or stage additional speech from event prose,
sourceStory, old shots or jury notes. For a split beat, play the whole line in its marked shot and use the others for silent actions.
Each shot must have direction.beat. atStart is the exact visible cast BEFORE movement. enter lists ONLY new arrivals during this shot.
characterIds is the union. Give each visible character an emotions entry describing start -> end and the perceived cause.
Off-camera speakers are absent from characterIds. speakerMode is on_camera, off_camera or speakerphone.
Include direction.action (one action), backgroundMotion=false, propStart and propEnd, and cameraMotion static or gentle push.
Preserve every marked beat emotion in one angle of that beat. Include at least one emotional turn per chapter. For EVERY emotional turn set direction.emotion to surprise, betrayal, decision, humiliation, romance or breakdown.
Other beats use ordinary. Specify listener (visible actor ID), trigger (specific word or gesture), change (playable
expression or decision), holdSec and timing: after (after cue/line), before (cue from previous shot, wait before reply)
or under (react during speech, supply cueSec from clip start). Protect reaction time with a separate reverse angle if necessary.
Use exact IDs from the bible. Generate 4–10s takes, at least 6s for speech. Edit spoken takes to the performed beat
starting from editSec, as short as 3s when the full line and reaction fit. Silent reverse edits can be 1.5s.
Stage all preserves actions. For the chapter's upgradeProductId trigger exactly one silent card on firstWearBeat,
with heroine visible, the same featuredProductId and a look containing it. Never show her wearing that piece earlier.
If empty trigger none. Never combine a card with an emotional revelation. Subtitles must match speech. No baked text.
When firstWearBeat requires an emotion, give it TWO consecutive silent shots sharing that beat ID, even in a full chapter.
First show the outfit in its starting pose with emotion ordinary and the card. Then play the cue and reaction with no card.
Where currentShots exist, retain shots unaffected by the repairs. Return the complete part and keep its established continuity.
Fix the listed defects. Set playsLine correctly even when retaining a shot from currentShots. Keep silent beats silent.
Return {"shots":[{"direction":{"beat":"B1","playsLine":true,"atStart":["heroine"],"enter":[],"emotions":{"heroine":"hopeful -> curious"},"cause":"...",
"action":"looks up","backgroundMotion":false,"propStart":"","propEnd":"","emotion":"surprise","listener":"heroine",
"trigger":"he points","change":"her smile slips","timing":"after","holdSec":1.2},
"narrativeFunction":"hook","sceneSummary":"...","generationMode":"frames_to_video","generationDurationSec":6,
"targetEditDurationSec":6,"locationId":"...","outfitLookId":"...","characterIds":["heroine"],
"speakerMode":"on_camera","voiceDirection":"...","audioMood":"tension",
"startFramePrompt":"static frame zero with expressions and blocking","videoPrompt":"one immediate action",
"cameraMotion":"...","mustPreserve":"...","triggerUpgradeOverlay":false,"featuredProductId":""}]}.
)RULES";
    QString shotJurySchema = jurySchema;
    shotJurySchema.replace("\"criticalDefects\":[]", "\"criticalDefects\":[],\"screenplayIssues\":[]");
    const QString review = directing() + R"RULES(
BLIND SHOT PLAN JURY. Check feasibility and emotion independently. Flag missing emotional turns, an omitted
listener or too little time after a decisive word. Reject busy backgrounds or compound action. Watch the proposed cuts and audible lines in order. Check that the screenplay's key actions,
essential dialogue and payoffs reach the viewer. Keep criticalDefects for missing causes, premature reactions,
incoherent entrances, broken handoffs or filmability blockers. Judge the adaptation at its runtime.
Suggest optional polish in feedback. Do not require restoring scenes cut from the screenplay unless a plot point depends on them.
The director must keep the screenplay's dialogue verbatim. Return screenplayIssues as an array of the critical notes that
require changing the screenplay (e.g. an essential fact that has no spoken line). Cite beat IDs. A shot that fails to play
an existing line or action is a directing issue. List both kinds of blocker in criticalDefects.
Return partsToRevise as affected part numbers, empty only on acceptance. Include "screenplayIssues":[] when none apply.
)RULES" + shotJurySchema;
    const QString screenplayRepairPrompt = directing() + R"RULES(
You are revising the screenplay to resolve the shot plan jury's critical notes. The director cannot add or change a line.
Diagnose which notes require screenplay edits. Repair only those. Use short spoken lines for essential facts the
viewer cannot see or infer. Put the trigger before the reaction. Put a reply in a later beat. Put all audible dialogue,
including playback and narration, in line and give it one speakerId. Do not write extra spoken lines in event.
Audit ALL beats for dialogue buried in event prose, including the setup of a later joke. The audience hears ONLY line.
Trim or combine nonessential business and redistribute essential dialogue. If you have spare shots, add a separate
spoken beat immediately before or after an existing beat. Allow room for reverse angles within the production budget.
Use one entry per existing ID. Optional before and after each have exactly event, speakerId and line. The app supplies IDs.
Do not add a second speaker to a line. Aim for 18 words or fewer except protected lines. Keep all other story content,
episode breaks, questions, answers, keepLines verbatim, keepMoments, cast IDs and beat IDs. Never put speech on firstWearBeat.
In changes edit existing event, line, speakerId, learns or requires fields only. Omit unused fields.
Return {"repairs":[{"id":"B1","before":{"event":"He turns.","line":"Wait.","speakerId":"..."},"changes":{"line":"...","speakerId":"heroine"}}]}.
Return {"repairs":[]} if every issue can be fixed in direction.
)RULES";
    QJsonArray bestParts{QJsonArray{}, QJsonArray{}, QJsonArray{}};
    QJsonArray reviewedParts;
    QJsonObject bestSaved;
    int bestScore = -1;
    QString fixes;
    QSet<int> revise{1, 2, 3};
    QJsonObject pendingJury;
    int screenplayRepairAttempts = 0;
    if (!checkpoint.isEmpty())
    {
        for (const auto &value : checkpoint.value("shots").toArray())
        {
            const int index = value.toObject().value("partNumber").toInt() - 1;
            if (index < 0 || index >= bestParts.size()) co_return stop("Saved shot draft has an invalid part number.");
            auto part = bestParts.at(index).toArray();
            part.append(value);
            bestParts.replace(index, part);
        }
        bestSaved = checkpoint;
        pendingJury = checkpoint.value("jury").toObject();
        const bool interrupted = checkpoint.contains("pendingParts");
        const auto parts = interrupted ? checkpoint.value("pendingParts").toArray() : pendingJury.value("partsToRevise").toArray();
        if (interrupted) fixes = checkpoint.value("errors").toString();
        if (interrupted || !parts.isEmpty())
        {
            revise.clear();
            for (const auto &part : parts)
                if (part.toInt() >= 1 && part.toInt() <= 3) revise.insert(part.toInt());
            if (!interrupted && revise.isEmpty()) revise = {1, 2, 3};
        }
    }
    QStringList problems;
    for (int pass = 1; pass <= 4; ++pass)
    {
        const auto openIssues = pendingJury.value("criticalDefects").toArray();
        const auto screenplayIssues = pendingJury.value("screenplayIssues").toArray();
        const bool stagingOnly = !openIssues.isEmpty() && pendingJury.value("screenplayIssues").isArray()
            && screenplayIssues.isEmpty() && pendingJury.value("causality").toInt() >= 7;
        const bool reviewerTurn = pass > 3;
        if (reviewerTurn)
            report(5, QObject::tr("Shot-plan reviewer — correcting the remaining shots directly"));
        QJsonArray patchedShots;
        if (pass == 1 && stagingOnly && checkpoint.contains("savedTimingPatch"))
        {
            patchedShots = patchDirection(bestSaved.value("shots").toArray(), checkpoint.value("savedTimingPatch").toArray());
            if (!patchedShots.isEmpty())
            {
                report(5, QObject::tr("Restoring the director's saved cut timings for independent review"));
                pendingJury = {};
            }
        }
        if (stagingOnly && patchedShots.isEmpty())
        {
            report(5, QObject::tr("Director — repairing only the shots flagged by the jury"));
            auto input = material;
            input.insert("criticalDefects", openIssues);
            input.insert("shots", bestSaved.value("shots"));
            const QString prompt = directing() + R"RULES(
Repair every criticalDefect with surgical staging changes. Return only {"patches":[{"shotId":"S01","changes":{"videoPrompt":"..."}}]}.
One patch per affected shot. Leave unaffected fields out. Allowed fields: sceneSummary, characterIds, cameraMotion,
direction (complete object, same beat), audioMood, speakerMode, voiceDirection, startFramePrompt, endFramePrompt,
videoPrompt, mustPreserve, locationId, generationDurationSec, targetEditDurationSec.
The lines, speakers, order, wardrobe, shot count and IDs are locked. One generation per shot. No second source,
hidden scene change or extra speech. Use a single continuous setting, off-camera sound, visual recognition or a
motivated cut between existing shots. You may solve the underlying issue differently from the suggested edit.
Keep atStart plus enter to TWO distinct actors TOTAL, including people who leave. No unlisted background actors.
Resolve contradictions across ALL changed fields and neighboring cuts. Check that the audience receives the cause
in time. For a memory or recording, use off_camera voice over the listener, with the listener's lips still.
)RULES";
            const auto response = co_await studioCall(reviewerTurn ? critic : writer, run,
                QStringLiteral("shot_patch_%1").arg(pass), reviewerTurn ? prompt + reviewerRepair : prompt, input);
            if (cancelled && cancelled()) co_return false;
            patchedShots = patchDirection(bestSaved.value("shots").toArray(), response.value("patches").toArray());
            if (patchedShots.isEmpty())
            {
                if (log) log(QObject::tr("Invalid shot patch. Keeping the last reviewed cut."));
                // A failed patch still leaves the complete affected part available for redirection.
            }
            else pendingJury = {};
        }
        if (patchedShots.isEmpty() && !pendingJury.isEmpty())
        {
            fixes = openIssues.isEmpty() ? pendingJury.value("feedback").toString()
                                         : QString::fromUtf8(QJsonDocument(openIssues).toJson(QJsonDocument::Compact));
            const bool needsDiagnosis = !openIssues.isEmpty()
                && ((pass == 1 && !checkpoint.isEmpty()) || !pendingJury.value("screenplayIssues").isArray());
            if ((needsDiagnosis || !screenplayIssues.isEmpty()) && screenplayRepairAttempts < 2)
            {
                report(4, QObject::tr("Repairing screenplay issues raised by the shot-plan jury"));
                auto input = material;
                input.insert("criticalDefects", openIssues);
                input.insert("screenplayIssues", screenplayIssues);
                QJsonArray shotMap;
                for (int index = 0, number = 1; index < bestParts.size(); ++index)
                {
                    for (const auto &value : bestParts.at(index).toArray())
                    {
                        const auto shot = value.toObject();
                        shotMap.append(QJsonObject{
                            {"shotId", QStringLiteral("S%1").arg(number++, 2, 10, QLatin1Char('0'))},
                            {"partNumber", index + 1}, {"beat", shot.value("direction").toObject().value("beat")},
                            {"sceneSummary", shot.value("sceneSummary")}, {"spokenDialogue", shot.value("spokenDialogue")}});
                    }
                }
                input.insert("shotMap", shotMap);
                const auto stage = QStringLiteral("shot_screenplay_repair_%1").arg(++screenplayRepairAttempts);
                auto response = co_await studioCall(critic, run, stage, screenplayRepairPrompt, input);
                if (cancelled && cancelled()) co_return false;
                auto proposed = response.value("repairs").toArray();
                auto patched = applyScreenplayRepairs(arc, proposed);
                auto repairErrors = patched.isEmpty() ? QStringList{"Use existing anchor IDs once each. Supply only event, line, speakerId for an insertion."}
                                                       : validateArc(patched);
                if (!proposed.isEmpty() && !repairErrors.isEmpty())
                {
                    report(4, QObject::tr("Correcting screenplay repair — %1").arg(repairErrors.join(" / ")));
                    input.insert("rejectedRepairs", proposed);
                    input.insert("validationErrors", QJsonArray::fromStringList(repairErrors));
                    const QString correction = screenplayRepairPrompt + QStringLiteral(
                        "\nCorrect the rejectedRepairs using validationErrors. Keep the valid changes and return the complete corrected patch. "
                        "A firstWearBeat must stay silent. Move any essential speech to a neighboring non-wear beat, preserving speaker and timing.");
                    response = co_await studioCall(critic, run, stage + "_correction", correction, input);
                    if (cancelled && cancelled()) co_return false;
                    proposed = response.value("repairs").toArray();
                    patched = applyScreenplayRepairs(arc, proposed);
                    repairErrors = patched.isEmpty() ? QStringList{"No applicable screenplay edits."} : validateArc(patched);
                }
                if (!patched.isEmpty() && repairErrors.isEmpty())
                {
                    const auto previous = arc.value("chapters").toArray();
                    const auto changed = patched.value("chapters").toArray();
                    for (int i = 0; i < changed.size(); ++i)
                        if (changed.at(i) != previous.at(i)) revise.insert(i + 1);
                    arc = patched;
                    setScreenplay();
                    if (!writeObject(run.filePath(stage + "/screenplay.json"), arc))
                        co_return stop("Cannot save the repaired screenplay.");
                    // Keep the old shots as direction references. Score the revised screenplay on its own.
                    bestScore = -1;
                    fixes.prepend(QObject::tr("Follow the updated screenplay, including its repaired dialogue and actions. "
                                              "Use the jury notes for any remaining directing issues.\n"));
                }
                else if (log)
                {
                    log(QObject::tr("Screenplay unchanged after repair. Continuing with directing. %1")
                            .arg(proposed.isEmpty() ? QString{} : repairErrors.join(" / ")));
                }
            }
            pendingJury = {};
        }
        QJsonArray parts = bestParts;
        QHash<int, QStringList> dialogueErrors;
        if (!patchedShots.isEmpty())
        {
            for (int p = 1; p <= 3; ++p)
            {
                QJsonArray group;
                for (const auto &v : patchedShots)
                    if (v.toObject().value("partNumber").toInt() == p) group.append(v);
                parts.replace(p-1, group);
            }
            revise.clear();
        }
        for (int p = 1; p <= 3; ++p)
        {
            if (!revise.contains(p)) continue;
            report(4 + p, QObject::tr("Director — part %1, draft %2").arg(p).arg(pass));
            QJsonObject input = material;
            input.insert("requestedPart", p);
            input.insert("fix", fixes);
            input.insert("currentShots", parts.at(p-1));
            if (p > 1 && !parts.at(p-2).toArray().isEmpty())
                input.insert("precedingShot", parts.at(p-2).toArray().last());
            const QString stage = QStringLiteral("draft_%1_part_%2").arg(pass).arg(p);
            const auto draft = co_await studioCall(reviewerTurn ? critic : writer, run, stage,
                                                     reviewerTurn ? director + reviewerRepair : director, input);
            if (cancelled && cancelled()) co_return false;
            auto shots = draft.value("shots").toArray();
            if (shots.isEmpty())
            {
                dialogueErrors[p] << QStringLiteral("Part %1 returned no shots. Supply its complete shots array.").arg(p);
                continue;
            }
            const auto part = chapter(base, p);
            dialogueErrors.insert(p, bindScreenplayDialogue(shots, part));
            if (separateFirstWear(shots, part) && log)
                log(QObject::tr("Part %1 — separated the outfit reveal from the %2 reaction in %3.")
                        .arg(p).arg(firstWearReaction(part), part.value("firstWearBeat").toString()));
            parts.replace(p-1, shots);
        }
        StoryProductionState candidate = base;
        QJsonArray combined;
        for (int p = 1; p <= 3; ++p)
        {
            for (const auto &v : parts.at(p-1).toArray())
            {
                auto sh = v.toObject();
                sh.insert("partNumber", p);
                sh.insert("shotId", QStringLiteral("S%1").arg(combined.size()+1, 2, 10, QLatin1Char('0')));
                combined.append(sh);
            }
        }
        const QJsonObject plan{{"shots", combined}};
        applyPlanJsonToState(candidate, plan);
        // Keep the reviewed timing, saved plan and rendered contract identical.
        if (Direction::enabled(candidate))
        {
            for (int i = 0; i < candidate.shots.size(); ++i)
            {
                const auto &shot = candidate.shots.at(i);
                auto row = combined.at(i).toObject();
                row.insert("direction", shot.direction);
                row.insert("cameraMotion", shot.cameraMotion);
                row.insert("generationDurationSec", shot.generationDurationSec);
                row.insert("targetEditDurationSec", shot.targetEditDurationSec);
                combined.replace(i, row);
            }
        }
        revise.clear();
        problems.clear();
        for (int p = 1; p <= 3; ++p)
        {
            const auto errors = dialogueErrors.value(p) + validatePart(candidate, p);
            if (!errors.isEmpty())
            {
                revise.insert(p);
                problems << QStringLiteral("Part %1: %2").arg(p).arg(errors.join(" / "));
            }
        }
        // A missing part or an unavailable jury can prevent a first verdict entirely.
        // Keep only validated parts. On resume all three still face a joint review.
        const auto savePending = [&]() {
            QJsonArray pending, retained;
            for (int p = 1; p <= 3; ++p)
                if (revise.contains(p)) pending.append(p);
            for (const auto &v : combined)
                if (!revise.contains(v.toObject().value("partNumber").toInt())) retained.append(v);
            QJsonObject saved{{"storyArc", arc}, {"shots", retained}, {"pendingParts", pending},
                              {"errors", problems.join("\n")}, {"material", material}};
            if (!writeObject(run.filePath("pending_direction.json"), saved) && log)
                log(QObject::tr("Cannot save the partial shot plan."));
        };
        const auto durationIssue = runtimeIssue(candidate);
        if (!durationIssue.isEmpty() && problems.isEmpty())
        {
            problems << durationIssue;
            revise = {1, 2, 3};
        }
        if (!problems.isEmpty())
        {
            fixes = problems.join("\n");
            if (log) log(fixes);
            if (patchedShots.isEmpty()) bestParts = parts;
            if (pass == 4 && bestScore < 0) savePending();
            if (pass == 3 && bestScore >= 0)
                fixes.prepend(Development::compact(bestSaved.value("jury").toObject()) + "\n");
            continue;
        }
        report(8, QObject::tr("Independent jury — checking all cuts, promises and payoffs"));
        QJsonObject input = material;
        input.insert("shots", combined);
        input.insert("combinedEditSec", plannedSeconds(candidate));
        if (log) log(QObject::tr("Combined planned edit %1s across three parts. Minimum %2s.")
                        .arg(plannedSeconds(candidate), 0, 'f', 1).arg(minimumDramaSeconds));
        QString instructions = review;
        if (!patchedShots.isEmpty())
        {
            input.insert("previousDefects", openIssues);
            instructions += "\nVerify each previousDefect against the actual cut. Accept equivalent solutions. "
                "Check for regressions and any remaining critical defects. Keep preferences in feedback.";
        }
        const auto jury = co_await reviewCall(critic, run, QStringLiteral("jury_%1").arg(pass),
                                              instructions, input, shotVerdict, log, cancelled);
        if (cancelled && cancelled()) co_return false;
        auto &score = candidate.scriptScore;
        if (!readScore(jury, score) || !jury.value("criticalDefects").isArray() || !jury.value("partsToRevise").isArray())
        {
            if (bestScore < 0) savePending();
            co_return stop("Incomplete jury response. No approval was issued.");
        }
        for (const auto &x : jury.value("partsToRevise").toArray())
            if (x.toInt() >= 1 && x.toInt() <= 3) revise.insert(x.toInt());
        fixes = score.feedback;
        if (log) log(QObject::tr("Draft %1 scored %2/100. %3").arg(pass).arg(score.totalScore).arg(score.feedback));
        const bool clean = jury.value("criticalDefects").toArray().isEmpty()
            && jury.value("screenplayIssues").toArray().isEmpty();
        const int rank = score.totalScore + (clean ? 101 : 0);
        const bool approved = passes(score) && clean && jury.value("partsToRevise").toArray().isEmpty();
        const bool fewerBlockers = rank == bestScore && jury.value("criticalDefects").toArray().size()
            < bestSaved.value("jury").toObject().value("criticalDefects").toArray().size();
        if (approved || rank > bestScore || fewerBlockers)
        {
            bestScore = rank;
            bestParts = parts;
            reviewedParts = parts;
            pendingJury = jury;
            QJsonObject saved = treatment;
            saved.insert("storyArc", arc);
            saved.insert("shots", combined);
            saved.insert("jury", jury);
            bestSaved = saved;
            if (!writeObject(run.filePath("best.json"), saved)) co_return stop("Cannot save the draft.");
            if (approved)
            {
                candidate.teaserStopAfterShotIndex = candidate.shotRangeForPart(1).second - 1;
                if (!writeObject(dir.filePath("story_plan.json"), saved)) co_return stop("Cannot save the approved plan.");
                state = candidate;
                report(10, QObject::tr("Approved %1 shots, jury %2/100").arg(state.shots.size()).arg(state.scriptScore.totalScore));
                co_return true;
            }
        }
        else
        {
            // Use the notes and affected parts from the strongest draft on this screenplay.
            pendingJury = bestSaved.value("jury").toObject();
            bestParts = reviewedParts;
            revise.clear();
            for (const auto &part : pendingJury.value("partsToRevise").toArray())
                if (part.toInt() >= 1 && part.toInt() <= 3) revise.insert(part.toInt());
        }
        if (revise.isEmpty()) revise = {1, 2, 3};
    }
    const auto blockers = pendingJury.value("criticalDefects").toArray();
    const auto detail = blockers.isEmpty() ? fixes : QString::fromUtf8(QJsonDocument(blockers).toJson(QJsonDocument::Compact));
    co_return stop("No approved shot plan after director retries and reviewer repair. " + detail);
}

// Older interrupted runs can contain a complete performance in a rejected
// director draft. Only recover it when the same screenplay required the split.
static void recoverFirstWear(const QDir &run, StoryProductionState base,
                             const QJsonObject &material, QJsonObject &checkpoint)
{
    using namespace Development;
    base.storyArc = checkpoint.value("storyArc").toObject();
    auto pending = checkpoint.value("pendingParts").toArray();
    auto retained = checkpoint.value("shots").toArray();
    for (int j = pending.size() - 1; j >= 0; --j)
    {
        const int p = pending.at(j).toInt();
        if (p < 1 || p > 3) continue;
        const auto ch = chapter(base, p);
        if (firstWearReaction(ch).isEmpty()) continue;
        for (int pass = 4; pass >= 1; --pass)
        {
            const QDir stage(run.filePath(QStringLiteral("draft_%1_part_%2").arg(pass).arg(p)));
            auto input = readJsonFileOrReply(stage.filePath("input.json"), {});
            if (input.take("requestedPart").toInt() != p) continue;
            for (const auto key : {"fix", "currentShots", "precedingShot"}) input.remove(key);
            if (input != material) continue;
            auto shots = readJsonFileOrReply(stage.filePath("result.json"), {}).value("shots").toArray();
            if (!bindScreenplayDialogue(shots, ch).isEmpty() || !separateFirstWear(shots, ch)) continue;
            for (int i = 0; i < shots.size(); ++i)
            {
                auto shot = shots.at(i).toObject();
                shot.insert("partNumber", p);
                shots.replace(i, shot);
            }
            auto trial = base;
            applyPlanJsonToState(trial, QJsonObject{{"shots", shots}});
            if (!validatePart(trial, p).isEmpty()) continue;
            for (const auto &shot : shots) retained.append(shot);
            pending.removeAt(j);
            break;
        }
    }
    checkpoint.insert("pendingParts", pending);
    checkpoint.insert("shots", retained);
}

// A jury input records exactly which draft was reviewed and the brief and products used for it.
static QJsonObject savedShotDraft(const StoryProductionState &state, const QDir &dir, const QString &brief,
                                 const QList<FeaturedProduct> &catalog)
{
    using namespace Development;
    const QDir runs(dir.filePath("story_development"));
    QJsonObject latest;
    QDateTime newest;
    for (const auto &folder : runs.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        const QDir run(folder.absoluteFilePath());
        QFileInfo file(run.filePath("best.json"));
        const QFileInfo pending(run.filePath("pending_direction.json"));
        const bool interrupted = pending.isFile() && (!file.isFile() || pending.lastModified() > file.lastModified());
        if (interrupted) file = pending;
        if (!file.isFile() || (newest.isValid() && file.lastModified() <= newest)) continue;
        auto best = readJsonFileOrReply(file.absoluteFilePath(), {});
        const auto arc = best.value("storyArc").toObject();
        const auto shots = best.value("shots").toArray();
        if (arc.value("minimumDurationSec").toInt() != minimumDramaSeconds
            || arc.value("directionVersion").toInt() < 1
            || arc.value("maxTakeSec").toInt(10) != (Direction::lite(state.flowModel) ? 8 : 10)
            || !validateArc(arc).isEmpty()) continue;
        auto input = best.take("material").toObject();
        auto treatment = interrupted ? input.value("sourceStory").toObject() : best;
        treatment.remove("shots");
        treatment.remove("storyArc");
        treatment.remove("jury");
        if (!completeStory(treatment)) continue;
        auto base = dramaProductionBase(state, treatment, catalog);
        auto screenplay = arc;
        for (const auto key : {"prose", "readerExperience", "writer", "critic", "runId"})
            screenplay.remove(QLatin1String(key));
        const auto eligible = QJsonArray::fromStringList(eligibleDramaUpgrades(base));
        const auto products = formatProductsBlockForPrompt(base.bible);
        const auto matches = [&](const QJsonObject &obj) {
            return obj.value("brief").toString() == brief && obj.value("language").toString() == state.dialogueLanguage
                && obj.value("eligibleUpgradeIds").toArray() == eligible && obj.value("products").toString() == products
                && obj.value("sourceStory").toObject() == treatment && obj.value("screenplay").toObject() == screenplay;
        };
        if (interrupted)
        {
            if (!matches(input) || !best.value("pendingParts").isArray()) continue;
            recoverFirstWear(run, base, input, best);
            latest = QJsonObject{{"checkpoint", best}, {"material", input}};
            newest = file.lastModified();
            continue;
        }
        const auto jury = best.value("jury").toObject();
        ScriptScore score;
        if (shots.isEmpty() || !readScore(jury, score) || !shotVerdict(jury)) continue;
        const bool approved = passes(score) && jury.value("partsToRevise").toArray().isEmpty()
            && jury.value("criticalDefects").toArray().isEmpty() && jury.value("screenplayIssues").toArray().isEmpty();
        for (const auto &stage : run.entryInfoList({"jury_*"}, QDir::Dirs))
        {
            input = readJsonFileOrReply(QDir(stage.absoluteFilePath()).filePath("input.json"), {});
            if (!matches(input) || input.value("shots").toArray() != shots) continue;
            base.storyArc = arc;
            applyPlanJsonToState(base, QJsonObject{{"shots", shots}});
            if (!runtimeIssue(base).isEmpty() || !validatePart(base, 1).isEmpty() || !validatePart(base, 2).isEmpty() || !validatePart(base, 3).isEmpty())
                break;
            input.remove("shots");
            // A previous app version could discard a director's timing edits
            // before review. Only replay a timing-only patch to this exact cut.
            if (!approved && Direction::enabled(base))
            {
                const QDir last(run.filePath("shot_patch_4"));
                const auto source = readJsonFileOrReply(last.filePath("input.json"), {});
                if (matches(source) && source.value("shots").toArray() == shots)
                {
                    const auto changes = readJsonFileOrReply(last.filePath("result.json"), {}).value("patches").toArray();
                    if (!changes.isEmpty() && std::all_of(changes.begin(), changes.end(), [](const QJsonValue &v) {
                            const auto fields = v.toObject().value("changes").toObject();
                            return fields.size() == 1 && fields.contains("targetEditDurationSec");
                        }))
                        best.insert("savedTimingPatch", changes);
                }
            }
            // A newer approved plan supersedes earlier failures for the same brief.
            latest = approved ? QJsonObject{} : QJsonObject{{"checkpoint", best}, {"material", input}};
            newest = file.lastModified();
            break;
        }
    }
    return latest;
}

QCoro::Task<bool> planDrama(StoryProductionState &state, AbstractCli *writer, AbstractCli *critic,
                             const QDir &dir, const QString &brief, const QList<FeaturedProduct> &catalog,
                             StoryPlanner::LogFn log, StoryPlanner::ProgressFn progress, std::function<bool()> cancelled,
                             StoryPlanner::ReviewStoryFn reviewStory, QJsonObject approvedDraft, bool resumeUnfinished)
{
    using namespace Development;
    const QString runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QDir run(dir.absoluteFilePath("story_development/" + runId));
    const auto report = [&](int n, const QString &message) {
        if (log) log(message);
        if (progress) progress(n, 10, message);
    };
    const auto stop = [&](const QString &reason) {
        report(0, QObject::tr("Planning stopped before production. %1 Drafts in %2").arg(reason, run.absolutePath()));
        return false;
    };
    if (resumeUnfinished && state.shots.isEmpty() && approvedDraft.isEmpty())
    {
        const auto saved = savedShotDraft(state, dir, brief, catalog);
        if (!saved.isEmpty())
        {
            const auto checkpoint = saved.value("checkpoint").toObject();
            const auto material = saved.value("material").toObject();
            const auto treatment = material.value("sourceStory").toObject();
            auto arc = checkpoint.value("storyArc").toObject();
            arc.insert("runId", runId);
            arc.insert("writer", writer->getName());
            arc.insert("critic", critic->getName());
            if (!run.mkpath(".") || !saveReadingCopy(run, treatment))
                co_return stop("Cannot save the story for reading.");
            const auto title = treatment.value("title").toString();
            report(4, checkpoint.contains("pendingParts")
                          ? QObject::tr("Continuing shot planning for %1 from the saved screenplay and verified parts").arg(title)
                          : QObject::tr("Continuing shot planning for %1 from its saved jury review").arg(title));
            const auto base = dramaProductionBase(state, treatment, catalog);
            const bool directed = co_await directDrama(state, base, writer, critic, dir, run, arc, material, checkpoint,
                                                       log, progress, cancelled);
            co_return directed;
        }
    }
    if (log) log(QObject::tr("Simple staging and reaction timing enabled. Up to two people per shot, %1s maximum per take.")
                     .arg(Direction::lite(state.flowModel) ? 8 : 10));
    const QJsonObject seed{{"premise", state.userBrief}, {"language", state.dialogueLanguage}};
    const bool reuseStory = completeStory(approvedDraft);
    auto revision = seed;
    QString selectionReason;
    if (reuseStory)
        report(3, QObject::tr("Continuing with %1").arg(approvedDraft.value("title").toString()));
    else
    {
        QJsonArray contenders;
        const int count = state.competingWriters ? 3 : 2;
        const QString writerPrompt = QStringLiteral(R"RULES(
Write a complete, entertaining story for women who enjoy short serial dramas. Follow the supplied premise
and its tone. Improve what exists and finish it with new scenes and a satisfying ending. Write natural prose
and dialogue in the requested language. Let the characters surprise us. You have creative freedom.
Leave product placement and outfit effects to the wardrobe editor. Estimate natural edited playing time for each scene
in the actual prose, including visible acting, with no overlapping or hypothetical scenes. If given a previousDraft,
expand its weakest stretch with meaningful new consequences. Replace it if the premise needs a fresh approach.
Return {"title":"...","story":"the complete story with paragraph breaks","scenes":[{"turn":"what changes","seconds":25}]}.
)RULES");
        for (int i = 1; i <= count; ++i)
        {
            report(i - 1, QObject::tr("Writer %1 of %2 — complete story").arg(i).arg(count));
            auto request = seed;
            QJsonObject draft;
            for (int attempt = 1; attempt <= 3; ++attempt)
            {
                auto stage = QStringLiteral("writer_%1").arg(i);
                const bool handoff = attempt == 3;
                if (handoff)
                {
                    stage += "_reviewer";
                    report(i - 1, QObject::tr("Reviewer — completing writer %1’s draft").arg(i));
                }
                else if (attempt > 1) stage += QStringLiteral("_expand_%1").arg(attempt);
                draft = co_await studioCall(handoff ? critic : writer, run, stage,
                                            handoff ? writerPrompt + reviewerRepair : writerPrompt, request);
                if (cancelled && cancelled()) co_return false;
                const double seconds = storyEstimate(draft);
                if (completeStory(draft) && seconds >= minimumDramaSeconds) break;
                if (handoff)
                {
                    if (log) log(QObject::tr("Writer %1 still incomplete. Retaining other eligible drafts.").arg(i));
                    draft = {};
                    break;
                }
                report(i - 1, QObject::tr("Writer %1 — expanding draft (%2s estimated, minimum %3s)")
                                  .arg(i).arg(seconds).arg(minimumDramaSeconds));
                request.insert("previousDraft", draft);
                request.insert("missingSeconds", qMax(0., minimumDramaSeconds - seconds));
            }
            if (draft.isEmpty()) continue;
            contenders.append(QJsonObject{{"id", contenders.size() + 1}, {"title", draft.value("title")}, {"story", draft.value("story")},
                                           {"scenes", draft.value("scenes")}});
        }

        if (contenders.isEmpty()) co_return stop("No complete five-minute story after reviewer repairs.");
        report(3, QObject::tr("Story Jury — comparing complete stories"));
        auto selection = seed;
        selection.insert("stories", contenders);
        const QString competition = QStringLiteral(R"RULES(
Check that the actual scenes earn their estimated time. Reject implausible padding in your comparison. Which one would you finish and send to a friend? Choose ONE intact story.
Compare emotional truth, memorable dialogue, humor, chemistry, anticipation and the pleasure of the payoff
where they fit this genre. Notice dramatic irony: knowing a secret can make us desperate to see someone else learn it.
Cite a concrete strength and the weakest stretch of each story. Reward fidelity to the narrative premise.
Defer all product choices, brand mentions, purchases requested for product placement, outfit changes and effects
to the wardrobe stage. Exclude these from this round's criticism.
Return {"winner":1,"reason":"...","reviews":["one assessment per story in input order"]}. Use the winning numeric id.
)RULES");
        const auto validChoice = [&](const QJsonObject &v) {
            const int id = v.value("winner").toInt();
            return id > 0 && id <= contenders.size() && v.value("reviews").toArray().size() == contenders.size()
                && !v.value("reason").toString().trimmed().isEmpty();
        };
        const auto verdict = co_await reviewCall(critic, run, "competition", competition, selection,
                                                 validChoice, log, cancelled);
        if (cancelled && cancelled()) co_return false;
        const int winner = verdict.value("winner").toInt();
        if (verdict.isEmpty())
            co_return stop("Incomplete comparison of the stories.");
        const auto selected = contenders.at(winner - 1).toObject();
        if (log) log(QObject::tr("Selected %1. %2").arg(selected.value("title").toString(), verdict.value("reason").toString()));

        revision.insert("original", selected);
        selectionReason = verdict.value("reason").toString();
        revision.insert("strengths", selectionReason);
        revision.insert("review", verdict.value("reviews").toArray().at(winner - 1));
    }

    const QString polish = QStringLiteral(R"RULES(
Edit this winning story scene by scene. Preserve its voice, best exchanges, hooks and ending.
Use the Pradize research as optional editing questions. Storr: what does the viewer expect? McKee: what changes
between the people in this scene? Truby: do their motives make sense? Berger: which detail might a friend repeat?
Let the heroine drive the outcome. Keep the scope of the original conflict. Repair missing causes and unearned surprises.
Polish the weakest scenes with specific behavior, conversational rhythm, subtext, silence or a callback where useful.
Keep successful scenes intact. Defer all shopping details requested for product placement, brand names,
outfit updates and upgrade effects. Leave room for those beats. Return {"title":"...","story":"full revised prose with dialogue and paragraph breaks"}.
)RULES");
    const QString readerPrompt = QStringLiteral(R"RULES(
Read the whole story from the audience's point of view. Walk through the actual scenes. Where do you laugh,
hurt, start to predict the reveal, want the next scene, or lose interest? Check the original promise, setup
and payoff. The next editor handles product placement, any requested purchases for product placement, brands,
outfit changes and upgrade effects. Exclude missing or incomplete wardrobe integration from fixes, approval and keepMoments.
Identify the essential narrative turns, visual callbacks and quiet reactions a shorter version could lose.
Protect consequential actions, developing reactions and quiet payoffs. Ask for expansion if the draft cannot sustain five minutes.
When approvedByUser is true, the prose is settled. Approve with empty fixes and use this pass to identify what the adaptation must preserve.
Choose 1–4 short dialogue lines that must survive. Copy exact substrings, including punctuation, without outer quotes.
Only request changes for real flaws. On acceptance give an empty fixes array.
Return {"approved":true,"experience":"specific reader reactions in order","fixes":[],
"keepLines":["verbatim line"],"keepMoments":{"M1":"specific indispensable action","M2":"..."}}
)RULES");
    QJsonObject story = approvedDraft;
    QJsonObject reader;
    const int readingPasses = reuseStory ? 1 : 3;
    for (int pass = 1; pass <= readingPasses; ++pass)
    {
        if (!reuseStory)
        {
            report(3, QObject::tr("Polishing scenes and testing the reader’s experience — pass %1").arg(pass));
            const bool handoff = pass == readingPasses;
            if (handoff) report(3, QObject::tr("Reader — rewriting the unresolved scenes"));
            const QString stage = handoff ? QStringLiteral("polish_reviewer") : QStringLiteral("polish_%1").arg(pass);
            story = co_await studioCall(handoff ? critic : writer, run, stage,
                                        handoff ? polish + reviewerRepair : polish, revision);
            if (cancelled && cancelled()) co_return false;
            if (!completeStory(story))
            {
                if (handoff) co_return stop("Incomplete story after reader repair.");
                revision.insert("fix", "Return the full original story with the necessary edits, title and paragraph breaks.");
                continue;
            }
        }
        auto reading = seed;
        reading.insert("draft", story);
        if (reuseStory) reading.insert("approvedByUser", true);
        const auto validReader = [&](const QJsonObject &v) {
            if (!v.value("approved").isBool() || !v.value("fixes").isArray()
                || v.value("experience").toString().trimmed().isEmpty()) return false;
            if (!reuseStory && (!v.value("approved").toBool() || !v.value("fixes").toArray().isEmpty())) return true;
            return containsLines(story, v.value("keepLines").toArray()) && !v.value("keepMoments").toObject().isEmpty();
        };
        reader = co_await reviewCall(critic, run, QStringLiteral("reader_%1").arg(pass),
                                     readerPrompt, reading, validReader, log, cancelled);
        if (cancelled && cancelled()) co_return false;
        if (reader.isEmpty()) co_return stop("Reader did not return a usable review with traceable dialogue.");
        if (reuseStory || (reader.value("approved").toBool() && reader.value("fixes").toArray().isEmpty())) break;
        if (pass == readingPasses) co_return stop("Story needs revision. " + compact(reader));
        revision.insert("original", story);
        revision.insert("review", reader);
    }
    const auto keepLines = reader.value("keepLines").toArray();
    const auto keepMoments = reader.value("keepMoments").toObject();

    // Only the wardrobe and adaptation stages receive production information.
    const QJsonObject assignment{{"brief", brief}, {"language", state.dialogueLanguage},
                                 {"maxTakeSec", Direction::lite(state.flowModel) ? 8 : 10}};
    auto styling = assignment;
    styling.insert("draft", story);
    styling.insert("keepLines", keepLines);
    styling.insert("keepMoments", keepMoments);
    report(4, QObject::tr("Wardrobe — adding first wears to the chosen story"));
    const QString selectPrompt = QStringLiteral(R"RULES(
You are the wardrobe and continuity editor. The story is settled. Return the complete prose with the SAME
dialogue and ending. Change only the clothing details and add brief moments where she decides to put on a
new outfit. Keep silent acting, jokes, relationships and every keepMoment. Preserve keepLines verbatim.
Follow the requested product order. Show her buying and wearing items as separate actions when appropriate.
Keep other brands as props. Only Pradize gets an unlock on first wear, added later in editing. No product speeches.
Use real catalog IDs. Include all actors and locations. Use heroine for the protagonist's ID.
Return {"title":"...","story":"complete prose with paragraph breaks","psychology":"motives and relationships",
"decision":"what she does","ending":"the original payoff","selectedProductIds":[],
"productionBible":{"characterDescription":"...","locationDescription":"...",
"beforeOutfitDescription":"...","afterOutfitDescription":"...","lightingStyle":"...","continuityRules":"...",
"cast":[{"characterId":"heroine","name":"...","role":"protagonist","appearanceDescription":"...","voiceProfile":"..."}],
"locations":[{"locationId":"...","name":"...","purpose":"why this setting matters","visualDescription":"...","lightingStyle":"..."}],
"outfitLooks":[{"lookId":"before","dayLabel":"...","outfitDescription":"...","productIds":[]}],
"inventedSupportingItems":[]}}. Include each distinct daily look.
)RULES");
    QJsonObject treatment;
    for (int pass = 1; pass <= 3; ++pass)
    {
        const bool handoff = pass == 3;
        const QString stage = handoff ? "wardrobe_reviewer" : pass == 1 ? "wardrobe" : "wardrobe_correction";
        if (handoff) report(4, QObject::tr("Reviewer — repairing wardrobe, cast and locations"));
        treatment = co_await studioCall(handoff ? critic : writer, run, stage,
                                        handoff ? selectPrompt + reviewerRepair : selectPrompt, styling);
        if (cancelled && cancelled()) co_return false;
        QStringList errors;
        if (!completeStory(treatment) || treatment.value("ending").toString().trimmed().isEmpty())
            errors << "Return the complete prose with title and original ending.";
        if (!containsLines(treatment, keepLines)) errors << "Restore every keepLines entry exactly.";
        const auto bible = treatment.value("productionBible").toObject();
        for (const auto key : {"cast", "locations", "outfitLooks"})
            if (bible.value(key).toArray().isEmpty()) errors << QStringLiteral("Supply productionBible.%1.").arg(key);
        if (errors.isEmpty()) break;
        if (handoff) co_return stop("Wardrobe repair incomplete. " + errors.join(" "));
        styling.insert("previousDraft", treatment);
        styling.insert("validationErrors", QJsonArray::fromStringList(errors));
        if (log) log(errors.join(" "));
    }
    Direction::simplifyLocations(treatment);
    treatment.insert("title", story.value("title"));
    treatment.insert("selectionReason", selectionReason);
    const QString aiFilmableRule = QStringLiteral(
        "\nAI-FILMABLE DRAMA CONSTRAINT (MANDATORY): Design the entire story to be filmed with Google Flow AI video clips (4–10s per take). "
        "Tell the drama through expressive faces, crisp spoken dialogue, speakerphone calls (voice heard aloud while camera holds on actors' faces), outfits, and clear physical gestures. "
        "NEVER invent complex multi-phone screen UIs, live-stream polls, viewer counters, readable text/numbers/bank-transfer screens, or tiny icon/button puzzles.\n");
    if (!saveReadingCopy(run, treatment)) co_return stop("Cannot save the story for reading.");
    if (log) log(QObject::tr("Full story saved to %1").arg(run.filePath("story.md")));
    if (reviewStory && !reviewStory(treatment.value("title").toString(), treatment.value("story").toString()))
        co_return stop("Story saved for review. No screenplay was requested.");
    if (cancelled && cancelled()) co_return false;

    auto base = dramaProductionBase(state, treatment, catalog);
    const auto eligible = eligibleDramaUpgrades(base);
    if (base.upgradeOverlay.enabled && eligible.isEmpty() && log)
        log(QObject::tr("No selected product is marked Pradize. This story will have no unlock cards."));
    const QString schedule = eligible.isEmpty()
        ? QStringLiteral("No upgrade cards. Leave upgradeProductId and firstWearBeat empty throughout.")
        : QStringLiteral("Use the eligible Pradize IDs in the requested order. Schedule a card on the silent beat "
                         "where she first wears each new daily look, never on purchase. Spotlight one piece per new "
                         "look, at most one per day and chapter. Never repeat an ID. For other chapters leave "
                         "upgradeProductId and firstWearBeat empty. Include at least one reveal.");
    QJsonObject material = assignment;
    material.insert("sourceStory", treatment);
    material.insert("keepLines", keepLines);
    material.insert("keepMoments", keepMoments);
    material.insert("eligibleUpgradeIds", QJsonArray::fromStringList(eligible));
    material.insert("products", formatProductsBlockForPrompt(base.bible));
    const QString suspense = aiFilmableRule + "\n" + schedule + R"RULES(
SUSPENSE EDITOR AND SCREENWRITER. Adapt sourceStory faithfully into three watchable episodes of flexible length.
Preserve her choices, relationships, voice, humor, quiet acting and final payoff. Compress repetition first.
Audiences must hear facts that cannot be inferred visually: motives, unseen events, identities, dates, who called and why.
Use brief natural speech to convey those facts before anyone acts on them. A prop, facial expression or mime cannot supply them alone.
Respect the premise's required exchanges, entrances, order and outcomes. Preserve each keepLines entry exactly
as a beat's line. Stage each keepMoments action visibly and put its ID in that beat's preserves array.
Each part opens with a distinct hook understandable out of order and answers at least one local question.
Use suspense, anticipation or dramatic irony. The audience can know something a character has yet to discover.
Parts 1 and 2 end in a consequence with a compelling unanswered question. Part 3 pays off the central promise.
Define globally unique beat IDs. Each beat is one filmable action or one short spoken line, no camera instructions yet. A beat has at most one speaker.
Specific spoken words, narration, and audio playback belong in line with a speakerId. Event describes visible action and timing.
If a reply is essential, give the reply its own beat. Never use event to add speech outside line.
Include at least one discovery with a dependent reaction. Use actor.fact tokens in learns for newly observed facts, and in requires ONLY on later beats relying on them.
Give each question an ID, open it on exactly one beat and answer it exactly once LATER. Open the main question
in part 1 and answer in part 3. Include at least one local answer per part. Preserve the seed and explicit event order.
End parts 1 and 2 on different pending questions other than the main one. Set cliffhangerId to the question
opened in that part, paid off early in the very next part. No cliffhangerId in part 3. Preserve the full ending.
For each arrival or discovery show the approaching person or clue, then the moment of perception. Only then change her expression.
Keep the spoken lines short and idiomatic. Keep the strongest exchanges intact. Direction will lock the dialogue.
Write enough distinct beats to exceed five minutes with room for trims. For example, 54 beats averaging 6 seconds
give 324 seconds. Use more or fewer as the story warrants. Supply editSec for each beat, at most maxTakeSec.
When asked to expand, add consequential beats to previousDraft and keep its strongest scenes. Give every beat a short visual action in event, a story purpose and optional spoken line. Budget 2.5 words/s plus acting time.
Mark the beat that shows each important reaction with emotion (surprise, betrayal, decision, humiliation, romance or breakdown).
Allocate silent reverses for long protected lines. Give every chapter at least one visible emotional turn.
Make the silent firstWearBeat ordinary. Put any important choice or emotional response in its own following beat.
Label each chapter with the day of its reveal or main action. Make any passage of time clear. firstWearBeat is a beat ID.
Return {"ending":"...","decision":"...","questions":{"Q1":"...","Q2":"..."},"mainQuestionId":"Q1",
"chapters":[{"day":"D1","hook":"...","description":"post caption","cliffhanger":"...","cliffhangerId":"Q3","upgradeProductId":"","firstWearBeat":"",
"beats":[{"id":"B1","preserves":[],"event":"...","editSec":6,"purpose":"...","emotion":"ordinary","speakerId":"","line":"","opens":["Q1"],"answers":[],"learns":[],"requires":[]}]}]}.
)RULES";
    const QString storyReview = R"RULES(
You are the STORY EDITOR. Read the actual brief against the complete screenplay before the director spends any time.
Compare the adaptation with sourceStory. Verify each preserves tag against the actual staged action and
check the premise for any missing exchange, entrance or outcome. Protect chemistry, comic timing and silent callbacks.
Read only the episode beats as a viewer would hear and see them. Flag any cause, identity or unseen event they must
know that exists only in prose or in a camera-invisible assumption. Trim details unnecessary to the payoff.
Check that each scheduled reveal coincides with the first wear, never a purchase. Reject a changed ending.
For each episode, state the moment a viewer might swipe away, her prediction, the new information that changes it,
the local reward, and the concrete reason to watch the next episode or share the ending. Trace the causal chain in order.
Require separate arrivals as requested, the first perceived trigger BEFORE a reaction, truthful clues, brand order,
earned character change, and an ending worth the wait. Reject filler, repetitive humiliation or a mystery sustained
only by omitting basic information. Return JSON {"approved":true,"episodes":["...","...","..."],"fixes":[]}.
On rejection list specific repairs by beat ID. Do not invent concerns just to request a revision.
)RULES";
    QJsonObject arc;
    QJsonObject lastReviewedArc;
    QJsonArray lastRequestedRepairs;
    QStringList problems;
    for (int pass = 1; pass <= 4; ++pass)
    {
        const bool handoff = pass == 4;
        if (handoff && !lastRequestedRepairs.isEmpty())
        {
            report(4, QObject::tr("Story editor — repairing the remaining screenplay issues"));
            auto input = material;
            input.remove("previousDraft");
            input.remove("fix");
            input.insert("screenplay", lastReviewedArc);
            input.insert("requestedRepairs", lastRequestedRepairs);
            const QString repairPrompt = aiFilmableRule + R"RULES(
You reviewed this screenplay. Apply your requestedRepairs directly to the affected beats.
Preserve all other story content, the episode ending, keepLines verbatim, keepMoments, questions and answers,
silent first wears, and the beat IDs and order. Fit the repairs into the existing beats. Keep spoken lines short.
Put audible words in line, assign one speakerId, and keep extra speech out of event. Move an essential reply to another existing beat.
Edit only event, line, speakerId, learns or requires. Use exact cast IDs. For knowledge changes use actor.fact tokens.
Replacing learns also removes any obsolete learn field on that beat.
Return one entry per affected beat, with changed fields only.
Return {"repairs":[{"id":"B1","changes":{"event":"...","line":"...","speakerId":"heroine","learns":[],"requires":[]}}]}.
Return {"repairs":[]} if these fixes require changing the structure or you cannot resolve them within the affected beats.
)RULES";
            const auto repair = co_await studioCall(critic, run, "editor_repair", repairPrompt, input);
            if (cancelled && cancelled()) co_return false;
            const auto patched = applyScreenplayRepairs(lastReviewedArc, repair.value("repairs").toArray());
            auto errors = patched.isEmpty() ? QStringList{"The patch could not be applied."} : validateArc(patched);
            if (errors.isEmpty())
            {
                report(4, QObject::tr("Story editor — verifying the repaired beats"));
                input.insert("previousScreenplay", lastReviewedArc);
                input.insert("screenplay", patched);
                const auto verify = storyReview + "\nCheck the requested repairs against the previous screenplay and flag regressions.";
                const auto verified = co_await reviewCall(critic, run, "editor_verify_repair", verify,
                                                          input, editorVerdict, log, cancelled);
                if (cancelled && cancelled()) co_return false;
                if (verified.value("approved").toBool() && verified.value("fixes").toArray().isEmpty())
                {
                    arc = patched;
                    problems.clear();
                    break;
                }
                errors << "Unresolved repairs: " + compact(verified);
            }
            if (log) log(errors.join(" / "));
            material.insert("previousDraft", lastReviewedArc);
            material.insert("requestedRepairs", lastRequestedRepairs);
            material.insert("rejectedPatch", repair);
            material.insert("fix", QJsonArray::fromStringList(errors));
        }
        report(4, handoff ? QObject::tr("Reviewer — rebuilding the screenplay around the unresolved issues")
                          : QObject::tr("Suspense editor — questions, answers, reveals and daily looks"));
        const QString stage = handoff ? QStringLiteral("editor_rebuild") : QStringLiteral("screenplay_%1").arg(pass);
        arc = co_await studioCall(handoff ? critic : writer, run, stage, handoff ? suspense + reviewerRepair : suspense, material);
        if (cancelled && cancelled()) co_return false;
        arc.insert("version", 2);
        arc.insert("directionVersion", 1);
        arc.insert("minimumDurationSec", minimumDramaSeconds);
        arc.insert("maxTakeSec", assignment.value("maxTakeSec"));
        arc.insert("keepLines", keepLines);
        arc.insert("keepMoments", keepMoments);
        problems = validateArc(arc);
        bool hasReveal = false;
        for (const auto &v : arc.value("chapters").toArray())
        {
            const QString product = v.toObject().value("upgradeProductId").toString();
            if (product.isEmpty()) continue;
            hasReveal = true;
            if (!eligible.contains(product)) problems << "Ineligible upgrade ID " + product + ". " + schedule;
        }
        if (!eligible.isEmpty() && !hasReveal) problems << schedule;
        if (problems.isEmpty())
        {
            report(4, QObject::tr("Story editor — testing each cliffhanger and the ending"));
            auto check = material;
            check.remove("previousDraft");
            check.remove("fix");
            check.insert("screenplay", arc);
            const auto response = co_await reviewCall(critic, run, QStringLiteral("editor_%1").arg(pass),
                                                       storyReview, check, editorVerdict, log, cancelled);
            if (cancelled && cancelled()) co_return false;
            if (response.isEmpty()) co_return stop("No complete screenplay review after retries.");
            if (response.value("approved").toBool() && response.value("fixes").toArray().isEmpty()) break;
            lastReviewedArc = arc;
            lastRequestedRepairs = response.value("fixes").toArray();
            problems << compact(response);
        }
        if (log && !problems.isEmpty() && problems.first().startsWith("Screenplay estimates")) log(problems.first());
        material.insert("previousDraft", arc);
        material.insert("fix", QJsonArray::fromStringList(problems));
    }
    if (!problems.isEmpty()) co_return stop(problems.join(" / "));
    arc.insert("title", treatment.value("title"));
    arc.insert("prose", treatment.value("story"));
    arc.insert("readerExperience", reader.value("experience"));
    arc.insert("runId", runId);
    arc.insert("psychology", treatment.value("psychology"));
    arc.insert("writer", writer->getName());
    arc.insert("critic", critic->getName());
    material.remove("previousDraft");
    material.remove("fix");
    material.remove("rejectedPatch");
    material.remove("requestedRepairs");
    const bool directed = co_await directDrama(state, base, writer, critic, dir, run, arc, material, {},
                                               log, progress, cancelled);
    co_return directed;
}

} // namespace

QJsonObject StoryPlanner::savedDramaDraft(const StoryProductionState &state, const QString &workingDir)
{
    if (workingDir.isEmpty() || (state.templateId != QLatin1String("dramabox_long_microdrama") && state.deliveryParts < 3))
        return {};
    const QDir runs(QDir(workingDir).filePath("story_development"));
    QJsonObject latest;
    QDateTime newest;
    for (const auto &run : runs.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        const QDir folder(run.absoluteFilePath());
        for (const auto &polish : folder.entryInfoList({"polish_*"}, QDir::Dirs))
        {
            const QDir stage(polish.absoluteFilePath());
            const QFileInfo result(stage.filePath("result.json"));
            if (!result.isFile() || (newest.isValid() && result.lastModified() <= newest)) continue;
            const auto context = readJsonFileOrReply(stage.filePath("input.json"), {});
            if (context.value("premise").toString() != state.userBrief
                || context.value("language").toString() != state.dialogueLanguage) continue;
            const auto draft = readJsonFileOrReply(result.absoluteFilePath(), {});
            if (!completeStory(draft)) continue;
            latest = draft;
            newest = result.lastModified();
        }
    }
    return latest;
}

QCoro::Task<bool> StoryPlanner::planAndScoreStory(StoryProductionState &output,
                                                  AbstractCli *plannerCli,
                                                  const QString &workingDir,
                                                  LogFn log,
                                                  ProgressFn onProgress,
                                                  const QList<FeaturedProduct> &catalogCandidates,
                                                  AbstractCli *critic,
                                                  std::function<bool()> cancelled,
                                                  ReviewStoryFn reviewStory,
                                                  QJsonObject approvedDraft,
                                                  bool resumeUnfinished)
{
    if (!critic) critic = plannerCli;
    StoryProductionState state = output;
    if (!state.shots.isEmpty())
    {
        // A new plan gets fresh production paths and a fresh identity. Never resurrect
        // old clips, links or approvals just because a new shot is also numbered S01.
        state.storyId.clear();
        state.shots.clear();
        state.storyArc = {};
        state.assemblyRecords = {};
        state.audienceReviews = {};
        state.finalReview = {};
        state.humanConfirmedAssets = state.humanConfirmedFinalVideo = state.teaserCompleted = false;
        state.teaserVideoPath.clear();
        state.assembledVideoPath.clear();
        state.finalizedShortCode.clear();
        state.fullShortCode.clear();
        for (int p = 1; p <= 3; ++p)
        {
            state.setPartVideoPath(p, {});
            state.setPartShortCode(p, {});
        }
        state.bible.characterImagePath.clear();
        state.bible.locationImagePath.clear();
        state.bible.characterApproved = state.bible.locationApproved = false;
        state.bible.cast.clear();
        state.bible.locations.clear();
        state.bible.outfitLooks.clear();
        state.bible.inventedSupportingItems.clear();
        for (auto &fp : state.bible.featuredProducts) fp.styledCardThumbPath.clear();
        state.totalGenerationAttempts = state.totalCreditsUsed = state.firstAttemptApprovedShots = 0;
        state.defectCounts.clear();
    }
    auto emitLog = [&](const QString &msg) {
        if (log) log(msg);
    };
    auto emitProgress = [&](int current, int total, const QString &label) {
        if (onProgress) onProgress(current, total, label);
    };

    if (state.storyId.isEmpty())
    {
        state.storyId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    const StoryTemplateInfo tpl = templateById(state.templateId);

    if (!plannerCli)
    {
        emitLog(QObject::tr("Choose a writer to plan a reviewed story, or load a manual template."));
        co_return false;
    }

    QDir dir(workingDir);
    dir.mkpath(QStringLiteral("."));
    const QString planFile = dir.absoluteFilePath(QStringLiteral("story_plan.json"));


    const auto realProducts = state.bible.effectiveFeaturedProducts();
    QString productsBlock = formatProductsBlockForPrompt(state.bible);
    const bool useAiAutoPick = state.autoSelectProductsFromCatalog && !catalogCandidates.isEmpty();
    if (useAiAutoPick)
    {
        QString poolBlock;
        if (!realProducts.isEmpty())
        {
            poolBlock += QStringLiteral("- MUST-INCLUDE USER-CHECKED PRODUCT(S):\n");
            for (int i = 0; i < realProducts.size(); ++i)
            {
                poolBlock += QStringLiteral("  %1. %2\n").arg(i + 1).arg(formatSingleProduct(realProducts[i]));
            }
        }
        poolBlock += QStringLiteral(
            "- AUTO-PICK PRODUCT POOL (USER'S CURATED PRODUCTS TAB — YOU CHOOSE THE BEST MIX FOR THIS STORY!):\n"
            "  Pick the ideal products from this list to fit the story, weather, and daily outfit upgrades "
            "(for example: if an anchor brand like Zara is in the list, pick 1 Zara item FIRST to anchor real-brand credibility, "
            "then pick 2–4 Pradize products across Day 1 & optional Day 2 outfits!).\n"
            "  Include EVERY chosen product's exact ID in top-level \"selectedProductIds\": [\"id1\", \"id2\", ...]:\n");
        const int cap = qMin<int>(40, catalogCandidates.size());
        for (int i = 0; i < cap; ++i)
        {
            poolBlock += QStringLiteral("  * %1\n").arg(formatSingleProduct(catalogCandidates[i]));
        }
        productsBlock = poolBlock;
    }
    const bool isLongMicroDrama = (state.templateId == QLatin1String("dramabox_long_microdrama"))
        || (state.deliveryParts >= 3);
    const bool isDramaEpisode = (state.templateId == QLatin1String("dramabox_voiced_episode")) || isLongMicroDrama;
    const int suggestedShotCount = isLongMicroDrama
        ? tpl.defaultShotCount
        : (isDramaEpisode
               ? qBound(14, tpl.defaultShotCount, 18)
               : qMax(tpl.defaultShotCount, int(realProducts.size()) + 2));
    const int suggestedDurSec = isLongMicroDrama
        ? qMax(Development::minimumDramaSeconds, tpl.targetDurationSec)
        : (isDramaEpisode
               ? qBound(65, tpl.targetDurationSec, 110)
               : qMax(tpl.targetDurationSec, suggestedShotCount * 4 + 2));

    const QString competingNote = state.competingWriters
        ? QStringLiteral(
              "\nCOMPETING WRITERS MODE: Internally draft 3 competing concepts — (A) DramaBox social-conflict & status-reversal, "
              "(B) Will Storr unexpected-change curiosity hook, (C) Commercial fashion-RPG style upgrade — then pick the SINGLE "
              "strongest, highest-feasibility story for the final JSON output.\n")
        : QString{};

    const QString inventedItemsRule = state.bible.allowInventedSupportingItems
        ? QStringLiteral(
              "- IMAGINED SUPPORTING ITEMS ALLOWED (NON-PRADIZE): If the story or outfit benefits from missing accessories "
              "not listed above (for example, a handbag, earrings/jewelry, sunglasses, belt, scarf, or clutch when only Coat and Heels "
              "are provided), you ARE allowed and encouraged to invent them from your imagination! List every invented item under "
              "\"productionBible.inventedSupportingItems\" with \"displayName\", \"productType\", a specific \"visualDescription\" "
              "(exact color/material/silhouette so it stays consistent across every clip), and \"isInventedProp\": true. "
              "STRICT BRANDING RULE: Invented supporting items are NOT from Pradize — NEVER claim they are Pradize products, "
              "NEVER set \"triggerUpgradeOverlay\": true on an invented item, and NEVER put a brand badge or price on them.\n")
        : QStringLiteral(
              "- IMAGINED SUPPORTING ITEMS DISABLED: Do NOT invent extra statement accessories (bags, jewelry, etc.) beyond plain base wardrobe; "
              "keep \"productionBible.inventedSupportingItems\" empty ([]).\n");

    const QString upgradeNote = state.upgradeOverlay.enabled
        ? (isDramaEpisode
               ? QStringLiteral(
                     "- DRAMABOX UPGRADE INTEGRATION (%1%2): Keep the story 85%+ pure high-emotion character drama, dialogue, and plot twists! "
                     "Embed ONLY %3 crisp ~5.0s Pradize outfit upgrade beat(s) naturally in Act 3 right before her big comeback "
                     "(set \"triggerUpgradeOverlay\": true, generationDurationSec: 6, targetEditDurationSec: 5.0, and set \"featuredProductId\" & \"featuredProductName\" "
                     "to the exact real featured product on each upgrade shot; MAX 2 upgrade shots total!). "
                     "NEVER set \"triggerUpgradeOverlay\": true on invented props or non-upgrade drama beats. Do NOT mention sizes.\n")
                     .arg(state.upgradeOverlay.visualStyle,
                          state.upgradeOverlay.showPrice ? QStringLiteral(", showing product price") : QString{})
                     .arg(qBound(1, int(realProducts.size()), 2))
               : (realProducts.size() > 1
                      ? QStringLiteral(
                            "- OPTIONAL SIGNATURE UPGRADE OVERLAY IS ENABLED (%1%2) WITH %3 REAL PRODUCTS: Mark ONE reveal/upgrade shot "
                            "PER real featured product (up to %3 shots) with \"triggerUpgradeOverlay\": true, AND set each shot's "
                            "\"featuredProductId\" and \"featuredProductName\" to the exact real product revealed in that shot! "
                            "NEVER set \"triggerUpgradeOverlay\": true for an invented non-Pradize prop. "
                            "Do NOT mention sizes in the story or overlay.\n")
                            .arg(state.upgradeOverlay.visualStyle,
                                 state.upgradeOverlay.showPrice ? QStringLiteral(", showing each product's price") : QString{})
                            .arg(realProducts.size())
                      : QStringLiteral(
                            "- OPTIONAL SIGNATURE UPGRADE OVERLAY IS ENABLED (%1%2): Mark EXACTLY ONE transformation/reveal shot with "
                            "\"triggerUpgradeOverlay\": true (with \"featuredProductId\" and \"featuredProductName\" set to the real product), "
                            "and populate \"upgradeOverlaySuggestion\" with fitting creative rarity (\"Classic\"|\"Rare\"|\"Epic\"|\"Legendary\") "
                            "and 2 fictional style stats (e.g. Elegance +35, Boldness +50). Do NOT mention sizes in the story or overlay.\n")
                            .arg(state.upgradeOverlay.visualStyle,
                                 state.upgradeOverlay.showPrice && !state.bible.productPriceText.isEmpty()
                                     ? QStringLiteral(", showing price %1").arg(state.bible.productPriceText)
                                     : QString{})))
        : QStringLiteral(
              "- Signature gaming upgrade overlay is OFF for this video (set \"triggerUpgradeOverlay\": false on all shots). "
              "Do NOT mention sizes in the story.\n");

    const QString dramaDialogueRule = (isDramaEpisode || state.enableSpokenDialogue)
        ? QStringLiteral(
              "- DRAMABOX MULTI-ACTOR VOICED EPISODE ARCHITECTURE (60–120 SECONDS):\n"
              "  * Write a gripping 5-Act DramaBox vertical drama (Act 1: Explosive public humiliation hook in 0–3s; "
              "Act 2: Escalating conflict, ultimatum & cliffhanger — set \"teaserStopAfterShotIndex\" right at the Act 2 cliffhanger around shot 6–8 so Part 1 is ~35–45s!; "
              "Act 3: 1–2 crisp ~5.0s Pradize outfit upgrades; Act 4: Commanding return, jaw-dropping status/identity plot twist & rival backlash; "
              "Act 5: Calm mic-drop final line & victorious payoff).\n"
              "  * MULTI-CHARACTER CAST BIBLE: Define 3 recurring Western/European/American actors in \"productionBible.cast\" "
              "(characterId: \"heroine\" matching the required protagonist casting, \"rival\", and \"vip\"/\"ally\"), each with exact "
              "\"name\", \"role\", \"appearanceDescription\", and a locked \"voiceProfile\" (accent, timbre, pace in %1).\n"
              "  * SPOKEN ACTOR DIALOGUE (%1): Most drama beats MUST have natural spoken lines (6–14 words max per 6s shot so Veo 3.1 finishes every word cleanly with breathing room; always set generationDurationSec: 6 and targetEditDurationSec: 6.0 on spoken shots so the ending is never cropped!). "
              "Populate \"characterIds\" (actors visible in that shot), \"speakerId\", \"spokenDialogue\", \"voiceDirection\", \"subtitleText\" (matching the spoken line for TikTok captions), "
              "and \"audioMood\" (\"tension\"|\"humiliation\"|\"resolve\"|\"upgrade\"|\"triumph\") on EVERY shot.\n"
              "  * IMPORTANT WARDROBE TIMING: During Acts 1–2 (before Act 3's upgrade), the heroine wears ONLY \"beforeOutfitDescription\" (plain everyday outfit — NEVER the upgraded Pradize pieces yet!). "
              "Only starting in Act 3 through Act 5 does she wear the featured Pradize pieces.\n")
              .arg(state.dialogueLanguage.isEmpty() ? QStringLiteral("English (US)") : state.dialogueLanguage)
        : QString{};

    QStringList productUrls;
    for (const auto &fp : realProducts)
    {
        if (!fp.productUrl.trimmed().isEmpty())
        {
            productUrls << QStringLiteral("%1 (%2)").arg(fp.displayName, fp.productUrl.trimmed());
        }
    }
    const QString urlHint = productUrls.isEmpty()
        ? QString{}
        : QStringLiteral("  * Real product URL(s) available (%1): you may optionally use \"website_capture\" for a 3-4s website-discovery beat.")
              .arg(productUrls.join(QStringLiteral(", ")));

    const QString castingText = state.bible.protagonistCasting.trimmed().isEmpty()
        ? ProductionBible::defaultProtagonistCasting()
        : state.bible.protagonistCasting.trimmed();
    const QString workspaceLang = state.dialogueLanguage.trimmed().isEmpty()
        ? QStringLiteral("English (US)")
        : state.dialogueLanguage.trimmed();
    const QString castingRule = QStringLiteral(
        "- MANDATORY WORKSPACE LANGUAGE (NON-NEGOTIABLE): Every single piece of audience-facing text AND audio in this video — "
        "spoken dialogue, character voice accents/timbres, on-screen subtitles, voice-over lines, hookText, postDescription, hashtags, "
        "and title — MUST be strictly in %2 (never mix languages).\n"
        "- TARGET AUDIENCE & PROTAGONIST CASTING (NON-NEGOTIABLE): Our buyers are European & American women. "
        "Cast the protagonist strictly matching: %1. Write productionBible.characterDescription to match this exact casting. "
        "CRITICAL: NEVER copy the ethnicity, face, hair, hat, or background of any vendor/supplier model appearing in product "
        "reference photos (e.g. Asian/wholesale supplier catalog images) — extract ONLY the garment/footwear design from product photos!\n")
        .arg(castingText, workspaceLang);

    const QString workspaceRoot = resolveWorkspaceDirFromStoryPath(workingDir);
    const QString lessonsPromptText = PromptLessons(workspaceRoot).asPromptSection().trimmed();
    const QString lessonsRule = lessonsPromptText.isEmpty()
        ? QString{}
        : QStringLiteral(
              "- PAST HUMAN & QA LESSONS FOR THIS WORKSPACE (STRICTLY APPLY SO PAST MISTAKES ARE NOT REPEATED):\n%1\n")
              .arg(lessonsPromptText);

    const QString verticalDirectingRule = Development::directing(false);
    const QString history = Development::feedback(workspaceRoot);
    if (!approvedDraft.isEmpty() && (!isLongMicroDrama || !completeStory(approvedDraft)))
    {
        emitLog(QObject::tr("Choose a complete saved draft for a three-part drama."));
        co_return false;
    }
    if (isLongMicroDrama)
    {
        const QString brief = state.userBrief + "\n" + productsBlock + "\n" + castingRule
            + inventedItemsRule + lessonsRule + history;
        const bool ok = co_await planDrama(state, plannerCli, critic, dir, brief, catalogCandidates, log, onProgress,
                                          cancelled, reviewStory, approvedDraft, resumeUnfinished && output.shots.isEmpty());
        if (ok) output = state;
        co_return ok;
    }

    QFile::remove(planFile);
    const QString writerPrompt = Development::principles() + history + QStringLiteral(
        "\nYou are the short-form director and screenwriter for Pradize.\n"
        "%1\n"
        "ASSIGNMENT:\n"
        "- Template: %2 (%3)\n"
        "- Target shots: %4 shots (~%5 seconds total, %6)\n"
        "%7"
        "%13"
        "- User creative notes: %8\n"
        "%9"
        "%10"
        "%14"
        "%15"
        "- Google Flow shot-mode design (CRITICAL for clean AI video generation):\n"
        "  * Keep each shot to ONE clear physical action & ONE camera movement (4s or 6s per clip).\n"
        "  * DEFAULT to \"frames_to_video\" for ALL narrative action & product-reveal shots (write startFramePrompt + immediate-motion videoPrompt) so Frame 0 locks the exact protagonist, room, outfit, and featured product(s) with zero vendor-photo background bleed.\n"
        "  * Use \"start_end_frames\" ONLY for controlled transformations (write BOTH startFramePrompt and endFramePrompt with same framing).\n"
        "  * Avoid \"ingredients_to_video\" whenever startFramePrompt is provided (only use it when intentionally omitting startFramePrompt).\n"
        "  * Use \"still_beat\" (2s) sparingly for crisp pacing beats.\n"
        "%11\n"
        "Using your file tools, write ONE strict JSON object (no markdown fences) to '%12' with this exact schema:\n"
        "{\n"
        "  \"title\": \"...\",\n"
        "  \"selectedProductIds\": [\"optional_auto_picked_product_ids\"],\n"
        "  \"emotionalTerritory\": \"distinction|empowerment|recognition\",\n"
        "  \"primaryTransformation\": \"...\",\n"
        "  \"secondaryTransformation\": \"...\",\n"
        "  \"narrativeMechanism\": \"...\",\n"
        "  \"teaserStopAfterShotIndex\": 1,\n"
        "  \"hookText\": \"Short punchy hook (<10 words)\",\n"
        "  \"postDescription\": \"Caption + up to 5 hashtags (no size claims)\",\n"
        "  \"suggestedHooks\": [{\"hook\": \"...\", \"description\": \"...\"}],\n"
        "  \"productionBible\": {\n"
        "    \"characterDescription\": \"Consistent single protagonist appearance matching the required European/American casting\",\n"
        "    \"locationDescription\": \"Consistent setting(s)\",\n"
        "    \"beforeOutfitDescription\": \"Before-transformation wardrobe\",\n"
        "    \"afterOutfitDescription\": \"After-transformation wardrobe featuring ALL real user-selected product(s) plus any invented non-Pradize supporting items\",\n"
        "    \"lightingStyle\": \"...\",\n"
        "    \"continuityRules\": \"...\",\n"
        "    \"inventedSupportingItems\": [\n"
        "      {\"displayName\": \"Sculpted Black Mini Bag\", \"productType\": \"Handbag\", \"visualDescription\": \"Compact matte-black structured leather mini bag with subtle gold clasp (non-Pradize imagined prop)\", \"isInventedProp\": true}\n"
        "    ],\n"
        "    \"cast\": [\n"
        "      {\"characterId\": \"heroine\", \"name\": \"Elena\", \"role\": \"protagonist\", \"appearanceDescription\": \"...\", \"voiceProfile\": \"Warm poised mid-low American-Spanish female voice\"},\n"
        "      {\"characterId\": \"rival\", \"name\": \"Camille\", \"role\": \"antagonist\", \"appearanceDescription\": \"...\", \"voiceProfile\": \"Sharp condescending American female voice\"},\n"
        "      {\"characterId\": \"vip\", \"name\": \"Julian\", \"role\": \"vip\", \"appearanceDescription\": \"...\", \"voiceProfile\": \"Deep warm baritone American male voice\"}\n"
        "    ]\n"
        "  },\n"
        "  \"upgradeOverlaySuggestion\": {\n"
        "    \"classification\": \"Rare|Epic|Legendary\",\n"
        "    \"stats\": [{\"name\": \"Elegance\", \"value\": 35}, {\"name\": \"Boldness\", \"value\": 50}]\n"
        "  },\n"
        "  \"shots\": [\n"
        "    {\n"
        "      \"shotId\": \"S01\",\n"
        "      \"narrativeFunction\": \"hook|desire_obstacle|social_conflict|discovery|upgrade_reveal|transformation|status_reversal|payoff|brand_cta\",\n"
        "      \"featuredProductId\": \"Exact id of the real featured product spotlighted in this shot, or empty string for ensemble/non-product beats\",\n"
        "      \"featuredProductName\": \"Display name of that spotlighted product, or empty string\",\n"
        "      \"sceneSummary\": \"...\",\n"
        "      \"generationMode\": \"frames_to_video|start_end_frames|ingredients_to_video|extend_previous|still_beat\",\n"
        "      \"generationDurationSec\": 4,\n"
        "      \"targetEditDurationSec\": 3.5,\n"
        "      \"aspectRatio\": \"9:16\",\n"
        "      \"startFramePrompt\": \"Detailed static visual description of Frame 0\",\n"
        "      \"endFramePrompt\": \"Only for start_end_frames; empty otherwise\",\n"
        "      \"videoPrompt\": \"Immediate physical motion & camera move starting directly on frame 1 (no 'cut to' or 'open on')\",\n"
        "      \"cameraMotion\": \"...\",\n"
        "      \"mustPreserve\": \"identity, exact featured product(s) geometry/color/fabric, consistent non-Pradize props, outfit, location\",\n"
        "      \"characterIds\": [\"heroine\", \"rival\"],\n"
        "      \"speakerId\": \"rival\",\n"
        "      \"spokenDialogue\": \"Optional concise 6-16 word spoken line in the workspace language, or empty for silent/action beat\",\n"
        "      \"voiceDirection\": \"Optional vocal emotion/delivery cue\",\n"
        "      \"audioMood\": \"tension|humiliation|resolve|upgrade|triumph\",\n"
        "      \"subtitleText\": \"Optional concise subtitle line (matching spokenDialogue when voiced) or empty\",\n"
        "      \"voiceOverLine\": \"Optional short narration line or empty\",\n"
        "      \"triggerUpgradeOverlay\": false\n"
        "    }\n"
        "  ]\n"
        "}\n"
        "After writing '%12', reply with: done. If you cannot write files, output the JSON object directly.")
        .arg(competingNote,
             tpl.name,
             tpl.description,
             QString::number(suggestedShotCount),
             QString::number(suggestedDurSec),
             state.videoFormatLabel,
             productsBlock,
             state.userBrief.trimmed().isEmpty() ? QStringLiteral("(Follow template cleanly)") : state.userBrief.trimmed(),
             inventedItemsRule,
             upgradeNote,
             urlHint,
             QFileInfo(planFile).fileName(),
             castingRule,
             dramaDialogueRule + verticalDirectingRule,
             lessonsRule);

    emitProgress(0, 3, QObject::tr("Step 1/3 — Story Writer (%1) drafting script & shots...").arg(plannerCli->getName()));
    emitLog(QObject::tr("Story Writer (%1) drafting script, Production Bible & shot contracts...")
                .arg(plannerCli->getName()));

    CliRunResult writeRes;
    writeRes = co_await plannerCli->runPrompt(writerPrompt, dir.absolutePath());
    if (cancelled && cancelled()) co_return false;
    QJsonObject planObj = readJsonFileOrReply(planFile, writeRes.output);
    if (planObj.isEmpty() || planObj.value(QStringLiteral("shots")).toArray().isEmpty())
    {
        emitLog(QObject::tr("Writer returned an incomplete script. No production started."));
        co_return false;
    }

    if (useAiAutoPick)
    {
        QStringList pickedIds;
        for (const QJsonValue &pv : planObj.value(QStringLiteral("selectedProductIds")).toArray())
        {
            const QString id = pv.toString().trimmed();
            if (!id.isEmpty()) pickedIds.append(id);
        }
        applyCatalogAutoSelection(state, catalogCandidates, pickedIds);
        emitLog(QObject::tr("🤖 Writer auto-selected %1 product(s) from your list: %2")
                    .arg(state.bible.effectiveFeaturedProducts().size())
                    .arg(state.bible.summaryRealProducts(QStringLiteral(" + "))));
    }
    applyPlanJsonToState(state, planObj);

    // PDF sections 5 and 8. Invalid reviews are not scores.
    for (int pass = 1; pass <= 3; ++pass)
    {
        emitProgress(pass, 4, QObject::tr("Independent jury, draft %1").arg(pass));
        const QString juryFile = dir.filePath(QStringLiteral("story_jury_%1.json").arg(pass));
        QFile::remove(juryFile);
        const QString prompt = "BLIND STORY JURY. Evaluate this short script. Write to '"
            + QFileInfo(juryFile).fileName() + "'.\n" + Development::principles() + jurySchema
            + "\n" + Development::compact(planObj);
        const auto result = co_await critic->runPrompt(prompt, dir.absolutePath());
        if (cancelled && cancelled()) co_return false;
        const auto jury = readJsonFileOrReply(juryFile, result.output);
        if (result.exitCode != 0 || !Development::readScore(jury, state.scriptScore)
            || !jury.value("criticalDefects").isArray() || !jury.value("partsToRevise").isArray())
        {
            emitLog(QObject::tr("Incomplete review. Script remains unapproved."));
            co_return false;
        }
        emitLog(QObject::tr("Jury %1/100 — %2").arg(state.scriptScore.totalScore).arg(state.scriptScore.feedback));
        if (Development::passes(state.scriptScore) && jury.value("criticalDefects").toArray().isEmpty()
            && jury.value("partsToRevise").toArray().isEmpty())
        {
            output = state;
            Development::writeObject(planFile, planObj);
            emitProgress(4, 4, QObject::tr("Approved script"));
            co_return true;
        }
        if (pass == 3) break;
        QJsonObject data{{"draft", planObj}, {"critique", jury}};
        const QString revise = "Revise this complete short screenplay to fix the critique. Return the same JSON schema including shots."
            + Development::principles() + verticalDirectingRule;
        planObj = co_await studioCall(plannerCli, dir, QStringLiteral("revision_%1").arg(pass), revise, data);
        if (cancelled && cancelled()) co_return false;
        if (planObj.value("shots").toArray().isEmpty()) break;
        applyPlanJsonToState(state, planObj);
    }
    emitLog(QObject::tr("No approved script. Production paused."));
    co_return false;
}

} // namespace Storytelling
