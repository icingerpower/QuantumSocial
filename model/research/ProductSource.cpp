#include "ProductSource.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kMinHighResDimension = 200;

QMap<QString, const ProductSource *> &registry()
{
    static QMap<QString, const ProductSource *> sources;
    return sources;
}

QString colorSlug(const QString &color)
{
    QString result;
    for (const QChar &c : color.toLower())
    {
        if (c.isLetterOrNumber())
            result += c;
        else if (!result.isEmpty() && result.back() != QLatin1Char('-'))
            result += QLatin1Char('-');
    }
    while (result.endsWith(QLatin1Char('-')))
        result.chop(1);
    return result.isEmpty() ? QStringLiteral("unknown") : result;
}

QString translatedColorSlug(const QString &colorOrSlug)
{
    static const QHash<QString, QString> kTokenMap{
        {QStringLiteral("schwarz"), QStringLiteral("black")},
        {QStringLiteral("weiß"), QStringLiteral("white")},
        {QStringLiteral("weiss"), QStringLiteral("white")},
        {QStringLiteral("grau"), QStringLiteral("grey")},
        {QStringLiteral("silber"), QStringLiteral("silver")},
        {QStringLiteral("gold"), QStringLiteral("gold")},
        {QStringLiteral("blau"), QStringLiteral("blue")},
        {QStringLiteral("rot"), QStringLiteral("red")},
        {QStringLiteral("gelb"), QStringLiteral("yellow")},
        {QStringLiteral("grün"), QStringLiteral("green")},
        {QStringLiteral("gruen"), QStringLiteral("green")},
        {QStringLiteral("braun"), QStringLiteral("brown")},
        {QStringLiteral("kastanienbraun"), QStringLiteral("brown")},
        {QStringLiteral("marine"), QStringLiteral("navy")},
        {QStringLiteral("und"), QStringLiteral("and")},
        {QStringLiteral("zwart"), QStringLiteral("black")},
        {QStringLiteral("wit"), QStringLiteral("white")},
        {QStringLiteral("grijs"), QStringLiteral("grey")},
        {QStringLiteral("zilver"), QStringLiteral("silver")},
        {QStringLiteral("blauw"), QStringLiteral("blue")},
        {QStringLiteral("rood"), QStringLiteral("red")},
        {QStringLiteral("geel"), QStringLiteral("yellow")},
        {QStringLiteral("groen"), QStringLiteral("green")},
        {QStringLiteral("bruin"), QStringLiteral("brown")},
        {QStringLiteral("kastanjebruin"), QStringLiteral("brown")},
        {QStringLiteral("roze"), QStringLiteral("rose")},
        {QStringLiteral("en"), QStringLiteral("and")},
        {QStringLiteral("noir"), QStringLiteral("black")},
        {QStringLiteral("blanc"), QStringLiteral("white")},
        {QStringLiteral("gris"), QStringLiteral("grey")},
        {QStringLiteral("argent"), QStringLiteral("silver")},
        {QStringLiteral("bleu"), QStringLiteral("blue")},
        {QStringLiteral("rouge"), QStringLiteral("red")},
        {QStringLiteral("jaune"), QStringLiteral("yellow")},
        {QStringLiteral("vert"), QStringLiteral("green")},
        {QStringLiteral("marron"), QStringLiteral("brown")},
        {QStringLiteral("brun"), QStringLiteral("brown")},
        {QStringLiteral("châtain"), QStringLiteral("brown")},
        {QStringLiteral("chatain"), QStringLiteral("brown")},
        {QStringLiteral("et"), QStringLiteral("and")},
        {QStringLiteral("nero"), QStringLiteral("black")},
        {QStringLiteral("bianco"), QStringLiteral("white")},
        {QStringLiteral("grigio"), QStringLiteral("grey")},
        {QStringLiteral("rosso"), QStringLiteral("red")},
        {QStringLiteral("blu"), QStringLiteral("blue")},
        {QStringLiteral("giallo"), QStringLiteral("yellow")},
        {QStringLiteral("verde"), QStringLiteral("green")},
        {QStringLiteral("marrone"), QStringLiteral("brown")},
        {QStringLiteral("castano"), QStringLiteral("brown")},
        {QStringLiteral("negro"), QStringLiteral("black")},
        {QStringLiteral("blanco"), QStringLiteral("white")},
        {QStringLiteral("plata"), QStringLiteral("silver")},
        {QStringLiteral("azul"), QStringLiteral("blue")},
        {QStringLiteral("amarillo"), QStringLiteral("yellow")},
        {QStringLiteral("marrón"), QStringLiteral("brown")},
        {QStringLiteral("castaño"), QStringLiteral("brown")},
    };
    const QStringList parts = colorSlug(colorOrSlug).split(QLatin1Char('-'), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return QStringLiteral("unknown");
    QStringList mapped;
    mapped.reserve(parts.size());
    for (const QString &part : parts)
        mapped.append(kTokenMap.value(part, part));
    return mapped.join(QLatin1Char('-'));
}

QString sortedTokensKey(const QString &colorOrSlug)
{
    QStringList parts = translatedColorSlug(colorOrSlug).split(QLatin1Char('-'), Qt::SkipEmptyParts);
    parts.removeDuplicates();
    std::sort(parts.begin(), parts.end());
    return parts.isEmpty() ? QStringLiteral("unknown") : parts.join(QLatin1Char('-'));
}

bool isHighResImage(const QString &path, QSize *dimensions = nullptr)
{
    QImageReader reader(path);
    const QSize size = reader.size();
    if (dimensions)
        *dimensions = size;
    if (size.isValid())
        return qMax(size.width(), size.height()) >= kMinHighResDimension;
    return false;
}

struct APlusFolder
{
    QString dirName;
    QString uploadedAt;
    QSet<QString> excludedSlugs;
    QMap<QString, QStringList> colorImagesBySlug;
    QMap<QString, QStringList> colorImagesByTokenSet;
    QStringList genericImages;
    QMap<QString, QString> mainImages;
    bool multiColor = false;
};

bool folderHasAPlusContent(const QDir &subDir, const QString &uploadedAt)
{
    if (!uploadedAt.isEmpty())
        return true;
    QFile indexFile(subDir.filePath("aplus/index.json"));
    if (!indexFile.open(QIODevice::ReadOnly))
        return false;
    const auto doc = QJsonDocument::fromJson(indexFile.readAll());
    for (const auto &val : doc.object().value("elements").toArray())
    {
        const auto elem = val.toObject();
        const QString type = elem.value("type").toString();
        if ((type == QLatin1String("image") || type == QLatin1String("faq"))
            && !elem.value("versions").toArray().isEmpty())
        {
            return true;
        }
    }
    return false;
}

QStringList resolveHighResImages(const APlusFolder &folder, const QString &color, const QString &asin)
{
    const QString slug = colorSlug(color);
    const QString translated = translatedColorSlug(color);
    if (folder.excludedSlugs.contains(slug) || folder.excludedSlugs.contains(translated))
        return {};
    if (folder.colorImagesBySlug.contains(slug))
        return folder.colorImagesBySlug.value(slug);
    if (folder.colorImagesBySlug.contains(translated))
        return folder.colorImagesBySlug.value(translated);
    const QString tokenKey = sortedTokensKey(color);
    if (tokenKey != QLatin1String("unknown") && folder.colorImagesByTokenSet.contains(tokenKey))
        return folder.colorImagesByTokenSet.value(tokenKey);
    if (!folder.multiColor)
    {
        if (!folder.genericImages.isEmpty())
            return folder.genericImages;
        if (folder.mainImages.contains(asin))
            return {folder.mainImages.value(asin)};
        if (folder.mainImages.size() == 1)
            return {folder.mainImages.first()};
    }
    return {};
}

struct CachedPrice
{
    double amount = -1.0;
    QString currency;
    QString marketplace;
};

double parsePositiveAmount(const QJsonValue &val)
{
    double amount = -1.0;
    if (val.isDouble())
    {
        amount = val.toDouble(-1.0);
    }
    else if (val.isString())
    {
        bool ok = false;
        const double parsed = val.toString().trimmed().toDouble(&ok);
        if (ok)
        {
            amount = parsed;
        }
    }
    return (std::isfinite(amount) && amount > 0.0 && amount < 1000000.0) ? amount : -1.0;
}

QString defaultCurrencyForMarketplace(const QString &mp)
{
    if (mp == QLatin1String("ATVPDKIKX0DER")) return QStringLiteral("USD");
    if (mp == QLatin1String("A1F83G8C2ARO7P")) return QStringLiteral("GBP");
    if (mp == QLatin1String("A2EUQ1WTGCTBG2")) return QStringLiteral("CAD");
    if (mp == QLatin1String("A1VC38T7YXB528")) return QStringLiteral("JPY");
    return QStringLiteral("EUR");
}

QStringList findAmazonListingCacheDirs(const QDir &root)
{
    QStringList dirs;
    const QDir v1Dir(root.filePath(QStringLiteral("cache/amazon/v1")));
    if (!v1Dir.exists())
    {
        return dirs;
    }
    const QString listingHash = QString::fromLatin1(
        QCryptographicHash::hash(QByteArrayLiteral("listing"), QCryptographicHash::Sha256).toHex());
    for (const QFileInfo &accInfo : v1Dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
    {
        const QDir listingDir(QDir(accInfo.absoluteFilePath()).filePath(listingHash));
        if (listingDir.exists())
        {
            dirs.append(listingDir.absolutePath());
        }
    }
    return dirs;
}

CachedPrice readCachedListingPrice(const QStringList &listingDirs,
                                   const QString &marketplaceId,
                                   const QString &sku)
{
    CachedPrice best;
    if (listingDirs.isEmpty() || marketplaceId.isEmpty() || sku.isEmpty())
    {
        return best;
    }
    const QByteArray keyBytes = QJsonDocument(QJsonArray{marketplaceId, sku}).toJson(QJsonDocument::Compact);
    const QString fileName = QString::fromLatin1(
        QCryptographicHash::hash(keyBytes, QCryptographicHash::Sha256).toHex()) + QStringLiteral(".json");
    qint64 bestFetchedUtc = -1;
    for (const QString &dirPath : listingDirs)
    {
        const QString filePath = QDir(dirPath).filePath(fileName);
        if (!QFileInfo::exists(filePath))
        {
            continue;
        }
        QFile f(filePath);
        if (!f.open(QIODevice::ReadOnly))
        {
            continue;
        }
        const QJsonObject rec = QJsonDocument::fromJson(f.readAll()).object();
        const qint64 fetched = rec.value(QStringLiteral("fetchedUtc")).toInteger(0);
        if (best.amount > 0.0 && fetched <= bestFetchedUtc)
        {
            continue;
        }
        const QJsonObject payload = rec.value(QStringLiteral("payload")).toObject();
        const QJsonObject body = payload.value(QStringLiteral("body")).toObject();

        double price = parsePositiveAmount(payload.value(QStringLiteral("price")));
        QString currency;

        for (const QJsonValue &ov : body.value(QStringLiteral("offers")).toArray())
        {
            const QJsonObject offer = ov.toObject();
            if (offer.value(QStringLiteral("marketplaceId")).toString() != marketplaceId
                || offer.value(QStringLiteral("offerType")).toString() == QLatin1String("B2B"))
            {
                continue;
            }
            const QJsonObject priceObj = offer.value(QStringLiteral("price")).toObject();
            const QString c = priceObj.value(QStringLiteral("currencyCode")).toString().trimmed();
            const QString c2 = priceObj.value(QStringLiteral("currency")).toString().trimmed();
            if (currency.isEmpty())
            {
                currency = !c.isEmpty() ? c : c2;
            }
            if (price <= 0.0)
            {
                price = parsePositiveAmount(priceObj.value(QStringLiteral("amount")));
            }
            if (price <= 0.0)
            {
                price = parsePositiveAmount(priceObj.value(QStringLiteral("listingPrice")).toObject().value(QStringLiteral("amount")));
            }
            if (price <= 0.0)
            {
                price = parsePositiveAmount(offer.value(QStringLiteral("listingPrice")).toObject().value(QStringLiteral("amount")));
            }
            if (price > 0.0 && !currency.isEmpty())
            {
                break;
            }
        }

        if (price <= 0.0 || currency.isEmpty())
        {
            const QJsonObject attrs = body.value(QStringLiteral("attributes")).toObject();
            for (const QJsonValue &pv : attrs.value(QStringLiteral("purchasable_offer")).toArray())
            {
                const QJsonObject po = pv.toObject();
                const QString audience = po.value(QStringLiteral("audience")).toString();
                if (po.value(QStringLiteral("marketplace_id")).toString() != marketplaceId
                    || (!audience.isEmpty() && audience != QLatin1String("ALL")))
                {
                    continue;
                }
                if (currency.isEmpty())
                {
                    currency = po.value(QStringLiteral("currency")).toString().trimmed();
                }
                if (price <= 0.0)
                {
                    const QJsonArray ourPrice = po.value(QStringLiteral("our_price")).toArray();
                    if (!ourPrice.isEmpty())
                    {
                        const QJsonArray sched = ourPrice.first().toObject().value(QStringLiteral("schedule")).toArray();
                        if (!sched.isEmpty())
                        {
                            price = parsePositiveAmount(sched.first().toObject().value(QStringLiteral("value_with_tax")));
                        }
                    }
                }
                if (price > 0.0 && !currency.isEmpty())
                {
                    break;
                }
            }
        }

        if (price > 0.0)
        {
            best.amount = price;
            best.currency = currency.isEmpty() ? defaultCurrencyForMarketplace(marketplaceId) : currency.toUpper();
            best.marketplace = marketplaceId;
            bestFetchedUtc = fetched;
        }
    }
    return best;
}

void resolveCachedPricesForProduct(const QStringList &listingDirs, QJsonObject &product)
{
    QStringList skus;
    const QString topSku = product.value(QStringLiteral("sku")).toString().trimmed();
    if (!topSku.isEmpty())
    {
        skus.append(topSku);
    }
    for (const QJsonValue &vv : product.value(QStringLiteral("variants")).toArray())
    {
        const QString s = vv.toObject().value(QStringLiteral("sku")).toString().trimmed();
        if (!s.isEmpty() && !skus.contains(s))
        {
            skus.append(s);
        }
    }

    // Fallback: direct price on store catalog item if present
    double directPrice = parsePositiveAmount(product.value(QStringLiteral("price")));
    QString directCurrency = product.value(QStringLiteral("currency")).toString().trimmed().toUpper();
    const QString primaryMp = product.value(QStringLiteral("marketplace")).toString().trimmed();

    QStringList mpOrder;
    auto addMp = [&](const QString &mp) {
        if (!mp.isEmpty() && !mpOrder.contains(mp))
        {
            mpOrder.append(mp);
        }
    };
    addMp(primaryMp);
    // Prefer EU EUR marketplaces first, then US/UK/CA
    addMp(QStringLiteral("A13V1IB3VIYZZH")); // FR (EUR)
    addMp(QStringLiteral("A1PA6795UKMFR9")); // DE (EUR)
    addMp(QStringLiteral("APJ6JRA9NG5V4"));  // IT (EUR)
    addMp(QStringLiteral("A1RKKUPIHCS9HS")); // ES (EUR)
    addMp(QStringLiteral("ATVPDKIKX0DER"));  // US (USD)
    addMp(QStringLiteral("A1F83G8C2ARO7P")); // UK (GBP)
    addMp(QStringLiteral("A2EUQ1WTGCTBG2")); // CA (CAD)

    CachedPrice primaryFound;
    QJsonObject pricesByCurrency;

    if (!listingDirs.isEmpty() && !skus.isEmpty())
    {
        for (const QString &mp : mpOrder)
        {
            const QString expectedCur = defaultCurrencyForMarketplace(mp);
            if (primaryFound.amount > 0.0 && pricesByCurrency.contains(expectedCur))
            {
                continue;
            }
            for (const QString &sku : skus)
            {
                const CachedPrice cp = readCachedListingPrice(listingDirs, mp, sku);
                if (cp.amount > 0.0)
                {
                    if (!pricesByCurrency.contains(cp.currency))
                    {
                        pricesByCurrency.insert(cp.currency, cp.amount);
                    }
                    if (primaryFound.amount <= 0.0)
                    {
                        primaryFound = cp;
                    }
                    break;
                }
            }
        }
    }

    if (primaryFound.amount > 0.0)
    {
        product.insert(QStringLiteral("price"), primaryFound.amount);
        product.insert(QStringLiteral("currency"), primaryFound.currency);
        product.insert(QStringLiteral("priceMarketplace"), primaryFound.marketplace);
        product.insert(QStringLiteral("priceSource"), QStringLiteral("amazon-cache"));
        if (!pricesByCurrency.isEmpty())
        {
            product.insert(QStringLiteral("pricesByCurrency"), pricesByCurrency);
        }
    }
    else if (directPrice > 0.0)
    {
        product.insert(QStringLiteral("price"), directPrice);
        product.insert(QStringLiteral("currency"),
                       directCurrency.isEmpty() ? defaultCurrencyForMarketplace(primaryMp) : directCurrency);
        product.insert(QStringLiteral("priceSource"), QStringLiteral("catalog"));
    }
}

QStringList extractItemCategories(const QJsonObject &item)
{
    QStringList out;
    const auto addCat = [&](const QString &cat) {
        const QString trimmed = cat.trimmed();
        if (!trimmed.isEmpty() && !out.contains(trimmed, Qt::CaseInsensitive))
        {
            out.append(trimmed);
        }
    };
    addCat(item.value(QStringLiteral("category")).toString());
    for (const auto &v : item.value(QStringLiteral("categories")).toArray())
    {
        addCat(v.toString());
    }
    for (const auto &placement : item.value(QStringLiteral("placements")).toArray())
    {
        const auto path = placement.toObject().value(QStringLiteral("path")).toArray();
        if (path.size() > 1)
        {
            addCat(path.at(1).toString());
        }
    }
    return out;
}

class AmazonTemplateSource final : public ProductSource
{
public:
    QString id() const override { return QStringLiteral("amazon-template3"); }
    QString name() const override { return QStringLiteral("AmazonTemplate3 working directory"); }
    CatalogFacets discoverFacets(const QString &directory, const QString &brandFilter = {}) const override
    {
        CatalogFacets facets;
        const QString trimmed = directory.trimmed();
        if (trimmed.isEmpty() || !QDir(trimmed).exists())
        {
            facets.error = QStringLiteral("Select an existing AmazonTemplate3 working directory.");
            return facets;
        }
        const QDir root(QFileInfo(trimmed).canonicalFilePath());
        const QDir stores(root.filePath(QStringLiteral("stores")));
        if (!stores.exists())
        {
            facets.error = QStringLiteral("Folder \"stores\" not found in \"%1\".").arg(QDir::toNativeSeparators(trimmed));
            return facets;
        }
        const QString wantBrand = brandFilter.trimmed();
        QMap<QString, QString> brandsByLower;
        QMap<QString, QString> catsByLower;
        const QRegularExpression validMarketplace(QStringLiteral("^[A-Z0-9]{10,20}$"));
        for (const QFileInfo &info : stores.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name))
        {
            if (!validMarketplace.match(info.baseName()).hasMatch())
            {
                continue;
            }
            QFile file(info.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly))
            {
                continue;
            }
            const auto doc = QJsonDocument::fromJson(file.readAll());
            if (!doc.isArray())
            {
                continue;
            }
            for (const auto &val : doc.array())
            {
                const auto item = val.toObject();
                if (item.isEmpty() || item.value(QStringLiteral("deleted")).toBool())
                {
                    continue;
                }
                const QString brand = item.value(QStringLiteral("brand")).toString().trimmed();
                if (!brand.isEmpty() && !brandsByLower.contains(brand.toLower()))
                {
                    brandsByLower.insert(brand.toLower(), brand);
                }
                if (!wantBrand.isEmpty() && brand.compare(wantBrand, Qt::CaseInsensitive) != 0)
                {
                    continue;
                }
                for (const QString &cat : extractItemCategories(item))
                {
                    if (!catsByLower.contains(cat.toLower()))
                    {
                        catsByLower.insert(cat.toLower(), cat);
                    }
                }
            }
        }
        facets.brands = brandsByLower.values();
        facets.categories = catsByLower.values();
        return facets;
    }
    Result read(const QString &directory, const ScopeFilter &scope) const override
    {
        Result result;
        const QString requiredBrand = scope.brand.trimmed();
        QSet<QString> allowedCategoryLower;
        for (const QString &cat : scope.allowedCategories)
        {
            const QString clean = cat.trimmed().toLower();
            if (!clean.isEmpty())
            {
                allowedCategoryLower.insert(clean);
            }
        }
        const QString trimmed = directory.trimmed();
        if (trimmed.isEmpty())
        {
            result.error = QStringLiteral("Select an AmazonTemplate3 working directory first.");
            return result;
        }
        if (!QDir(trimmed).exists())
        {
            result.error = QStringLiteral("The working directory \"%1\" does not exist and seems invalid.")
                .arg(QDir::toNativeSeparators(trimmed));
            return result;
        }
        const QDir root(QFileInfo(trimmed).canonicalFilePath());
        const QDir stores(root.filePath("stores"));
        if (!stores.exists())
        {
            result.error = QStringLiteral("The working directory \"%1\" does not contain the folder \"stores\" and seems invalid.")
                .arg(QDir::toNativeSeparators(trimmed));
            return result;
        }
        const QDir sizing(root.filePath("sizing"));
        if (!sizing.exists())
        {
            result.error = QStringLiteral("The working directory \"%1\" does not contain the folder \"sizing\" and seems invalid.")
                .arg(QDir::toNativeSeparators(trimmed));
            return result;
        }

        // Index only sizing subfolders that have A+ content and high-resolution product photos
        // (never falling back to the 54x54 preview thumbnails in stores/thumbs/).
        QList<APlusFolder> aplusFolders;
        QHash<QString, int> asinToFolder;
        QHash<QString, int> skuToFolder;
        const QRegularExpression colorImgRe(QStringLiteral(R"(^(.+)-image-(\d+)\.(?:jpg|jpeg|png)$)"),
                                            QRegularExpression::CaseInsensitiveOption);
        const QRegularExpression genericImgRe(QStringLiteral(R"(^image-(\d+)\.(?:jpg|jpeg|png)$)"),
                                              QRegularExpression::CaseInsensitiveOption);
        const QRegularExpression asinPrefixRe(QStringLiteral("^B0[A-Z0-9]{8,}$"));

        for (const QFileInfo &dirInfo : sizing.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        {
            const QDir subDir(dirInfo.absoluteFilePath());
            QSettings ini(subDir.filePath("settings.ini"), QSettings::IniFormat);
            const QString uploadedAt = ini.value("aplus/uploadedAt").toString().trimmed();
            if (!folderHasAPlusContent(subDir, uploadedAt))
                continue;

            APlusFolder folder;
            folder.dirName = dirInfo.fileName();
            folder.uploadedAt = uploadedAt;

            for (const QString &rawEntry : ini.value("aplus/excluded_colors").toStringList())
            {
                for (const QString &part : rawEntry.split(QLatin1Char(','), Qt::SkipEmptyParts))
                {
                    const QString clean = part.trimmed();
                    if (!clean.isEmpty())
                    {
                        folder.excludedSlugs.insert(colorSlug(clean));
                        folder.excludedSlugs.insert(translatedColorSlug(clean));
                    }
                }
            }

            QSet<QString> folderAsins;
            QSet<QString> folderSkus;
            const QString parentAsin = ini.value("sizing/parentAsin").toString().trimmed();
            if (!parentAsin.isEmpty())
                folderAsins.insert(parentAsin);

            ini.beginGroup("sizing/skus");
            for (const QString &asinKey : ini.childKeys())
            {
                const QString a = asinKey.trimmed();
                const QString s = ini.value(asinKey).toString().trimmed();
                if (!a.isEmpty()) folderAsins.insert(a);
                if (!s.isEmpty()) folderSkus.insert(s);
            }
            ini.endGroup();

            QFile healthFile(subDir.filePath("broken_child_health.json"));
            if (healthFile.open(QIODevice::ReadOnly))
            {
                const auto healthDoc = QJsonDocument::fromJson(healthFile.readAll());
                for (const auto &rowVal : healthDoc.object().value("rows").toArray())
                {
                    const auto row = rowVal.toObject();
                    const QString a = row.value("asin").toString().trimmed();
                    const QString s = row.value("sku").toString().trimmed();
                    if (!a.isEmpty()) folderAsins.insert(a);
                    if (!s.isEmpty()) folderSkus.insert(s);
                }
            }

            const QString namePrefix = folder.dirName.section(QLatin1Char('-'), 0, 0);
            if (asinPrefixRe.match(namePrefix).hasMatch())
                folderAsins.insert(namePrefix);

            for (const QFileInfo &fileInfo : subDir.entryInfoList(QDir::Files, QDir::Name))
            {
                const QString fileName = fileInfo.fileName();
                const QString filePath = fileInfo.absoluteFilePath();
                if (const auto m = colorImgRe.match(fileName); m.hasMatch())
                {
                    if (isHighResImage(filePath))
                    {
                        const QString rawSlug = colorSlug(m.captured(1));
                        const QString transSlug = translatedColorSlug(rawSlug);
                        const QString tokKey = sortedTokensKey(rawSlug);
                        folder.colorImagesBySlug[rawSlug].append(filePath);
                        if (transSlug != rawSlug)
                            folder.colorImagesBySlug[transSlug].append(filePath);
                        if (tokKey != QLatin1String("unknown"))
                            folder.colorImagesByTokenSet[tokKey].append(filePath);
                    }
                    continue;
                }
                if (genericImgRe.match(fileName).hasMatch())
                {
                    if (isHighResImage(filePath))
                        folder.genericImages.append(filePath);
                    continue;
                }
                if (fileName.endsWith(QLatin1String("_main.jpg"), Qt::CaseInsensitive))
                {
                    const QString mainAsin = fileName.left(fileName.size() - 9);
                    if (!mainAsin.isEmpty() && mainAsin.compare(QLatin1String("main"), Qt::CaseInsensitive) != 0)
                    {
                        folderAsins.insert(mainAsin);
                        if (isHighResImage(filePath))
                            folder.mainImages.insert(mainAsin, filePath);
                    }
                }
            }

            folder.multiColor = !folder.colorImagesBySlug.isEmpty()
                || QDir(subDir.filePath("excluded")).exists();
            if (folder.colorImagesBySlug.isEmpty() && folder.genericImages.isEmpty() && folder.mainImages.isEmpty())
                continue;

            const int folderIdx = aplusFolders.size();
            aplusFolders.append(folder);
            const auto shouldPrefer = [&](int existingIdx) {
                return aplusFolders[existingIdx].uploadedAt.isEmpty() && !folder.uploadedAt.isEmpty();
            };
            for (const QString &a : folderAsins)
            {
                if (!asinToFolder.contains(a) || shouldPrefer(asinToFolder.value(a)))
                    asinToFolder.insert(a, folderIdx);
            }
            for (const QString &s : folderSkus)
            {
                if (!skuToFolder.contains(s) || shouldPrefer(skuToFolder.value(s)))
                    skuToFolder.insert(s, folderIdx);
            }
        }

        const auto files = stores.entryInfoList({"*.json"}, QDir::Files, QDir::Name);
        QMap<QString, QJsonObject> groups;
        QSet<QString> seen;
        int marketplaceFiles = 0;
        const auto validMarketplace = QRegularExpression(QStringLiteral("^[A-Z0-9]{10,20}$"));
        for (const QFileInfo &info : files)
        {
            const QString marketplace = info.baseName();
            if (!validMarketplace.match(marketplace).hasMatch()) continue;
            ++marketplaceFiles;
            QFile file(info.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly))
            {
                result.error = info.fileName() + ": " + file.errorString();
                return result;
            }
            QJsonParseError parseError;
            const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isArray())
            {
                result.error = info.fileName() + ": invalid product catalog JSON array.";
                return result;
            }
            for (const auto &value : document.array())
            {
                if (!value.isObject() || value.toObject().value("asin").toString().isEmpty())
                {
                    result.error = info.fileName() + ": product record missing ASIN.";
                    return result;
                }
                const auto item = value.toObject();
                if (item.value("deleted").toBool())
                {
                    ++result.archivedRecords;
                    continue;
                }
                const QString asin = item.value("asin").toString();
                const QString variantKey = marketplace + ":" + asin;
                if (seen.contains(variantKey)) continue;
                seen.insert(variantKey);

                if (!requiredBrand.isEmpty())
                {
                    const QString itemBrand = item.value(QStringLiteral("brand")).toString().trimmed();
                    if (itemBrand.compare(requiredBrand, Qt::CaseInsensitive) != 0)
                    {
                        ++result.skippedByWorkspaceScope;
                        continue;
                    }
                }
                if (!allowedCategoryLower.isEmpty())
                {
                    bool catMatch = false;
                    for (const QString &cat : extractItemCategories(item))
                    {
                        if (allowedCategoryLower.contains(cat.toLower()))
                        {
                            catMatch = true;
                            break;
                        }
                    }
                    if (!catMatch)
                    {
                        ++result.skippedByWorkspaceScope;
                        continue;
                    }
                }

                const QString sku = item.value("sku").toString().trimmed();
                const int folderIdx = asinToFolder.contains(asin)
                    ? asinToFolder.value(asin)
                    : skuToFolder.value(sku, -1);
                if (folderIdx < 0)
                {
                    ++result.skippedWithoutAPlus;
                    continue;
                }

                const APlusFolder &folder = aplusFolders.at(folderIdx);
                const QStringList resolvedImages = resolveHighResImages(folder, item.value("color").toString(), asin);
                if (resolvedImages.isEmpty())
                {
                    ++result.skippedWithoutAPlus;
                    continue;
                }

                const QString primaryImage = resolvedImages.first();
                const QString key = marketplace + QChar(0x1f) + item.value("brand").toString()
                    + QChar(0x1f) + folder.dirName + QChar(0x1f) + QFileInfo(primaryImage).fileName();
                QJsonObject product = groups.value(key);
                if (product.isEmpty())
                {
                    product = item;
                    product.remove("placements");
                    // Stock is per variant and may be missing/stale, never a group total.
                    product.remove("inventory");
                    product.insert("id", QString::fromLatin1(QCryptographicHash::hash(
                        (root.absolutePath() + QChar(0x1f) + key).toUtf8(), QCryptographicHash::Sha256).toHex()));
                    product.insert("source", id());
                    product.insert("sourceDirectory", root.absolutePath());
                    product.insert("marketplace", marketplace);
                    product.insert("sizingFolder", folder.dirName);
                    if (!folder.uploadedAt.isEmpty())
                        product.insert("aplusUploadedAt", folder.uploadedAt);
                    product.insert("localImage", primaryImage);
                    QJsonArray allImages;
                    for (const QString &imgPath : resolvedImages)
                        allImages.append(imgPath);
                    product.insert("localImages", allImages);
                    QSize imgSize;
                    if (isHighResImage(primaryImage, &imgSize) && imgSize.isValid())
                        product.insert("imageResolution", QStringLiteral("%1x%2").arg(imgSize.width()).arg(imgSize.height()));
                    product.insert("sourceModifiedAt", info.lastModified().toUTC().toString(Qt::ISODateWithMs));
                    product.insert("importedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                }
                QJsonObject variant = item;
                variant.insert("localImage", primaryImage);
                auto variants = product.value("variants").toArray();
                variants.append(variant);
                product.insert("variants", variants);
                auto categories = product.value("categories").toArray();
                const auto addCategory = [&](const QString &category) {
                    if (!category.isEmpty() && !categories.contains(category)) categories.append(category);
                };
                addCategory(item.value("category").toString());
                for (const auto &placement : item.value("placements").toArray())
                {
                    const auto path = placement.toObject().value("path").toArray();
                    if (path.size() > 1) addCategory(path.at(1).toString());
                }
                product.insert("categories", categories);
                groups.insert(key, product);
            }
        }
        if (!marketplaceFiles)
        {
            result.error = QStringLiteral("The working directory \"%1\" contains \"stores\", but no marketplace catalog JSON files were found in \"stores/\" and seems invalid.")
                .arg(QDir::toNativeSeparators(trimmed));
        }
        else if (aplusFolders.isEmpty() || groups.isEmpty())
        {
            if (result.skippedByWorkspaceScope > 0 && (!requiredBrand.isEmpty() || !allowedCategoryLower.isEmpty()))
            {
                const QString scopeDesc = requiredBrand.isEmpty()
                    ? QStringLiteral("Categories: %1").arg(scope.allowedCategories.join(QStringLiteral(", ")))
                    : (allowedCategoryLower.isEmpty()
                        ? QStringLiteral("Brand: %1").arg(requiredBrand)
                        : QStringLiteral("Brand: %1, Categories: %2").arg(requiredBrand, scope.allowedCategories.join(QStringLiteral(", "))));
                result.error = QStringLiteral("No products matching workspace scope (%1) with A+ content and high-resolution images were found in \"%2\" (%3 records skipped outside workspace scope).")
                    .arg(scopeDesc, QDir::toNativeSeparators(trimmed))
                    .arg(result.skippedByWorkspaceScope);
            }
            else
            {
                result.error = QStringLiteral("No products with A+ content and high-resolution images were found in \"%1\".")
                    .arg(QDir::toNativeSeparators(trimmed));
            }
        }
        const QStringList listingCacheDirs = findAmazonListingCacheDirs(root);
        for (auto it = groups.begin(); it != groups.end(); ++it)
        {
            resolveCachedPricesForProduct(listingCacheDirs, it.value());
            result.products.append(it.value());
        }
        return result;
    }
};
const AmazonTemplateSource amazonSource;
const ProductSource::Recorder amazonRecorder(&amazonSource);
}

const QMap<QString, const ProductSource *> &ProductSource::all() { return registry(); }
ProductSource::Recorder::Recorder(const ProductSource *source) { registry().insert(source->id(), source); }
