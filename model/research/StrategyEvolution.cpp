#include "StrategyEvolution.h"
#include "InspirationAdaptationMethod.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <limits>

namespace {

StrategyEvolution::StrategyCard makeSeedCard(
    const QString &id,
    const QString &name,
    const QString &archetype,
    const QString &executionFormat,
    const QString &preferredMediaKind,
    int targetDurationSec,
    const QString &targetCategory,
    const QString &comparisonAxis,
    const QString &beliefTopicId,
    const QString &beliefADirection,
    const QStringList &stepActions,
    const QString &visualDirection,
    const QString &hookTemplate,
    const QString &overlayPolicy,
    const QString &status,
    const QDateTime &nowUtc)
{
    StrategyEvolution::StrategyCard c;
    c.id = id;
    c.name = name;
    c.archetype = archetype;
    c.executionFormat = executionFormat;
    c.preferredMediaKind = preferredMediaKind;
    c.targetDurationSec = targetDurationSec;
    c.targetCategory = targetCategory;
    c.comparisonAxis = comparisonAxis;
    c.beliefTopicId = beliefTopicId;
    c.beliefADirection = beliefADirection;
    c.stepActions = stepActions;
    c.visualDirection = visualDirection;
    c.hookTemplate = hookTemplate;
    c.overlayPolicy = overlayPolicy;
    c.status = status;
    c.origin = QStringLiteral("seed");
    c.createdAtUtc = nowUtc;
    c.updatedAtUtc = nowUtc;
    return c;
}

QList<StrategyEvolution::StrategyCard> defaultSeedCards(const QDateTime &nowUtc)
{
    return {
        // Proven Winner #1 (backed by real @pradize.high.heel Step-2 analytics: 58% women, +28 to +53 follows)
        makeSeedCard(
            QStringLiteral("winter_storefront_heels"),
            QStringLiteral("Winter Street Editorial Heel Styling"),
            QStringLiteral("reference_variant"),
            QStringLiteral("reference_variant"),
            QStringLiteral("video"),
            6,
            QStringLiteral("boots"),
            QStringLiteral("outfit_pairing"),
            QStringLiteral("winter_heels_statement"),
            QString{},
            {},
            QStringLiteral("Sheer black tights + tailored wool winter coat + leather handbag outside a warmly lit luxury boutique street; confident editorial stride showcasing the exact footwear."),
            QStringLiteral("High heels in winter?"),
            QStringLiteral("classic_black_pill"),
            QStringLiteral("proven_winner"),
            nowUtc),
        // Proven Winner #2 (backed by 59%-78% women on "Do you wear kitten heels?" & "Kitten heels could never do this")
        makeSeedCard(
            QStringLiteral("kitten_heels_opposition"),
            QStringLiteral("Belief Opposition: Kitten Heels vs. 10cm+ Stilettos"),
            QStringLiteral("belief_opposition_cut"),
            QStringLiteral("belief_opposition_cut"),
            QStringLiteral("video"),
            6,
            QStringLiteral("all"),
            QStringLiteral("silhouette_choice"),
            QStringLiteral("kitten_vs_stiletto"),
            QStringLiteral("plain low 3cm kitten heels or flat loafers with the same tailored trousers/coat"),
            {},
            QStringLiteral("2-beat A->B contrast in the exact same outfit & daylight setting: Beat 1 (2.5s) shows low kitten heels looking understated; Beat 2 (4s) hard-cuts to our exact tall catalog heels transforming posture and silhouette."),
            QStringLiteral("Kitten heels could never do this"),
            QStringLiteral("classic_black_pill"),
            QStringLiteral("proven_winner"),
            nowUtc),
        // Active Trial #1: Mia Croft / layrs & layrs 5s Inspiring Outfit + Editorial Quote (65% women verified!)
        makeSeedCard(
            QStringLiteral("inspiring_outfit_quote_mia"),
            QStringLiteral("5s Inspiring Quiet-Luxury Outfit + Quote"),
            QStringLiteral("inspiring_outfit_quote"),
            QStringLiteral("inspiring_outfit_quote"),
            QStringLiteral("video"),
            5,
            QStringLiteral("pumps"),
            QStringLiteral("style_debate"),
            QStringLiteral("sharper_silhouette_quote"),
            QString{},
            {},
            QStringLiteral("Full-length quiet-luxury winter outfit (wool coat, structured leather bag, tailored trousers or midi dress, our exact heels) in warm architectural daylight; smooth 5-second loopable stride leaving clean upper-middle space for an editorial serif quote."),
            QStringLiteral("The sharper the silhouette, the more elegant it looks."),
            QStringLiteral("elegance_serif"),
            QStringLiteral("active_trial"),
            nowUtc),
        // Active Trial #2: Kerina Wang Step-by-Step Outfit Upgrade (chained 3-beat video / 4-slide carousel)
        makeSeedCard(
            QStringLiteral("outfit_upgrade_kerina"),
            QStringLiteral("Step-by-Step Outfit Upgrade (Kerina Wang Style)"),
            QStringLiteral("outfit_upgrade_steps"),
            QStringLiteral("outfit_upgrade_steps"),
            QStringLiteral("video"),
            7,
            QStringLiteral("all"),
            QStringLiteral("outfit_pairing"),
            QStringLiteral("step_by_step_base_to_chic"),
            QString{},
            {
                QStringLiteral("Basic everyday base outfit: plain dark straight-leg jeans, simple knit top, and basic flat shoes standing naturally in a bright full-length boutique mirror."),
                QStringLiteral("Add a tailored long charcoal or camel wool coat and structured leather handbag with delicate gold earrings over the exact same jeans and top."),
                QStringLiteral("Swap the plain flat shoes for OUR EXACT CATALOG HEELS/BOOTS — instant elevated quiet-luxury silhouette and confident posture.")
            },
            QStringLiteral("3-step progressive outfit transformation chained from the exact same woman and mirror setting: basic base -> tailored outerwear + handbag -> final animated hero step in our exact catalog footwear."),
            QStringLiteral("3 steps to upgrade a basic jeans outfit"),
            QStringLiteral("classic_black_pill"),
            QStringLiteral("active_trial"),
            nowUtc),
        // Active Trial #3: Educational Outfit AS VIDEO (3-beat 7s video teaching the 3-color winter rule!)
        // Keeps 100% video priority while testing Pillar 3 (Educational Styling) head-to-head against
        // Pillars 1, 2, and 4. (If Carousel format is enabled, selectCardForSlot auto-provides a 4-slide
        // educational_styling_carousel card from the curated 8-topic Fashion Education Bank.)
        makeSeedCard(
            QStringLiteral("edu_3color_formula_video"),
            QStringLiteral("Educational Video: 3-Color Winter Outfit Rule"),
            QStringLiteral("outfit_upgrade_steps"),
            QStringLiteral("outfit_upgrade_steps"),
            QStringLiteral("video"),
            7,
            QStringLiteral("all"),
            QStringLiteral("education_rule"),
            QStringLiteral("edu_3color_winter_rule"),
            QString{},
            {
                QStringLiteral("Rule Step 1 (Neutral Anchor): Monochrome matte black knit + tailored charcoal trousers in a clean daylight boutique hallway with plain flat shoes."),
                QStringLiteral("Rule Step 2 (Layer + Structured Tone): Add a tailored espresso or charcoal wool coat and matching structured leather handbag to lock in the 2-neutral base."),
                QStringLiteral("Rule Step 3 (The Hero 3rd Accent): Complete the 3-color formula by slipping into OUR EXACT CATALOG HEELS/BOOTS — instant luxury texture contrast and elongated silhouette.")
            },
            QStringLiteral("3-beat educational outfit video teaching women the 3-color winter rule (2 matte neutrals + 1 hero texture/heel) chained seamlessly on the exact same woman and setting."),
            QStringLiteral("The 3-color winter outfit rule women save"),
            QStringLiteral("elegance_serif"),
            QStringLiteral("active_trial"),
            nowUtc)
    };
}

} // namespace

QJsonObject StrategyEvolution::StrategyCard::toJson() const
{
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("archetype"), archetype},
        {QStringLiteral("executionFormat"), executionFormat},
        {QStringLiteral("preferredMediaKind"), preferredMediaKind},
        {QStringLiteral("targetDurationSec"), targetDurationSec},
        {QStringLiteral("targetCategory"), targetCategory},
        {QStringLiteral("comparisonAxis"), comparisonAxis},
        {QStringLiteral("beliefTopicId"), beliefTopicId},
        {QStringLiteral("beliefADirection"), beliefADirection},
        {QStringLiteral("stepActions"), QJsonArray::fromStringList(stepActions)},
        {QStringLiteral("visualDirection"), visualDirection},
        {QStringLiteral("hookTemplate"), hookTemplate},
        {QStringLiteral("overlayPolicy"), overlayPolicy},
        {QStringLiteral("allowAllProductTypes"), allowAllProductTypes},
        {QStringLiteral("productSelectionMode"), productSelectionMode},
        {QStringLiteral("requiredProductCount"), requiredProductCount},
        {QStringLiteral("status"), status},
        {QStringLiteral("origin"), origin},
        {QStringLiteral("parentCardId"), parentCardId},
        {QStringLiteral("measuredPosts"), measuredPosts},
        {QStringLiteral("winCount"), winCount},
        {QStringLiteral("medianScore"), medianScore},
        {QStringLiteral("avgSaveRatePct"), avgSaveRatePct},
        {QStringLiteral("totalFollows"), totalFollows},
        {QStringLiteral("avgFemalePercent"), avgFemalePercent},
        {QStringLiteral("avgFullWatchPercent"), avgFullWatchPercent},
        {QStringLiteral("createdAt"), createdAtUtc.isValid() ? createdAtUtc.toUTC().toString(Qt::ISODate) : QString{}},
        {QStringLiteral("updatedAt"), updatedAtUtc.isValid() ? updatedAtUtc.toUTC().toString(Qt::ISODate) : QString{}},
        {QStringLiteral("statusReason"), statusReason}
    };
}

StrategyEvolution::StrategyCard StrategyEvolution::StrategyCard::fromJson(const QJsonObject &obj)
{
    StrategyCard c;
    c.id = obj.value(QStringLiteral("id")).toString().trimmed();
    c.name = obj.value(QStringLiteral("name")).toString().trimmed();
    c.archetype = obj.value(QStringLiteral("archetype")).toString(QStringLiteral("reference_variant")).trimmed();
    c.executionFormat = obj.value(QStringLiteral("executionFormat")).toString(c.archetype).trimmed();
    c.preferredMediaKind = obj.value(QStringLiteral("preferredMediaKind")).toString(
        (c.executionFormat == QLatin1String("educational_styling_carousel")
         || c.executionFormat == QLatin1String("multi_product_same_outfit_swap")
         || c.executionFormat == QLatin1String("multi_product_occasion_lineup")
         || c.executionFormat == QLatin1String("multi_product_2slide_battle")
         || c.executionFormat == QLatin1String("single_product_4_outfits_carousel"))
            ? QStringLiteral("carousel")
            : ((c.executionFormat == QLatin1String("single_image_women_quote_reel")
                || c.executionFormat == QLatin1String("single_image_4pair_grid_reel"))
                   ? QStringLiteral("image")
                   : QStringLiteral("video"))).trimmed();
    c.targetDurationSec = obj.value(QStringLiteral("targetDurationSec")).toInt(
        c.executionFormat == QLatin1String("inspiring_outfit_quote")
            ? 5
            : (c.executionFormat == QLatin1String("walking_outfit_upgrade")
                   ? 7
                   : (c.executionFormat == QLatin1String("multi_camera_views_10") ? 8 : 6)));
    c.targetCategory = obj.value(QStringLiteral("targetCategory")).toString(QStringLiteral("all")).trimmed();
    c.comparisonAxis = obj.value(QStringLiteral("comparisonAxis")).toString(QStringLiteral("style_debate")).trimmed();
    c.beliefTopicId = obj.value(QStringLiteral("beliefTopicId")).toString().trimmed();
    c.beliefADirection = obj.value(QStringLiteral("beliefADirection")).toString().trimmed();
    for (const QJsonValue &sv : obj.value(QStringLiteral("stepActions")).toArray())
    {
        const QString s = sv.toString().trimmed();
        if (!s.isEmpty()) c.stepActions << s;
    }
    c.visualDirection = obj.value(QStringLiteral("visualDirection")).toString().trimmed();
    c.hookTemplate = obj.value(QStringLiteral("hookTemplate")).toString().trimmed();
    c.overlayPolicy = obj.value(QStringLiteral("overlayPolicy")).toString(QStringLiteral("auto")).trimmed();
    c.allowAllProductTypes = obj.value(QStringLiteral("allowAllProductTypes")).toBool(
        c.executionFormat == QLatin1String("walking_gaming_product_tags")
        || c.executionFormat == QLatin1String("woman_talk_career_outfits")
        || c.executionFormat == QLatin1String("high_status_man_gaming_glowup"));
    c.productSelectionMode = obj.value(QStringLiteral("productSelectionMode")).toString(
        (c.executionFormat == QLatin1String("winner_grid_2x2")
         || c.executionFormat == QLatin1String("winner_hybrid_remix"))
            ? QStringLiteral("winner_reuse")
            : ((c.executionFormat == QLatin1String("ten_products_10s_photo")
                || c.executionFormat == QLatin1String("ten_products_10s_ai")
                || c.executionFormat == QLatin1String("two_women_sisterhood_quotes"))
                   ? QStringLiteral("mcp_same_type_group")
                   : (c.allowAllProductTypes ? QStringLiteral("mcp_outfit_set") : QStringLiteral("inherit")))).trimmed();
    c.requiredProductCount = obj.value(QStringLiteral("requiredProductCount")).toInt(
        (c.executionFormat == QLatin1String("ten_products_10s_photo")
         || c.executionFormat == QLatin1String("ten_products_10s_ai"))
            ? 10
            : (c.executionFormat == QLatin1String("woman_talk_career_outfits")
                   ? 5
                   : (c.executionFormat == QLatin1String("walking_gaming_product_tags")
                          ? 4
                          : (c.executionFormat == QLatin1String("two_women_sisterhood_quotes")
                                 ? 2
                                 : (c.executionFormat == QLatin1String("winner_grid_2x2") ? 0 : 1)))));
    c.status = obj.value(QStringLiteral("status")).toString(QStringLiteral("active_trial")).trimmed();
    c.origin = obj.value(QStringLiteral("origin")).toString(QStringLiteral("seed")).trimmed();
    c.parentCardId = obj.value(QStringLiteral("parentCardId")).toString().trimmed();
    c.measuredPosts = obj.value(QStringLiteral("measuredPosts")).toInt(0);
    c.winCount = obj.value(QStringLiteral("winCount")).toInt(0);
    c.medianScore = obj.value(QStringLiteral("medianScore")).toDouble(0.0);
    c.avgSaveRatePct = obj.value(QStringLiteral("avgSaveRatePct")).toDouble(0.0);
    c.totalFollows = obj.value(QStringLiteral("totalFollows")).toInteger(0);
    c.avgFemalePercent = obj.value(QStringLiteral("avgFemalePercent")).toDouble(-1.0);
    c.avgFullWatchPercent = obj.value(QStringLiteral("avgFullWatchPercent")).toDouble(-1.0);
    c.createdAtUtc = QDateTime::fromString(obj.value(QStringLiteral("createdAt")).toString(), Qt::ISODate).toUTC();
    c.updatedAtUtc = QDateTime::fromString(obj.value(QStringLiteral("updatedAt")).toString(), Qt::ISODate).toUTC();
    c.statusReason = obj.value(QStringLiteral("statusReason")).toString().trimmed();
    return c;
}

QJsonObject StrategyEvolution::EvolutionState::toJson() const
{
    QJsonArray arr;
    for (const auto &c : cards)
    {
        arr.append(c.toJson());
    }
    return QJsonObject{
        {QStringLiteral("schemaVersion"), schemaVersion},
        {QStringLiteral("maxConcurrentTrials"), maxConcurrentTrials},
        {QStringLiteral("nextReplacementMode"), nextReplacementMode},
        {QStringLiteral("updatedAt"), updatedAtUtc.isValid() ? updatedAtUtc.toUTC().toString(Qt::ISODate) : QString{}},
        {QStringLiteral("cards"), arr}
    };
}

StrategyEvolution::EvolutionState StrategyEvolution::EvolutionState::fromJson(const QJsonObject &obj)
{
    EvolutionState st;
    st.schemaVersion = obj.value(QStringLiteral("schemaVersion")).toInt(1);
    st.maxConcurrentTrials = qBound(1, obj.value(QStringLiteral("maxConcurrentTrials")).toInt(3), 24);
    const QString mode = obj.value(QStringLiteral("nextReplacementMode")).toString().trimmed();
    st.nextReplacementMode = (mode == QLatin1String("explore_new"))
        ? QStringLiteral("explore_new")
        : QStringLiteral("improve_winner");
    st.updatedAtUtc = QDateTime::fromString(obj.value(QStringLiteral("updatedAt")).toString(), Qt::ISODate).toUTC();
    for (const QJsonValue &v : obj.value(QStringLiteral("cards")).toArray())
    {
        StrategyCard c = StrategyCard::fromJson(v.toObject());
        if (!c.id.isEmpty())
        {
            st.cards.append(c);
        }
    }
    return st;
}

QString StrategyEvolution::filePathForWorkspace(const QString &workingDir)
{
    return QDir{workingDir}.filePath(QStringLiteral("strategies.json"));
}

StrategyEvolution::EvolutionState StrategyEvolution::loadOrSeed(const QString &workingDir)
{
    const QString path = filePathForWorkspace(workingDir);
    QFile f{path};
    if (f.open(QIODevice::ReadOnly))
    {
        const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        EvolutionState st = EvolutionState::fromJson(root);
        if (!st.cards.isEmpty())
        {
            // Clean auto-migration: if an unmeasured v1 seed file exists, upgrade to v2
            // (calibrated from real TikTok Studio female-audience data + executable Round 2 formats).
            bool anyMeasured = false;
            for (const auto &c : st.cards)
            {
                if (c.measuredPosts > 0 || c.origin != QLatin1String("seed"))
                {
                    anyMeasured = true;
                    break;
                }
            }
            if (st.schemaVersion < 2 && !anyMeasured)
            {
                EvolutionState migrated;
                const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
                migrated.schemaVersion = 2;
                migrated.updatedAtUtc = nowUtc;
                migrated.cards = defaultSeedCards(nowUtc);
                return migrated;
            }
            return st;
        }
    }
    EvolutionState seeded;
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    seeded.schemaVersion = 2;
    seeded.updatedAtUtc = nowUtc;
    seeded.cards = defaultSeedCards(nowUtc);
    return seeded;
}

int StrategyEvolution::registerAdvancedTrialCards(const QString &workingDir)
{
    if (workingDir.trimmed().isEmpty())
    {
        return 0;
    }
    EvolutionState st = loadOrSeed(workingDir);
    QSet<QString> have;
    for (const auto &c : st.cards)
    {
        have.insert(c.id);
    }
    int added = 0;
    for (const auto &adv : advancedTrialCards())
    {
        if (!have.contains(adv.id))
        {
            st.cards.append(adv);
            have.insert(adv.id);
            ++added;
        }
    }
    if (added > 0)
    {
        st.maxConcurrentTrials = qMax(st.maxConcurrentTrials, 12);
        save(workingDir, st);
    }
    return added;
}

bool StrategyEvolution::save(const QString &workingDir, const EvolutionState &state)
{
    if (workingDir.trimmed().isEmpty())
    {
        return false;
    }
    EvolutionState copy = state;
    copy.updatedAtUtc = QDateTime::currentDateTimeUtc();
    QSaveFile sf{filePathForWorkspace(workingDir)};
    if (!sf.open(QIODevice::WriteOnly))
    {
        return false;
    }
    sf.write(QJsonDocument{copy.toJson()}.toJson(QJsonDocument::Indented));
    return sf.commit();
}

QList<StrategyEvolution::EducationTopic> StrategyEvolution::educationTopicBank(const QString &productCategory)
{
    static const QList<EducationTopic> kAllTopics = {
        {
            QStringLiteral("edu_3color_winter_rule"),
            QStringLiteral("The 3-Color Winter Outfit Formula"),
            QStringLiteral("all"),
            QStringLiteral("The 3-color winter outfit rule women save"),
            QStringLiteral("Show how anchoring an outfit to 2 neutrals (charcoal/espresso coat + black tights/trousers) plus 1 statement texture/heel creates effortless quiet luxury."),
            {
                QStringLiteral("The 3-color winter outfit rule"),
                QStringLiteral("2 timeless neutrals + 1 hero texture"),
                QStringLiteral("Match bag hardware to your heel tone"),
                QStringLiteral("Save this formula for winter styling")
            }
        },
        {
            QStringLiteral("edu_coat_boot_proportion"),
            QStringLiteral("Coat Hem vs. Boot Shaft Proportion Rule"),
            QStringLiteral("boots"),
            QStringLiteral("Why coat hem vs. boot height changes everything"),
            QStringLiteral("Contrast awkward mid-calf gaps against clean continuous lines where a midi wool coat glides over tall heeled boots with sheer tights."),
            {
                QStringLiteral("The coat + boot proportion rule"),
                QStringLiteral("Avoid cutting the leg at mid-calf"),
                QStringLiteral("Let the coat hem skim the boot shaft"),
                QStringLiteral("Instant elongated winter silhouette")
            }
        },
        {
            QStringLiteral("edu_pointed_toe_elongation"),
            QStringLiteral("How Pointed Toes Elongate Wide-Leg Trousers"),
            QStringLiteral("pumps"),
            QStringLiteral("Why pointed pumps transform wide-leg trousers"),
            QStringLiteral("Show tailored full-length trousers with a crisp pointed toe peeking out cleanly vs bulky rounded shoes that shorten the leg line."),
            {
                QStringLiteral("Wide-leg trousers need this toe shape"),
                QStringLiteral("Pointed toes extend your vertical line"),
                QStringLiteral("Keep the trouser hem 1cm off the floor"),
                QStringLiteral("Save for your next office-to-dinner look")
            }
        },
        {
            QStringLiteral("edu_tights_texture_contrast"),
            QStringLiteral("Texture Contrast: Matte Wool + Glossy Patent"),
            QStringLiteral("all"),
            QStringLiteral("How to make all-black outfits look expensive"),
            QStringLiteral("Demonstrate mixing matte wool coat + sheer black tights + glossy patent or croc-textured heels so an all-black look reads luxury instead of flat."),
            {
                QStringLiteral("How to make all-black look expensive"),
                QStringLiteral("Never wear 1 flat texture head-to-toe"),
                QStringLiteral("Pair matte wool + sheer tights + patent"),
                QStringLiteral("Texture contrast does all the work")
            }
        },
        {
            QStringLiteral("edu_statement_print_neutral_anchor"),
            QStringLiteral("How to Style Leopard / Cheetah Heels Without Overdoing It"),
            QStringLiteral("pumps"),
            QStringLiteral("How to wear cheetah heels the chic way"),
            QStringLiteral("Treat animal print as a neutral: pair cheetah stilettos with all-black knitwear, trench coat, and minimal gold jewelry."),
            {
                QStringLiteral("Treat cheetah heels like a neutral"),
                QStringLiteral("Keep coat + knitwear clean & solid"),
                QStringLiteral("Echo warm tones with gold jewelry"),
                QStringLiteral("Save this effortless winter pairing")
            }
        },
        {
            QStringLiteral("edu_one_heel_three_outfits"),
            QStringLiteral("1 Pair of Heels, 3 Capsule Outfits"),
            QStringLiteral("all"),
            QStringLiteral("One winter heel, three effortless outfits"),
            QStringLiteral("Show the exact same catalog footwear styled 3 wearable ways: dark jeans + knit, tailored office trousers + coat, and evening midi dress."),
            {
                QStringLiteral("1 hero pair, 3 wearable outfits"),
                QStringLiteral("Look 1: Straight jeans + cashmere knit"),
                QStringLiteral("Look 2: Tailored trousers + wool coat"),
                QStringLiteral("Look 3: Evening midi dress + clutch")
            }
        },
        {
            QStringLiteral("edu_heel_height_silhouette"),
            QStringLiteral("Kitten Heels vs. 10cm+ Stilettos: Silhouette Guide"),
            QStringLiteral("pumps"),
            QStringLiteral("Kitten heels vs. 10cm: which flatters more?"),
            QStringLiteral("Compare how heel pitch changes posture, ankle line, and dress drape so women can pick the right height for each silhouette."),
            {
                QStringLiteral("Kitten heels vs. 10cm stilettos"),
                QStringLiteral("Low pitch = relaxed cropped trousers"),
                QStringLiteral("High pitch = dramatic midi & coat drape"),
                QStringLiteral("Which silhouette do you reach for?")
            }
        },
        {
            QStringLiteral("edu_outsole_detail_luxury"),
            QStringLiteral("Small Details That Make Heels Look Designer"),
            QStringLiteral("all"),
            QStringLiteral("3 details that make heels look luxury"),
            QStringLiteral("Highlight sleek silhouette, clean heel pitch, crisp outsole contrast, and polished material finish paired with structured outerwear."),
            {
                QStringLiteral("3 details that make heels look luxury"),
                QStringLiteral("1. Clean arch & razor-sharp silhouette"),
                QStringLiteral("2. Structured material (patent or croc)"),
                QStringLiteral("3. Balanced with tailored outerwear")
            }
        }
    };

    if (productCategory.trimmed().isEmpty() || productCategory == QLatin1String("all"))
    {
        return kAllTopics;
    }
    QList<EducationTopic> filtered;
    for (const auto &t : kAllTopics)
    {
        if (t.targetCategory == productCategory || t.targetCategory == QLatin1String("all"))
        {
            filtered.append(t);
        }
    }
    return filtered.isEmpty() ? kAllTopics : filtered;
}

StrategyEvolution::EducationTopic StrategyEvolution::pickEducationTopic(
    const QString &productCategory, int slotSeed)
{
    const auto topics = educationTopicBank(productCategory);
    if (topics.isEmpty())
    {
        return {};
    }
    const int idx = qAbs(slotSeed) % topics.size();
    return topics.at(idx);
}

QStringList StrategyEvolution::womenQuoteBank()
{
    static const QStringList kQuotes = {
        QStringLiteral("The sharper the silhouette, the more elegant it looks."),
        QStringLiteral("The right heels don't change who you are—they remind you."),
        QStringLiteral("Dress for the woman you're becoming, not the one playing small."),
        QStringLiteral("Quiet luxury is walking in like you already belong in the room."),
        QStringLiteral("Nothing shifts a woman's posture—or her standards—like great heels."),
        QStringLiteral("Elegance isn't loud; it's the sound of heels on marble."),
        QStringLiteral("Never wait for a special occasion to wear your favorite heels."),
        QStringLiteral("A sharper heel turns an ordinary Tuesday into a statement."),
        QStringLiteral("Life is too short to save your best heels for someday."),
        QStringLiteral("Confidence starts the second your heels hit the floor.")
    };
    return kQuotes;
}

QStringList StrategyEvolution::sisterhoodQuoteBank()
{
    static const QStringList kSisterhoodQuotes = {
        QStringLiteral("Real sisterhood is adjusting her crown—and lending her your best heels."),
        QStringLiteral("Surround yourself with women who clap louder when you walk in taller."),
        QStringLiteral("Two women, zero competition, effortless standards."),
        QStringLiteral("Best friends don't let best friends settle for boring shoes."),
        QStringLiteral("Send this to the friend who always makes you dress 10x better."),
        QStringLiteral("When your best friend upgrades her standards, you both walk taller."),
        QStringLiteral("Sisterhood means fixing her coat, hyping her outfit, and owning the room together."),
        QStringLiteral("Find a friend who matches your ambition—and your heels.")
    };
    return kSisterhoodQuotes;
}

QStringList StrategyEvolution::delayedRevealQuoteBank()
{
    static const QStringList kDelayedRevealQuotes = {
        QStringLiteral("This is how you dress to attract a great man."),
        QStringLiteral("Great men notice quiet elegance before you say a word."),
        QStringLiteral("This is the elegance that elevates who walks beside you."),
        QStringLiteral("Raise your standards—and watch who steps beside you."),
        QStringLiteral("A great man matches a woman who never shrinks her style."),
        QStringLiteral("How you dress tells the right man your standards."),
        QStringLiteral("Quiet luxury, sharp heels, and a man who meets your level."),
        QStringLiteral("Dress like the prize—attract a man who knows your worth.")
    };
    return kDelayedRevealQuotes;
}

QList<QPair<QString, QString>> StrategyEvolution::highStatusCareerBank()
{
    static const QList<QPair<QString, QString>> kCareers = {
        {QStringLiteral("CEO"),
         QStringLiteral("Sculpted tailored charcoal or ivory power blazer dress, structured luxury leather tote, minimalist gold watch, and exact Pradize heels.")},
        {QStringLiteral("Corporate Lawyer"),
         QStringLiteral("Sharp midnight-navy double-breasted tailored pantsuit over crisp silk blouse, sleek leather folio, and exact Pradize pointed pumps.")},
        {QStringLiteral("AI Engineer"),
         QStringLiteral("Minimalist quiet-luxury black cashmere turtleneck, tailored architectural wool coat, sleek trousers, and exact Pradize heels.")},
        {QStringLiteral("VP of Marketing"),
         QStringLiteral("Belted warm camel wool coat draped over a chic monochrome midi dress with structured designer handbag and exact Pradize heels.")},
        {QStringLiteral("Chief People Officer"),
         QStringLiteral("Refined warm taupe cashmere knit paired with a tailored high-waisted midi skirt, pearl-gold accents, and exact Pradize heels.")},
        {QStringLiteral("Architect"),
         QStringLiteral("Sculptural all-black monochrome wool coat, razor-sharp wide-leg tailored trousers, sleek structured bag, and exact Pradize heels.")},
        {QStringLiteral("Creative Director"),
         QStringLiteral("Editorial belted oversized blazer, lustrous satin midi skirt, bold sculptural gold earrings, and exact Pradize statement heels.")},
        {QStringLiteral("Founder"),
         QStringLiteral("Timeless tailored bouclé two-piece skirt set with structured top-handle leather bag and exact Pradize heels.")},
        {QStringLiteral("Investment Banker"),
         QStringLiteral("Tailored obsidian pencil midi dress with long tailored wool coat over shoulders and exact Pradize stiletto pumps.")}
    };
    return kCareers;
}

QList<StrategyEvolution::StrategyCard> StrategyEvolution::advancedTrialCards()
{
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    auto makeAdv = [&](const QString &id,
                       const QString &name,
                       const QString &execFmt,
                       int durSec,
                       const QString &axis,
                       const QString &topicId,
                       const QStringList &steps,
                       const QString &visDir,
                       const QString &hook,
                       const QString &overlayPol,
                       bool allowAllTypes,
                       const QString &prodMode,
                       int reqCount) {
        StrategyCard c = makeSeedCard(
            id, name, execFmt, execFmt, QStringLiteral("video"), durSec,
            QStringLiteral("all"), axis, topicId, QString{}, steps,
            visDir, hook, overlayPol, QStringLiteral("active_trial"), nowUtc);
        c.origin = QStringLiteral("seed_v3");
        c.allowAllProductTypes = allowAllTypes;
        c.productSelectionMode = prodMode;
        c.requiredProductCount = reqCount;
        return c;
    };

    return {
        // 1A. 10 Pradize Products in 10s — Fast Photo/Worn Beats (Zero Video-AI Quota)
        makeAdv(
            QStringLiteral("ten_products_10s_photo_beats"),
            QStringLiteral("10s Rapid Showcase: 10 Pradize Products (Photo Beats + pradize.com)"),
            QStringLiteral("ten_products_10s_photo"),
            10,
            QStringLiteral("product_discovery"),
            QStringLiteral("ten_products_10s_photo"),
            {},
            QStringLiteral("Exact 10.0s rapid showcase displaying 10 distinct Pradize catalog models (1.0s punch-zoom beat each) with pinned 'pradize.com' header and 2-word item tags."),
            QStringLiteral("10 Pradize heels in 10 seconds — which # is yours?"),
            QStringLiteral("brand_top"),
            false,
            QStringLiteral("mcp_same_type_group"),
            10),
        // 1B. 10 Pradize Products in 10s — AI-Animated Beats
        makeAdv(
            QStringLiteral("ten_products_10s_ai_beats"),
            QStringLiteral("10s Rapid Showcase: 10 Pradize Products (AI-Animated Beats + pradize.com)"),
            QStringLiteral("ten_products_10s_ai"),
            10,
            QStringLiteral("product_discovery"),
            QStringLiteral("ten_products_10s_ai"),
            {},
            QStringLiteral("Exact 10.0s AI-animated rapid showcase featuring 10 distinct Pradize catalog products (1.0s live motion cut per model) with pinned 'pradize.com' header and 2-word item tags."),
            QStringLiteral("10 Pradize pairs in 10s — pause on your favorite"),
            QStringLiteral("brand_top"),
            false,
            QStringLiteral("mcp_same_type_group"),
            10),
        // 2. High-Status Handsome Man (2s) -> Woman Arrives at His Side Wearing Pradize
        makeAdv(
            QStringLiteral("high_status_man_delayed_reveal"),
            QStringLiteral("High-Status Man Opener → Woman Enters at 2s in Pradize"),
            QStringLiteral("high_status_man_delayed_reveal"),
            8,
            QStringLiteral("aspirational_couple"),
            QStringLiteral("high_status_delayed_reveal"),
            {
                QStringLiteral("Opening 2.0s: Handsome high-status man in a tailored charcoal wool coat standing/walking alone in a luxury light-colored marble hotel lobby — zero woman in frame yet."),
                QStringLiteral("Reveal (2.0s–8.0s): Elegant woman enters seamlessly at his side wearing OUR EXACT PRADIZE PRODUCT; camera glides to showcase her heels and the high-status couple walking together.")
            },
            QStringLiteral("2-beat delayed reveal: 2.0s text-free solo handsome high-status man hook (filters out men), followed at t=2.0s by a radiant woman arriving at his side in exact Pradize footwear + fading in an aspirational women's quote."),
            QStringLiteral("This is how you dress to attract a great man."),
            QStringLiteral("delayed_quote"),
            false,
            QStringLiteral("inherit"),
            1),
        // 3. High-Status Man (2 views) -> Underdressed Woman Arrives -> Surprise -> Gaming pradize.com Glow-Up
        makeAdv(
            QStringLiteral("high_status_man_gaming_glowup"),
            QStringLiteral("High-Status Man (2 Views) → Underdressed Arrival → pradize.com Gaming Glow-Up"),
            QStringLiteral("high_status_man_gaming_glowup"),
            9,
            QStringLiteral("gaming_transformation"),
            QStringLiteral("high_status_gaming_glowup"),
            {
                QStringLiteral("Beat 1 (2.0s, 2 camera views): Handsome high-status man in a tailored suit/coat waiting at a luxury marble hotel entrance, shown across 2 sharp cinematic camera angles."),
                QStringLiteral("Beat 2 (2.0s): Woman walks up visibly underdressed and overly casual (oversized baggy hoodie, worn sweatpants, messy bun, plain flat sneakers); the man pauses in unmistakable polite surprise."),
                QStringLiteral("Beat 3 (5.0s, Gaming Glow-Up): Instant pradize.com gaming RPG level-up flash transforms her into a radiant top model wearing a tailored Pradize outfit and exact Pradize heels; the high-status couple smiles and strides off together.")
            },
            QStringLiteral("3-beat cinematic gaming transformation: 2-angle handsome high-status man -> underdressed casual arrival & surprise pause -> pradize.com RPG glow-up overlay + SFX into top-model couture & heels."),
            QStringLiteral("Watch what happens after the pradize.com upgrade"),
            QStringLiteral("gaming_rpg"),
            true,
            QStringLiteral("mcp_outfit_set"),
            1),
        // 4. Two Women Trying Outfits / Walking Together + Sisterhood Quotes
        makeAdv(
            QStringLiteral("two_women_sisterhood_quotes"),
            QStringLiteral("2 Women Together + Sisterhood Quote"),
            QStringLiteral("two_women_sisterhood_quotes"),
            6,
            QStringLiteral("women_sisterhood"),
            QStringLiteral("sisterhood_quotes"),
            {},
            QStringLiteral("Two confident, stylish women (best friends / sisterhood energy) walking and laughing together in a bright luxury hotel lobby or upscale avenue, wearing 2 complementary exact Pradize pairs with clean upper space for a relatable sisterhood quote."),
            QStringLiteral("Real sisterhood is adjusting her crown—and lending her your best heels."),
            QStringLiteral("elegance_serif"),
            false,
            QStringLiteral("mcp_same_type_group"),
            2),
        // 5. Woman Walking in Pradize Outfits/Heels + Gaming 2-Word Product Tag Every 2s
        makeAdv(
            QStringLiteral("walking_gaming_product_tags"),
            QStringLiteral("Walking Outfits + 2-Word Gaming Product Tags (2s / Outfit)"),
            QStringLiteral("walking_gaming_product_tags"),
            8,
            QStringLiteral("gaming_product_showcase"),
            QStringLiteral("walking_2word_gaming_tags"),
            {
                QStringLiteral("Beat 1 (0-2s): Woman walking confidently forward in Outfit #1 + Pradize footwear."),
                QStringLiteral("Beat 2 (2-4s): Seamless mid-stride cut to Outfit #2 + Pradize footwear."),
                QStringLiteral("Beat 3 (4-6s): Seamless mid-stride cut to Outfit #3 + Pradize footwear."),
                QStringLiteral("Beat 4 (6-8s): Seamless mid-stride cut to Outfit #4 + Pradize footwear.")
            },
            QStringLiteral("4 concatenated 2.0s walking clips (8.0s total) showcasing real Pradize outfits/heels with a sleek gaming HUD popping up a 2-word product tag (e.g. 'Frida Boots', 'Évelyne Dress') + unlock chime every 2.0s."),
            QStringLiteral("Which Pradize item are you equipping first?"),
            QStringLiteral("gaming_tag"),
            true,
            QStringLiteral("mcp_outfit_set"),
            4),
        // 6. Woman Talking/Presenting + pradize.com Title + High-Status Job Title Every 2s
        makeAdv(
            QStringLiteral("woman_talk_career_outfits"),
            QStringLiteral("High-Status Career Outfits: pradize.com + Job Title Every 2s"),
            QStringLiteral("woman_talk_career_outfits"),
            10,
            QStringLiteral("women_career_status"),
            QStringLiteral("career_outfits_2s"),
            {
                QStringLiteral("CEO"),
                QStringLiteral("Corporate Lawyer"),
                QStringLiteral("AI Engineer"),
                QStringLiteral("VP of Marketing"),
                QStringLiteral("Chief People Officer")
            },
            QStringLiteral("5 concatenated 2.0s clips (10.0s total) of an expressive woman talking/presenting confidently while her Pradize outfit + heels transform every 2.0s under a pinned 'pradize.com' title and bold high-status career title."),
            QStringLiteral("Dress for the title you're claiming — which career look wins?"),
            QStringLiteral("brand_top"),
            true,
            QStringLiteral("mcp_outfit_set"),
            5),
        // 7A. Winner Video Reuse #1 — 4 Close Successful Videos in a 2x2 Grid (Zero Video-AI Quota)
        makeAdv(
            QStringLiteral("winner_grid_2x2"),
            QStringLiteral("Winner Reuse: 4 Close Top Videos in 2×2 Grid (>=55% Women, >=650 Views)"),
            QStringLiteral("winner_grid_2x2"),
            7,
            QStringLiteral("winner_reuse"),
            QStringLiteral("winner_quad_grid_2x2"),
            {},
            QStringLiteral("Synchronized 2x2 vertical grid playing 4 proven close winning videos (>=55% women, >=650 views) simultaneously with luxury 1-4 quadrant badges, 'pradize.com' header, and save-worthy poll hook."),
            QStringLiteral("Which look wins: 1, 2, 3 or 4?"),
            QStringLiteral("quadrant_grid"),
            false,
            QStringLiteral("winner_reuse"),
            0),
        // 7B. Winner Video Reuse #2 — Merge Winning Segment + Regenerate Fresh Part
        makeAdv(
            QStringLiteral("winner_hybrid_remix"),
            QStringLiteral("Winner Reuse: Hybrid Remix (Keep Winning Cut + Regenerate Fresh Part)"),
            QStringLiteral("winner_hybrid_remix"),
            7,
            QStringLiteral("winner_reuse"),
            QStringLiteral("winner_hybrid_remix"),
            {},
            QStringLiteral("Slices the highest-impact segment from a proven winning video (>=55% women, >=650 views) and seamlessly merges it with a freshly regenerated opening hook or fresh Pradize payoff segment."),
            QStringLiteral("Quiet luxury is walking in like you already belong in the room."),
            QStringLiteral("classic_black_pill"),
            false,
            QStringLiteral("winner_reuse"),
            1)
    };
}

QList<StrategyEvolution::StrategyCard> StrategyEvolution::carouselStarterCards()
{
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    return {
        makeSeedCard(
            QStringLiteral("multi_product_same_outfit_swap"),
            QStringLiteral("Carousel: Same Outfit, 4 Close Heels — Which Wins?"),
            QStringLiteral("multi_product_same_outfit_swap"),
            QStringLiteral("multi_product_same_outfit_swap"),
            QStringLiteral("carousel"),
            0,
            QStringLiteral("all"),
            QStringLiteral("silhouette_choice"),
            QStringLiteral("same_outfit_4_heels_swap"),
            QString{},
            {
                QStringLiteral("#1 — Classic anchor silhouette in our locked quiet-luxury outfit."),
                QStringLiteral("#2 — Same woman, same outfit, swapped to close companion pair #2."),
                QStringLiteral("#3 — Same woman, same outfit, swapped to close companion pair #3."),
                QStringLiteral("#4 — Same woman, same outfit, swapped to close companion pair #4. Comment 1-4!")
            },
            QStringLiteral("4-slide anchor-chained carousel: Slide 1 establishes ONE full-length quiet-luxury outfit in a top-3 winning background; Slides 2-4 keep the exact same woman, outfit & room while swapping ONLY the heels across 4 close catalog pairs."),
            QStringLiteral("Same outfit, 4 heels — which pair wins?"),
            QStringLiteral("elegance_serif"),
            QStringLiteral("active_trial"),
            nowUtc),
        makeSeedCard(
            QStringLiteral("multi_product_occasion_lineup"),
            QStringLiteral("Carousel: 4 Close Heels for 4 Winter Looks"),
            QStringLiteral("multi_product_occasion_lineup"),
            QStringLiteral("multi_product_occasion_lineup"),
            QStringLiteral("carousel"),
            0,
            QStringLiteral("all"),
            QStringLiteral("outfit_pairing"),
            QStringLiteral("4_heels_4_looks_lineup"),
            QString{},
            {
                QStringLiteral("Look #1 (Daytime Editorial): Warm cashmere knit, tailored wool coat worn open, and structured leather bag striding across a bright upscale city avenue."),
                QStringLiteral("Look #2 (Chic Gallery / Café): Monochrome ivory-and-camel tailored look photographed three-quarter-to-floor inside a sunlit modern gallery."),
                QStringLiteral("Look #3 (Cocktail & Candlelit Dinner): Sleek black slit midi dress with delicate gold jewelry seated gracefully in a warm modern hotel lounge."),
                QStringLiteral("Look #4 (Late-Night Luxury Lobby): Statement belted coat or evening dress striding confidently across a marble light-colored luxury hotel lobby.")
            },
            QStringLiteral("4-slide multi-product carousel pairing 4 closely related catalog heels across 4 visibly distinct outfits, poses, and upscale settings so every swipe feels fresh and saveable."),
            QStringLiteral("4 heels, 4 winter looks — save your #1"),
            QStringLiteral("classic_black_pill"),
            QStringLiteral("active_trial"),
            nowUtc),
        makeSeedCard(
            QStringLiteral("multi_product_2slide_battle"),
            QStringLiteral("2-Slide Carousel: Pair #1 or Pair #2? (This or That)"),
            QStringLiteral("multi_product_2slide_battle"),
            QStringLiteral("multi_product_2slide_battle"),
            QStringLiteral("carousel"),
            0,
            QStringLiteral("all"),
            QStringLiteral("style_debate"),
            QStringLiteral("2slide_pair_battle"),
            QString{},
            {
                QStringLiteral("Pair #1: Full-length confident stride in a tailored quiet-luxury outfit inside a luxury light-colored hotel lobby showcasing Product #1."),
                QStringLiteral("Pair #2: Contrasting full-length evening-editorial look in a warm modern architectural setting showcasing close companion Product #2 — comment 1 or 2!")
            },
            QStringLiteral("Fast, high-contrast 2-slide TikTok Photo poll pitting 2 closely related catalog heels head-to-head to spark instant 1-vs-2 comments."),
            QStringLiteral("Be honest: Pair #1 or Pair #2?"),
            QStringLiteral("classic_black_pill"),
            QStringLiteral("active_trial"),
            nowUtc),
        makeSeedCard(
            QStringLiteral("single_product_4_outfits_carousel"),
            QStringLiteral("Carousel: 1 Pair of Heels, 4 Distinct Outfits"),
            QStringLiteral("single_product_4_outfits_carousel"),
            QStringLiteral("single_product_4_outfits_carousel"),
            QStringLiteral("carousel"),
            0,
            QStringLiteral("all"),
            QStringLiteral("outfit_pairing"),
            QStringLiteral("1_heel_4_outfits_saveable"),
            QString{},
            {
                QStringLiteral("Outfit 1 (Quiet-Luxury Street): Tailored long camel wool coat over dark straight-leg jeans and fitted knit walking forward on a bright city avenue."),
                QStringLiteral("Outfit 2 (Monochrome Chic): All-black fitted turtleneck, structured tailored skirt/trousers, and leather clutch photographed three-quarter-to-floor in a warm modern interior."),
                QStringLiteral("Outfit 3 (Dinner Elegance): Sleek burgundy or espresso slit midi dress seated on a velvet banquette in a warm luxury hotel lounge, showcasing the exact heel profile."),
                QStringLiteral("Outfit 4 (Confidence Finale): Belted ivory winter coat striding confidently through a luxury light-colored hotel lobby — full-length editorial silhouette with breathing room for a women's quote.")
            },
            QStringLiteral("4-slide saveable styling guide featuring 1 hero pair of heels across 4 completely different outfits, poses, and camera framings (anti-duplicate enforced)."),
            QStringLiteral("1 pair of heels, 4 outfits — which look wins?"),
            QStringLiteral("elegance_serif"),
            QStringLiteral("active_trial"),
            nowUtc)
    };
}

QList<StrategyEvolution::StrategyCard> StrategyEvolution::singleImageStarterCards()
{
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    return {
        makeSeedCard(
            QStringLiteral("single_image_women_quote_reel"),
            QStringLiteral("5s Slow-Zoom Editorial Quote Poster (1 Image → TikTok Video)"),
            QStringLiteral("single_image_women_quote_reel"),
            QStringLiteral("single_image_women_quote_reel"),
            QStringLiteral("image"),
            5,
            QStringLiteral("all"),
            QStringLiteral("women_quote"),
            QStringLiteral("single_image_women_quote"),
            QString{},
            {},
            QStringLiteral("One scroll-stopping full-length quiet-luxury editorial photograph with clean upper-margin space for a relatable women's serif quote, auto-wrapped into a smooth 5s Ken Burns TikTok video."),
            QStringLiteral("Wear the heels that make you walk taller."),
            QStringLiteral("elegance_serif"),
            QStringLiteral("active_trial"),
            nowUtc),
        makeSeedCard(
            QStringLiteral("single_image_4pair_grid_reel"),
            QStringLiteral("5s Slow-Zoom 4-Pair Comparison Moodboard (1 Image → TikTok Video)"),
            QStringLiteral("single_image_4pair_grid_reel"),
            QStringLiteral("single_image_4pair_grid_reel"),
            QStringLiteral("image"),
            5,
            QStringLiteral("all"),
            QStringLiteral("silhouette_choice"),
            QStringLiteral("single_image_4pair_grid"),
            QString{},
            {},
            QStringLiteral("One magazine-grade 2x2 luxury comparison moodboard showcasing 4 closely related catalog heels (#1-#4) with hairline cream borders, auto-wrapped into a smooth 5s Ken Burns TikTok video."),
            QStringLiteral("Pick your signature heel: 1, 2, 3 or 4?"),
            QStringLiteral("classic_black_pill"),
            QStringLiteral("active_trial"),
            nowUtc)
    };
}

bool StrategyEvolution::isCardCompatibleWithProduct(
    const StrategyCard &card,
    const QString &productCategory,
    const QString &productSummary,
    QString *outReason)
{
    const QString catNorm = productCategory.trimmed().toLower();
    const QString cardCat = card.targetCategory.trimmed().toLower();
    const bool catMatch = cardCat.isEmpty()
        || cardCat == QLatin1String("all")
        || catNorm.isEmpty()
        || cardCat == catNorm;
    if (!catMatch)
    {
        if (outReason)
        {
            *outReason = QStringLiteral("card targets \"%1\", incompatible with product category \"%2\"")
                             .arg(cardCat, catNorm);
        }
        return false;
    }

    const QString fullProductText = (productSummary + QLatin1Char(' ') + productCategory).trimmed();
    if (!fullProductText.isEmpty())
    {
        QStringList cardTextParts{
            card.id,
            card.name,
            card.hookTemplate,
            card.beliefTopicId,
            card.visualDirection
        };
        cardTextParts.append(card.stepActions);
        if (InspirationAdaptationMethod::hasTextProductCompatibilityClash(
                cardTextParts.join(QLatin1Char(' ')),
                fullProductText,
                InspirationAdaptationMethod::effectiveCurrentDate(),
                outReason,
                false))
        {
            return false;
        }
    }
    return true;
}

QHash<QString, int> StrategyEvolution::countGeneratedByCard(const QString &workingDir)
{
    QHash<QString, int> counts;
    if (workingDir.trimmed().isEmpty())
    {
        return counts;
    }
    const QString gensRoot = QDir(workingDir).filePath(QStringLiteral("projects/generations"));
    if (!QDir(gensRoot).exists())
    {
        return counts;
    }
    QDirIterator it(gensRoot, {QStringLiteral("creative_dna.json")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject dna = QJsonDocument::fromJson(f.readAll()).object();
        const QString cardId = dna.value(QStringLiteral("strategyCardId")).toString().trimmed();
        if (!cardId.isEmpty())
        {
            counts[cardId] = counts.value(cardId, 0) + 1;
        }
    }
    return counts;
}

StrategyEvolution::StrategyCard StrategyEvolution::selectCardForSlot(
    const QString &workingDir,
    const QString &productCategory,
    bool isVideoSlot,
    int slotIndex,
    const QString &productSummary,
    const QString &explicitMediaKind,
    const QHash<QString, int> *generatedCountsByCard,
    bool newStrategiesOnly)
{
    const EvolutionState st = loadOrSeed(workingDir);
    const QString catNorm = productCategory.trimmed().toLower();
    const QString wantKind = !explicitMediaKind.trimmed().isEmpty()
        ? explicitMediaKind.trimmed().toLower()
        : (isVideoSlot ? QStringLiteral("video") : QStringLiteral("carousel"));

    QList<StrategyCard> winners;
    QList<StrategyCard> trials;
    for (const auto &c : st.cards)
    {
        if (c.status == QLatin1String("discarded"))
        {
            continue;
        }
        const bool kindMatch = c.preferredMediaKind.isEmpty() || c.preferredMediaKind == wantKind;
        if (!kindMatch)
        {
            continue;
        }
        if (!isCardCompatibleWithProduct(c, catNorm, productSummary))
        {
            continue;
        }
        if (c.status == QLatin1String("proven_winner"))
        {
            winners.append(c);
        }
        else if (c.status == QLatin1String("active_trial"))
        {
            trials.append(c);
        }
    }

    // Only relax targetCategory if BOTH winners and trials are completely empty for this product,
    // and even then NEVER bypass occasion/season clashes (e.g. never put thigh-high boots in an office card).
    if (winners.isEmpty() && trials.isEmpty())
    {
        const QString fullProductText = (productSummary + QLatin1Char(' ') + productCategory).trimmed();
        for (const auto &c : st.cards)
        {
            if (c.status == QLatin1String("discarded")) continue;
            if (!c.preferredMediaKind.isEmpty() && c.preferredMediaKind != wantKind) continue;
            if (!fullProductText.isEmpty())
            {
                QStringList cardTextParts{c.id, c.name, c.hookTemplate, c.beliefTopicId, c.visualDirection};
                cardTextParts.append(c.stepActions);
                if (InspirationAdaptationMethod::hasTextProductCompatibilityClash(
                        cardTextParts.join(QLatin1Char(' ')),
                        fullProductText,
                        InspirationAdaptationMethod::effectiveCurrentDate(),
                        nullptr,
                        false))
                {
                    continue;
                }
            }
            if (c.status == QLatin1String("proven_winner"))
            {
                winners.append(c);
            }
            else if (c.status == QLatin1String("active_trial"))
            {
                trials.append(c);
            }
        }
    }

    if (winners.isEmpty() && trials.isEmpty())
    {
        // When all active strategy cards are video-first and a Carousel slot is requested,
        // synthesize a curated Fashion Education 4-slide Carousel card from the topic bank.
        if (wantKind == QLatin1String("carousel"))
        {
            const EducationTopic topic = pickEducationTopic(catNorm, slotIndex);
            return makeSeedCard(
                QStringLiteral("educational_carousel_") + topic.id,
                QStringLiteral("Educational Carousel: ") + topic.title,
                QStringLiteral("educational_styling_carousel"),
                QStringLiteral("educational_styling_carousel"),
                QStringLiteral("carousel"),
                0,
                topic.targetCategory,
                QStringLiteral("education_rule"),
                topic.id,
                QString{},
                {},
                topic.visualGuidance,
                topic.hookTemplate,
                QStringLiteral("elegance_serif"),
                QStringLiteral("active_trial"),
                QDateTime::currentDateTimeUtc());
        }
        return {};
    }
    // ~65% proven winners (slots 0, 1, 3, 4...), ~35% active trials (slots 2, 5, 8...),
    // automatically boosted to 50% trials whenever untested (0-generated) active trials exist,
    // or 100% active trials when newStrategiesOnly is requested.
    // When generatedCountsByCard is provided, ALWAYS pick the least-generated active trial card
    // first so short recurring daemon cycles (e.g. 5 videos/cycle) rotate evenly across ALL
    // active trials instead of repeatedly picking trials[0].
    const int slotAbs = qAbs(slotIndex);
    bool hasUntestedTrial = false;
    if (generatedCountsByCard)
    {
        for (const auto &t : trials)
        {
            if (generatedCountsByCard->value(t.id, 0) == 0)
            {
                hasUntestedTrial = true;
                break;
            }
        }
    }
    const bool pickTrial = (!trials.isEmpty())
        && (newStrategiesOnly
            || winners.isEmpty()
            || (hasUntestedTrial ? ((slotAbs % 2) == 1) : ((slotAbs % 3) == 2)));
    if (pickTrial)
    {
        if (generatedCountsByCard)
        {
            int minGen = std::numeric_limits<int>::max();
            for (const auto &t : trials)
            {
                minGen = qMin(minGen, generatedCountsByCard->value(t.id, 0));
            }
            QList<StrategyCard> leastTested;
            for (const auto &t : trials)
            {
                if (generatedCountsByCard->value(t.id, 0) == minGen)
                {
                    leastTested.append(t);
                }
            }
            const int tieOrdinal = (newStrategiesOnly || winners.isEmpty())
                ? slotAbs
                : (hasUntestedTrial ? (slotAbs / 2) : (slotAbs / 3));
            return leastTested.at(tieOrdinal % leastTested.size());
        }
        const int trialOrdinal = (newStrategiesOnly || winners.isEmpty()) ? slotAbs : (slotAbs / 3);
        return trials.at(trialOrdinal % trials.size());
    }
    const int winnerOrdinal = trials.isEmpty()
        ? slotAbs
        : (hasUntestedTrial ? (slotAbs - (slotAbs / 2)) : (slotAbs - (slotAbs / 3)));
    return winners.at(winnerOrdinal % winners.size());
}

StrategyEvolution::EvolutionResult StrategyEvolution::evaluateAndEvolve(
    const QString &workingDir,
    const SocialStatistics::ReferenceExperimentSummary &summary,
    bool forceSpawnWhenSlotOpen)
{
    EvolutionResult res;
    EvolutionState state = loadOrSeed(workingDir);
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();

    QHash<QString, SocialStatistics::StrategyCardPerformance> cardById;
    for (const auto &scp : summary.strategyCardBreakdown)
    {
        cardById.insert(scp.cardId, scp);
    }
    QHash<QString, SocialStatistics::CategoryPerformance> catByKey;
    for (const auto &cp : summary.categoryBreakdown)
    {
        catByKey.insert(cp.category, cp);
    }
    QHash<QString, SocialStatistics::AdaptationStrategyStats> stratById;
    for (const auto &st : summary.strategyBreakdown)
    {
        stratById.insert(st.strategyId, st);
    }

    // Update each card's observed performance from direct per-card stats first (exact attribution
    // for every card including newly spawned trials), falling back to aggregate category/archetype
    // stats ONLY for legacy seed cards with 0 direct strategyCardId posts.
    for (auto &card : state.cards)
    {
        if (card.status == QLatin1String("discarded"))
        {
            continue;
        }
        const bool archetypeArchived = summary.archivedStrategies.contains(card.archetype);
        const bool archetypeEarlyStopped = summary.earlyStoppedStrategies.contains(card.archetype);
        if (archetypeArchived || (archetypeEarlyStopped && card.status == QLatin1String("active_trial")))
        {
            card.status = QStringLiteral("discarded");
            card.updatedAtUtc = nowUtc;
            card.statusReason = QStringLiteral("Underlying archetype '%1' was archived/early-stopped.").arg(card.archetype);
            ++res.discardedTrials;
            continue;
        }

        if (cardById.contains(card.id))
        {
            const auto &scp = cardById[card.id];
            card.measuredPosts = scp.postCount;
            card.winCount = scp.winCount;
            card.medianScore = scp.medianScore;
            card.avgSaveRatePct = scp.avgSaveRatePct;
            card.totalFollows = scp.totalFollows;
            card.avgFemalePercent = scp.avgFemalePercent;
            card.avgFullWatchPercent = scp.avgFullWatchPercent;
        }
        else if (card.origin == QLatin1String("seed"))
        {
            if (catByKey.contains(card.targetCategory))
            {
                const auto &cp = catByKey[card.targetCategory];
                card.measuredPosts = qMax(card.measuredPosts, cp.postCount);
                card.winCount = qMax(card.winCount, cp.winCount);
                card.medianScore = cp.medianScore;
                card.avgSaveRatePct = cp.avgSaveRatePct;
                card.totalFollows = cp.totalFollows;
                card.avgFemalePercent = cp.avgFemalePercent;
            }
            else if (stratById.contains(card.archetype))
            {
                const auto &st = stratById[card.archetype];
                card.measuredPosts = qMax(card.measuredPosts, st.count);
                card.winCount = qMax(card.winCount, st.winCount);
                card.medianScore = st.medianScore;
                card.totalFollows = st.totalFollows;
                card.avgFemalePercent = st.avgFemalePercent;
            }
        }

        // Fast-kill & promotion thresholds (>=4 measured posts so losing beliefs never linger!)
        if (card.status == QLatin1String("active_trial") && card.measuredPosts >= 4 && summary.benchmarkScore > 0.0)
        {
            const bool maleSkewed = (card.avgFemalePercent >= 0.0 && card.avgFemalePercent < 45.0);
            const bool femaleValidated = (card.avgFemalePercent < 0.0 || card.avgFemalePercent >= 50.0);
            if (!maleSkewed && femaleValidated && card.medianScore >= summary.benchmarkScore * 1.15 && card.winCount >= 2)
            {
                card.status = QStringLiteral("proven_winner");
                card.updatedAtUtc = nowUtc;
                card.statusReason = QStringLiteral("Promoted after %1 posts: Save-First median %2 >= 1.15x benchmark %3 (%4 wins%5).")
                    .arg(card.measuredPosts)
                    .arg(QString::number(card.medianScore, 'f', 3),
                         QString::number(summary.benchmarkScore, 'f', 3))
                    .arg(card.winCount)
                    .arg(card.avgFemalePercent >= 0.0
                             ? QStringLiteral(", %1% women, +%2 follows")
                                   .arg(QString::number(card.avgFemalePercent, 'f', 0))
                                   .arg(card.totalFollows)
                             : QString{});
                ++res.promotedWinners;
            }
            else if (maleSkewed
                     || (card.medianScore < summary.benchmarkScore * 0.70 && card.winCount == 0))
            {
                card.status = QStringLiteral("discarded");
                card.updatedAtUtc = nowUtc;
                card.statusReason = maleSkewed
                    ? QStringLiteral("Fast-killed after %1 posts: male-skewed audience (%2% women < 45% threshold, +%3 follows).")
                          .arg(card.measuredPosts)
                          .arg(QString::number(card.avgFemalePercent, 'f', 0))
                          .arg(card.totalFollows)
                    : QStringLiteral("Fast-killed after %1 posts: Save-First median %2 < 0.70x benchmark (0 wins).")
                          .arg(card.measuredPosts)
                          .arg(QString::number(card.medianScore, 'f', 3));
                ++res.discardedTrials;
            }
        }
    }

    int activeTrials = 0;
    StrategyCard bestWinner;
    bool hasBestWinner = false;
    QSet<QString> existingIds;
    for (const auto &c : state.cards)
    {
        existingIds.insert(c.id);
        if (c.status == QLatin1String("active_trial")
            && (c.preferredMediaKind.isEmpty() || c.preferredMediaKind == QLatin1String("video")))
        {
            ++activeTrials;
        }
        else if (c.status == QLatin1String("proven_winner")
                 && (c.preferredMediaKind.isEmpty() || c.preferredMediaKind == QLatin1String("video")))
        {
            if (!hasBestWinner || c.medianScore > bestWinner.medianScore)
            {
                bestWinner = c;
                hasBestWinner = true;
            }
        }
    }

    // Curated EXPLORE_NEW replacement catalog covering all 4 women-first creative pillars
    // (Belief Opposition, Step-by-Step Upgrade, 5s Inspiring Quote, Curated Fashion Education).
    struct ExploreTemplate
    {
        QString id;
        QString name;
        QString executionFormat;
        QString mediaKind;
        int durationSec;
        QString targetCategory;
        QString axis;
        QString beliefTopicId;
        QString beliefADirection;
        QStringList stepActions;
        QString visualDirection;
        QString hookTemplate;
        QString overlayPolicy;
    };
    static const QList<ExploreTemplate> kExploreCatalog = {
        {
            QStringLiteral("winner_10_camera_views_gemini"),
            QStringLiteral("Proven Winner + 10 Dynamic Camera Views (Gemini)"),
            QStringLiteral("multi_camera_views_10"),
            QStringLiteral("video"),
            8,
            QStringLiteral("all"),
            QStringLiteral("outfit_pairing"),
            QStringLiteral("winner_10_camera_views"),
            QString{},
            {},
            QStringLiteral("Same proven image-inspiration starting frame (reference_swap on top >1k inspirations & top-3 backgrounds with our exact catalog footwear), animated on Gemini with 10 dynamic editorial camera views keeping the exact same woman, outfit, setting, and heels across every cut."),
            QStringLiteral("Would you wear 12cm heels with this outfit?"),
            QStringLiteral("classic_black_pill")
        },
        {
            QStringLiteral("women_confidence_quote_5s"),
            QStringLiteral("5s Women's Confidence & Style Quote"),
            QStringLiteral("inspiring_outfit_quote"),
            QStringLiteral("video"),
            5,
            QStringLiteral("all"),
            QStringLiteral("women_quote"),
            QStringLiteral("women_confidence_mindset_quote"),
            QString{},
            {},
            QStringLiteral("Aspirational female-gaze 5s walking stride in a luxury light-colored hotel lobby, warm modern interior, or snowy city avenue with clean upper-middle space for a relatable quote for women."),
            QStringLiteral("The right heels don't change who you are—they remind you."),
            QStringLiteral("classic_black_pill")
        },
        {
            QStringLiteral("walking_style_upgrade_quick_cuts"),
            QStringLiteral("Quick Walking Clothing Upgrade: Style Switch (3 Merged Short Clips)"),
            QStringLiteral("walking_outfit_upgrade"),
            QStringLiteral("video"),
            7,
            QStringLiteral("all"),
            QStringLiteral("outfit_pairing"),
            QStringLiteral("walking_style_upgrade_cuts"),
            QString{},
            {
                QStringLiteral("Casual everyday walking base: relaxed straight-leg denim jeans and a simple fitted knit sweater while walking smoothly forward in OUR EXACT CATALOG HEELS/BOOTS."),
                QStringLiteral("Mid-stride style upgrade: instant switch into tailored wide-leg wool trousers, a belted structured wool coat, and a sleek leather handbag on the EXACT SAME woman walking continuously in OUR EXACT CATALOG HEELS/BOOTS."),
                QStringLiteral("Final luxury hero look: instant switch into a refined long fur-trimmed coat or sleek slit midi dress with delicate gold accents while striding confidently in OUR EXACT CATALOG HEELS/BOOTS.")
            },
            QStringLiteral("3 short live-motion walking clips (~2.0s + 2.0s + 2.8s merged into ~6.8s) tracking the exact same woman walking forward while her outfit upgrades mid-stride from casual to tailored chic to quiet-luxury evening."),
            QStringLiteral("Same heels, 3 outfit upgrades while walking"),
            QStringLiteral("classic_black_pill")
        },
        {
            QStringLiteral("walking_color_upgrade_quick_cuts"),
            QStringLiteral("Quick Walking Clothing Upgrade: Color Switch (3 Merged Short Clips)"),
            QStringLiteral("walking_outfit_upgrade"),
            QStringLiteral("video"),
            7,
            QStringLiteral("all"),
            QStringLiteral("color_contrast"),
            QStringLiteral("walking_color_upgrade_cuts"),
            QString{},
            {
                QStringLiteral("Colorway 1 (Monochrome Black): all-black knit top, fitted black trousers/tights, and sleek black coat walking smoothly forward in OUR EXACT CATALOG HEELS/BOOTS."),
                QStringLiteral("Colorway 2 (Warm Ivory & Camel): instant mid-stride color switch to a cream cashmere knit, warm camel wool coat, and cream leather handbag on the EXACT SAME woman walking continuously in OUR EXACT CATALOG HEELS/BOOTS."),
                QStringLiteral("Colorway 3 (Deep Burgundy / Espresso Statement): instant mid-stride color switch to a rich burgundy or espresso luxury coat/midi dress with gold jewelry while striding confidently in OUR EXACT CATALOG HEELS/BOOTS.")
            },
            QStringLiteral("3 short live-motion walking clips (~2.0s + 2.0s + 2.8s merged into ~6.8s) tracking the exact same woman walking forward while her outfit color palette switches across monochrome black -> ivory & camel -> burgundy/espresso."),
            QStringLiteral("Which color upgrade wins with these heels?"),
            QStringLiteral("elegance_serif")
        },
        {
            QStringLiteral("heels_vs_sneakers_belief"),
            QStringLiteral("Belief Opposition: Sneakers vs. 10cm Heels"),
            QStringLiteral("belief_opposition_cut"),
            QStringLiteral("video"),
            6,
            QStringLiteral("pumps"),
            QStringLiteral("silhouette_choice"),
            QStringLiteral("sneakers_vs_heels"),
            QStringLiteral("plain white casual sneakers worn with tailored wide-leg wool trousers and trench coat"),
            {},
            QStringLiteral("2-beat A->B contrast: Beat 1 (2.5s) shows tailored trousers looking casual in white sneakers; Beat 2 (4s) hard-cuts to our exact pointed catalog pumps transforming the outfit into quiet luxury."),
            QStringLiteral("Sneakers or 10cm heels with tailored trousers?"),
            QStringLiteral("classic_black_pill")
        },
        {
            QStringLiteral("outsole_detail_opposition"),
            QStringLiteral("Belief Opposition: Black Outsole vs. Red Outsole"),
            QStringLiteral("belief_opposition_cut"),
            QStringLiteral("video"),
            6,
            QStringLiteral("pumps"),
            QStringLiteral("color_contrast"),
            QStringLiteral("black_vs_red_outsole"),
            QStringLiteral("classic black-sole matte pumps worn with dark tailored trousers in crisp boutique daylight"),
            {},
            QStringLiteral("2-beat A->B contrast: Beat 1 (2.2s) shows understated classic black-sole pumps; Beat 2 (4s) hard-cuts to our exact statement catalog heels walking cleanly across a luxury lobby."),
            QStringLiteral("Black outsole or red outsole?"),
            QStringLiteral("classic_black_pill")
        },
        {
            QStringLiteral("pointed_vs_square_belief"),
            QStringLiteral("Belief Opposition: Square Toe vs. Pointed Boots"),
            QStringLiteral("belief_opposition_cut"),
            QStringLiteral("video"),
            6,
            QStringLiteral("boots"),
            QStringLiteral("silhouette_choice"),
            QStringLiteral("square_vs_pointed"),
            QStringLiteral("chunky flat square-toe ankle boots worn with sheer tights and wool coat"),
            {},
            QStringLiteral("2-beat A->B contrast: Beat 1 (2.5s) shows bulky square-toe flat boots; Beat 2 (4s) hard-cuts to our sleek catalog heeled boots elongating the winter silhouette."),
            QStringLiteral("Square toe or pointed ankle boots?"),
            QStringLiteral("classic_black_pill")
        },
        {
            QStringLiteral("office_to_dinner_upgrade"),
            QStringLiteral("Step-by-Step: Office Trousers to Dinner Chic"),
            QStringLiteral("outfit_upgrade_steps"),
            QStringLiteral("video"),
            7,
            QStringLiteral("pumps"),
            QStringLiteral("outfit_pairing"),
            QStringLiteral("office_to_dinner_3step"),
            QString{},
            {
                QStringLiteral("Daytime office base: tailored black wide-leg trousers, simple crisp knit, and flat loafers in a bright modern lobby."),
                QStringLiteral("Swap work tote for a sleek structured evening clutch, drape a tailored wool coat over shoulders, and add gold earrings."),
                QStringLiteral("Swap flat loafers for OUR EXACT CATALOG STILETTO PUMPS — effortless evening transformation.")
            },
            QStringLiteral("3-step Kerina Wang office-to-dinner transformation chained from the exact same woman and room."),
            QStringLiteral("3 steps: office trousers to dinner chic"),
            QStringLiteral("classic_black_pill")
        },
        {
            QStringLiteral("coat_boot_proportion_edu"),
            QStringLiteral("Educational Carousel: Coat Hem vs. Boot Shaft Rule"),
            QStringLiteral("educational_styling_carousel"),
            QStringLiteral("carousel"),
            0,
            QStringLiteral("boots"),
            QStringLiteral("education_rule"),
            QStringLiteral("edu_coat_boot_proportion"),
            QString{},
            {},
            QStringLiteral("4-slide saveable winter proportion lesson showing why coat hem length vs. boot shaft height makes or breaks an outfit."),
            QStringLiteral("Why coat hem vs. boot height changes everything"),
            QStringLiteral("elegance_serif")
        },
        {
            QStringLiteral("cheetah_winter_quote_5s"),
            QStringLiteral("5s Inspiring Quote: Normalizing Statement Heels in Winter"),
            QStringLiteral("inspiring_outfit_quote"),
            QStringLiteral("video"),
            5,
            QStringLiteral("all"),
            QStringLiteral("style_debate"),
            QStringLiteral("normalizing_statement_winter"),
            QString{},
            {},
            QStringLiteral("Full-outfit winter editorial stride (black tailored coat + structured bag + our exact heels) on a clean city sidewalk; 5s loopable Flow clip with clean serif quote."),
            QStringLiteral("Normalizing statement stilettos in winter"),
            QStringLiteral("elegance_serif")
        }
    };

    if (forceSpawnWhenSlotOpen)
    {
        while (activeTrials < state.maxConcurrentTrials)
        {
            StrategyCard nextCard;
            const bool wantImprove = (state.nextReplacementMode == QLatin1String("improve_winner")) && hasBestWinner;
            if (wantImprove)
            {
                int suffix = 2;
                QString candId = bestWinner.id + QStringLiteral("_v2");
                while (existingIds.contains(candId))
                {
                    ++suffix;
                    candId = QStringLiteral("%1_v%2").arg(bestWinner.id).arg(suffix);
                }
                nextCard = bestWinner;
                nextCard.id = candId;
                nextCard.name = QStringLiteral("%1 (Mutated #%2)").arg(bestWinner.name).arg(suffix);
                nextCard.status = QStringLiteral("active_trial");
                nextCard.origin = QStringLiteral("improve_winner");
                nextCard.parentCardId = bestWinner.id;
                nextCard.measuredPosts = 0;
                nextCard.winCount = 0;
                nextCard.medianScore = 0.0;
                nextCard.avgSaveRatePct = 0.0;
                nextCard.totalFollows = 0;
                nextCard.avgFemalePercent = -1.0;
                nextCard.avgFullWatchPercent = -1.0;
                // Mutate one controlled variable: flip overlay policy or duration
                nextCard.overlayPolicy = (bestWinner.overlayPolicy == QLatin1String("elegance_serif"))
                    ? QStringLiteral("classic_black_pill")
                    : QStringLiteral("elegance_serif");
                nextCard.createdAtUtc = nowUtc;
                nextCard.updatedAtUtc = nowUtc;
                nextCard.statusReason = QStringLiteral("1:1 IMPROVE_WINNER mutation of '%1' (flipped overlayPolicy to '%2').")
                    .arg(bestWinner.id, nextCard.overlayPolicy);
                state.nextReplacementMode = QStringLiteral("explore_new");
            }
            else
            {
                bool foundExplore = false;
                // First check advanced v3 trial cards so EXPLORE_NEW automatically explores them
                for (const auto &adv : advancedTrialCards())
                {
                    if (!existingIds.contains(adv.id))
                    {
                        nextCard = adv;
                        nextCard.origin = QStringLiteral("explore_new");
                        nextCard.status = QStringLiteral("active_trial");
                        nextCard.createdAtUtc = nowUtc;
                        nextCard.updatedAtUtc = nowUtc;
                        nextCard.statusReason = QStringLiteral("1:1 EXPLORE_NEW v3 strategy trial.");
                        foundExplore = true;
                        break;
                    }
                }
                for (const auto &entry : kExploreCatalog)
                {
                    if (foundExplore) break;
                    if (!existingIds.contains(entry.id))
                    {
                        nextCard = makeSeedCard(
                            entry.id, entry.name, entry.executionFormat, entry.executionFormat,
                            entry.mediaKind, entry.durationSec, entry.targetCategory, entry.axis,
                            entry.beliefTopicId, entry.beliefADirection, entry.stepActions,
                            entry.visualDirection, entry.hookTemplate, entry.overlayPolicy,
                            QStringLiteral("active_trial"), nowUtc);
                        nextCard.origin = QStringLiteral("explore_new");
                        nextCard.statusReason = QStringLiteral("1:1 EXPLORE_NEW female-first strategy trial.");
                        foundExplore = true;
                        break;
                    }
                }
                if (!foundExplore)
                {
                    break;
                }
                state.nextReplacementMode = QStringLiteral("improve_winner");
            }

            existingIds.insert(nextCard.id);
            state.cards.append(nextCard);
            res.spawnedCardIds.append(nextCard.id);
            ++res.spawnedCards;
            ++activeTrials;
        }
    }

    save(workingDir, state);
    res.nextReplacementMode = state.nextReplacementMode;
    res.state = state;
    res.summaryLine = QStringLiteral("Strategy Evolution: %1 promoted, %2 discarded, %3 spawned (next mode=%4, active cards=%5).")
        .arg(res.promotedWinners)
        .arg(res.discardedTrials)
        .arg(res.spawnedCards)
        .arg(res.nextReplacementMode)
        .arg(state.cards.size());
    return res;
}

QString StrategyEvolution::plannerPromptAddendum(const QString &workingDir)
{
    const EvolutionState st = loadOrSeed(workingDir);
    if (st.cards.isEmpty())
    {
        return QString{};
    }
    QString out = QStringLiteral("\nACTIVE EVOLVING STRATEGY CARDS (65% Proven Winners / 35% Active Trials — Fast-Kill >=4 posts):\n");
    for (const auto &c : st.cards)
    {
        if (c.status == QLatin1String("discarded")) continue;
        QString metrics;
        if (c.avgFemalePercent >= 0.0)
        {
            metrics += QStringLiteral(", women=%1%").arg(QString::number(c.avgFemalePercent, 'f', 0));
        }
        if (c.totalFollows > 0)
        {
            metrics += QStringLiteral(", +%1 follows").arg(c.totalFollows);
        }
        out += QStringLiteral("  - [%1] %2 (format=%3, media=%4, dur=%5s, cat=%6, overlay=%7%8): %9 | hook example: \"%10\"\n")
            .arg(c.status.toUpper(), c.name, c.executionFormat, c.preferredMediaKind)
            .arg(c.targetDurationSec)
            .arg(c.targetCategory, c.overlayPolicy, metrics, c.visualDirection, c.hookTemplate);
    }
    out += QStringLiteral("WOMEN-FIRST QUOTE FOCUS: For inspiring_outfit_quote slots, write relatable, saveable editorial/confidence quotes for women (examples: \"%1\" | \"%2\" | \"%3\").\n")
        .arg(womenQuoteBank().value(0), womenQuoteBank().value(1), womenQuoteBank().value(3));
    return out;
}
