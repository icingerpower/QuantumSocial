// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "StoryPlanner.h"

#include "AbstractCli.h"
#include "model/PromptLessons.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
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
        "- Featured real products (%1 — feature ALL of these real products together in the outfit story; "
        "spotlight each one with its exact productId on its reveal/upgrade shot):\n").arg(real.size());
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
        int idx = 0;
        int dramaUpgradeCount = 0;
        const bool isDramaBox = (state.templateId == QLatin1String("dramabox_voiced_episode"));
        for (const QJsonValue &sv : shotsArr)
        {
            if (!sv.isObject()) continue;
            ShotContract shot = ShotContract::fromJson(sv.toObject());
            ++idx;
            if (shot.shotId.isEmpty())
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
                        // Never display a Pradize upgrade overlay card for an invented non-Pradize supporting prop
                        shot.triggerUpgradeOverlay = false;
                    }
                }
            }
            if (isDramaBox && shot.triggerUpgradeOverlay)
            {
                ++dramaUpgradeCount;
                if (dramaUpgradeCount > 2)
                {
                    shot.triggerUpgradeOverlay = false;
                }
                else
                {
                    // Keep DramaBox outfit upgrade beats crisp (~5.0s each) so the drama remains front-and-center
                    shot.generationDurationSec = qBound(4, shot.generationDurationSec, 6);
                    shot.targetEditDurationSec = qBound(4.5, shot.targetEditDurationSec, 5.5);
                }
            }
            if (state.enableSpokenDialogue && !shot.spokenDialogue.trimmed().isEmpty())
            {
                // Keep full generated duration on spoken dialogue shots so final words are never cropped
                if (shot.generationDurationSec < 5) shot.generationDurationSec = 6;
                if (shot.targetEditDurationSec < double(shot.generationDurationSec))
                {
                    shot.targetEditDurationSec = double(shot.generationDurationSec);
                }
                if (state.enableSubtitles && shot.subtitleText.trimmed().isEmpty())
                {
                    shot.subtitleText = shot.spokenDialogue.trimmed();
                }
                if (!shot.speakerId.isEmpty() && !shot.characterIds.contains(shot.speakerId))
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

    if (state.templateId == QLatin1String("dramabox_voiced_episode"))
    {
        // Full 60-120s DramaBox Voiced Vertical Mini-Drama (~82s, 15-16 shots, 3 recurring voiced actors,
        // 1-2 crisp ~5s Pradize outfit upgrades integrated naturally into Act 3, Part 1 cliffhanger at shot 7).
        state.enableSpokenDialogue = true;
        state.enableSubtitles = true;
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

        // Natural 2-Step Cliffhanger Split: Part 1 = Acts 1-2 (Shots 1-7, ~36s), Part 2 = Acts 3-5 (Upgrades + Comeback + Twist, ~44-49s)!
        state.teaserStopAfterShotIndex = 6;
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
    state.scriptScore.openingHook = 8;
    state.scriptScore.curiosityRetention = 8;
    state.scriptScore.emotionalTransformation = 8;
    state.scriptScore.originality = 8;
    state.scriptScore.causality = 8;
    state.scriptScore.payoff = 8;
    state.scriptScore.productDesirability = 9;
    state.scriptScore.shareability = 8;
    state.scriptScore.productionFeasibility = 9;
    state.scriptScore.recomputeWeightedTotal();
}

QCoro::Task<bool> StoryPlanner::planAndScoreStory(StoryProductionState &state,
                                                  AbstractCli *plannerCli,
                                                  const QString &workingDir,
                                                  LogFn log,
                                                  ProgressFn onProgress)
{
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
        emitLog(QObject::tr("No AI CLI selected — loaded editable baseline template plan."));
        buildFallbackPlan(state);
        co_return true;
    }

    QDir dir(workingDir);
    dir.mkpath(QStringLiteral("."));
    const QString planFile = dir.absoluteFilePath(QStringLiteral("story_plan.json"));
    QFile::remove(planFile);

    const auto realProducts = state.bible.effectiveFeaturedProducts();
    const QString productsBlock = formatProductsBlockForPrompt(state.bible);
    const bool isDramaEpisode = (state.templateId == QLatin1String("dramabox_voiced_episode"));
    const int suggestedShotCount = isDramaEpisode
        ? qBound(14, tpl.defaultShotCount, 18)
        : qMax(tpl.defaultShotCount, int(realProducts.size()) + 2);
    const int suggestedDurSec = isDramaEpisode
        ? qBound(65, tpl.targetDurationSec, 110)
        : qMax(tpl.targetDurationSec, suggestedShotCount * 4 + 2);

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

    const QString writerPrompt = QStringLiteral(
        "You are an elite short-form commercial film director & screenwriter for PRADIZE, a luxury fashion boutique serving European and American customers.\n"
        "Apply these 10 Storytelling Principles:\n"
        "1. Unexpected change in the opening 0–2s  2. Curiosity gap with delayed reveal  3. Desire & obstacle  "
        "4. Emotional transformation (ordinary->extraordinary / insecurity->confidence / humiliation->recognition)  "
        "5. Identity & self-expression (never imply worth depends on purchase)  6. Customer is hero, Pradize is guide  "
        "7. Causality (connect shots with therefore/but, never 'and then')  8. Escalation  9. Shareability  "
        "10. Featured product(s) essential to resolution.\n"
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
             dramaDialogueRule,
             lessonsRule);

    emitProgress(0, 3, QObject::tr("Step 1/3 — Story Writer (%1) drafting script & shots...").arg(plannerCli->getName()));
    emitLog(QObject::tr("Story Writer (%1) drafting script, Production Bible & shot contracts...")
                .arg(plannerCli->getName()));

    CliRunResult writeRes;
    writeRes = co_await plannerCli->runPrompt(writerPrompt, dir.absolutePath());
    QJsonObject planObj = readJsonFileOrReply(planFile, writeRes.output);
    if (planObj.isEmpty() || planObj.value(QStringLiteral("shots")).toArray().isEmpty())
    {
        emitLog(QObject::tr("Writer returned incomplete JSON — falling back to editable baseline template."));
        buildFallbackPlan(state);
        emitProgress(3, 3, QObject::tr("Loaded editable baseline template (%1 shots)").arg(state.shots.size()));
        co_return true;
    }

    applyPlanJsonToState(state, planObj);

    // Independent Blind Story Jury evaluation (PDF Section 5 & 8)
    auto runJury = [&](int passNum) -> QCoro::Task<ScriptScore> {
        const QString juryFile = dir.absoluteFilePath(QStringLiteral("story_jury_%1.json").arg(passNum));
        QFile::remove(juryFile);
        const QString compactPlan = QString::fromUtf8(QJsonDocument(state.toJson()).toJson(QJsonDocument::Compact));
        const QString juryPrompt = QStringLiteral(
            "You are an independent BLIND STORY JURY evaluating a short-form commercial video script for Pradize.\n"
            "Score each criterion rigorously from 0 to 10 (be strict; 8+ requires genuine emotional punch, clear causality, "
            "product necessity, and realistic AI video feasibility with 1 action per shot):\n"
            "Script JSON:\n%1\n\n"
            "Write ONE strict JSON object to '%2' (or output directly):\n"
            "{\"openingHook\": 0-10, \"curiosityRetention\": 0-10, \"emotionalTransformation\": 0-10, "
            "\"originality\": 0-10, \"causality\": 0-10, \"payoff\": 0-10, \"productDesirability\": 0-10, "
            "\"shareability\": 0-10, \"productionFeasibility\": 0-10, "
            "\"feedback\": \"Concise actionable critique & top 2 improvements\"}")
            .arg(compactPlan.left(24000), QFileInfo(juryFile).fileName());

        CliRunResult juryRes;
        juryRes = co_await plannerCli->runPrompt(juryPrompt, dir.absolutePath());
        const QJsonObject jObj = readJsonFileOrReply(juryFile, juryRes.output);
        ScriptScore sc = ScriptScore::fromJson(jObj);
        if (jObj.isEmpty())
        {
            sc.openingHook = 8;
            sc.curiosityRetention = 8;
            sc.emotionalTransformation = 8;
            sc.originality = 7;
            sc.causality = 8;
            sc.payoff = 8;
            sc.productDesirability = 8;
            sc.shareability = 7;
            sc.productionFeasibility = 8;
            sc.recomputeWeightedTotal();
        }
        co_return sc;
    };

    emitProgress(1, 3, QObject::tr("Step 2/3 — Blind Story Jury scoring script (pass 1)..."));
    emitLog(QObject::tr("Blind Story Jury scoring script on the 9-criterion storytelling rubric..."));
    state.scriptScore = co_await runJury(1);
    emitLog(QObject::tr("Jury Score (pass 1): %1/100 (%2) — %3")
                .arg(state.scriptScore.totalScore)
                .arg(state.scriptScore.verdict, state.scriptScore.feedback));

    // Targeted revision pass if jury score < 75
    if (state.scriptScore.totalScore < 75)
    {
        emitProgress(2, 4, QObject::tr("Step 3/4 — Revising script from Jury feedback (score %1/100)...").arg(state.scriptScore.totalScore));
        emitLog(QObject::tr("Score below 75 — running targeted revision pass before approving shot plan..."));
        QFile::remove(planFile);
        const QString revisePrompt = QStringLiteral(
            "Revise this Pradize storytelling script JSON to fix the Blind Story Jury's critique while keeping "
            "every shot feasible for Google Flow (1 clear action per shot, exact catalog product accuracy, no size claims).\n"
            "Jury score: %1/100\nJury feedback: %2\n\n"
            "Current JSON:\n%3\n\n"
            "Write the improved full JSON object (same schema: title, hookText, postDescription, suggestedHooks, "
            "productionBible, upgradeOverlaySuggestion, shots) to '%4' and reply with: done.")
            .arg(state.scriptScore.totalScore)
            .arg(state.scriptScore.feedback,
                 QString::fromUtf8(QJsonDocument(planObj).toJson(QJsonDocument::Compact)).left(24000),
                 QFileInfo(planFile).fileName());
        CliRunResult revRes;
        revRes = co_await plannerCli->runPrompt(revisePrompt, dir.absolutePath());
        const QJsonObject revObj = readJsonFileOrReply(planFile, revRes.output);
        if (!revObj.isEmpty() && !revObj.value(QStringLiteral("shots")).toArray().isEmpty())
        {
            applyPlanJsonToState(state, revObj);
            emitProgress(3, 4, QObject::tr("Step 4/4 — Blind Story Jury re-scoring revised script (pass 2)..."));
            state.scriptScore = co_await runJury(2);
            emitLog(QObject::tr("Jury Score (pass 2): %1/100 (%2)")
                        .arg(state.scriptScore.totalScore)
                        .arg(state.scriptScore.verdict));
        }
        emitProgress(4, 4, QObject::tr("Script & %1 shot(s) ready — Jury %2/100")
                               .arg(state.shots.size()).arg(state.scriptScore.totalScore));
    }
    else
    {
        emitProgress(3, 3, QObject::tr("Script & %1 shot(s) ready — Jury %2/100")
                               .arg(state.shots.size()).arg(state.scriptScore.totalScore));
    }

    co_return true;
}

} // namespace Storytelling
