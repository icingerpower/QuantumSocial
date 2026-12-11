#include "StorySchemas.h"

#include "model/research/ResearchStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>

#include <cmath>

namespace Storytelling
{

QList<StoryTemplateInfo> availableTemplates()
{
    return {
        {
            QStringLiteral("dramabox_voiced_episode"),
            QObject::tr("DramaBox Voiced Drama (60–120s, 16 shots, 1–2 Upgrades)"),
            QObject::tr("Full 60–120s DramaBox-style vertical mini-drama with 3 recurring voiced actors (English US lip-synced speech, TikTok subtitles, auto-ducked cinematic score) and 1–2 crisp ~5s Pradize outfit upgrades integrated naturally into the comeback. Supports optional 2-Step split (Part 1 ~40s cliffhanger -> Part 2 ~55s payoff)."),
            QStringLiteral("recognition"),
            QStringLiteral("humiliation_to_recognition"),
            QStringLiteral("ordinary_to_extraordinary"),
            QStringLiteral("dramabox_status_reversal"),
            16,
            90,
            true,
            true,
            QStringLiteral("dramabox_cinematic")
        },
        {
            QStringLiteral("gamer_outfit_upgrade"),
            QObject::tr("Gamer-Style Outfit Upgrade (15–25s, 4 shots)"),
            QObject::tr("Ordinary/flat outfit -> hesitates before going out -> slips on exact Pradize heels with optional gaming-luxury upgrade overlay & price -> confident entrance."),
            QStringLiteral("distinction"),
            QStringLiteral("ordinary_to_extraordinary"),
            QStringLiteral("insecurity_to_confidence"),
            QStringLiteral("outfit_upgrade"),
            4,
            18,
            true,
            false,
            QStringLiteral("none")
        },
        {
            QStringLiteral("underestimated_woman"),
            QObject::tr("Underestimated Woman — Short Reversal (25–35s, 6 shots)"),
            QObject::tr("Critic dismisses her plain outfit -> she discovers Pradize heels -> dramatic transformation -> enters next event confidently -> critic stares & asks where she got them."),
            QStringLiteral("recognition"),
            QStringLiteral("humiliation_to_recognition"),
            QStringLiteral("ordinary_to_extraordinary"),
            QStringLiteral("status_reversal"),
            6,
            28,
            true,
            false,
            QStringLiteral("none")
        },
        {
            QStringLiteral("mysterious_woman"),
            QObject::tr("Mysterious Woman — Curiosity Reveal (15–25s, 4 shots)"),
            QObject::tr("Low-angle mystery stride in striking Pradize heels -> guests whisper wondering who wears them -> upward reveal with commanding presence -> brand recall."),
            QStringLiteral("distinction"),
            QStringLiteral("curiosity_to_amazement"),
            QStringLiteral("ordinary_to_extraordinary"),
            QStringLiteral("curiosity_reveal"),
            4,
            18,
            false,
            false,
            QStringLiteral("none")
        },
        {
            QStringLiteral("forbidden_heels"),
            QObject::tr("Forbidden Heels — Courage & Freedom (15–20s, 4 shots)"),
            QObject::tr("Friend warns the heels are 'too bold' -> protagonist pauses, chooses self-expression -> steps out in exact Pradize heels -> owns the room."),
            QStringLiteral("empowerment"),
            QStringLiteral("hesitation_to_courage"),
            QStringLiteral("constraint_to_freedom"),
            QStringLiteral("bold_self_expression"),
            4,
            17,
            true,
            false,
            QStringLiteral("none")
        },
        {
            QStringLiteral("breakup_comeback"),
            QObject::tr("Breakup Comeback — Independence Arc (30–45s, 7 shots)"),
            QObject::tr("Cold breakup message -> quiet resolve -> outfit & Pradize heel upgrade -> radiant night out with friends -> walks past ex unbothered."),
            QStringLiteral("recognition"),
            QStringLiteral("rejection_to_independence"),
            QStringLiteral("insecurity_to_confidence"),
            QStringLiteral("independence_payoff"),
            7,
            34,
            true,
            false,
            QStringLiteral("none")
        },
        {
            QStringLiteral("custom"),
            QObject::tr("Custom Storytelling Brief"),
            QObject::tr("Write your own story concept and let the AI Writer + Blind Critic decompose it into Google Flow shot contracts."),
            QStringLiteral("distinction"),
            QStringLiteral("ordinary_to_extraordinary"),
            QStringLiteral("insecurity_to_confidence"),
            QStringLiteral("custom"),
            4,
            20,
            false,
            false,
            QStringLiteral("none")
        }
    };
}

StoryTemplateInfo templateById(const QString &id)
{
    const auto all = availableTemplates();
    for (const auto &t : all)
    {
        if (t.id == id)
        {
            return t;
        }
    }
    return all.first();
}

void ScriptScore::recomputeWeightedTotal()
{
    const double sum =
        qBound(0, openingHook, 10) * 1.5 +
        qBound(0, curiosityRetention, 10) * 1.5 +
        qBound(0, emotionalTransformation, 10) * 1.5 +
        qBound(0, originality, 10) * 1.0 +
        qBound(0, causality, 10) * 1.0 +
        qBound(0, payoff, 10) * 1.0 +
        qBound(0, productDesirability, 10) * 1.0 +
        qBound(0, shareability, 10) * 0.5 +
        qBound(0, productionFeasibility, 10) * 1.0;
    totalScore = qBound(0, qRound(sum), 100);
    if (totalScore >= 80)
    {
        verdict = QStringLiteral("approved");
    }
    else if (totalScore >= 60)
    {
        verdict = QStringLiteral("improve");
    }
    else
    {
        verdict = QStringLiteral("rewrite");
    }
}

QJsonObject ScriptScore::toJson() const
{
    return QJsonObject{
        {QStringLiteral("openingHook"), openingHook},
        {QStringLiteral("curiosityRetention"), curiosityRetention},
        {QStringLiteral("emotionalTransformation"), emotionalTransformation},
        {QStringLiteral("originality"), originality},
        {QStringLiteral("causality"), causality},
        {QStringLiteral("payoff"), payoff},
        {QStringLiteral("productDesirability"), productDesirability},
        {QStringLiteral("shareability"), shareability},
        {QStringLiteral("productionFeasibility"), productionFeasibility},
        {QStringLiteral("totalScore"), totalScore},
        {QStringLiteral("verdict"), verdict},
        {QStringLiteral("feedback"), feedback}
    };
}

ScriptScore ScriptScore::fromJson(const QJsonObject &obj)
{
    ScriptScore s;
    s.openingHook = obj.value(QStringLiteral("openingHook")).toInt(0);
    s.curiosityRetention = obj.value(QStringLiteral("curiosityRetention")).toInt(0);
    s.emotionalTransformation = obj.value(QStringLiteral("emotionalTransformation")).toInt(0);
    s.originality = obj.value(QStringLiteral("originality")).toInt(0);
    s.causality = obj.value(QStringLiteral("causality")).toInt(0);
    s.payoff = obj.value(QStringLiteral("payoff")).toInt(0);
    s.productDesirability = obj.value(QStringLiteral("productDesirability")).toInt(0);
    s.shareability = obj.value(QStringLiteral("shareability")).toInt(0);
    s.productionFeasibility = obj.value(QStringLiteral("productionFeasibility")).toInt(0);
    s.feedback = obj.value(QStringLiteral("feedback")).toString().trimmed();
    s.recomputeWeightedTotal();
    if (obj.contains(QStringLiteral("totalScore")) && s.totalScore == 0)
    {
        s.totalScore = qBound(0, obj.value(QStringLiteral("totalScore")).toInt(0), 100);
    }
    if (!obj.value(QStringLiteral("verdict")).toString().trimmed().isEmpty())
    {
        s.verdict = obj.value(QStringLiteral("verdict")).toString().trimmed();
    }
    return s;
}

QJsonObject FeaturedProduct::toJson() const
{
    QJsonArray statsArr;
    for (const auto &st : upgradeStats)
    {
        if (!st.first.trimmed().isEmpty() && st.second != 0)
        {
            statsArr.append(QJsonObject{
                {QStringLiteral("name"), st.first.trimmed()},
                {QStringLiteral("value"), st.second}
            });
        }
    }
    return QJsonObject{
        {QStringLiteral("productId"), productId},
        {QStringLiteral("displayName"), displayName},
        {QStringLiteral("productType"), productType},
        {QStringLiteral("brand"), isInventedProp ? QString{} : brand},
        {QStringLiteral("priceText"), isInventedProp ? QString{} : priceText},
        {QStringLiteral("productUrl"), isInventedProp ? QString{} : productUrl},
        {QStringLiteral("imagePaths"), QJsonArray::fromStringList(imagePaths)},
        {QStringLiteral("styledCardThumbPath"), isInventedProp ? QString{} : styledCardThumbPath},
        {QStringLiteral("isInventedProp"), isInventedProp},
        {QStringLiteral("visualDescription"), visualDescription},
        {QStringLiteral("upgradeClassification"), upgradeClassification},
        {QStringLiteral("upgradeStats"), statsArr}
    };
}

FeaturedProduct FeaturedProduct::fromJson(const QJsonObject &obj)
{
    FeaturedProduct fp;
    fp.productId = obj.value(QStringLiteral("productId")).toString().trimmed();
    if (fp.productId.isEmpty())
    {
        fp.productId = obj.value(QStringLiteral("id")).toString().trimmed();
    }
    fp.displayName = obj.value(QStringLiteral("displayName")).toString().trimmed();
    if (fp.displayName.isEmpty())
    {
        fp.displayName = obj.value(QStringLiteral("name")).toString().trimmed();
    }
    fp.productType = obj.value(QStringLiteral("productType")).toString().trimmed();
    if (fp.productType.isEmpty())
    {
        fp.productType = obj.value(QStringLiteral("category")).toString().trimmed();
    }
    fp.brand = obj.value(QStringLiteral("brand")).toString().trimmed();
    fp.priceText = obj.value(QStringLiteral("priceText")).toString().trimmed();
    fp.productUrl = obj.value(QStringLiteral("productUrl")).toString().trimmed();
    for (const QJsonValue &v : obj.value(QStringLiteral("imagePaths")).toArray())
    {
        const QString p = v.toString().trimmed();
        if (!p.isEmpty() && !fp.imagePaths.contains(p))
        {
            fp.imagePaths.append(p);
        }
    }
    fp.styledCardThumbPath = obj.value(QStringLiteral("styledCardThumbPath")).toString().trimmed();
    fp.isInventedProp = obj.value(QStringLiteral("isInventedProp")).toBool(false);
    fp.visualDescription = obj.value(QStringLiteral("visualDescription")).toString().trimmed();
    if (fp.visualDescription.isEmpty())
    {
        fp.visualDescription = obj.value(QStringLiteral("description")).toString().trimmed();
    }
    fp.upgradeClassification = obj.value(QStringLiteral("upgradeClassification")).toString().trimmed();
    for (const QJsonValue &v : obj.value(QStringLiteral("upgradeStats")).toArray())
    {
        const QJsonObject so = v.toObject();
        const QString name = so.value(QStringLiteral("name")).toString().trimmed();
        const int val = so.value(QStringLiteral("value")).toInt(0);
        if (!name.isEmpty() && val != 0)
        {
            fp.upgradeStats.append({name, val});
        }
    }
    if (fp.isInventedProp)
    {
        // Security & branding integrity: invented props are NEVER branded as Pradize or given fake catalog prices
        fp.brand.clear();
        fp.priceText.clear();
        fp.productUrl.clear();
        fp.styledCardThumbPath.clear();
    }
    return fp;
}

FeaturedProduct FeaturedProduct::fromCatalogProduct(const QJsonObject &prod)
{
    FeaturedProduct fp;
    fp.productId = prod.value(QStringLiteral("id")).toString().trimmed();
    fp.displayName = ResearchStore::productDisplayName(prod);
    fp.productType = ResearchStore::productEffectiveType(prod);
    fp.brand = prod.value(QStringLiteral("brand")).toString().trimmed();
    fp.priceText = ResearchStore::productFormattedPrice(prod);
    fp.productUrl = prod.value(QStringLiteral("productUrl")).toString().trimmed();
    const QString mainImg = prod.value(QStringLiteral("localImage")).toString().trimmed();
    if (!mainImg.isEmpty())
    {
        fp.imagePaths.append(mainImg);
    }
    for (const QJsonValue &iv : prod.value(QStringLiteral("localImages")).toArray())
    {
        const QString p = iv.toString().trimmed();
        if (!p.isEmpty() && !fp.imagePaths.contains(p))
        {
            fp.imagePaths.append(p);
        }
    }
    fp.isInventedProp = false;
    fp.upgradeClassification = UpgradeOverlayComposer::UpgradeOverlaySpec::defaultClassificationForProduct(prod);
    fp.upgradeStats = UpgradeOverlayComposer::UpgradeOverlaySpec::defaultStatsForProduct(prod);
    return fp;
}

QJsonObject StoryCharacter::toJson() const
{
    return QJsonObject{
        {QStringLiteral("characterId"), characterId},
        {QStringLiteral("name"), name},
        {QStringLiteral("role"), role},
        {QStringLiteral("appearanceDescription"), appearanceDescription},
        {QStringLiteral("voiceProfile"), voiceProfile},
        {QStringLiteral("referenceImagePath"), referenceImagePath},
        {QStringLiteral("approved"), approved}
    };
}

StoryCharacter StoryCharacter::fromJson(const QJsonObject &obj)
{
    StoryCharacter c;
    c.characterId = obj.value(QStringLiteral("characterId")).toString().trimmed();
    if (c.characterId.isEmpty()) c.characterId = obj.value(QStringLiteral("id")).toString().trimmed();
    c.name = obj.value(QStringLiteral("name")).toString().trimmed();
    c.role = obj.value(QStringLiteral("role")).toString(QStringLiteral("supporting")).trimmed().toLower();
    c.appearanceDescription = obj.value(QStringLiteral("appearanceDescription")).toString().trimmed();
    if (c.appearanceDescription.isEmpty()) c.appearanceDescription = obj.value(QStringLiteral("appearance")).toString().trimmed();
    c.voiceProfile = obj.value(QStringLiteral("voiceProfile")).toString().trimmed();
    if (c.voiceProfile.isEmpty()) c.voiceProfile = obj.value(QStringLiteral("voice")).toString().trimmed();
    c.referenceImagePath = obj.value(QStringLiteral("referenceImagePath")).toString().trimmed();
    c.approved = obj.value(QStringLiteral("approved")).toBool(false);
    return c;
}

QString ProductionBible::defaultProtagonistCasting()
{
    return QStringLiteral(
        "European / American woman (American-Spanish mix — warm sun-kissed fair-to-light-olive complexion, "
        "expressive dark hazel-brown eyes, voluminous chestnut-brown hair, modern Western luxury appeal)");
}

QList<FeaturedProduct> ProductionBible::effectiveFeaturedProducts() const
{
    if (!featuredProducts.isEmpty())
    {
        return featuredProducts;
    }
    if (!productId.isEmpty() || !productDisplayName.isEmpty() || !productImagePaths.isEmpty())
    {
        FeaturedProduct legacy;
        legacy.productId = productId;
        legacy.displayName = productDisplayName;
        legacy.productType = productType;
        legacy.priceText = productPriceText;
        legacy.productUrl = productUrl;
        legacy.imagePaths = productImagePaths;
        legacy.isInventedProp = false;
        return {legacy};
    }
    return {};
}

QList<FeaturedProduct> ProductionBible::allStoryProducts() const
{
    QList<FeaturedProduct> out = effectiveFeaturedProducts();
    for (const auto &inv : inventedSupportingItems)
    {
        FeaturedProduct copy = inv;
        copy.isInventedProp = true;
        copy.brand.clear();
        copy.priceText.clear();
        copy.productUrl.clear();
        out.append(copy);
    }
    return out;
}

FeaturedProduct ProductionBible::findProductById(const QString &idOrName) const
{
    const QString key = idOrName.trimmed();
    if (key.isEmpty())
    {
        return {};
    }
    const auto all = allStoryProducts();
    for (const auto &fp : all)
    {
        if (!fp.productId.isEmpty() && fp.productId.compare(key, Qt::CaseInsensitive) == 0)
        {
            return fp;
        }
    }
    for (const auto &fp : all)
    {
        if (!fp.displayName.isEmpty() && fp.displayName.compare(key, Qt::CaseInsensitive) == 0)
        {
            return fp;
        }
    }
    // Soft partial match on displayName or productType (e.g. writer wrote "Coat" or short name)
    for (const auto &fp : all)
    {
        if (!fp.displayName.isEmpty()
            && (fp.displayName.contains(key, Qt::CaseInsensitive) || key.contains(fp.displayName, Qt::CaseInsensitive)))
        {
            return fp;
        }
    }
    return {};
}

StoryCharacter ProductionBible::findCharacterById(const QString &idOrName) const
{
    const QString key = idOrName.trimmed();
    if (key.isEmpty())
    {
        return {};
    }
    for (const auto &c : cast)
    {
        if (!c.characterId.isEmpty() && c.characterId.compare(key, Qt::CaseInsensitive) == 0)
        {
            return c;
        }
    }
    for (const auto &c : cast)
    {
        if (!c.name.isEmpty() && c.name.compare(key, Qt::CaseInsensitive) == 0)
        {
            return c;
        }
    }
    for (const auto &c : cast)
    {
        if (!c.role.isEmpty() && c.role.compare(key, Qt::CaseInsensitive) == 0)
        {
            return c;
        }
    }
    return {};
}

QString ProductionBible::formatCastSummary() const
{
    QStringList parts;
    for (const auto &c : cast)
    {
        if (c.name.isEmpty() && c.characterId.isEmpty()) continue;
        QString label = c.name.isEmpty() ? c.characterId : c.name;
        if (!c.role.isEmpty()) label += QStringLiteral(" (%1)").arg(c.role);
        if (!c.voiceProfile.isEmpty()) label += QStringLiteral(" — voice: %1").arg(c.voiceProfile);
        parts.append(label);
    }
    return parts.join(QStringLiteral(" | "));
}

QStringList ProductionBible::allRealProductImagePaths() const
{
    QStringList out;
    const auto real = effectiveFeaturedProducts();
    for (const auto &fp : real)
    {
        if (fp.isInventedProp) continue;
        for (const QString &p : fp.imagePaths)
        {
            const QString clean = p.trimmed();
            if (!clean.isEmpty() && !out.contains(clean))
            {
                out.append(clean);
            }
        }
    }
    for (const QString &p : productImagePaths)
    {
        const QString clean = p.trimmed();
        if (!clean.isEmpty() && !out.contains(clean))
        {
            out.append(clean);
        }
    }
    return out;
}

QString ProductionBible::summaryRealProducts(const QString &separator) const
{
    const auto real = effectiveFeaturedProducts();
    QStringList parts;
    for (const auto &fp : real)
    {
        if (fp.isInventedProp) continue;
        QString label = fp.displayName.isEmpty() ? fp.productId : fp.displayName;
        if (!fp.productType.isEmpty() && !label.contains(fp.productType, Qt::CaseInsensitive))
        {
            label += QStringLiteral(" (%1)").arg(fp.productType);
        }
        if (!label.isEmpty())
        {
            parts.append(label);
        }
    }
    return parts.join(separator);
}

QString ProductionBible::formatInventedItemsSummary() const
{
    QStringList parts;
    for (const auto &inv : inventedSupportingItems)
    {
        if (inv.displayName.trimmed().isEmpty()) continue;
        QString s = inv.displayName.trimmed();
        if (!inv.productType.trimmed().isEmpty())
        {
            s += QStringLiteral(" (%1)").arg(inv.productType.trimmed());
        }
        if (!inv.visualDescription.trimmed().isEmpty())
        {
            s += QStringLiteral(": %1").arg(inv.visualDescription.trimmed());
        }
        parts.append(s);
    }
    return parts.join(QStringLiteral("; "));
}

void ProductionBible::syncLegacyPrimaryProductFields()
{
    if (featuredProducts.isEmpty())
    {
        productId.clear();
        productDisplayName.clear();
        productType.clear();
        productPriceText.clear();
        productUrl.clear();
        productImagePaths.clear();
        return;
    }
    const auto &primary = featuredProducts.first();
    productId = primary.productId;
    productDisplayName = primary.displayName;
    productType = primary.productType;
    productPriceText = primary.priceText;
    productUrl = primary.productUrl;

    QStringList combinedImages;
    for (const auto &fp : featuredProducts)
    {
        if (fp.isInventedProp) continue;
        for (const QString &p : fp.imagePaths)
        {
            const QString clean = p.trimmed();
            if (!clean.isEmpty() && !combinedImages.contains(clean))
            {
                combinedImages.append(clean);
            }
        }
    }
    productImagePaths = combinedImages;
}

QJsonObject ProductionBible::toJson() const
{
    QJsonArray featuredArr;
    for (const auto &fp : effectiveFeaturedProducts())
    {
        featuredArr.append(fp.toJson());
    }
    QJsonArray inventedArr;
    for (const auto &inv : inventedSupportingItems)
    {
        FeaturedProduct copy = inv;
        copy.isInventedProp = true;
        copy.brand.clear();
        copy.priceText.clear();
        copy.productUrl.clear();
        inventedArr.append(copy.toJson());
    }
    QJsonArray castArr;
    for (const auto &c : cast)
    {
        castArr.append(c.toJson());
    }
    return QJsonObject{
        {QStringLiteral("protagonistCasting"), protagonistCasting},
        {QStringLiteral("characterDescription"), characterDescription},
        {QStringLiteral("characterImagePath"), characterImagePath},
        {QStringLiteral("characterApproved"), characterApproved},
        {QStringLiteral("locationDescription"), locationDescription},
        {QStringLiteral("locationImagePath"), locationImagePath},
        {QStringLiteral("locationApproved"), locationApproved},
        {QStringLiteral("beforeOutfitDescription"), beforeOutfitDescription},
        {QStringLiteral("afterOutfitDescription"), afterOutfitDescription},
        {QStringLiteral("lightingStyle"), lightingStyle},
        {QStringLiteral("continuityRules"), continuityRules},
        {QStringLiteral("productId"), productId},
        {QStringLiteral("productDisplayName"), productDisplayName},
        {QStringLiteral("productType"), productType},
        {QStringLiteral("productPriceText"), productPriceText},
        {QStringLiteral("productUrl"), productUrl},
        {QStringLiteral("productImagePaths"), QJsonArray::fromStringList(productImagePaths)},
        {QStringLiteral("featuredProducts"), featuredArr},
        {QStringLiteral("allowInventedSupportingItems"), allowInventedSupportingItems},
        {QStringLiteral("inventedSupportingItems"), inventedArr},
        {QStringLiteral("cast"), castArr}
    };
}

ProductionBible ProductionBible::fromJson(const QJsonObject &obj)
{
    ProductionBible b;
    const QString cast = obj.value(QStringLiteral("protagonistCasting")).toString().trimmed();
    b.protagonistCasting = cast.isEmpty() ? defaultProtagonistCasting() : cast;
    b.characterDescription = obj.value(QStringLiteral("characterDescription")).toString();
    b.characterImagePath = obj.value(QStringLiteral("characterImagePath")).toString();
    b.characterApproved = obj.value(QStringLiteral("characterApproved")).toBool(false);
    b.locationDescription = obj.value(QStringLiteral("locationDescription")).toString();
    b.locationImagePath = obj.value(QStringLiteral("locationImagePath")).toString();
    b.locationApproved = obj.value(QStringLiteral("locationApproved")).toBool(false);
    b.beforeOutfitDescription = obj.value(QStringLiteral("beforeOutfitDescription")).toString();
    b.afterOutfitDescription = obj.value(QStringLiteral("afterOutfitDescription")).toString();
    b.lightingStyle = obj.value(QStringLiteral("lightingStyle")).toString();
    b.continuityRules = obj.value(QStringLiteral("continuityRules")).toString();
    b.productId = obj.value(QStringLiteral("productId")).toString();
    b.productDisplayName = obj.value(QStringLiteral("productDisplayName")).toString();
    b.productType = obj.value(QStringLiteral("productType")).toString();
    b.productPriceText = obj.value(QStringLiteral("productPriceText")).toString();
    b.productUrl = obj.value(QStringLiteral("productUrl")).toString();
    for (const QJsonValue &v : obj.value(QStringLiteral("productImagePaths")).toArray())
    {
        const QString p = v.toString().trimmed();
        if (!p.isEmpty()) b.productImagePaths.append(p);
    }
    for (const QJsonValue &fv : obj.value(QStringLiteral("featuredProducts")).toArray())
    {
        if (fv.isObject())
        {
            FeaturedProduct fp = FeaturedProduct::fromJson(fv.toObject());
            fp.isInventedProp = false;
            if (!fp.productId.isEmpty() || !fp.displayName.isEmpty() || !fp.imagePaths.isEmpty())
            {
                b.featuredProducts.append(fp);
            }
        }
    }
    if (b.featuredProducts.isEmpty()
        && (!b.productId.isEmpty() || !b.productDisplayName.isEmpty() || !b.productImagePaths.isEmpty()))
    {
        FeaturedProduct legacy;
        legacy.productId = b.productId;
        legacy.displayName = b.productDisplayName;
        legacy.productType = b.productType;
        legacy.priceText = b.productPriceText;
        legacy.productUrl = b.productUrl;
        legacy.imagePaths = b.productImagePaths;
        legacy.isInventedProp = false;
        b.featuredProducts.append(legacy);
    }
    else if (!b.featuredProducts.isEmpty())
    {
        b.syncLegacyPrimaryProductFields();
    }
    b.allowInventedSupportingItems = obj.value(QStringLiteral("allowInventedSupportingItems")).toBool(true);
    for (const QJsonValue &iv : obj.value(QStringLiteral("inventedSupportingItems")).toArray())
    {
        if (iv.isObject())
        {
            FeaturedProduct inv = FeaturedProduct::fromJson(iv.toObject());
            inv.isInventedProp = true;
            inv.brand.clear();
            inv.priceText.clear();
            inv.productUrl.clear();
            if (!inv.displayName.isEmpty())
            {
                if (inv.productId.isEmpty())
                {
                    inv.productId = QStringLiteral("invented_%1").arg(b.inventedSupportingItems.size() + 1);
                }
                b.inventedSupportingItems.append(inv);
            }
        }
    }
    for (const QJsonValue &cv : obj.value(QStringLiteral("cast")).toArray())
    {
        if (cv.isObject())
        {
            StoryCharacter c = StoryCharacter::fromJson(cv.toObject());
            if (!c.characterId.isEmpty() || !c.name.isEmpty())
            {
                if (c.characterId.isEmpty())
                {
                    c.characterId = QStringLiteral("char_%1").arg(b.cast.size() + 1);
                }
                b.cast.append(c);
            }
        }
    }
    return b;
}

QJsonObject ShotDefect::toJson() const
{
    return QJsonObject{
        {QStringLiteral("code"), code},
        {QStringLiteral("severity"), severity},
        {QStringLiteral("startSec"), startSec},
        {QStringLiteral("endSec"), endSec},
        {QStringLiteral("description"), description},
        {QStringLiteral("confidence"), confidence}
    };
}

ShotDefect ShotDefect::fromJson(const QJsonObject &obj)
{
    ShotDefect d;
    d.code = obj.value(QStringLiteral("code")).toString(QStringLiteral("OTHER")).trimmed().toUpper();
    d.severity = obj.value(QStringLiteral("severity")).toString(QStringLiteral("MAJOR")).trimmed().toUpper();
    d.startSec = obj.value(QStringLiteral("startSec")).toDouble(0.0);
    d.endSec = obj.value(QStringLiteral("endSec")).toDouble(0.0);
    d.description = obj.value(QStringLiteral("description")).toString().trimmed();
    d.confidence = obj.value(QStringLiteral("confidence")).toDouble(0.0);
    return d;
}

bool ShotReview::hasCriticalDefect() const
{
    for (const auto &d : defects)
    {
        if (d.severity == QLatin1String("CRITICAL"))
        {
            return true;
        }
    }
    return false;
}

int ShotReview::averageScore() const
{
    return qRound((productAccuracy + characterConsistency + motionQuality + narrativeExecution) / 4.0);
}

QJsonObject ShotReview::toJson() const
{
    QJsonArray defArr;
    for (const auto &d : defects)
    {
        defArr.append(d.toJson());
    }
    return QJsonObject{
        {QStringLiteral("attempt"), attempt},
        {QStringLiteral("status"), status},
        {QStringLiteral("productAccuracy"), productAccuracy},
        {QStringLiteral("characterConsistency"), characterConsistency},
        {QStringLiteral("motionQuality"), motionQuality},
        {QStringLiteral("narrativeExecution"), narrativeExecution},
        {QStringLiteral("defects"), defArr},
        {QStringLiteral("repairAction"), repairAction},
        {QStringLiteral("repairInstruction"), repairInstruction},
        {QStringLiteral("trimToSec"), trimToSec},
        {QStringLiteral("summary"), summary}
    };
}

ShotReview ShotReview::fromJson(const QJsonObject &obj)
{
    ShotReview r;
    r.attempt = obj.value(QStringLiteral("attempt")).toInt(1);
    r.status = obj.value(QStringLiteral("status")).toString(QStringLiteral("APPROVED")).trimmed().toUpper();
    r.productAccuracy = obj.value(QStringLiteral("productAccuracy")).toInt(85);
    r.characterConsistency = obj.value(QStringLiteral("characterConsistency")).toInt(85);
    r.motionQuality = obj.value(QStringLiteral("motionQuality")).toInt(85);
    r.narrativeExecution = obj.value(QStringLiteral("narrativeExecution")).toInt(85);
    for (const QJsonValue &dv : obj.value(QStringLiteral("defects")).toArray())
    {
        if (dv.isObject()) r.defects.append(ShotDefect::fromJson(dv.toObject()));
    }
    r.repairAction = obj.value(QStringLiteral("repairAction")).toString(QStringLiteral("APPROVE")).trimmed().toUpper();
    r.repairInstruction = obj.value(QStringLiteral("repairInstruction")).toString().trimmed();
    r.trimToSec = obj.value(QStringLiteral("trimToSec")).toDouble(0.0);
    r.summary = obj.value(QStringLiteral("summary")).toString().trimmed();
    return r;
}

bool ShotContract::isExecutableVideoMode() const
{
    return generationMode == QLatin1String("frames_to_video")
        || generationMode == QLatin1String("start_end_frames")
        || generationMode == QLatin1String("ingredients_to_video")
        || generationMode == QLatin1String("extend_previous");
}

QString ShotContract::effectiveClipPath() const
{
    if (!trimmedVideoPath.isEmpty() && QFileInfo::exists(trimmedVideoPath))
    {
        return trimmedVideoPath;
    }
    return videoPath;
}

QJsonObject ShotContract::toJson() const
{
    QJsonArray revArr;
    for (const auto &r : reviews)
    {
        revArr.append(r.toJson());
    }
    return QJsonObject{
        {QStringLiteral("shotId"), shotId},
        {QStringLiteral("narrativeFunction"), narrativeFunction},
        {QStringLiteral("sceneSummary"), sceneSummary},
        {QStringLiteral("generationMode"), generationMode},
        {QStringLiteral("generationDurationSec"), generationDurationSec},
        {QStringLiteral("targetEditDurationSec"), targetEditDurationSec},
        {QStringLiteral("aspectRatio"), aspectRatio},
        {QStringLiteral("startFramePrompt"), startFramePrompt},
        {QStringLiteral("endFramePrompt"), endFramePrompt},
        {QStringLiteral("videoPrompt"), videoPrompt},
        {QStringLiteral("cameraMotion"), cameraMotion},
        {QStringLiteral("mustPreserve"), mustPreserve},
        {QStringLiteral("subtitleText"), subtitleText},
        {QStringLiteral("voiceOverLine"), voiceOverLine},
        {QStringLiteral("characterIds"), QJsonArray::fromStringList(characterIds)},
        {QStringLiteral("speakerId"), speakerId},
        {QStringLiteral("spokenDialogue"), spokenDialogue},
        {QStringLiteral("voiceDirection"), voiceDirection},
        {QStringLiteral("audioMood"), audioMood},
        {QStringLiteral("triggerUpgradeOverlay"), triggerUpgradeOverlay},
        {QStringLiteral("featuredProductId"), featuredProductId},
        {QStringLiteral("featuredProductName"), featuredProductName},
        {QStringLiteral("startFramePath"), startFramePath},
        {QStringLiteral("endFramePath"), endFramePath},
        {QStringLiteral("startFrameApproved"), startFrameApproved},
        {QStringLiteral("endFrameApproved"), endFrameApproved},
        {QStringLiteral("state"), state},
        {QStringLiteral("attemptsUsed"), attemptsUsed},
        {QStringLiteral("maxAttempts"), maxAttempts},
        {QStringLiteral("creditsUsed"), creditsUsed},
        {QStringLiteral("videoPath"), videoPath},
        {QStringLiteral("trimmedVideoPath"), trimmedVideoPath},
        {QStringLiteral("previewWithOverlayPath"), previewWithOverlayPath},
        {QStringLiteral("lastFrameImagePath"), lastFrameImagePath},
        {QStringLiteral("humanApproved"), humanApproved},
        {QStringLiteral("humanNote"), humanNote},
        {QStringLiteral("humanFeedbackAction"), humanFeedbackAction},
        {QStringLiteral("humanTrimToSec"), humanTrimToSec},
        {QStringLiteral("humanRebuildStartFrame"), humanRebuildStartFrame},
        {QStringLiteral("humanRechainNextClip"), humanRechainNextClip},
        {QStringLiteral("conversationUrl"), conversationUrl},
        {QStringLiteral("lastError"), lastError},
        {QStringLiteral("reviews"), revArr}
    };
}

ShotContract ShotContract::fromJson(const QJsonObject &obj)
{
    ShotContract s;
    s.shotId = obj.value(QStringLiteral("shotId")).toString().trimmed();
    s.narrativeFunction = obj.value(QStringLiteral("narrativeFunction")).toString().trimmed();
    s.sceneSummary = obj.value(QStringLiteral("sceneSummary")).toString().trimmed();
    s.generationMode = obj.value(QStringLiteral("generationMode")).toString(QStringLiteral("frames_to_video")).trimmed();
    s.generationDurationSec = qBound(2, obj.value(QStringLiteral("generationDurationSec")).toInt(4), 15);
    s.targetEditDurationSec = qBound(1.0, obj.value(QStringLiteral("targetEditDurationSec")).toDouble(double(s.generationDurationSec)), 15.0);
    s.aspectRatio = obj.value(QStringLiteral("aspectRatio")).toString(QStringLiteral("9:16")).trimmed();
    s.startFramePrompt = obj.value(QStringLiteral("startFramePrompt")).toString();
    s.endFramePrompt = obj.value(QStringLiteral("endFramePrompt")).toString();
    s.videoPrompt = obj.value(QStringLiteral("videoPrompt")).toString();
    s.cameraMotion = obj.value(QStringLiteral("cameraMotion")).toString();
    s.mustPreserve = obj.value(QStringLiteral("mustPreserve")).toString();
    s.subtitleText = obj.value(QStringLiteral("subtitleText")).toString();
    s.voiceOverLine = obj.value(QStringLiteral("voiceOverLine")).toString();
    for (const QJsonValue &cid : obj.value(QStringLiteral("characterIds")).toArray())
    {
        const QString id = cid.toString().trimmed();
        if (!id.isEmpty() && !s.characterIds.contains(id)) s.characterIds.append(id);
    }
    s.speakerId = obj.value(QStringLiteral("speakerId")).toString().trimmed();
    s.spokenDialogue = obj.value(QStringLiteral("spokenDialogue")).toString().trimmed();
    s.voiceDirection = obj.value(QStringLiteral("voiceDirection")).toString().trimmed();
    s.audioMood = obj.value(QStringLiteral("audioMood")).toString().trimmed().toLower();
    s.triggerUpgradeOverlay = obj.value(QStringLiteral("triggerUpgradeOverlay")).toBool(false);
    s.featuredProductId = obj.value(QStringLiteral("featuredProductId")).toString().trimmed();
    s.featuredProductName = obj.value(QStringLiteral("featuredProductName")).toString().trimmed();
    s.startFramePath = obj.value(QStringLiteral("startFramePath")).toString();
    s.endFramePath = obj.value(QStringLiteral("endFramePath")).toString();
    s.startFrameApproved = obj.value(QStringLiteral("startFrameApproved")).toBool(false);
    s.endFrameApproved = obj.value(QStringLiteral("endFrameApproved")).toBool(false);
    s.state = obj.value(QStringLiteral("state")).toString(QStringLiteral("PLANNED")).trimmed().toUpper();
    s.attemptsUsed = obj.value(QStringLiteral("attemptsUsed")).toInt(0);
    s.maxAttempts = qBound(1, obj.value(QStringLiteral("maxAttempts")).toInt(3), 10);
    s.creditsUsed = obj.value(QStringLiteral("creditsUsed")).toInt(0);
    s.videoPath = obj.value(QStringLiteral("videoPath")).toString();
    s.trimmedVideoPath = obj.value(QStringLiteral("trimmedVideoPath")).toString();
    s.previewWithOverlayPath = obj.value(QStringLiteral("previewWithOverlayPath")).toString();
    s.lastFrameImagePath = obj.value(QStringLiteral("lastFrameImagePath")).toString();
    s.humanApproved = obj.value(QStringLiteral("humanApproved")).toBool(false);
    s.humanNote = obj.value(QStringLiteral("humanNote")).toString();
    s.humanFeedbackAction = obj.value(QStringLiteral("humanFeedbackAction")).toString().trimmed().toLower();
    s.humanTrimToSec = obj.value(QStringLiteral("humanTrimToSec")).toDouble(0.0);
    s.humanRebuildStartFrame = obj.value(QStringLiteral("humanRebuildStartFrame")).toBool(false);
    s.humanRechainNextClip = obj.value(QStringLiteral("humanRechainNextClip")).toBool(false);
    s.conversationUrl = obj.value(QStringLiteral("conversationUrl")).toString();
    s.lastError = obj.value(QStringLiteral("lastError")).toString();
    for (const QJsonValue &rv : obj.value(QStringLiteral("reviews")).toArray())
    {
        if (rv.isObject()) s.reviews.append(ShotReview::fromJson(rv.toObject()));
    }
    return s;
}

QJsonObject ColdAudienceReview::toJson() const
{
    return QJsonObject{
        {QStringLiteral("completed"), completed},
        {QStringLiteral("perceivedStory"), perceivedStory},
        {QStringLiteral("perceivedDesire"), perceivedDesire},
        {QStringLiteral("perceivedTransformation"), perceivedTransformation},
        {QStringLiteral("perceivedProduct"), perceivedProduct},
        {QStringLiteral("perceivedBrand"), perceivedBrand},
        {QStringLiteral("alignmentScore"), alignmentScore},
        {QStringLiteral("productClarityScore"), productClarityScore},
        {QStringLiteral("brandRecallScore"), brandRecallScore},
        {QStringLiteral("emotionalImpactScore"), emotionalImpactScore},
        {QStringLiteral("passed"), passed},
        {QStringLiteral("suggestedEdits"), QJsonArray::fromStringList(suggestedEdits)},
        {QStringLiteral("summary"), summary}
    };
}

ColdAudienceReview ColdAudienceReview::fromJson(const QJsonObject &obj)
{
    ColdAudienceReview r;
    r.completed = obj.value(QStringLiteral("completed")).toBool(false);
    r.perceivedStory = obj.value(QStringLiteral("perceivedStory")).toString();
    r.perceivedDesire = obj.value(QStringLiteral("perceivedDesire")).toString();
    r.perceivedTransformation = obj.value(QStringLiteral("perceivedTransformation")).toString();
    r.perceivedProduct = obj.value(QStringLiteral("perceivedProduct")).toString();
    r.perceivedBrand = obj.value(QStringLiteral("perceivedBrand")).toString();
    r.alignmentScore = obj.value(QStringLiteral("alignmentScore")).toInt(0);
    r.productClarityScore = obj.value(QStringLiteral("productClarityScore")).toInt(0);
    r.brandRecallScore = obj.value(QStringLiteral("brandRecallScore")).toInt(0);
    r.emotionalImpactScore = obj.value(QStringLiteral("emotionalImpactScore")).toInt(0);
    r.passed = obj.value(QStringLiteral("passed")).toBool(false);
    for (const QJsonValue &ev : obj.value(QStringLiteral("suggestedEdits")).toArray())
    {
        const QString s = ev.toString().trimmed();
        if (!s.isEmpty()) r.suggestedEdits.append(s);
    }
    r.summary = obj.value(QStringLiteral("summary")).toString();
    return r;
}

int StoryProductionState::effectiveTeaserLastShotIndex() const
{
    if (shots.isEmpty())
    {
        return -1;
    }
    if (teaserStopAfterShotIndex >= 0 && teaserStopAfterShotIndex < shots.size())
    {
        return teaserStopAfterShotIndex;
    }
    // ~30% of shots (at least 2 shots when >= 4 shots exist, so teaser has Hook + Conflict/Cliffhanger)
    const int count = qBound(1, int(std::ceil(shots.size() * 0.35)), qMax(1, int(shots.size()) - 1));
    return count - 1;
}

double StoryProductionState::approvedDurationSeconds(bool teaserOnly) const
{
    double total = 0.0;
    const int limit = teaserOnly ? (effectiveTeaserLastShotIndex() + 1) : int(shots.size());
    for (int i = 0; i < qMin<int>(limit, shots.size()); ++i)
    {
        if (shots[i].state == QLatin1String("APPROVED"))
        {
            total += shots[i].targetEditDurationSec;
        }
    }
    return total;
}

QJsonObject StoryProductionState::toCreativeDna(const QString &shortCode,
                                                const QString &accountId,
                                                const QString &deliveryPart) const
{
    QJsonObject dna;
    dna.insert(QStringLiteral("schemaVersion"), 1);
    dna.insert(QStringLiteral("shortCode"), shortCode);
    dna.insert(QStringLiteral("createdAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    if (!accountId.isEmpty())
    {
        dna.insert(QStringLiteral("accountId"), accountId);
    }
    dna.insert(QStringLiteral("format"), QStringLiteral("video"));
    dna.insert(QStringLiteral("strategy"), QStringLiteral("storytelling_studio"));
    dna.insert(QStringLiteral("executionFormat"),
               upgradeOverlay.enabled ? QStringLiteral("story_gamer_upgrade") : QStringLiteral("story_dramabox_arc"));
    dna.insert(QStringLiteral("storyId"), storyId);
    dna.insert(QStringLiteral("storySeriesId"), storyId);
    dna.insert(QStringLiteral("storyTemplateId"), templateId);
    dna.insert(QStringLiteral("emotionalTerritory"), emotionalTerritory);
    dna.insert(QStringLiteral("primaryTransformation"), primaryTransformation);
    dna.insert(QStringLiteral("secondaryTransformation"), secondaryTransformation);
    dna.insert(QStringLiteral("narrativeMechanism"), narrativeMechanism);
    const QString cleanPart = deliveryPart.trimmed().toLower().isEmpty() ? QStringLiteral("full") : deliveryPart.trimmed().toLower();
    const bool isPart1 = (cleanPart == QLatin1String("part1"))
        || (cleanPart == QLatin1String("full") && teaserMode && !assembledVideoPath.isEmpty() && teaserVideoPath == assembledVideoPath);
    dna.insert(QStringLiteral("storyPart"), isPart1 ? QStringLiteral("part1") : cleanPart);
    dna.insert(QStringLiteral("isTeaser"), isPart1);
    dna.insert(QStringLiteral("hasPart2Pending"), isPart1 && part2ShortCode.isEmpty());
    if (!part1ShortCode.isEmpty() && !isPart1)
    {
        dna.insert(QStringLiteral("parentPart1ShortCode"), part1ShortCode);
    }
    dna.insert(QStringLiteral("scriptScore"), scriptScore.totalScore);

    // Product metadata (primary + full multi-product list + optional invented supporting props)
    if (!bible.productId.isEmpty()) dna.insert(QStringLiteral("productId"), bible.productId);
    if (!bible.productDisplayName.isEmpty())
    {
        dna.insert(QStringLiteral("productCustomName"), bible.productDisplayName);
        dna.insert(QStringLiteral("productTitle"), bible.productDisplayName);
    }
    if (!bible.productType.isEmpty()) dna.insert(QStringLiteral("productType"), bible.productType);
    if (!bible.productPriceText.isEmpty()) dna.insert(QStringLiteral("productFormattedPrice"), bible.productPriceText);
    const auto realProducts = bible.effectiveFeaturedProducts();
    if (!realProducts.isEmpty())
    {
        QJsonArray idsArr;
        QJsonArray prodsArr;
        for (const auto &fp : realProducts)
        {
            if (fp.isInventedProp) continue;
            if (!fp.productId.isEmpty()) idsArr.append(fp.productId);
            prodsArr.append(QJsonObject{
                {QStringLiteral("productId"), fp.productId},
                {QStringLiteral("displayName"), fp.displayName},
                {QStringLiteral("productType"), fp.productType},
                {QStringLiteral("priceText"), fp.priceText}
            });
        }
        if (!idsArr.isEmpty()) dna.insert(QStringLiteral("featuredProductIds"), idsArr);
        if (!prodsArr.isEmpty()) dna.insert(QStringLiteral("featuredProducts"), prodsArr);
    }
    dna.insert(QStringLiteral("allowInventedSupportingItems"), bible.allowInventedSupportingItems);
    if (!bible.inventedSupportingItems.isEmpty())
    {
        QJsonArray invArr;
        for (const auto &inv : bible.inventedSupportingItems)
        {
            invArr.append(QJsonObject{
                {QStringLiteral("displayName"), inv.displayName},
                {QStringLiteral("productType"), inv.productType},
                {QStringLiteral("visualDescription"), inv.visualDescription}
            });
        }
        dna.insert(QStringLiteral("inventedSupportingItems"), invArr);
    }

    // Overlay & audio metadata (ensures TikTok auto-publisher won't double-overlay or mute SFX/VO!)
    dna.insert(QStringLiteral("upgradeOverlayEnabled"), upgradeOverlay.enabled);
    dna.insert(QStringLiteral("upgradeEffectStyle"), upgradeOverlay.enabled ? upgradeOverlay.visualStyle : QStringLiteral("none"));
    dna.insert(QStringLiteral("upgradeShowPrice"), upgradeOverlay.enabled && upgradeOverlay.showPrice);
    const bool hasBurnedOverlay = upgradeOverlay.enabled || enableSubtitles;
    const bool hasBurnedAudio = (upgradeOverlay.enabled && !upgradeOverlay.soundEffectId.isEmpty()
                                 && upgradeOverlay.soundEffectId != QLatin1String("none"))
        || enableSpokenDialogue
        || enableVoiceOver
        || !voiceOverAudioPath.isEmpty()
        || !musicAudioPath.isEmpty()
        || (!musicPreset.isEmpty() && musicPreset != QLatin1String("none"));
    dna.insert(QStringLiteral("enableSpokenDialogue"), enableSpokenDialogue);
    dna.insert(QStringLiteral("musicPreset"), musicPreset);
    dna.insert(QStringLiteral("castSize"), int(bible.cast.size()));
    dna.insert(QStringLiteral("overlayPolicy"), hasBurnedOverlay ? QStringLiteral("clean") : QStringLiteral("auto"));
    dna.insert(QStringLiteral("preserveOriginalAudio"), hasBurnedAudio);

    // Production Learning telemetry
    dna.insert(QStringLiteral("videoGeneratorId"), generatorId);
    if (!flowModel.isEmpty()) dna.insert(QStringLiteral("flowModel"), flowModel);
    dna.insert(QStringLiteral("shotCount"), int(shots.size()));
    dna.insert(QStringLiteral("totalGenerationAttempts"), totalGenerationAttempts);
    dna.insert(QStringLiteral("firstAttemptApprovedShots"), firstAttemptApprovedShots);
    const double approvedSec = approvedDurationSeconds(false);
    dna.insert(QStringLiteral("approvedDurationSec"), approvedSec);
    dna.insert(QStringLiteral("totalCreditsUsed"), totalCreditsUsed);
    if (approvedSec > 0.0 && totalCreditsUsed >= 0)
    {
        dna.insert(QStringLiteral("creditsPerApprovedSecond"),
                   std::round((double(totalCreditsUsed) / approvedSec) * 100.0) / 100.0);
    }
    if (!defectCounts.isEmpty())
    {
        QJsonObject dc;
        for (auto it = defectCounts.begin(); it != defectCounts.end(); ++it)
        {
            dc.insert(it.key(), it.value());
        }
        dna.insert(QStringLiteral("defectCategories"), dc);
    }
    if (finalReview.completed)
    {
        dna.insert(QStringLiteral("coldAudiencePassed"), finalReview.passed);
        dna.insert(QStringLiteral("coldAudienceAlignmentScore"), finalReview.alignmentScore);
    }
    if (!hookText.isEmpty()) dna.insert(QStringLiteral("hook"), hookText);
    return dna;
}

QJsonObject StoryProductionState::toJson() const
{
    QJsonArray shotsArr;
    for (const auto &s : shots)
    {
        shotsArr.append(s.toJson());
    }
    QJsonArray hooksArr;
    for (const auto &h : suggestedHooks)
    {
        hooksArr.append(QJsonObject{{QStringLiteral("hook"), h.first}, {QStringLiteral("description"), h.second}});
    }
    QJsonObject defObj;
    for (auto it = defectCounts.begin(); it != defectCounts.end(); ++it)
    {
        defObj.insert(it.key(), it.value());
    }
    return QJsonObject{
        {QStringLiteral("schemaVersion"), schemaVersion},
        {QStringLiteral("storyId"), storyId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : storyId},
        {QStringLiteral("templateId"), templateId},
        {QStringLiteral("title"), title},
        {QStringLiteral("userBrief"), userBrief},
        {QStringLiteral("emotionalTerritory"), emotionalTerritory},
        {QStringLiteral("primaryTransformation"), primaryTransformation},
        {QStringLiteral("secondaryTransformation"), secondaryTransformation},
        {QStringLiteral("narrativeMechanism"), narrativeMechanism},
        {QStringLiteral("teaserMode"), teaserMode},
        {QStringLiteral("teaserStopAfterShotIndex"), teaserStopAfterShotIndex},
        {QStringLiteral("teaserCompleted"), teaserCompleted},
        {QStringLiteral("humanReviewMode"), humanReviewMode},
        {QStringLiteral("humanInTheLoop"), humanInTheLoop},
        {QStringLiteral("humanConfirmedAssets"), humanConfirmedAssets},
        {QStringLiteral("humanConfirmedFinalVideo"), humanConfirmedFinalVideo},
        {QStringLiteral("hookText"), hookText},
        {QStringLiteral("postDescription"), postDescription},
        {QStringLiteral("suggestedHooks"), hooksArr},
        {QStringLiteral("videoFormatLabel"), videoFormatLabel},
        {QStringLiteral("generatorId"), generatorId},
        {QStringLiteral("flowModel"), flowModel},
        {QStringLiteral("flowResolution"), flowResolution},
        {QStringLiteral("competingWriters"), competingWriters},
        {QStringLiteral("enableSubtitles"), enableSubtitles},
        {QStringLiteral("enableSpokenDialogue"), enableSpokenDialogue},
        {QStringLiteral("dialogueLanguage"), dialogueLanguage},
        {QStringLiteral("enableVoiceOver"), enableVoiceOver},
        {QStringLiteral("voiceOverAudioPath"), voiceOverAudioPath},
        {QStringLiteral("musicPreset"), musicPreset},
        {QStringLiteral("musicAudioPath"), musicAudioPath},
        {QStringLiteral("scriptScore"), scriptScore.toJson()},
        {QStringLiteral("bible"), bible.toJson()},
        {QStringLiteral("upgradeOverlay"), upgradeOverlay.toJson()},
        {QStringLiteral("shots"), shotsArr},
        {QStringLiteral("assembledVideoPath"), assembledVideoPath},
        {QStringLiteral("teaserVideoPath"), teaserVideoPath},
        {QStringLiteral("part1VideoPath"), part1VideoPath},
        {QStringLiteral("part2VideoPath"), part2VideoPath},
        {QStringLiteral("finalizedShortCode"), finalizedShortCode},
        {QStringLiteral("part1ShortCode"), part1ShortCode},
        {QStringLiteral("part2ShortCode"), part2ShortCode},
        {QStringLiteral("fullShortCode"), fullShortCode},
        {QStringLiteral("finalReview"), finalReview.toJson()},
        {QStringLiteral("totalGenerationAttempts"), totalGenerationAttempts},
        {QStringLiteral("firstAttemptApprovedShots"), firstAttemptApprovedShots},
        {QStringLiteral("totalCreditsUsed"), totalCreditsUsed},
        {QStringLiteral("defectCounts"), defObj}
    };
}

StoryProductionState StoryProductionState::fromJson(const QJsonObject &obj)
{
    StoryProductionState st;
    st.schemaVersion = obj.value(QStringLiteral("schemaVersion")).toInt(1);
    st.storyId = obj.value(QStringLiteral("storyId")).toString();
    if (st.storyId.isEmpty()) st.storyId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    st.templateId = obj.value(QStringLiteral("templateId")).toString(QStringLiteral("gamer_outfit_upgrade"));
    st.title = obj.value(QStringLiteral("title")).toString();
    st.userBrief = obj.value(QStringLiteral("userBrief")).toString();
    st.emotionalTerritory = obj.value(QStringLiteral("emotionalTerritory")).toString(QStringLiteral("distinction"));
    st.primaryTransformation = obj.value(QStringLiteral("primaryTransformation")).toString(QStringLiteral("ordinary_to_extraordinary"));
    st.secondaryTransformation = obj.value(QStringLiteral("secondaryTransformation")).toString(QStringLiteral("insecurity_to_confidence"));
    st.narrativeMechanism = obj.value(QStringLiteral("narrativeMechanism")).toString(QStringLiteral("outfit_upgrade"));
    st.teaserMode = obj.value(QStringLiteral("teaserMode")).toBool(false);
    st.teaserStopAfterShotIndex = obj.value(QStringLiteral("teaserStopAfterShotIndex")).toInt(-1);
    st.teaserCompleted = obj.value(QStringLiteral("teaserCompleted")).toBool(false);
    if (obj.contains(QStringLiteral("humanReviewMode")))
    {
        st.humanReviewMode = obj.value(QStringLiteral("humanReviewMode")).toString(QStringLiteral("batch")).trimmed().toLower();
        if (st.humanReviewMode != QLatin1String("batch")
            && st.humanReviewMode != QLatin1String("per_clip")
            && st.humanReviewMode != QLatin1String("auto"))
        {
            st.humanReviewMode = QStringLiteral("batch");
        }
        st.humanInTheLoop = (st.humanReviewMode == QLatin1String("per_clip"))
            || obj.value(QStringLiteral("humanInTheLoop")).toBool(false);
    }
    else if (obj.contains(QStringLiteral("humanInTheLoop")))
    {
        st.humanInTheLoop = obj.value(QStringLiteral("humanInTheLoop")).toBool(false);
        st.humanReviewMode = st.humanInTheLoop ? QStringLiteral("per_clip") : QStringLiteral("batch");
    }
    else
    {
        st.humanReviewMode = QStringLiteral("batch");
        st.humanInTheLoop = false;
    }
    st.humanConfirmedAssets = obj.value(QStringLiteral("humanConfirmedAssets")).toBool(false);
    st.humanConfirmedFinalVideo = obj.value(QStringLiteral("humanConfirmedFinalVideo")).toBool(false);
    st.hookText = obj.value(QStringLiteral("hookText")).toString();
    st.postDescription = obj.value(QStringLiteral("postDescription")).toString();
    for (const QJsonValue &hv : obj.value(QStringLiteral("suggestedHooks")).toArray())
    {
        const QJsonObject ho = hv.toObject();
        st.suggestedHooks.append({ho.value(QStringLiteral("hook")).toString(),
                                  ho.value(QStringLiteral("description")).toString()});
    }
    st.videoFormatLabel = obj.value(QStringLiteral("videoFormatLabel")).toString(QStringLiteral("vertical (9:16)"));
    st.generatorId = obj.value(QStringLiteral("generatorId")).toString(QStringLiteral("google-flow-browser"));
    st.flowModel = obj.value(QStringLiteral("flowModel")).toString();
    st.flowResolution = obj.value(QStringLiteral("flowResolution")).toString(QStringLiteral("720p"));
    st.competingWriters = obj.value(QStringLiteral("competingWriters")).toBool(false);
    st.enableSubtitles = obj.value(QStringLiteral("enableSubtitles")).toBool(false);
    st.enableSpokenDialogue = obj.value(QStringLiteral("enableSpokenDialogue")).toBool(false);
    st.dialogueLanguage = obj.value(QStringLiteral("dialogueLanguage")).toString(QStringLiteral("English (US)")).trimmed();
    if (st.dialogueLanguage.isEmpty()) st.dialogueLanguage = QStringLiteral("English (US)");
    st.enableVoiceOver = obj.value(QStringLiteral("enableVoiceOver")).toBool(false);
    st.voiceOverAudioPath = obj.value(QStringLiteral("voiceOverAudioPath")).toString();
    st.musicPreset = obj.value(QStringLiteral("musicPreset")).toString(QStringLiteral("none")).trimmed().toLower();
    if (st.musicPreset.isEmpty()) st.musicPreset = QStringLiteral("none");
    st.musicAudioPath = obj.value(QStringLiteral("musicAudioPath")).toString();
    st.scriptScore = ScriptScore::fromJson(obj.value(QStringLiteral("scriptScore")).toObject());
    st.bible = ProductionBible::fromJson(obj.value(QStringLiteral("bible")).toObject());
    st.upgradeOverlay = UpgradeOverlayComposer::UpgradeOverlaySpec::fromJson(
        obj.value(QStringLiteral("upgradeOverlay")).toObject());
    for (const QJsonValue &sv : obj.value(QStringLiteral("shots")).toArray())
    {
        if (sv.isObject()) st.shots.append(ShotContract::fromJson(sv.toObject()));
    }
    st.assembledVideoPath = obj.value(QStringLiteral("assembledVideoPath")).toString();
    st.teaserVideoPath = obj.value(QStringLiteral("teaserVideoPath")).toString();
    st.part1VideoPath = obj.value(QStringLiteral("part1VideoPath")).toString();
    st.part2VideoPath = obj.value(QStringLiteral("part2VideoPath")).toString();
    st.finalizedShortCode = obj.value(QStringLiteral("finalizedShortCode")).toString();
    st.part1ShortCode = obj.value(QStringLiteral("part1ShortCode")).toString();
    st.part2ShortCode = obj.value(QStringLiteral("part2ShortCode")).toString();
    st.fullShortCode = obj.value(QStringLiteral("fullShortCode")).toString();
    st.finalReview = ColdAudienceReview::fromJson(obj.value(QStringLiteral("finalReview")).toObject());
    st.totalGenerationAttempts = obj.value(QStringLiteral("totalGenerationAttempts")).toInt(0);
    st.firstAttemptApprovedShots = obj.value(QStringLiteral("firstAttemptApprovedShots")).toInt(0);
    st.totalCreditsUsed = obj.value(QStringLiteral("totalCreditsUsed")).toInt(0);
    const QJsonObject defObj = obj.value(QStringLiteral("defectCounts")).toObject();
    for (auto it = defObj.begin(); it != defObj.end(); ++it)
    {
        st.defectCounts.insert(it.key(), it.value().toInt(0));
    }
    return st;
}

bool StoryProductionState::saveToFile(const QString &filePath, QString *outError) const
{
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    const QByteArray bytes = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
    {
        if (outError) *outError = f.errorString();
        return false;
    }
    return true;
}

bool StoryProductionState::loadFromFile(const QString &filePath, StoryProductionState *outState, QString *outError)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
    {
        if (outError) *outError = f.errorString();
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
    {
        if (outError) *outError = err.errorString();
        return false;
    }
    if (outState)
    {
        *outState = fromJson(doc.object());
    }
    return true;
}

UpgradeOverlayComposer::UpgradeOverlaySpec buildUpgradeOverlayForShot(
    const StoryProductionState &state,
    const ShotContract &shot,
    bool *outIsInventedProp)
{
    if (outIsInventedProp)
    {
        *outIsInventedProp = false;
    }
    UpgradeOverlayComposer::UpgradeOverlaySpec card = state.upgradeOverlay;

    FeaturedProduct matched;
    if (!shot.featuredProductId.trimmed().isEmpty())
    {
        matched = state.bible.findProductById(shot.featuredProductId);
    }
    if (matched.displayName.isEmpty() && matched.productId.isEmpty() && !shot.featuredProductName.trimmed().isEmpty())
    {
        matched = state.bible.findProductById(shot.featuredProductName);
    }

    if (matched.isInventedProp)
    {
        // Invented non-Pradize supporting props MUST NEVER display a Pradize catalog card or fake price
        if (outIsInventedProp)
        {
            *outIsInventedProp = true;
        }
        card.enabled = false;
        return card;
    }

    if (!matched.displayName.isEmpty() || !matched.productId.isEmpty())
    {
        card.productName = matched.displayName;
        if (!matched.productType.isEmpty())
        {
            card.productType = matched.productType;
        }
        card.priceText = matched.priceText;
        if (!matched.brand.trimmed().isEmpty())
        {
            card.brandName = matched.brand.trimmed().toUpper();
        }
        // Prefer the regenerated styled thumbnail (matching video protagonist + film style) over raw vendor photo
        if (!matched.styledCardThumbPath.isEmpty() && QFileInfo::exists(matched.styledCardThumbPath))
        {
            card.thumbnailPath = matched.styledCardThumbPath;
        }
        else if (!matched.imagePaths.isEmpty())
        {
            card.thumbnailPath = matched.imagePaths.first();
        }
        if (!matched.upgradeClassification.trimmed().isEmpty())
        {
            card.classification = matched.upgradeClassification.trimmed();
        }
        if (!matched.upgradeStats.isEmpty())
        {
            card.stats = matched.upgradeStats;
        }
    }
    else
    {
        const auto realProds = state.bible.effectiveFeaturedProducts();
        if (card.productName.isEmpty()) card.productName = state.bible.productDisplayName;
        if (card.productType.isEmpty()) card.productType = state.bible.productType;
        if (card.priceText.isEmpty()) card.priceText = state.bible.productPriceText;
        if (!realProds.isEmpty() && !realProds.first().styledCardThumbPath.isEmpty()
            && QFileInfo::exists(realProds.first().styledCardThumbPath))
        {
            card.thumbnailPath = realProds.first().styledCardThumbPath;
        }
        else if (card.thumbnailPath.isEmpty() && !state.bible.productImagePaths.isEmpty())
        {
            card.thumbnailPath = state.bible.productImagePaths.first();
        }
    }
    return card;
}

} // namespace Storytelling
