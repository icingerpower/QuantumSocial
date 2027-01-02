// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1.
#pragma GCC optimize("O1")

#include "McpCatalogClient.h"
#include "InspirationAdaptationMethod.h"

#include <QCoro/QCoroTimer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>

#include <chrono>

namespace {

McpCatalogClient::MockToolFn g_mockToolFn;
McpCatalogClient::MockImageFn g_mockImageFn;

int popularityRank(const QString &tier)
{
    const QString low = tier.trimmed().toLower();
    if (low == QLatin1String("bestseller")) return 3;
    if (low == QLatin1String("popular")) return 2;
    return 1;
}

int minTierRequiredRank(const QString &minTier)
{
    const QString low = minTier.trimmed().toLower();
    if (low == QLatin1String("bestseller")) return 3;
    if (low == QLatin1String("popular")) return 2;
    return 1;
}

bool isExtremeMaleSkewedProduct(const QJsonObject &mcpItem)
{
    const QString title = mcpItem.value(QStringLiteral("title")).toString().toLower();
    // Skip extreme 15-18cm stripper/fetish platforms when targeting women-first organic growth
    static const QRegularExpression extremeCmRe(QStringLiteral(R"(\b(1[5-9]|2[0-4])\s*cm\b)"));
    if (extremeCmRe.match(title).hasMatch())
    {
        return true;
    }
    if (title.contains(QLatin1String("pole dance"))
        || title.contains(QLatin1String("stripper"))
        || title.contains(QLatin1String("clear platform"))
        || title.contains(QLatin1String("very high")))
    {
        if (title.contains(QLatin1String("14 cm")) || title.contains(QLatin1String("16 cm"))
            || title.contains(QLatin1String("clear-platform")))
        {
            return true;
        }
    }
    return false;
}

QString normalizeShortCategoryNoun(const QString &title, const QString &productType)
{
    const QString combined = (productType + QLatin1Char(' ') + title).toLower();
    if (combined.contains(QLatin1String("bootie")) || combined.contains(QLatin1String("ankle boot")))
        return QStringLiteral("Booties");
    if (combined.contains(QLatin1String("boot")))
        return QStringLiteral("Boots");
    if (combined.contains(QLatin1String("sandal")))
        return QStringLiteral("Sandals");
    if (combined.contains(QLatin1String("pump")))
        return QStringLiteral("Pumps");
    if (combined.contains(QLatin1String("stiletto")) || combined.contains(QLatin1String("heel")))
        return QStringLiteral("Heels");
    if (combined.contains(QLatin1String("gown")))
        return QStringLiteral("Gown");
    if (combined.contains(QLatin1String("dress")))
        return QStringLiteral("Dress");
    if (combined.contains(QLatin1String("coat")))
        return QStringLiteral("Coat");
    if (combined.contains(QLatin1String("jacket")) || combined.contains(QLatin1String("blazer")))
        return QStringLiteral("Jacket");
    if (combined.contains(QLatin1String("skirt")) || combined.contains(QLatin1String("set"))
        || combined.contains(QLatin1String("suit")))
        return QStringLiteral("Set");
    if (combined.contains(QLatin1String("clutch")))
        return QStringLiteral("Clutch");
    if (combined.contains(QLatin1String("bag")))
        return QStringLiteral("Bag");
    if (combined.contains(QLatin1String("flat")) || combined.contains(QLatin1String("loafer")))
        return QStringLiteral("Flats");
    return QStringLiteral("Style");
}

QString mapToBroadCategory(const QString &productType, const QString &title)
{
    const QString combined = (productType + QLatin1Char(' ') + title).toLower();
    if (combined.contains(QLatin1String("boot"))) return QStringLiteral("boots");
    if (combined.contains(QLatin1String("sandal"))) return QStringLiteral("sandals");
    if (combined.contains(QLatin1String("pump")) || combined.contains(QLatin1String("stiletto"))
        || combined.contains(QLatin1String("heel"))) return QStringLiteral("pumps");
    if (combined.contains(QLatin1String("dress")) || combined.contains(QLatin1String("gown")))
        return QStringLiteral("dresses");
    if (combined.contains(QLatin1String("coat")) || combined.contains(QLatin1String("jacket")))
        return QStringLiteral("coats");
    if (combined.contains(QLatin1String("set")) || combined.contains(QLatin1String("suit")))
        return QStringLiteral("sets");
    if (combined.contains(QLatin1String("bag")) || combined.contains(QLatin1String("clutch")))
        return QStringLiteral("bags");
    return QStringLiteral("shoes");
}

bool isFlatlayOrOverheadText(const QString &text)
{
    const QString low = text.toLower();
    return low.contains(QLatin1String("overhead"))
        || low.contains(QLatin1String("insole"))
        || low.contains(QLatin1String("top-down"))
        || low.contains(QLatin1String("top down"))
        || low.contains(QLatin1String("flatlay"))
        || low.contains(QLatin1String("flat lay"))
        || low.contains(QLatin1String("flat-lay"))
        || low.contains(QLatin1String("birdseye"))
        || low.contains(QLatin1String("bird's-eye"))
        || low.contains(QLatin1String("strap layout"))
        || low.contains(QLatin1String("sole view"));
}

bool isExplicitOnModelText(const QString &text)
{
    const QString low = text.toLower();
    return low.contains(QLatin1String("on-model"))
        || low.contains(QLatin1String("on model"))
        || low.contains(QLatin1String("leg stride"))
        || low.contains(QLatin1String("stride"))
        || low.contains(QLatin1String("lifestyle"))
        || low.contains(QLatin1String("editorial"))
        || low.contains(QLatin1String("poised"))
        || low.contains(QLatin1String("stance"));
}

} // namespace

void McpCatalogClient::setMockTransportForTests(MockToolFn toolFn, MockImageFn imageFn)
{
    g_mockToolFn = std::move(toolFn);
    g_mockImageFn = std::move(imageFn);
}

QList<QPair<QString, QString>> McpCatalogClient::majorProductTypeOptions()
{
    return {
        {QStringLiteral("heels"), QStringLiteral("Heels (mostly Heels/Pumps + Boots/Sandals)")},
        {QStringLiteral("shoes"), QStringLiteral("Shoes (Heels, Pumps, Boots, Sandals)")},
        {QStringLiteral("pumps"), QStringLiteral("Classic & Evening Pumps")},
        {QStringLiteral("boots"), QStringLiteral("Boots (Knee-High, Ankle, Tall)")},
        {QStringLiteral("dresses"), QStringLiteral("Dresses & Gowns")},
        {QStringLiteral("coats"), QStringLiteral("Coats & Outerwear")},
        {QStringLiteral("sets"), QStringLiteral("Sets & Workwear")},
        {QStringLiteral("all"), QStringLiteral("All Product Types (Unrestricted)")}
    };
}

QString McpCatalogClient::majorProductTypeLabel(const QString &key)
{
    const QString low = key.trimmed().toLower();
    for (const auto &opt : majorProductTypeOptions())
    {
        if (opt.first == low)
        {
            return opt.second;
        }
    }
    return QStringLiteral("All Product Types (Unrestricted)");
}

QString McpCatalogClient::inferMajorProductType(const QString &workspaceDirName,
                                                const QStringList &workspaceCategories)
{
    const QString joined = (workspaceDirName + QLatin1Char(' ')
                            + workspaceCategories.join(QLatin1Char(' '))).toLower();
    if (joined.contains(QLatin1String("heel")) || joined.contains(QLatin1String("stiletto")))
        return QStringLiteral("heels");
    if (joined.contains(QLatin1String("pump")))
        return QStringLiteral("pumps");
    if (joined.contains(QLatin1String("boot")))
        return QStringLiteral("boots");
    if (joined.contains(QLatin1String("shoe")) || joined.contains(QLatin1String("footwear")))
        return QStringLiteral("shoes");
    if (joined.contains(QLatin1String("dress")) || joined.contains(QLatin1String("gown")))
        return QStringLiteral("dresses");
    if (joined.contains(QLatin1String("coat")) || joined.contains(QLatin1String("outerwear")))
        return QStringLiteral("coats");
    if (joined.contains(QLatin1String("set")) || joined.contains(QLatin1String("workwear")))
        return QStringLiteral("sets");
    return QStringLiteral("all");
}

QString McpCatalogClient::makeTwoWordProductTag(const QString &title, const QString &productType)
{
    QString clean = title.trimmed();
    // Strip leading brand prefix if present
    static const QRegularExpression brandPrefixRe(QStringLiteral(R"(^pradize\s*[-·—:]?\s*)"),
                                                  QRegularExpression::CaseInsensitiveOption);
    clean.remove(brandPrefixRe);
    // Split on em-dash / hyphen / pipe to get the model name first
    const QString head = clean.split(QRegularExpression(QStringLiteral(R"(\s*[—–|:]\s*)"))).value(0).trimmed();
    const QStringList words = head.split(QRegularExpression(QStringLiteral(R"(\s+)")), Qt::SkipEmptyParts);
    QString firstWord;
    for (const QString &w : words)
    {
        int start = 0;
        int end = w.size();
        while (start < end && !w.at(start).isLetterOrNumber()) ++start;
        while (end > start && !w.at(end - 1).isLetterOrNumber()) --end;
        const QString stripped = w.mid(start, end - start);
        if (stripped.size() >= 2 && stripped.compare(QLatin1String("the"), Qt::CaseInsensitive) != 0)
        {
            firstWord = stripped;
            break;
        }
    }
    if (firstWord.isEmpty())
    {
        firstWord = QStringLiteral("Pradize");
    }
    else
    {
        firstWord[0] = firstWord[0].toUpper();
    }
    const QString noun = normalizeShortCategoryNoun(title, productType);
    if (firstWord.compare(noun, Qt::CaseInsensitive) == 0)
    {
        return QStringLiteral("Pradize %1").arg(noun);
    }
    return QStringLiteral("%1 %2").arg(firstWord, noun);
}

QString McpCatalogClient::footwearGroupKey(const QString &productType, const QString &title)
{
    const QString combined = (productType + QLatin1Char(' ') + title).toLower();
    if (combined.contains(QLatin1String("bootie")) || combined.contains(QLatin1String("ankle boot")))
        return QStringLiteral("ankle_boots");
    if (combined.contains(QLatin1String("knee-high")) || combined.contains(QLatin1String("thigh"))
        || combined.contains(QLatin1String("over-the-knee")) || combined.contains(QLatin1String("boot")))
        return QStringLiteral("tall_boots");
    if (combined.contains(QLatin1String("sandal")))
        return QStringLiteral("sandals");
    if (combined.contains(QLatin1String("pump")) || combined.contains(QLatin1String("stiletto"))
        || combined.contains(QLatin1String("heel")) || combined.contains(QLatin1String("mary jane"))
        || combined.contains(QLatin1String("slingback")))
        return QStringLiteral("pumps_heels");
    if (combined.contains(QLatin1String("dress")) || combined.contains(QLatin1String("gown")))
        return QStringLiteral("dresses");
    if (combined.contains(QLatin1String("coat")) || combined.contains(QLatin1String("jacket")))
        return QStringLiteral("coats");
    if (combined.contains(QLatin1String("set")) || combined.contains(QLatin1String("suit")))
        return QStringLiteral("sets");
    if (combined.contains(QLatin1String("bag")) || combined.contains(QLatin1String("clutch")))
        return QStringLiteral("bags");
    return QStringLiteral("other");
}

bool McpCatalogClient::hasCleanWornOnModelImage(const QJsonObject &mcpItem)
{
    const QJsonArray images = mcpItem.value(QStringLiteral("images")).toArray();
    if (images.isEmpty())
    {
        // Minimal summary / offline mock without an `images` metadata array
        return true;
    }
    for (const QJsonValue &iv : images)
    {
        const QJsonObject img = iv.toObject();
        const QString url = img.value(QStringLiteral("url")).toString().trimmed();
        if (url.isEmpty()) continue;
        const QString role = img.value(QStringLiteral("shot_role")).toString().toLower();
        const QString alt = img.value(QStringLiteral("alt_text")).toString();
        const bool worn = img.value(QStringLiteral("is_worn")).toBool(false);
        const bool flatlay = isFlatlayOrOverheadText(alt) || isFlatlayOrOverheadText(url);
        if ((worn || role == QLatin1String("lifestyle") || isExplicitOnModelText(alt)) && !flatlay)
        {
            return true;
        }
    }
    return false;
}

QString McpCatalogClient::pickBestImageUrl(const QJsonObject &mcpItem, bool preferWornImage)
{
    const QJsonArray images = mcpItem.value(QStringLiteral("images")).toArray();
    QString img7OnModelUrl;
    QString explicitOnModelUrl;
    QString cleanWornUrl;
    QString anyWornUrl;
    QString heroUrl;
    QString firstUrl;
    for (const QJsonValue &iv : images)
    {
        const QJsonObject img = iv.toObject();
        const QString url = img.value(QStringLiteral("url")).toString().trimmed();
        if (url.isEmpty()) continue;
        if (firstUrl.isEmpty()) firstUrl = url;

        const int order = img.value(QStringLiteral("display_order")).toInt(0);
        const QString role = img.value(QStringLiteral("shot_role")).toString().toLower();
        const QString alt = img.value(QStringLiteral("alt_text")).toString();
        const bool worn = img.value(QStringLiteral("is_worn")).toBool(false);
        const bool flatlay = isFlatlayOrOverheadText(alt) || isFlatlayOrOverheadText(url);

        if (worn || role == QLatin1String("lifestyle"))
        {
            if (anyWornUrl.isEmpty()) anyWornUrl = url;
            if (!flatlay)
            {
                if (order == 7 && img7OnModelUrl.isEmpty())
                {
                    img7OnModelUrl = url;
                }
                if (isExplicitOnModelText(alt) && explicitOnModelUrl.isEmpty())
                {
                    explicitOnModelUrl = url;
                }
                if (cleanWornUrl.isEmpty())
                {
                    cleanWornUrl = url;
                }
            }
        }
        if ((img.value(QStringLiteral("is_primary")).toBool(false) || role == QLatin1String("hero"))
            && heroUrl.isEmpty())
        {
            heroUrl = url;
        }
    }
    const QString primaryUrl = mcpItem.value(QStringLiteral("primary_image")).toObject()
        .value(QStringLiteral("url")).toString().trimmed();
    if (preferWornImage)
    {
        // Prefer Image 7 (uniform on-model lifestyle shot across Pradize pumps & boots),
        // then explicitly tagged on-model/lifestyle shots, avoiding Overhead Insole flatlays.
        if (!img7OnModelUrl.isEmpty()) return img7OnModelUrl;
        if (!explicitOnModelUrl.isEmpty()) return explicitOnModelUrl;
        if (!cleanWornUrl.isEmpty()) return cleanWornUrl;
        if (!anyWornUrl.isEmpty()) return anyWornUrl;
    }
    if (!heroUrl.isEmpty()) return heroUrl;
    if (!primaryUrl.isEmpty()) return primaryUrl;
    if (!cleanWornUrl.isEmpty()) return cleanWornUrl;
    if (!anyWornUrl.isEmpty()) return anyWornUrl;
    return firstUrl;
}

QJsonObject McpCatalogClient::mcpItemToProductJson(const QJsonObject &mcpItem,
                                                   const QString &localImagePath,
                                                   const QStringList &allLocalImages,
                                                   const QString &brandName)
{
    const int mcpId = mcpItem.value(QStringLiteral("id")).toInt();
    const QString title = mcpItem.value(QStringLiteral("title")).toString().trimmed();
    const QString productType = mcpItem.value(QStringLiteral("product_type")).toString().trimmed();
    const QString vendor = mcpItem.value(QStringLiteral("vendor")).toString().trimmed();
    const QString brand = vendor.isEmpty() ? brandName : vendor;
    const QString broadCat = mapToBroadCategory(productType, title);
    const QString shortTag = makeTwoWordProductTag(title, productType);

    QStringList colors;
    for (const QJsonValue &cv : mcpItem.value(QStringLiteral("available_colors")).toArray())
    {
        const QString c = cv.toString().trimmed();
        if (!c.isEmpty()) colors.append(c);
    }
    QStringList imgs = allLocalImages;
    if (imgs.isEmpty() && !localImagePath.trimmed().isEmpty())
    {
        imgs.append(localImagePath.trimmed());
    }

    QJsonObject prod;
    prod.insert(QStringLiteral("id"), QStringLiteral("mcp_%1").arg(mcpId));
    prod.insert(QStringLiteral("mcpProductId"), mcpId);
    prod.insert(QStringLiteral("source"), QStringLiteral("mcp"));
    prod.insert(QStringLiteral("name"), title);
    prod.insert(QStringLiteral("title"), title);
    prod.insert(QStringLiteral("shortTag2Words"), shortTag);
    prod.insert(QStringLiteral("brand"), brand);
    prod.insert(QStringLiteral("category"), broadCat);
    prod.insert(QStringLiteral("productType"), productType);
    prod.insert(QStringLiteral("categories"), QJsonArray{broadCat, productType});
    prod.insert(QStringLiteral("color"), colors.value(0));
    prod.insert(QStringLiteral("availableColors"), QJsonArray::fromStringList(colors));
    prod.insert(QStringLiteral("sizeRange"), mcpItem.value(QStringLiteral("size_range")).toString());
    prod.insert(QStringLiteral("description"), mcpItem.value(QStringLiteral("description")).toString());
    prod.insert(QStringLiteral("productUrl"), mcpItem.value(QStringLiteral("product_url")).toString());
    prod.insert(QStringLiteral("url"), mcpItem.value(QStringLiteral("product_url")).toString());
    prod.insert(QStringLiteral("popularityTier"),
                mcpItem.value(QStringLiteral("popularity_tier")).toString(QStringLiteral("standard")));
    if (mcpItem.contains(QStringLiteral("store_sales")))
    {
        prod.insert(QStringLiteral("storeSales"), mcpItem.value(QStringLiteral("store_sales")));
    }
    if (mcpItem.contains(QStringLiteral("sales_estimated")))
    {
        prod.insert(QStringLiteral("salesEstimated"), mcpItem.value(QStringLiteral("sales_estimated")));
    }
    const QJsonValue priceVal = mcpItem.value(QStringLiteral("price"));
    const double priceNum = priceVal.isString() ? priceVal.toString().toDouble() : priceVal.toDouble(-1.0);
    if (priceNum > 0.0)
    {
        prod.insert(QStringLiteral("price"), priceNum);
    }
    prod.insert(QStringLiteral("currency"),
                mcpItem.value(QStringLiteral("currency")).toString(QStringLiteral("USD")));
    prod.insert(QStringLiteral("primaryImageUrl"), pickBestImageUrl(mcpItem, false));
    prod.insert(QStringLiteral("wornImageUrl"), pickBestImageUrl(mcpItem, true));
    prod.insert(QStringLiteral("localImage"), localImagePath);
    prod.insert(QStringLiteral("imagePath"), localImagePath);
    prod.insert(QStringLiteral("localImagePath"), localImagePath);
    prod.insert(QStringLiteral("image"), localImagePath);
    prod.insert(QStringLiteral("images"), QJsonArray::fromStringList(imgs));
    return prod;
}

QList<McpCatalogClient::QueryPlan> McpCatalogClient::buildQueryPlansForScope(
    const QString &majorProductType,
    const QString &cardTargetCategory,
    bool allowAllProductTypes,
    int slotSeed,
    bool isWinterSeason)
{
    auto makeSearch = [](const QString &groupLabel, const QJsonObject &extraArgs) {
        QJsonObject args = extraArgs;
        args.insert(QStringLiteral("in_stock_only"), true);
        args.insert(QStringLiteral("sort"), QStringLiteral("bestsellers"));
        return QueryPlan{QStringLiteral("search_catalog"), args, groupLabel};
    };
    auto makeCollection = [](const QString &groupLabel, const QString &slug) {
        return QueryPlan{
            QStringLiteral("browse_collection"),
            QJsonObject{
                {QStringLiteral("slug"), slug},
                {QStringLiteral("sort"), QStringLiteral("bestsellers")}
            },
            groupLabel
        };
    };

    const QString scope = allowAllProductTypes
        ? QStringLiteral("all")
        : majorProductType.trimmed().toLower();
    const QString cardCat = cardTargetCategory.trimmed().toLower();

    QList<QueryPlan> plans;

    // Narrow explicitly when a strategy card targets a specific footwear sub-category
    // (unless workspace scope is non-footwear like dresses/coats).
    if (!allowAllProductTypes && (scope == QLatin1String("heels") || scope == QLatin1String("shoes") || scope.isEmpty() || scope == QLatin1String("all")))
    {
        if (cardCat == QLatin1String("boots"))
        {
            plans << makeSearch(QStringLiteral("Knee-High Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Knee-High Boots")}})
                  << makeSearch(QStringLiteral("Ankle Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Ankle Boots")}})
                  << makeSearch(QStringLiteral("Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Boots")}});
        }
        else if (cardCat == QLatin1String("pumps"))
        {
            plans << makeSearch(QStringLiteral("Pumps"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Pumps")}})
                  << makeCollection(QStringLiteral("Classic Pumps"), QStringLiteral("pumps"))
                  << makeCollection(QStringLiteral("Block & Comfort Heels"), QStringLiteral("block-and-comfort-heels"));
        }
        else if (cardCat == QLatin1String("sandals") && !isWinterSeason)
        {
            plans << makeSearch(QStringLiteral("Heeled Sandals"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Heeled Sandals")}});
        }
    }

    if (plans.isEmpty())
    {
        if (scope == QLatin1String("heels"))
        {
            // Mostly heels/pumps (~75% of slots), with occasional knee-high/ankle boots (and sandals off-winter)
            // so a heels-focused account stays ~80% heels while keeping healthy variety.
            plans << makeSearch(QStringLiteral("Heels"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Heels")}})
                  << makeSearch(QStringLiteral("Pumps"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Pumps")}})
                  << makeCollection(QStringLiteral("Classic Pumps"), QStringLiteral("pumps"))
                  << makeCollection(QStringLiteral("Block & Comfort Heels"), QStringLiteral("block-and-comfort-heels"))
                  << makeSearch(QStringLiteral("Stiletto Heels"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Stiletto Heels")}})
                  << makeSearch(QStringLiteral("Knee-High Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Knee-High Boots")}})
                  << makeSearch(QStringLiteral("Ankle Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Ankle Boots")}});
            if (!isWinterSeason)
            {
                plans << makeSearch(QStringLiteral("Heeled Sandals"),
                                    QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Heeled Sandals")}});
            }
        }
        else if (scope == QLatin1String("shoes"))
        {
            plans << makeSearch(QStringLiteral("Heels"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Heels")}})
                  << makeSearch(QStringLiteral("Knee-High Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Knee-High Boots")}})
                  << makeSearch(QStringLiteral("Pumps"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Pumps")}})
                  << makeSearch(QStringLiteral("Ankle Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Ankle Boots")}})
                  << makeCollection(QStringLiteral("Block & Comfort Heels"), QStringLiteral("block-and-comfort-heels"))
                  << makeSearch(QStringLiteral("Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Boots")}});
            if (!isWinterSeason)
            {
                plans << makeSearch(QStringLiteral("Heeled Sandals"),
                                    QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Heeled Sandals")}});
            }
        }
        else if (scope == QLatin1String("pumps"))
        {
            plans << makeSearch(QStringLiteral("Pumps"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Pumps")}})
                  << makeCollection(QStringLiteral("Classic Pumps"), QStringLiteral("pumps"))
                  << makeCollection(QStringLiteral("Block & Comfort Heels"), QStringLiteral("block-and-comfort-heels"))
                  << makeSearch(QStringLiteral("Heels"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Heels")}});
        }
        else if (scope == QLatin1String("boots"))
        {
            plans << makeSearch(QStringLiteral("Knee-High Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Knee-High Boots")}})
                  << makeSearch(QStringLiteral("Ankle Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Ankle Boots")}})
                  << makeSearch(QStringLiteral("Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Boots")}})
                  << makeSearch(QStringLiteral("Flat Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Flat Boots")}});
        }
        else if (scope == QLatin1String("dresses"))
        {
            plans << makeSearch(QStringLiteral("Midi Dress"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Midi Dress")}})
                  << makeSearch(QStringLiteral("Evening Dress"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Evening Dress")}})
                  << makeSearch(QStringLiteral("Mini Dress"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Mini Dress")}});
        }
        else if (scope == QLatin1String("coats"))
        {
            plans << makeSearch(QStringLiteral("Long Wool Coat"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Long Wool Coat")}})
                  << makeSearch(QStringLiteral("Faux Fur Coat"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Faux Fur Coat")}});
        }
        else if (scope == QLatin1String("sets"))
        {
            plans << makeSearch(QStringLiteral("Two Piece Skirt Set"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Two Piece Skirt Set")}})
                  << makeCollection(QStringLiteral("Sets & Workwear"), QStringLiteral("sets-and-workwear"));
        }
        else
        {
            // "all" (unrestricted or allowAllProductTypes == true)
            plans << makeSearch(QStringLiteral("Heels"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Heels")}})
                  << makeSearch(QStringLiteral("Knee-High Boots"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Knee-High Boots")}})
                  << makeSearch(QStringLiteral("Midi Dress"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Midi Dress")}})
                  << makeSearch(QStringLiteral("Long Wool Coat"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Long Wool Coat")}})
                  << makeSearch(QStringLiteral("Two Piece Skirt Set"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Two Piece Skirt Set")}})
                  << makeSearch(QStringLiteral("Pumps"),
                                QJsonObject{{QStringLiteral("product_type"), QStringLiteral("Pumps")}});
        }
    }

    if (plans.size() > 1 && slotSeed != 0)
    {
        const int shift = qAbs(slotSeed) % plans.size();
        QList<QueryPlan> rotated;
        rotated.reserve(plans.size());
        for (int i = 0; i < plans.size(); ++i)
        {
            rotated.append(plans.at((i + shift) % plans.size()));
        }
        return rotated;
    }
    return plans;
}

QSet<int> McpCatalogClient::collectPreviouslyUsedMcpIds(const QString &workingDir, int maxScanCount)
{
    QSet<int> used;
    if (workingDir.trimmed().isEmpty())
    {
        return used;
    }
    const QString gensRoot = QDir(workingDir).filePath(QStringLiteral("projects/generations"));
    if (!QDir(gensRoot).exists())
    {
        return used;
    }
    int scanned = 0;
    QDirIterator it(gensRoot, {QStringLiteral("creative_dna.json")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext() && scanned < maxScanCount)
    {
        const QString path = it.next();
        ++scanned;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject dna = QJsonDocument::fromJson(f.readAll()).object();
        const int directId = dna.value(QStringLiteral("mcpProductId")).toInt(0);
        if (directId > 0) used.insert(directId);
        for (const QJsonValue &v : dna.value(QStringLiteral("mcpProductIds")).toArray())
        {
            const int id = v.toInt(0);
            if (id > 0) used.insert(id);
        }
    }
    return used;
}

QCoro::Task<QJsonObject> McpCatalogClient::callTool(const Config &cfg,
                                                    const QString &toolName,
                                                    const QJsonObject &arguments,
                                                    QString *outError)
{
    if (g_mockToolFn)
    {
        const QJsonObject mocked = g_mockToolFn(toolName, arguments);
        if (mocked.contains(QStringLiteral("__mock_error")))
        {
            if (outError) *outError = mocked.value(QStringLiteral("__mock_error")).toString();
            co_return QJsonObject{};
        }
        co_return mocked;
    }

    const QUrl url(cfg.endpoint.trimmed());
    if (!url.isValid() || url.scheme().isEmpty())
    {
        if (outError) *outError = QStringLiteral("Invalid MCP endpoint URL: %1").arg(cfg.endpoint);
        co_return QJsonObject{};
    }

    QNetworkAccessManager nam;
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json, text/event-stream");
    req.setRawHeader("User-Agent", "QuantumSocial-MCP-Client/1.1");
    if (!cfg.bearerToken.trimmed().isEmpty())
    {
        const QString tok = cfg.bearerToken.trimmed();
        const QString headerVal = tok.startsWith(QLatin1String("Bearer "), Qt::CaseInsensitive)
            ? tok
            : (QStringLiteral("Bearer ") + tok);
        req.setRawHeader("Authorization", headerVal.toUtf8());
    }

    const QJsonObject rpcBody{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), 1},
        {QStringLiteral("method"), QStringLiteral("tools/call")},
        {QStringLiteral("params"), QJsonObject{
            {QStringLiteral("name"), toolName},
            {QStringLiteral("arguments"), arguments}
        }}
    };

    QNetworkReply *reply = nam.post(req, QJsonDocument(rpcBody).toJson(QJsonDocument::Compact));
    QElapsedTimer timer;
    timer.start();
    const int timeoutMs = qBound(3000, cfg.timeoutMs, 60000);
    while (reply && !reply->isFinished() && timer.elapsed() < timeoutMs)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(30));
    }
    if (!reply)
    {
        if (outError) *outError = QStringLiteral("Failed to create network request for MCP.");
        co_return QJsonObject{};
    }
    if (!reply->isFinished())
    {
        reply->abort();
        reply->deleteLater();
        if (outError) *outError = QStringLiteral("MCP tool '%1' timed out after %2ms.").arg(toolName).arg(timeoutMs);
        co_return QJsonObject{};
    }

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray raw = reply->readAll();
    const auto netErr = reply->error();
    const QString netErrStr = reply->errorString();
    reply->deleteLater();

    if (netErr != QNetworkReply::NoError && raw.isEmpty())
    {
        if (outError) *outError = QStringLiteral("MCP HTTP error (%1): %2").arg(httpStatus).arg(netErrStr);
        co_return QJsonObject{};
    }

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject())
    {
        if (outError)
        {
            *outError = QStringLiteral("MCP invalid JSON response (HTTP %1): %2")
                            .arg(httpStatus)
                            .arg(QString::fromUtf8(raw.left(240)));
        }
        co_return QJsonObject{};
    }

    const QJsonObject root = doc.object();
    if (root.contains(QStringLiteral("error")))
    {
        const QJsonObject errObj = root.value(QStringLiteral("error")).toObject();
        if (outError)
        {
            *outError = QStringLiteral("MCP JSON-RPC error %1: %2")
                            .arg(errObj.value(QStringLiteral("code")).toInt())
                            .arg(errObj.value(QStringLiteral("message")).toString());
        }
        co_return QJsonObject{};
    }

    const QJsonObject res = root.value(QStringLiteral("result")).toObject();
    if (res.value(QStringLiteral("isError")).toBool(false))
    {
        const QJsonArray errContent = res.value(QStringLiteral("content")).toArray();
        const QString msg = errContent.isEmpty()
            ? QString{}
            : errContent.at(0).toObject().value(QStringLiteral("text")).toString();
        if (outError) *outError = msg.isEmpty() ? QStringLiteral("MCP tool returned isError=true.") : msg;
        co_return QJsonObject{};
    }

    const QJsonArray content = res.value(QStringLiteral("content")).toArray();
    if (!content.isEmpty())
    {
        const QString text = content.at(0).toObject().value(QStringLiteral("text")).toString();
        const QJsonDocument inner = QJsonDocument::fromJson(text.toUtf8());
        if (inner.isObject())
        {
            co_return inner.object();
        }
    }
    if (res.contains(QStringLiteral("structuredContent")))
    {
        co_return res.value(QStringLiteral("structuredContent")).toObject();
    }
    co_return res;
}

QCoro::Task<QString> McpCatalogClient::ensureCachedImage(const Config &cfg,
                                                         int mcpProductId,
                                                         const QString &imageUrl,
                                                         const QString &suffix)
{
    if (imageUrl.trimmed().isEmpty())
    {
        co_return QString{};
    }
    if (g_mockImageFn)
    {
        co_return g_mockImageFn(mcpProductId, imageUrl, cfg.workingDir);
    }

    const QUrl url(imageUrl.trimmed());
    if (!url.isValid() || url.scheme().isEmpty())
    {
        co_return QString{};
    }

    QString ext = QFileInfo(url.path()).suffix().toLower();
    if (ext != QLatin1String("jpg") && ext != QLatin1String("jpeg")
        && ext != QLatin1String("png") && ext != QLatin1String("webp"))
    {
        ext = QStringLiteral("jpg");
    }

    const QString baseDir = cfg.workingDir.trimmed().isEmpty()
        ? QDir::temp().filePath(QStringLiteral("quantumsocial_mcp_cache"))
        : QDir(cfg.workingDir).filePath(QStringLiteral("mcp_cache"));
    const QString prodDirPath = QDir(baseDir).filePath(
        QStringLiteral("products/%1").arg(mcpProductId > 0 ? mcpProductId : int(qHash(imageUrl) & 0x7FFFFFFF)));
    QDir().mkpath(prodDirPath);
    const QString urlHash = QString::fromLatin1(
        QCryptographicHash::hash(imageUrl.trimmed().toUtf8(), QCryptographicHash::Sha1).toHex().left(8));
    const QString destPath = QDir(prodDirPath).filePath(QStringLiteral("%1_%2.%3").arg(suffix, urlHash, ext));
    if (QFileInfo::exists(destPath) && QFileInfo(destPath).size() > 1024)
    {
        co_return destPath;
    }

    QNetworkAccessManager nam;
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "QuantumSocial-MCP-Client/1.1");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = nam.get(req);

    QElapsedTimer timer;
    timer.start();
    const int timeoutMs = qBound(4000, cfg.timeoutMs, 45000);
    while (reply && !reply->isFinished() && timer.elapsed() < timeoutMs)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(30));
    }
    if (!reply || !reply->isFinished())
    {
        if (reply)
        {
            reply->abort();
            reply->deleteLater();
        }
        co_return QString{};
    }
    const QByteArray bytes = reply->readAll();
    const bool ok = (reply->error() == QNetworkReply::NoError && bytes.size() > 512);
    reply->deleteLater();
    if (!ok)
    {
        co_return QString{};
    }

    QSaveFile sf(destPath);
    if (!sf.open(QIODevice::WriteOnly) || sf.write(bytes) != bytes.size() || !sf.commit())
    {
        co_return QString{};
    }
    co_return destPath;
}

QCoro::Task<McpCatalogClient::FetchResult> McpCatalogClient::fetchProductsForSlot(
    const Config &cfg,
    const SlotSelectionRequest &req)
{
    FetchResult out;
    const int wantCount = qBound(1, req.count, 20);
    const QString season = InspirationAdaptationMethod::currentSeasonLabel().toLower();
    const bool isWinter = season.contains(QLatin1String("winter")) || season.contains(QLatin1String("autumn"));

    QList<QueryPlan> plans;
    if (!req.forcedProductType.trimmed().isEmpty())
    {
        QJsonObject args{
            {QStringLiteral("product_type"), req.forcedProductType.trimmed()},
            {QStringLiteral("in_stock_only"), true},
            {QStringLiteral("sort"), QStringLiteral("bestsellers")}
        };
        plans.append(QueryPlan{QStringLiteral("search_catalog"), args, req.forcedProductType.trimmed()});
    }
    else
    {
        plans = buildQueryPlansForScope(cfg.majorProductType,
                                        req.targetCategory,
                                        req.allowAllProductTypes,
                                        req.slotSeed,
                                        isWinter);
    }

    QSet<int> excludedSet;
    for (int id : req.excludeMcpIds)
    {
        if (id > 0) excludedSet.insert(id);
    }

    const int minRank = minTierRequiredRank(cfg.minPopularityTier);
    const int candidateGoal = req.requireWornOnModelImage ? qMin(wantCount + 8, 24) : wantCount;
    QList<QJsonObject> acceptedRaw;
    QList<QJsonObject> fallbackRaw;
    QSet<int> pickedIds;
    QString lockedGroupFamily;

    auto collectFromPlan = [&](const QueryPlan &plan, const QJsonArray &results, bool ignoreExcludes) {
        for (const QJsonValue &rv : results)
        {
            const QJsonObject item = rv.toObject();
            const int id = item.value(QStringLiteral("id")).toInt(0);
            if (id <= 0 || (!ignoreExcludes && excludedSet.contains(id)) || pickedIds.contains(id))
            {
                continue;
            }
            if (req.avoidExtremeMaleSkew && isExtremeMaleSkewedProduct(item))
            {
                continue;
            }
            if (req.sameProductTypeGroup)
            {
                const QString itemFamily = footwearGroupKey(
                    item.value(QStringLiteral("product_type")).toString(),
                    item.value(QStringLiteral("title")).toString());
                if (lockedGroupFamily.isEmpty())
                {
                    const QString planFam = footwearGroupKey(plan.groupLabel);
                    lockedGroupFamily = (planFam != QLatin1String("other")) ? planFam : itemFamily;
                }
                if (lockedGroupFamily != QLatin1String("other")
                    && itemFamily != QLatin1String("other")
                    && itemFamily != lockedGroupFamily)
                {
                    continue;
                }
            }
            const int rank = popularityRank(item.value(QStringLiteral("popularity_tier")).toString());
            if (rank >= minRank)
            {
                pickedIds.insert(id);
                acceptedRaw.append(item);
                if (out.chosenGroupLabel.isEmpty())
                {
                    out.chosenGroupLabel = plan.groupLabel;
                }
            }
            else
            {
                fallbackRaw.append(item);
            }
            if (acceptedRaw.size() >= candidateGoal)
            {
                break;
            }
        }
    };

    QString lastErr;
    QList<QueryPlan> triedSameFamilyPlans;
    const int plansToTry = req.sameProductTypeGroup ? plans.size() : qMin(plans.size(), 4);
    for (int pi = 0; pi < plansToTry && acceptedRaw.size() < candidateGoal; ++pi)
    {
        const QueryPlan &plan = plans.at(pi);
        if (req.sameProductTypeGroup && !lockedGroupFamily.isEmpty() && lockedGroupFamily != QLatin1String("other"))
        {
            const QString planFamily = footwearGroupKey(plan.groupLabel);
            if (planFamily != lockedGroupFamily)
            {
                continue;
            }
        }
        QJsonObject args = plan.arguments;
        const int fetchLim = qBound(candidateGoal + 4, candidateGoal * 2, 24);
        args.insert(QStringLiteral("limit"), fetchLim);
        if (!cfg.language.trimmed().isEmpty())
        {
            args.insert(QStringLiteral("language"), cfg.language.trimmed());
        }
        if (plan.toolName == QLatin1String("search_catalog"))
        {
            if (!req.needHint.trimmed().isEmpty() && !args.contains(QStringLiteral("query")))
            {
                args.insert(QStringLiteral("query"), req.needHint.trimmed());
            }
            if (!excludedSet.isEmpty())
            {
                QJsonArray exArr;
                int exCount = 0;
                for (int eid : excludedSet)
                {
                    exArr.append(eid);
                    if (++exCount >= 100) break;
                }
                args.insert(QStringLiteral("exclude_product_ids"), exArr);
            }
        }

        QString err;
        const QJsonObject payload = co_await callTool(cfg, plan.toolName, args, &err);
        if (!err.isEmpty())
        {
            lastErr = err;
            continue;
        }
        const int beforeCount = acceptedRaw.size();
        collectFromPlan(plan, payload.value(QStringLiteral("results")).toArray(), false);
        if (req.sameProductTypeGroup && (acceptedRaw.size() > beforeCount || !fallbackRaw.isEmpty()))
        {
            triedSameFamilyPlans.append(plan);
        }
    }

    // If strict tier filter didn't reach candidateGoal, top up cleanly from lower-tier fallback candidates
    for (const QJsonObject &item : fallbackRaw)
    {
        if (acceptedRaw.size() >= candidateGoal) break;
        const int id = item.value(QStringLiteral("id")).toInt(0);
        if (id > 0 && !pickedIds.contains(id) && !excludedSet.contains(id))
        {
            pickedIds.insert(id);
            acceptedRaw.append(item);
        }
    }

    // In sameProductTypeGroup mode, if excluding previously used MCP IDs left fewer than wantCount
    // items in this footwear family (e.g. only 7 unused Ankle Boots), re-query the SAME footwear
    // family WITHOUT exclude_product_ids rather than mixing in a different silhouette (like Pumps!).
    if (req.sameProductTypeGroup && acceptedRaw.size() < candidateGoal && !excludedSet.isEmpty()
        && !triedSameFamilyPlans.isEmpty())
    {
        for (const QueryPlan &plan : triedSameFamilyPlans)
        {
            if (acceptedRaw.size() >= candidateGoal) break;
            QJsonObject args = plan.arguments;
            const int fetchLim = qBound(candidateGoal + 4, candidateGoal * 2, 24);
            args.insert(QStringLiteral("limit"), fetchLim);
            if (!cfg.language.trimmed().isEmpty())
            {
                args.insert(QStringLiteral("language"), cfg.language.trimmed());
            }
            if (plan.toolName == QLatin1String("search_catalog")
                && !req.needHint.trimmed().isEmpty() && !args.contains(QStringLiteral("query")))
            {
                args.insert(QStringLiteral("query"), req.needHint.trimmed());
            }
            QString err;
            const QJsonObject payload = co_await callTool(cfg, plan.toolName, args, &err);
            if (err.isEmpty())
            {
                collectFromPlan(plan, payload.value(QStringLiteral("results")).toArray(), true);
            }
        }
        for (const QJsonObject &item : fallbackRaw)
        {
            if (acceptedRaw.size() >= candidateGoal) break;
            const int id = item.value(QStringLiteral("id")).toInt(0);
            if (id > 0 && !pickedIds.contains(id))
            {
                pickedIds.insert(id);
                acceptedRaw.append(item);
            }
        }
    }

    if (acceptedRaw.isEmpty())
    {
        out.error = lastErr.isEmpty()
            ? QStringLiteral("MCP returned 0 matching products for scope '%1'.").arg(cfg.majorProductType)
            : lastErr;
        co_return out;
    }

    QList<QJsonObject> deferredFlatlayProducts;
    QList<int> deferredFlatlayIds;
    for (const QJsonObject &rawItem : acceptedRaw)
    {
        if (out.products.size() >= wantCount)
        {
            break;
        }
        QJsonObject item = rawItem;
        const int id = item.value(QStringLiteral("id")).toInt(0);

        // search_catalog returns only 3 preview images [1, 2, 6] where image 6 is sometimes an
        // Overhead Insole studio flatlay (no feet), whereas image 7 (display_order == 7) in
        // get_product is consistently an authentic on-model worn lifestyle shot!
        if (req.preferWornImage && id > 0)
        {
            bool hasOrder7 = false;
            for (const QJsonValue &iv : item.value(QStringLiteral("images")).toArray())
            {
                if (iv.toObject().value(QStringLiteral("display_order")).toInt(0) == 7)
                {
                    hasOrder7 = true;
                    break;
                }
            }
            if (!hasOrder7)
            {
                QString gpErr;
                QJsonObject gpArgs{{QStringLiteral("product_id"), id}};
                if (!cfg.language.trimmed().isEmpty())
                {
                    gpArgs.insert(QStringLiteral("language"), cfg.language.trimmed());
                }
                const QJsonObject fullItem = co_await callTool(cfg, QStringLiteral("get_product"), gpArgs, &gpErr);
                if (gpErr.isEmpty() && !fullItem.value(QStringLiteral("images")).toArray().isEmpty())
                {
                    item.insert(QStringLiteral("images"), fullItem.value(QStringLiteral("images")));
                }
            }
        }

        const bool isCleanWorn = hasCleanWornOnModelImage(item);
        const QString imgUrl = pickBestImageUrl(item, req.preferWornImage);
        const QString altUrl = pickBestImageUrl(item, !req.preferWornImage);
        const QString primaryLocal = co_await ensureCachedImage(
            cfg, id, imgUrl, req.preferWornImage ? QStringLiteral("worn_onmodel") : QStringLiteral("hero"));
        QStringList locals;
        if (!primaryLocal.isEmpty()) locals.append(primaryLocal);
        if (!altUrl.isEmpty() && altUrl != imgUrl)
        {
            const QString secondLocal = co_await ensureCachedImage(
                cfg, id, altUrl, req.preferWornImage ? QStringLiteral("hero") : QStringLiteral("worn_onmodel"));
            if (!secondLocal.isEmpty()) locals.append(secondLocal);
        }
        const QJsonObject prodJson = mcpItemToProductJson(item, primaryLocal, locals, cfg.brandName);
        if (req.requireWornOnModelImage && !isCleanWorn)
        {
            deferredFlatlayProducts.append(prodJson);
            deferredFlatlayIds.append(id);
            continue;
        }
        out.products.append(prodJson);
        out.mcpIds.append(id);
    }

    // Only fall back to flat-lay items if the entire candidate pool had ZERO clean worn products.
    if (out.products.isEmpty())
    {
        for (int i = 0; i < deferredFlatlayProducts.size() && out.products.size() < wantCount; ++i)
        {
            out.products.append(deferredFlatlayProducts.at(i));
            out.mcpIds.append(deferredFlatlayIds.at(i));
        }
    }

    co_return out;
}

QCoro::Task<McpCatalogClient::OutfitFetchResult> McpCatalogClient::fetchOutfitsForSlot(
    const Config &cfg,
    const OutfitSelectionRequest &req)
{
    OutfitFetchResult out;
    const int targetOutfits = qBound(1, req.outfitCount, 6);
    QStringList cats = req.primaryCategories;
    if (cats.isEmpty())
    {
        cats = {QStringLiteral("coat"), QStringLiteral("dress"), QStringLiteral("set")};
    }

    QList<int> runningExcludes = req.excludeMcpIds;
    QString lastErr;

    for (int i = 0; i < targetOutfits; ++i)
    {
        const QString cat = cats.at((qAbs(req.slotSeed) + i) % cats.size());
        const QString need = (i < req.needPrompts.size() && !req.needPrompts.at(i).trimmed().isEmpty())
            ? req.needPrompts.at(i).trimmed()
            : (cat == QLatin1String("set")
                   ? QStringLiteral("chic tailored office outfit with elegant pointed heels")
                   : (cat == QLatin1String("coat")
                          ? QStringLiteral("quiet luxury winter street coat with chic heeled boots or pumps")
                          : QStringLiteral("elegant evening dinner dress with classic pointed heels")));

        QJsonArray exArr;
        QSet<int> seenEx;
        for (int idx = 0; idx < runningExcludes.size() && exArr.size() < 100; ++idx)
        {
            const int eid = runningExcludes.at(idx);
            if (eid > 0 && !seenEx.contains(eid))
            {
                seenEx.insert(eid);
                exArr.append(eid);
            }
        }
        QJsonObject args{
            {QStringLiteral("primary_category"), cat},
            {QStringLiteral("need"), need},
            {QStringLiteral("max_outfits"), 1},
            {QStringLiteral("include_bag"), req.includeBag}
        };
        if (!exArr.isEmpty())
        {
            args.insert(QStringLiteral("exclude_product_ids"), exArr);
        }
        if (!cfg.language.trimmed().isEmpty())
        {
            args.insert(QStringLiteral("language"), cfg.language.trimmed());
        }

        QString err;
        const QJsonObject payload = co_await callTool(cfg, QStringLiteral("recommend_outfit"), args, &err);
        if (!err.isEmpty())
        {
            lastErr = err;
            continue;
        }
        const QJsonArray outfits = payload.value(QStringLiteral("outfits")).toArray();
        if (outfits.isEmpty())
        {
            continue;
        }
        const QJsonObject oObj = outfits.at(0).toObject();
        OutfitBundle bundle;
        bundle.outfitIndex = out.outfits.size() + 1;
        bundle.themeSummary = oObj.value(QStringLiteral("theme_summary")).toString();
        bundle.totalPrice = oObj.value(QStringLiteral("total_price")).toString();
        bundle.currency = oObj.value(QStringLiteral("currency")).toString(QStringLiteral("USD"));

        for (const QJsonValue &iv : oObj.value(QStringLiteral("items")).toArray())
        {
            const QJsonObject itemObj = iv.toObject();
            const QJsonObject prodRaw = itemObj.value(QStringLiteral("product")).toObject();
            const int pid = prodRaw.value(QStringLiteral("id")).toInt(0);
            if (pid > 0)
            {
                // Prepend newly picked items from THIS slot so they ALWAYS sit ahead of
                // the 100-item exclude_product_ids cap and never repeat on Beat 2/3!
                runningExcludes.prepend(pid);
                out.allMcpIds.append(pid);
            }
            const QString role = itemObj.value(QStringLiteral("role")).toString().trimmed();
            // For bags/accessories, prefer the clean studio close-up (not an on-model shot where
            // another model's dress dominates 85% of the thumbnail and crops the bag out of the RPG card!).
            const bool isBagRole = (role.compare(QLatin1String("bag"), Qt::CaseInsensitive) == 0);
            const QString imgUrl = pickBestImageUrl(prodRaw, !isBagRole);
            const QString localPath = co_await ensureCachedImage(
                cfg, pid, imgUrl, isBagRole ? QStringLiteral("bag_studio") : QStringLiteral("outfit"));
            OutfitItem oi;
            oi.role = role;
            oi.why = itemObj.value(QStringLiteral("why")).toString();
            oi.shortTag = makeTwoWordProductTag(
                prodRaw.value(QStringLiteral("title")).toString(),
                prodRaw.value(QStringLiteral("product_type")).toString());
            oi.product = mcpItemToProductJson(prodRaw, localPath, {}, cfg.brandName);
            bundle.items.append(oi);
        }
        if (!bundle.items.isEmpty())
        {
            out.outfits.append(bundle);
        }
    }

    if (out.outfits.isEmpty())
    {
        out.error = lastErr.isEmpty() ? QStringLiteral("MCP returned 0 outfits.") : lastErr;
    }
    co_return out;
}
