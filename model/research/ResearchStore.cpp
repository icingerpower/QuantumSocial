#include "ResearchStore.h"
#include "McpCatalogClient.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QUuid>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>

namespace {
QByteArray digest(const QByteArray &data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); }
QString now() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }
QString uuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
bool includes(const QJsonArray &values, const QString &text)
{
    for (const auto &v : values)
        if (!text.isEmpty() && v.toString().trimmed().compare(text.trimmed(), Qt::CaseInsensitive) == 0) return true;
    return false;
}
QString productFallbackKey(const QJsonObject &product)
{
    const QString folder = product.value(QStringLiteral("sizingFolder")).toString().trimmed().toLower();
    const QString color = product.value(QStringLiteral("color")).toString().trimmed().toLower();
    if (folder.isEmpty())
    {
        return {};
    }
    return folder + QLatin1Char('|') + color;
}
void applyCustomizationToProduct(QJsonObject &product, const QJsonObject &custom)
{
    const QStringList customKeys{
        QStringLiteral("customName"),
        QStringLiteral("customProductType"),
        QStringLiteral("customPrice"),
        QStringLiteral("customCurrency"),
        QStringLiteral("productUrl"),
        QStringLiteral("upgradeClassification"),
        QStringLiteral("upgradeStats"),
        QStringLiteral("customizedAt")
    };
    for (const QString &k : customKeys)
    {
        product.remove(k);
    }
    if (custom.isEmpty())
    {
        return;
    }
    const QString customName = custom.value(QStringLiteral("customName")).toString().trimmed();
    if (!customName.isEmpty())
    {
        product.insert(QStringLiteral("customName"), customName);
    }
    const QString customType = custom.value(QStringLiteral("customProductType")).toString().trimmed();
    if (!customType.isEmpty())
    {
        product.insert(QStringLiteral("customProductType"), customType);
    }
    const double customPrice = custom.value(QStringLiteral("customPrice")).toDouble(-1.0);
    if (std::isfinite(customPrice) && customPrice > 0.0)
    {
        product.insert(QStringLiteral("customPrice"), customPrice);
        const QString cur = custom.value(QStringLiteral("customCurrency")).toString().trimmed().toUpper();
        if (!cur.isEmpty())
        {
            product.insert(QStringLiteral("customCurrency"), cur);
        }
    }
    else
    {
        const QString cur = custom.value(QStringLiteral("customCurrency")).toString().trimmed().toUpper();
        if (!cur.isEmpty())
        {
            product.insert(QStringLiteral("customCurrency"), cur);
        }
    }
    const QString productUrl = custom.value(QStringLiteral("productUrl")).toString().trimmed();
    if (!productUrl.isEmpty())
    {
        product.insert(QStringLiteral("productUrl"), productUrl);
    }
    const QString classification = custom.value(QStringLiteral("upgradeClassification")).toString().trimmed();
    if (!classification.isEmpty())
    {
        product.insert(QStringLiteral("upgradeClassification"), classification);
    }
    const QJsonObject stats = custom.value(QStringLiteral("upgradeStats")).toObject();
    if (!stats.isEmpty())
    {
        product.insert(QStringLiteral("upgradeStats"), stats);
    }
    const QString ts = custom.value(QStringLiteral("updatedAt")).toString().trimmed();
    if (!ts.isEmpty())
    {
        product.insert(QStringLiteral("customizedAt"), ts);
    }
}
}

ResearchStore::ResearchStore(const QString &workspace, QObject *parent)
    : QObject(parent)
    , m_workspaceDir(workspace)
    , m_dir(QDir(workspace).filePath("research"))
{
    m_data = {{"schemaVersion", 1}, {"profiles", QJsonObject{}}, {"products", QJsonArray{}}, {"references", QJsonArray{}}};
    QFile file(m_dir.filePath("research.json"));
    if (!file.exists())
    {
        m_revision = digest({});
        loadWorkspaceScope();
        return;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        m_readOnly = true;
        m_error = file.errorString();
        loadWorkspaceScope();
        return;
    }
    const auto bytes = file.readAll();
    m_revision = digest(bytes);
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(bytes, &error);
    const auto object = doc.object();
    if (error.error != QJsonParseError::NoError || !doc.isObject()
        || object.value("schemaVersion").toInt() != 1 || !object.value("profiles").isObject()
        || !object.value("products").isArray() || !object.value("references").isArray())
    {
        m_readOnly = true;
        m_error = tr("Research data is invalid or uses an unsupported version. The file has been left untouched.");
        loadWorkspaceScope();
        return;
    }
    m_data = object;
    loadWorkspaceScope();
}

void ResearchStore::loadWorkspaceScope()
{
    m_workspaceBrand.clear();
    m_workspaceCategories.clear();

    const QString iniPath = workspaceSettingsPath();
    bool hasIniBrand = false;
    bool hasIniCategories = false;
    bool hasIniLanguage = false;
    bool hasIniMajorType = false;
    bool hasIniMcpEndpoint = false;
    m_workspaceLanguage = QStringLiteral("English (US)");
    m_workspaceMajorProductType.clear();
    m_workspaceMcpEndpoint.clear();
    m_workspaceMcpToken.clear();
    if (QFileInfo::exists(iniPath))
    {
        QSettings settings(iniPath, QSettings::IniFormat);
        hasIniBrand = settings.contains(QStringLiteral("Workspace/Brand"));
        hasIniCategories = settings.contains(QStringLiteral("Workspace/Categories"));
        hasIniLanguage = settings.contains(QStringLiteral("Workspace/Language"));
        hasIniMajorType = settings.contains(QStringLiteral("Workspace/MajorProductType"));
        hasIniMcpEndpoint = settings.contains(QStringLiteral("Workspace/McpEndpoint"));
        if (hasIniBrand)
        {
            m_workspaceBrand = settings.value(QStringLiteral("Workspace/Brand")).toString().trimmed();
        }
        if (hasIniCategories)
        {
            const QStringList rawCats = settings.value(QStringLiteral("Workspace/Categories")).toStringList();
            for (const QString &cat : rawCats)
            {
                const QString clean = cat.trimmed();
                if (!clean.isEmpty() && !m_workspaceCategories.contains(clean, Qt::CaseInsensitive))
                {
                    m_workspaceCategories.append(clean);
                }
            }
        }
        if (hasIniLanguage)
        {
            const QString lang = settings.value(QStringLiteral("Workspace/Language")).toString().trimmed();
            if (!lang.isEmpty())
            {
                m_workspaceLanguage = lang;
            }
        }
        if (hasIniMajorType)
        {
            m_workspaceMajorProductType = settings.value(QStringLiteral("Workspace/MajorProductType"))
                .toString().trimmed().toLower();
        }
        if (hasIniMcpEndpoint)
        {
            m_workspaceMcpEndpoint = settings.value(QStringLiteral("Workspace/McpEndpoint")).toString().trimmed();
        }
        if (settings.contains(QStringLiteral("Workspace/McpBearerToken")))
        {
            m_workspaceMcpToken = settings.value(QStringLiteral("Workspace/McpBearerToken")).toString().trimmed();
        }
    }
    if (!hasIniBrand && m_data.contains(QStringLiteral("workspaceBrand")))
    {
        m_workspaceBrand = m_data.value(QStringLiteral("workspaceBrand")).toString().trimmed();
    }
    if (!hasIniCategories && m_data.contains(QStringLiteral("workspaceCategories")))
    {
        for (const auto &val : m_data.value(QStringLiteral("workspaceCategories")).toArray())
        {
            const QString clean = val.toString().trimmed();
            if (!clean.isEmpty() && !m_workspaceCategories.contains(clean, Qt::CaseInsensitive))
            {
                m_workspaceCategories.append(clean);
            }
        }
    }
    if (!hasIniLanguage)
    {
        const QString jsonLang = m_data.value(QStringLiteral("workspaceLanguage")).toString().trimmed();
        if (!jsonLang.isEmpty())
        {
            m_workspaceLanguage = jsonLang;
        }
        else
        {
            // Fallback: infer from existing account profile language if configured
            const QJsonObject profiles = m_data.value(QStringLiteral("profiles")).toObject();
            for (auto it = profiles.begin(); it != profiles.end(); ++it)
            {
                const QString pLang = it.value().toObject().value(QStringLiteral("language")).toString().trimmed();
                if (!pLang.isEmpty())
                {
                    m_workspaceLanguage = pLang;
                    break;
                }
            }
        }
    }
    if (!hasIniMajorType || m_workspaceMajorProductType.isEmpty())
    {
        const QString jsonMajor = m_data.value(QStringLiteral("workspaceMajorProductType")).toString().trimmed().toLower();
        m_workspaceMajorProductType = jsonMajor.isEmpty()
            ? McpCatalogClient::inferMajorProductType(m_workspaceDir.dirName(), m_workspaceCategories)
            : jsonMajor;
    }
    if (!hasIniMcpEndpoint && m_workspaceMcpEndpoint.isEmpty())
    {
        const QString jsonEp = m_data.value(QStringLiteral("workspaceMcpEndpoint")).toString().trimmed();
        if (!jsonEp.isEmpty())
        {
            m_workspaceMcpEndpoint = jsonEp;
        }
        else
        {
            const QString brandHint = (m_workspaceBrand + QLatin1Char(' ') + m_workspaceDir.dirName()).toLower();
            if (brandHint.contains(QLatin1String("pradize")))
            {
                m_workspaceMcpEndpoint = QStringLiteral("https://pradize.com/mcp/v1/");
            }
        }
    }
}

bool ResearchStore::setWorkspaceLanguage(const QString &language)
{
    return setWorkspaceScope(m_workspaceBrand, m_workspaceCategories, language);
}

bool ResearchStore::setWorkspaceMcpConfig(const QString &majorProductType,
                                          const QString &mcpEndpoint,
                                          const QString &mcpToken)
{
    return setWorkspaceScope(m_workspaceBrand, m_workspaceCategories, m_workspaceLanguage,
                             majorProductType, mcpEndpoint, mcpToken, true);
}

bool ResearchStore::setWorkspaceScope(const QString &brand,
                                      const QStringList &defaultCategories,
                                      const QString &language,
                                      const QString &majorProductType,
                                      const QString &mcpEndpoint,
                                      const QString &mcpToken,
                                      bool updateMcpFields)
{
    const QString cleanBrand = brand.trimmed();
    const QString cleanLanguage = language.trimmed().isEmpty()
        ? (m_workspaceLanguage.trimmed().isEmpty() ? QStringLiteral("English (US)") : m_workspaceLanguage.trimmed())
        : language.trimmed();
    QStringList cleanCats;
    for (const QString &cat : defaultCategories)
    {
        const QString clean = cat.trimmed();
        if (!clean.isEmpty() && !cleanCats.contains(clean, Qt::CaseInsensitive))
        {
            cleanCats.append(clean);
        }
    }
    const QString cleanMajor = updateMcpFields
        ? (majorProductType.trimmed().isEmpty()
               ? McpCatalogClient::inferMajorProductType(m_workspaceDir.dirName(), cleanCats)
               : majorProductType.trimmed().toLower())
        : (m_workspaceMajorProductType.isEmpty()
               ? McpCatalogClient::inferMajorProductType(m_workspaceDir.dirName(), cleanCats)
               : m_workspaceMajorProductType);
    const QString cleanMcpEndpoint = updateMcpFields ? mcpEndpoint.trimmed() : m_workspaceMcpEndpoint;
    const QString cleanMcpToken = updateMcpFields ? mcpToken.trimmed() : m_workspaceMcpToken;

    if (!m_workspaceDir.exists())
    {
        m_workspaceDir.mkpath(QStringLiteral("."));
    }
    {
        QSettings settings(workspaceSettingsPath(), QSettings::IniFormat);
        settings.setValue(QStringLiteral("Workspace/Brand"), cleanBrand);
        settings.setValue(QStringLiteral("Workspace/Categories"), cleanCats);
        settings.setValue(QStringLiteral("Workspace/Language"), cleanLanguage);
        settings.setValue(QStringLiteral("Workspace/MajorProductType"), cleanMajor);
        if (updateMcpFields || !cleanMcpEndpoint.isEmpty())
        {
            settings.setValue(QStringLiteral("Workspace/McpEndpoint"), cleanMcpEndpoint);
        }
        if (updateMcpFields)
        {
            if (cleanMcpToken.isEmpty())
            {
                settings.remove(QStringLiteral("Workspace/McpBearerToken"));
            }
            else
            {
                settings.setValue(QStringLiteral("Workspace/McpBearerToken"), cleanMcpToken);
            }
        }
        settings.sync();
        if (settings.status() != QSettings::NoError)
        {
            m_error = tr("Could not write workspace brand configuration to settings.ini.");
            return false;
        }
    }

    m_workspaceBrand = cleanBrand;
    m_workspaceCategories = cleanCats;
    m_workspaceLanguage = cleanLanguage;
    m_workspaceMajorProductType = cleanMajor;
    m_workspaceMcpEndpoint = cleanMcpEndpoint;
    m_workspaceMcpToken = cleanMcpToken;

    if (!m_readOnly)
    {
        auto next = m_data;
        if (cleanBrand.isEmpty())
        {
            next.remove(QStringLiteral("workspaceBrand"));
        }
        else
        {
            next.insert(QStringLiteral("workspaceBrand"), cleanBrand);
        }
        if (cleanCats.isEmpty())
        {
            next.remove(QStringLiteral("workspaceCategories"));
        }
        else
        {
            next.insert(QStringLiteral("workspaceCategories"), QJsonArray::fromStringList(cleanCats));
        }
        next.insert(QStringLiteral("workspaceLanguage"), cleanLanguage);
        next.insert(QStringLiteral("workspaceMajorProductType"), cleanMajor);
        if (!cleanMcpEndpoint.isEmpty())
        {
            next.insert(QStringLiteral("workspaceMcpEndpoint"), cleanMcpEndpoint);
        }
        else
        {
            next.remove(QStringLiteral("workspaceMcpEndpoint"));
        }
        return save(next);
    }
    emit changed();
    return true;
}

bool ResearchStore::autoInferWorkspaceScopeFromProfilesIfUnset()
{
    if (!m_workspaceBrand.isEmpty() || !m_workspaceCategories.isEmpty())
    {
        return false;
    }
    const QString iniPath = workspaceSettingsPath();
    if (QFileInfo::exists(iniPath))
    {
        QSettings settings(iniPath, QSettings::IniFormat);
        if (settings.contains(QStringLiteral("Workspace/Brand")))
        {
            return false;
        }
    }

    // 1) If existing account research profiles agree on a single unique brand, adopt it + their categories.
    QMap<QString, QString> profileBrands;
    QMap<QString, QString> profileCategories;
    const QJsonObject profiles = m_data.value(QStringLiteral("profiles")).toObject();
    for (auto it = profiles.begin(); it != profiles.end(); ++it)
    {
        const QJsonObject prof = it.value().toObject();
        for (const auto &bv : prof.value(QStringLiteral("brands")).toArray())
        {
            const QString b = bv.toString().trimmed();
            if (!b.isEmpty() && !profileBrands.contains(b.toLower()))
            {
                profileBrands.insert(b.toLower(), b);
            }
        }
        for (const auto &cv : prof.value(QStringLiteral("categories")).toArray())
        {
            const QString c = cv.toString().trimmed();
            if (!c.isEmpty() && !profileCategories.contains(c.toLower()))
            {
                profileCategories.insert(c.toLower(), c);
            }
        }
    }
    if (profileBrands.size() == 1)
    {
        return setWorkspaceScope(profileBrands.first(), profileCategories.values());
    }

    // 2) Otherwise inspect stored catalog brands (unique brand, or unique brand matching workspace folder name).
    QMap<QString, QString> catalogBrands;
    for (const auto &pv : allStoredProducts())
    {
        const QString b = pv.toObject().value(QStringLiteral("brand")).toString().trimmed();
        if (!b.isEmpty() && !catalogBrands.contains(b.toLower()))
        {
            catalogBrands.insert(b.toLower(), b);
        }
    }
    if (catalogBrands.size() == 1)
    {
        return setWorkspaceScope(catalogBrands.first(), {});
    }
    const QString dirNameLower = m_workspaceDir.dirName().toLower();
    QStringList dirMatches;
    for (auto it = catalogBrands.begin(); it != catalogBrands.end(); ++it)
    {
        if (it.key().size() >= 3 && dirNameLower.contains(it.key()))
        {
            dirMatches.append(it.value());
        }
    }
    if (dirMatches.size() == 1)
    {
        return setWorkspaceScope(dirMatches.first(), {});
    }
    return false;
}

bool ResearchStore::matchesWorkspaceScope(const QJsonObject &product) const
{
    if (product.isEmpty())
    {
        return false;
    }
    if (!m_workspaceBrand.isEmpty())
    {
        const QString prodBrand = product.value(QStringLiteral("brand")).toString().trimmed();
        if (prodBrand.compare(m_workspaceBrand, Qt::CaseInsensitive) != 0)
        {
            return false;
        }
    }
    if (!m_workspaceCategories.isEmpty())
    {
        bool matched = false;
        const auto checkCat = [&](const QString &cat) {
            const QString clean = cat.trimmed();
            if (!clean.isEmpty() && m_workspaceCategories.contains(clean, Qt::CaseInsensitive))
            {
                matched = true;
            }
        };
        checkCat(product.value(QStringLiteral("category")).toString());
        checkCat(product.value(QStringLiteral("customProductType")).toString());
        for (const auto &v : product.value(QStringLiteral("categories")).toArray())
        {
            checkCat(v.toString());
        }
        if (!matched)
        {
            return false;
        }
    }
    return true;
}

QJsonArray ResearchStore::products() const
{
    const QJsonArray all = allStoredProducts();
    if (!hasWorkspaceScope())
    {
        return all;
    }
    QJsonArray filtered;
    for (const auto &v : all)
    {
        if (matchesWorkspaceScope(v.toObject()))
        {
            filtered.append(v);
        }
    }
    return filtered;
}

QJsonObject ResearchStore::resolveManualProduct(const QJsonObject &raw) const
{
    QJsonObject out = raw;
    out.insert(QStringLiteral("isManual"), true);
    if (out.value(QStringLiteral("source")).toString().isEmpty())
    {
        out.insert(QStringLiteral("source"), QStringLiteral("manual"));
    }
    if (!out.contains(QStringLiteral("curated")))
    {
        out.insert(QStringLiteral("curated"), true);
    }
    auto resolvePath = [this](const QString &p) -> QString {
        const QString clean = p.trimmed();
        if (clean.isEmpty())
        {
            return {};
        }
        if (QDir::isAbsolutePath(clean))
        {
            return clean;
        }
        if (QDir::cleanPath(clean).startsWith(QStringLiteral("..")))
        {
            return {};
        }
        return m_dir.absoluteFilePath(clean);
    };
    const QString resolvedImg = resolvePath(out.value(QStringLiteral("localImage")).toString());
    if (!resolvedImg.isEmpty())
    {
        out.insert(QStringLiteral("localImage"), resolvedImg);
    }
    QJsonArray resolvedImgs;
    for (const auto &v : out.value(QStringLiteral("localImages")).toArray())
    {
        const QString rp = resolvePath(v.toString());
        if (!rp.isEmpty())
        {
            resolvedImgs.append(rp);
        }
    }
    if (resolvedImgs.isEmpty() && !resolvedImg.isEmpty())
    {
        resolvedImgs.append(resolvedImg);
    }
    if (!resolvedImgs.isEmpty())
    {
        out.insert(QStringLiteral("localImages"), resolvedImgs);
    }
    return out;
}

QJsonArray ResearchStore::manualProducts() const
{
    QJsonArray out;
    for (const auto &v : m_data.value(QStringLiteral("manualProducts")).toArray())
    {
        if (v.isObject())
        {
            out.append(resolveManualProduct(v.toObject()));
        }
    }
    return out;
}

bool ResearchStore::hasExplicitCuration() const
{
    if (m_data.value(QStringLiteral("hasExplicitCuration")).toBool(false))
    {
        return true;
    }
    if (!m_data.value(QStringLiteral("curatedProductIds")).toArray().isEmpty())
    {
        return true;
    }
    if (!m_data.value(QStringLiteral("manualProducts")).toArray().isEmpty())
    {
        return true;
    }
    return false;
}

bool ResearchStore::isProductCurated(const QString &id) const
{
    if (id.trimmed().isEmpty())
    {
        return false;
    }
    for (const auto &v : m_data.value(QStringLiteral("manualProducts")).toArray())
    {
        const auto obj = v.toObject();
        if (obj.value(QStringLiteral("id")).toString() == id)
        {
            return obj.value(QStringLiteral("curated")).toBool(true);
        }
    }
    for (const auto &v : m_data.value(QStringLiteral("curatedProductIds")).toArray())
    {
        if (v.toString() == id)
        {
            return true;
        }
    }
    const QJsonArray curatedKeys = m_data.value(QStringLiteral("curatedProductKeys")).toArray();
    if (!curatedKeys.isEmpty())
    {
        for (const auto &v : allStoredProducts())
        {
            const auto obj = v.toObject();
            if (obj.value(QStringLiteral("id")).toString() == id)
            {
                const QString fbKey = productFallbackKey(obj);
                if (!fbKey.isEmpty())
                {
                    for (const auto &kv : curatedKeys)
                    {
                        if (kv.toString() == fbKey)
                        {
                            return true;
                        }
                    }
                }
                break;
            }
        }
    }
    return false;
}

bool ResearchStore::setProductCurated(const QString &id, bool curated)
{
    return setProductsCurated({id}, curated);
}

bool ResearchStore::setProductsCurated(const QStringList &ids, bool curated)
{
    if (ids.isEmpty())
    {
        return true;
    }
    QSet<QString> targetIds;
    for (const QString &id : ids)
    {
        const QString clean = id.trimmed();
        if (!clean.isEmpty())
        {
            targetIds.insert(clean);
        }
    }
    if (targetIds.isEmpty())
    {
        return true;
    }

    auto next = m_data;
    auto manuals = next.value(QStringLiteral("manualProducts")).toArray();
    QSet<QString> manualMatched;
    for (int i = 0; i < manuals.size(); ++i)
    {
        auto obj = manuals[i].toObject();
        const QString mid = obj.value(QStringLiteral("id")).toString();
        if (targetIds.contains(mid))
        {
            obj.insert(QStringLiteral("curated"), curated);
            obj.insert(QStringLiteral("updatedAt"), now());
            manuals[i] = obj;
            manualMatched.insert(mid);
        }
    }
    next.insert(QStringLiteral("manualProducts"), manuals);

    QSet<QString> curatedIdSet;
    for (const auto &v : next.value(QStringLiteral("curatedProductIds")).toArray())
    {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) curatedIdSet.insert(s);
    }
    QSet<QString> curatedKeySet;
    for (const auto &v : next.value(QStringLiteral("curatedProductKeys")).toArray())
    {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) curatedKeySet.insert(s);
    }

    QHash<QString, QString> fbById;
    for (const auto &v : allStoredProducts())
    {
        const auto obj = v.toObject();
        const QString pid = obj.value(QStringLiteral("id")).toString();
        const QString fb = productFallbackKey(obj);
        if (!pid.isEmpty() && !fb.isEmpty())
        {
            fbById.insert(pid, fb);
        }
    }

    for (const QString &id : targetIds)
    {
        if (manualMatched.contains(id))
        {
            continue;
        }
        const QString fb = fbById.value(id);
        if (curated)
        {
            curatedIdSet.insert(id);
            if (!fb.isEmpty()) curatedKeySet.insert(fb);
        }
        else
        {
            curatedIdSet.remove(id);
            if (!fb.isEmpty()) curatedKeySet.remove(fb);
        }
    }

    QStringList sortedIds = curatedIdSet.values();
    sortedIds.sort();
    QStringList sortedKeys = curatedKeySet.values();
    sortedKeys.sort();
    next.insert(QStringLiteral("curatedProductIds"), QJsonArray::fromStringList(sortedIds));
    next.insert(QStringLiteral("curatedProductKeys"), QJsonArray::fromStringList(sortedKeys));
    next.insert(QStringLiteral("hasExplicitCuration"), true);
    return save(next);
}

QString ResearchStore::addManualProduct(const QString &name,
                                        const QString &category,
                                        const QString &localImagePath,
                                        const QString &productUrl,
                                        double price,
                                        const QString &currency,
                                        const QString &brand,
                                        const QString &sku)
{
    const QString cleanName = name.trimmed();
    if (cleanName.isEmpty())
    {
        m_error = tr("Enter a product name.");
        return {};
    }
    const QString cleanImg = localImagePath.trimmed();
    if (cleanImg.isEmpty() || !QFileInfo::exists(cleanImg))
    {
        m_error = tr("Choose an existing product image file.");
        return {};
    }
    const QString suffix = QFileInfo(cleanImg).suffix().toLower();
    if (!QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("webp")}.contains(suffix))
    {
        m_error = tr("Product image must be a JPG, PNG, or WebP file.");
        return {};
    }
    const QString cleanUrl = productUrl.trimmed();
    if (!cleanUrl.isEmpty())
    {
        const QUrl parsed(cleanUrl);
        if (!parsed.isValid() || (parsed.scheme() != QLatin1String("http") && parsed.scheme() != QLatin1String("https"))
            || parsed.host().isEmpty())
        {
            m_error = tr("Product link must be a valid http(s) URL (or leave blank).");
            return {};
        }
    }

    const QString id = QStringLiteral("manual-") + uuid();
    const QString relImg = QStringLiteral("product_images/") + id + QLatin1Char('.') + suffix;
    if (!m_dir.mkpath(QStringLiteral("product_images")) || !QFile::copy(cleanImg, m_dir.filePath(relImg)))
    {
        m_error = tr("Could not copy the product image into the workspace.");
        return {};
    }

    const QString cleanCat = category.trimmed().isEmpty() ? QStringLiteral("Custom") : category.trimmed();
    const QString cleanBrand = brand.trimmed().isEmpty() ? m_workspaceBrand : brand.trimmed();
    const QString cleanCur = currency.trimmed().isEmpty() ? QStringLiteral("EUR") : currency.trimmed().toUpper();
    const QString cleanSku = sku.trimmed();
    const QString ts = now();

    QJsonObject prod{
        {QStringLiteral("id"), id},
        {QStringLiteral("source"), QStringLiteral("manual")},
        {QStringLiteral("isManual"), true},
        {QStringLiteral("curated"), true},
        {QStringLiteral("title"), cleanName},
        {QStringLiteral("customName"), cleanName},
        {QStringLiteral("brand"), cleanBrand},
        {QStringLiteral("category"), cleanCat},
        {QStringLiteral("categories"), QJsonArray{cleanCat}},
        {QStringLiteral("customProductType"), cleanCat},
        {QStringLiteral("localImage"), relImg},
        {QStringLiteral("localImages"), QJsonArray{relImg}},
        {QStringLiteral("createdAt"), ts},
        {QStringLiteral("updatedAt"), ts}
    };
    if (!cleanUrl.isEmpty())
    {
        prod.insert(QStringLiteral("productUrl"), cleanUrl);
    }
    if (!cleanSku.isEmpty())
    {
        prod.insert(QStringLiteral("sku"), cleanSku);
    }
    if (std::isfinite(price) && price > 0.0)
    {
        const double rounded = std::round(price * 100.0) / 100.0;
        prod.insert(QStringLiteral("price"), rounded);
        prod.insert(QStringLiteral("customPrice"), rounded);
        prod.insert(QStringLiteral("currency"), cleanCur);
        prod.insert(QStringLiteral("customCurrency"), cleanCur);
    }

    auto next = m_data;
    auto manuals = next.value(QStringLiteral("manualProducts")).toArray();
    manuals.append(prod);
    next.insert(QStringLiteral("manualProducts"), manuals);
    if (!save(next))
    {
        QFile::remove(m_dir.filePath(relImg));
        return {};
    }
    return id;
}

bool ResearchStore::removeManualProduct(const QString &id)
{
    if (id.trimmed().isEmpty())
    {
        m_error = tr("Select a manual product to delete.");
        return false;
    }
    auto next = m_data;
    const auto oldManuals = next.value(QStringLiteral("manualProducts")).toArray();
    QJsonArray kept;
    QString removedRelImg;
    bool found = false;
    for (const auto &v : oldManuals)
    {
        const auto obj = v.toObject();
        if (obj.value(QStringLiteral("id")).toString() == id)
        {
            found = true;
            removedRelImg = obj.value(QStringLiteral("localImage")).toString();
        }
        else
        {
            kept.append(obj);
        }
    }
    if (!found)
    {
        m_error = tr("Manual product not found.");
        return false;
    }
    next.insert(QStringLiteral("manualProducts"), kept);
    if (!save(next))
    {
        return false;
    }
    if (!removedRelImg.isEmpty() && !QDir::isAbsolutePath(removedRelImg)
        && !QDir::cleanPath(removedRelImg).startsWith(QStringLiteral("..")))
    {
        QFile::remove(m_dir.filePath(removedRelImg));
    }
    return true;
}

QJsonArray ResearchStore::allProductsWithManual() const
{
    QJsonArray out;
    for (const auto &v : manualProducts())
    {
        QJsonObject obj = v.toObject();
        obj.insert(QStringLiteral("isManual"), true);
        obj.insert(QStringLiteral("curated"), obj.value(QStringLiteral("curated")).toBool(true));
        out.append(obj);
    }
    for (const auto &v : products())
    {
        QJsonObject obj = v.toObject();
        const QString pid = obj.value(QStringLiteral("id")).toString();
        obj.insert(QStringLiteral("isManual"), false);
        obj.insert(QStringLiteral("curated"), isProductCurated(pid));
        out.append(obj);
    }
    return out;
}

QJsonArray ResearchStore::unselectedAmazonProducts() const
{
    QJsonArray out;
    for (const auto &v : products())
    {
        QJsonObject obj = v.toObject();
        const QString pid = obj.value(QStringLiteral("id")).toString();
        if (!isProductCurated(pid))
        {
            obj.insert(QStringLiteral("isManual"), false);
            obj.insert(QStringLiteral("curated"), false);
            out.append(obj);
        }
    }
    return out;
}

QJsonArray ResearchStore::selectedProducts() const
{
    QJsonArray out;
    for (const auto &v : manualProducts())
    {
        QJsonObject obj = v.toObject();
        if (obj.value(QStringLiteral("curated")).toBool(true))
        {
            obj.insert(QStringLiteral("isManual"), true);
            obj.insert(QStringLiteral("curated"), true);
            out.append(obj);
        }
    }
    for (const auto &v : products())
    {
        QJsonObject obj = v.toObject();
        const QString pid = obj.value(QStringLiteral("id")).toString();
        if (isProductCurated(pid))
        {
            obj.insert(QStringLiteral("isManual"), false);
            obj.insert(QStringLiteral("curated"), true);
            out.append(obj);
        }
    }
    return out;
}

QJsonArray ResearchStore::curatedProducts() const
{
    if (!hasExplicitCuration())
    {
        return products();
    }
    return selectedProducts();
}

bool ResearchStore::save(const QJsonObject &next)
{
    if (m_readOnly) return false;
    if (!m_dir.mkpath(".")) { m_error = tr("Cannot create research directory."); return false; }
    QLockFile lock(m_dir.filePath("research.lock"));
    if (!lock.tryLock(0)) { m_error = tr("Another process is saving research. Try again."); return false; }
    QFile existing(m_dir.filePath("research.json"));
    if (existing.exists() && !existing.open(QIODevice::ReadOnly)) { m_error = existing.errorString(); return false; }
    const auto current = existing.isOpen() ? existing.readAll() : QByteArray{};
    existing.close();
    if (digest(current) != m_revision)
    {
        m_error = tr("Research changed in another application instance. Reopen this workspace before saving.");
        return false;
    }
    const auto bytes = QJsonDocument(next).toJson();
    QSaveFile file(m_dir.filePath("research.json"));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
    { m_error = file.errorString(); return false; }
    m_data = next;
    m_revision = digest(bytes);
    m_error.clear();
    emit changed();
    return true;
}

QJsonObject ResearchStore::profile(const QString &id) const { return m_data.value("profiles").toObject().value(id).toObject(); }
bool ResearchStore::setProfile(const QString &id, const QJsonObject &profile)
{
    if (QUuid(id).isNull()) { m_error = tr("Choose an account first."); return false; }
    auto next = m_data;
    auto profiles = next.value("profiles").toObject();
    auto copy = profile;
    copy.insert("updatedAt", now());
    profiles.insert(id, copy);
    next.insert("profiles", profiles);
    return save(next);
}
QJsonObject ResearchStore::product(const QString &id) const
{
    for (const auto &v : manualProducts()) if (v.toObject().value("id").toString() == id) return v.toObject();
    for (const auto &v : products()) if (v.toObject().value("id").toString() == id) return v.toObject();
    return {};
}
QJsonObject ResearchStore::productCustomization(const QString &id) const
{
    if (id.isEmpty())
    {
        return {};
    }
    const QJsonObject byId = m_data.value(QStringLiteral("productCustomizations")).toObject();
    if (byId.contains(id))
    {
        return byId.value(id).toObject();
    }
    QJsonObject prod = product(id);
    if (prod.isEmpty())
    {
        for (const auto &v : allStoredProducts())
        {
            if (v.toObject().value(QStringLiteral("id")).toString() == id)
            {
                prod = v.toObject();
                break;
            }
        }
    }
    const QString fbKey = productFallbackKey(prod);
    if (!fbKey.isEmpty())
    {
        const QJsonObject byKey = m_data.value(QStringLiteral("productCustomizationsByKey")).toObject();
        if (byKey.contains(fbKey))
        {
            return byKey.value(fbKey).toObject();
        }
    }
    return {};
}
bool ResearchStore::updateProductCustomization(const QString &id, const QJsonObject &fields)
{
    if (id.trimmed().isEmpty())
    {
        m_error = tr("Select a product first.");
        return false;
    }
    auto next = m_data;
    auto manuals = next.value(QStringLiteral("manualProducts")).toArray();
    for (int i = 0; i < manuals.size(); ++i)
    {
        auto mObj = manuals[i].toObject();
        if (mObj.value(QStringLiteral("id")).toString() != id)
        {
            continue;
        }
        if (fields.contains(QStringLiteral("customName")))
        {
            const QString val = fields.value(QStringLiteral("customName")).toString().trimmed();
            if (!val.isEmpty())
            {
                mObj.insert(QStringLiteral("customName"), val);
                mObj.insert(QStringLiteral("title"), val);
            }
        }
        if (fields.contains(QStringLiteral("customProductType")))
        {
            const QString val = fields.value(QStringLiteral("customProductType")).toString().trimmed();
            if (!val.isEmpty())
            {
                mObj.insert(QStringLiteral("customProductType"), val);
                mObj.insert(QStringLiteral("category"), val);
                mObj.insert(QStringLiteral("categories"), QJsonArray{val});
            }
        }
        if (fields.contains(QStringLiteral("customPrice")))
        {
            const double p = fields.value(QStringLiteral("customPrice")).toDouble(-1.0);
            if (std::isfinite(p) && p > 0.0)
            {
                const double rounded = std::round(p * 100.0) / 100.0;
                mObj.insert(QStringLiteral("customPrice"), rounded);
                mObj.insert(QStringLiteral("price"), rounded);
            }
            else
            {
                mObj.remove(QStringLiteral("customPrice"));
                mObj.remove(QStringLiteral("price"));
            }
        }
        if (fields.contains(QStringLiteral("customCurrency")))
        {
            const QString cur = fields.value(QStringLiteral("customCurrency")).toString().trimmed().toUpper();
            if (!cur.isEmpty())
            {
                mObj.insert(QStringLiteral("customCurrency"), cur);
                mObj.insert(QStringLiteral("currency"), cur);
            }
        }
        if (fields.contains(QStringLiteral("productUrl")))
        {
            const QString url = fields.value(QStringLiteral("productUrl")).toString().trimmed();
            if (url.isEmpty()) mObj.remove(QStringLiteral("productUrl"));
            else mObj.insert(QStringLiteral("productUrl"), url);
        }
        if (fields.contains(QStringLiteral("upgradeClassification")))
        {
            const QString cls = fields.value(QStringLiteral("upgradeClassification")).toString().trimmed();
            if (cls.isEmpty()) mObj.remove(QStringLiteral("upgradeClassification"));
            else mObj.insert(QStringLiteral("upgradeClassification"), cls);
        }
        if (fields.contains(QStringLiteral("upgradeStats")))
        {
            const QJsonObject rawStats = fields.value(QStringLiteral("upgradeStats")).toObject();
            QJsonObject cleanedStats;
            for (auto it = rawStats.begin(); it != rawStats.end(); ++it)
            {
                const QString k = it.key().trimmed();
                const int v = it.value().toInt(0);
                if (!k.isEmpty() && v != 0) cleanedStats.insert(k, v);
            }
            if (cleanedStats.isEmpty()) mObj.remove(QStringLiteral("upgradeStats"));
            else mObj.insert(QStringLiteral("upgradeStats"), cleanedStats);
        }
        mObj.insert(QStringLiteral("updatedAt"), now());
        manuals[i] = mObj;
        next.insert(QStringLiteral("manualProducts"), manuals);
        return save(next);
    }

    auto prods = allStoredProducts();
    int foundIdx = -1;
    for (int i = 0; i < prods.size(); ++i)
    {
        if (prods[i].toObject().value(QStringLiteral("id")).toString() == id)
        {
            foundIdx = i;
            break;
        }
    }
    if (foundIdx < 0)
    {
        m_error = tr("Product no longer exists.");
        return false;
    }

    QJsonObject custom = productCustomization(id);
    const auto updateString = [&](const QString &key) {
        if (fields.contains(key))
        {
            const QString val = fields.value(key).toString().trimmed();
            if (val.isEmpty())
            {
                custom.remove(key);
            }
            else
            {
                custom.insert(key, val);
            }
        }
    };
    updateString(QStringLiteral("customName"));
    updateString(QStringLiteral("customProductType"));
    updateString(QStringLiteral("customCurrency"));
    updateString(QStringLiteral("productUrl"));
    updateString(QStringLiteral("upgradeClassification"));

    if (fields.contains(QStringLiteral("customPrice")))
    {
        const double p = fields.value(QStringLiteral("customPrice")).toDouble(-1.0);
        if (std::isfinite(p) && p > 0.0)
        {
            custom.insert(QStringLiteral("customPrice"), std::round(p * 100.0) / 100.0);
        }
        else
        {
            custom.remove(QStringLiteral("customPrice"));
        }
    }
    if (fields.contains(QStringLiteral("upgradeStats")))
    {
        const QJsonObject rawStats = fields.value(QStringLiteral("upgradeStats")).toObject();
        QJsonObject cleanedStats;
        for (auto it = rawStats.begin(); it != rawStats.end(); ++it)
        {
            const QString k = it.key().trimmed();
            const int v = it.value().toInt(0);
            if (!k.isEmpty() && v != 0)
            {
                cleanedStats.insert(k, v);
            }
        }
        if (cleanedStats.isEmpty())
        {
            custom.remove(QStringLiteral("upgradeStats"));
        }
        else
        {
            custom.insert(QStringLiteral("upgradeStats"), cleanedStats);
        }
    }

    auto customById = next.value(QStringLiteral("productCustomizations")).toObject();
    auto customByKey = next.value(QStringLiteral("productCustomizationsByKey")).toObject();
    QJsonObject prodObj = prods[foundIdx].toObject();
    const QString fbKey = productFallbackKey(prodObj);

    const bool hasAnyCustomField = custom.contains(QStringLiteral("customName"))
        || custom.contains(QStringLiteral("customProductType"))
        || custom.contains(QStringLiteral("customPrice"))
        || custom.contains(QStringLiteral("customCurrency"))
        || custom.contains(QStringLiteral("productUrl"))
        || custom.contains(QStringLiteral("upgradeClassification"))
        || custom.contains(QStringLiteral("upgradeStats"));

    if (hasAnyCustomField)
    {
        custom.insert(QStringLiteral("updatedAt"), now());
        customById.insert(id, custom);
        if (!fbKey.isEmpty())
        {
            customByKey.insert(fbKey, custom);
        }
    }
    else
    {
        custom = QJsonObject{};
        customById.remove(id);
        if (!fbKey.isEmpty())
        {
            customByKey.remove(fbKey);
        }
    }

    applyCustomizationToProduct(prodObj, custom);
    prods[foundIdx] = prodObj;
    next.insert(QStringLiteral("products"), prods);
    next.insert(QStringLiteral("productCustomizations"), customById);
    next.insert(QStringLiteral("productCustomizationsByKey"), customByKey);
    return save(next);
}
QJsonObject ResearchStore::reference(const QString &id) const
{
    for (const auto &v : references()) if (v.toObject().value("id").toString() == id) return v.toObject();
    return {};
}
bool ResearchStore::replaceProducts(const QJsonArray &incoming, const QString &sourceDirectory)
{
    auto next = m_data;
    auto customById = next.value(QStringLiteral("productCustomizations")).toObject();
    auto customByKey = next.value(QStringLiteral("productCustomizationsByKey")).toObject();

    // Preserve any legacy customizations embedded directly on previous products too.
    for (const auto &v : allStoredProducts())
    {
        const QJsonObject oldProd = v.toObject();
        const QString oldId = oldProd.value(QStringLiteral("id")).toString();
        const QString fbKey = productFallbackKey(oldProd);
        if (!customById.contains(oldId)
            && (oldProd.contains(QStringLiteral("customName"))
                || oldProd.contains(QStringLiteral("customPrice"))
                || oldProd.contains(QStringLiteral("customProductType"))
                || oldProd.contains(QStringLiteral("productUrl"))
                || oldProd.contains(QStringLiteral("upgradeClassification"))
                || oldProd.contains(QStringLiteral("upgradeStats"))))
        {
            QJsonObject extracted;
            for (const QString &k : {QStringLiteral("customName"), QStringLiteral("customProductType"),
                                     QStringLiteral("customPrice"), QStringLiteral("customCurrency"),
                                     QStringLiteral("productUrl"), QStringLiteral("upgradeClassification"),
                                     QStringLiteral("upgradeStats")})
            {
                if (oldProd.contains(k))
                {
                    extracted.insert(k, oldProd.value(k));
                }
            }
            if (!extracted.isEmpty())
            {
                if (!oldId.isEmpty()) customById.insert(oldId, extracted);
                if (!fbKey.isEmpty()) customByKey.insert(fbKey, extracted);
            }
        }
    }

    QSet<QString> curatedIdSet;
    for (const auto &v : next.value(QStringLiteral("curatedProductIds")).toArray())
    {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) curatedIdSet.insert(s);
    }
    QSet<QString> curatedKeySet;
    for (const auto &v : next.value(QStringLiteral("curatedProductKeys")).toArray())
    {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) curatedKeySet.insert(s);
    }

    QJsonArray merged;
    for (const auto &v : allStoredProducts())
        if (v.toObject().value("sourceDirectory").toString() != sourceDirectory) merged.append(v);
    for (const auto &v : incoming)
    {
        QJsonObject prod = v.toObject();
        const QString pid = prod.value(QStringLiteral("id")).toString();
        const QString fbKey = productFallbackKey(prod);
        QJsonObject custom = customById.value(pid).toObject();
        if (custom.isEmpty() && !fbKey.isEmpty())
        {
            custom = customByKey.value(fbKey).toObject();
            if (!custom.isEmpty() && !pid.isEmpty())
            {
                customById.insert(pid, custom);
            }
        }
        if (!pid.isEmpty() && !fbKey.isEmpty() && curatedKeySet.contains(fbKey))
        {
            curatedIdSet.insert(pid);
        }
        applyCustomizationToProduct(prod, custom);
        merged.append(prod);
    }
    next.insert("products", merged);
    if (!curatedIdSet.isEmpty())
    {
        QStringList sortedIds = curatedIdSet.values();
        sortedIds.sort();
        next.insert(QStringLiteral("curatedProductIds"), QJsonArray::fromStringList(sortedIds));
    }
    if (!customById.isEmpty())
    {
        next.insert(QStringLiteral("productCustomizations"), customById);
    }
    if (!customByKey.isEmpty())
    {
        next.insert(QStringLiteral("productCustomizationsByKey"), customByKey);
    }
    next.insert("lastProductDirectory", sourceDirectory);
    return save(next);
}

QString ResearchStore::canonicalUrl(const QString &text)
{
    QUrl url(text.trimmed());
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty()
        || !url.userInfo().isEmpty()) return {};
    QString host = url.host().toLower();
    // Normalize regional/mobile subdomains (e.g. fr.pinterest.com, de.pinterest.com,
    // pinterest.fr, m.tiktok.com, m.youtube.com) so duplicate & rejected checks
    // match across locales and devices.
    static const QRegularExpression pinterestHostRe(
        QStringLiteral("^(?:[a-z0-9-]+\\.)?pinterest\\.[a-z.]+$"));
    if (pinterestHostRe.match(host).hasMatch())
    {
        host = QStringLiteral("www.pinterest.com");
    }
    else if (host == QLatin1String("tiktok.com") || host == QLatin1String("m.tiktok.com"))
    {
        host = QStringLiteral("www.tiktok.com");
    }
    else if (host == QLatin1String("instagram.com") || host == QLatin1String("m.instagram.com"))
    {
        host = QStringLiteral("www.instagram.com");
    }
    else if (host == QLatin1String("youtube.com") || host == QLatin1String("m.youtube.com"))
    {
        host = QStringLiteral("www.youtube.com");
    }
    url.setScheme(QStringLiteral("https"));
    url.setHost(host);
    url.setFragment({});
    QUrlQuery query(url);
    const auto items = query.queryItems();
    for (const auto &item : items)
        if (item.first.startsWith("utm_") || item.first == "igsh" || item.first == "_t" || item.first == "_r") query.removeAllQueryItems(item.first);
    url.setQuery(query);
    QString path = url.path();
    while (path.endsWith('/') && path.size() > 1) path.chop(1);
    url.setPath(path);
    return url.toString(QUrl::FullyEncoded);
}

QString ResearchStore::addReference(const QString &accountId, const QString &url, const QString &title, const QString &media)
{
    if (QUuid(accountId).isNull()) { m_error = tr("Choose an account first."); return {}; }
    const QString normalized = canonicalUrl(url);
    if (normalized.isEmpty() && media.isEmpty()) { m_error = tr("Enter a valid http(s) post URL or select a local image/video."); return {}; }
    if (!url.trimmed().isEmpty() && normalized.isEmpty()) { m_error = tr("The post URL is invalid."); return {}; }
    for (const auto &v : references())
    {
        const auto r = v.toObject();
        if (!normalized.isEmpty()
            && canonicalUrl(r.value("url").toString()) == normalized
            && r.value("accountId").toString() == accountId)
        { m_error.clear(); return r.value("id").toString(); }
    }
    const QString id = uuid();
    QString relative;
    if (!media.isEmpty())
    {
        const QString suffix = QFileInfo(media).suffix().toLower();
        if (!QStringList{"jpg", "jpeg", "png", "webp", "mp4", "mov", "webm"}.contains(suffix))
        { m_error = tr("Choose a JPG, PNG, WebP, MP4, MOV, or WebM file."); return {}; }
        relative = "media/" + id + "." + suffix;
        if (!m_dir.mkpath("media") || !QFile::copy(media, m_dir.filePath(relative)))
        { m_error = tr("Could not copy the reference media into the workspace."); return {}; }
    }
    const QString host = QUrl(normalized).host();
    const QString platform = (host == "tiktok.com" || host.endsWith(".tiktok.com")) ? "tiktok"
        : (host == "pin.it" || host == "pinterest.com" || host.endsWith(".pinterest.com")) ? "pinterest"
        : (host == "instagram.com" || host.endsWith(".instagram.com")) ? "instagram"
        : (host == "youtu.be" || host == "youtube.com" || host.endsWith(".youtube.com")) ? "youtube"
        : "other";
    QJsonObject record{{"id", id}, {"accountId", accountId}, {"url", normalized}, {"title", title.trimmed()},
                       {"platform", platform}, {"media", relative}, {"status", "pending"}, {"createdAt", now()},
                       {"history", QJsonArray{}}, {"assessments", QJsonArray{}}};
    auto next = m_data;
    auto refs = references();
    refs.append(record);
    next.insert("references", refs);
    if (!save(next)) { if (!relative.isEmpty()) QFile::remove(m_dir.filePath(relative)); return {}; }
    return id;
}

bool ResearchStore::updateReference(const QString &id, const QJsonObject &fields)
{
    auto next = m_data;
    auto refs = references();
    for (int i = 0; i < refs.size(); ++i)
    {
        auto r = refs[i].toObject();
        if (r.value("id").toString() != id) continue;
        if (fields.contains("productId") && !fields.value("productId").toString().isEmpty())
        {
            const QString restriction = productRestriction(product(fields.value("productId").toString()), profile(r.value("accountId").toString()));
            if (!restriction.isEmpty()) { m_error = restriction; return false; }
        }
        bool changed = false;
        for (const QString key : {"title", "notes", "productId", "platform", "stats", "usedProducts"})
        {
            if (fields.contains(key) && fields.value(key) != r.value(key))
            {
                r.insert(key, fields.value(key));
                changed = true;
            }
        }
        if (!changed) return true;
        r.insert("updatedAt", now());
        refs[i] = r;
        next.insert("references", refs);
        return save(next);
    }
    m_error = tr("Reference no longer exists."); return false;
}

bool ResearchStore::attachMedia(const QString &id, const QString &localMedia, bool resetStatus)
{
    if (reference(id).isEmpty()) { m_error = tr("Select a reference first."); return false; }
    const QString suffix = QFileInfo(localMedia).suffix().toLower();
    if (!QStringList{"jpg", "jpeg", "png", "webp", "mp4", "mov", "webm"}.contains(suffix))
    { m_error = tr("Choose a supported image or video."); return false; }
    const QString relative = "media/" + uuid() + "." + suffix;
    if (!m_dir.mkpath("media") || !QFile::copy(localMedia, m_dir.filePath(relative)))
    { m_error = tr("Could not copy reference media."); return false; }
    auto refs = references();
    for (int i = 0; i < refs.size(); ++i)
    {
        auto r = refs[i].toObject();
        if (r.value("id").toString() != id) continue;
        if (resetStatus)
        {
            auto history = r.value("history").toArray();
            history.append(QJsonObject{{"status", "pending"}, {"reason", "Reference media changed"},
                {"previousMedia", r.value("media")}, {"at", now()}, {"actor", "human"}});
            r.insert("history", history);
            r.insert("status", "pending");
        }
        r.insert("media", relative);
        r.insert("updatedAt", now());
        refs[i] = r;
        break;
    }
    auto next = m_data;
    next.insert("references", refs);
    if (save(next)) return true;
    QFile::remove(m_dir.filePath(relative));
    return false;
}

bool ResearchStore::removeReferences(const QStringList &ids)
{
    if (ids.isEmpty())
    {
        m_error = tr("Choose references to delete.");
        return false;
    }

    QSet<QString> targetIds(ids.cbegin(), ids.cend());
    QSet<QString> affectedAccounts;
    QSet<QString> remainingAccountIds;
    QSet<QString> removedMediaPaths;
    QSet<QString> retainedMediaPaths;

    QJsonArray remaining;
    int removedCount = 0;
    for (const auto &v : references())
    {
        const auto r = v.toObject();
        const QString id = r.value("id").toString();
        const QString acc = r.value("accountId").toString();
        const QString path = mediaPath(r);
        const QString origPath = originalMediaPath(r);
        if (targetIds.contains(id))
        {
            ++removedCount;
            if (!acc.isEmpty())
            {
                affectedAccounts.insert(acc);
            }
            if (!path.isEmpty())
            {
                removedMediaPaths.insert(path);
            }
            if (!origPath.isEmpty())
            {
                removedMediaPaths.insert(origPath);
            }
        }
        else
        {
            remaining.append(r);
            if (!acc.isEmpty())
            {
                remainingAccountIds.insert(acc);
            }
            if (!path.isEmpty())
            {
                retainedMediaPaths.insert(path);
            }
            if (!origPath.isEmpty())
            {
                retainedMediaPaths.insert(origPath);
            }
        }
    }

    if (removedCount == 0)
    {
        m_error = tr("Selected references no longer exist.");
        return false;
    }

    auto next = m_data;
    next.insert("references", remaining);

    // If all references for an account were deleted, clear its last spy banner too
    auto sessions = next.value("spySessions").toObject();
    bool sessionsChanged = false;
    for (const QString &acc : affectedAccounts)
    {
        if (!remainingAccountIds.contains(acc) && sessions.contains(acc))
        {
            sessions.remove(acc);
            sessionsChanged = true;
        }
    }
    if (sessionsChanged)
    {
        next.insert("spySessions", sessions);
    }

    if (!save(next))
    {
        return false;
    }

    for (const QString &path : removedMediaPaths)
    {
        if (!retainedMediaPaths.contains(path))
        {
            QFile::remove(path);
            QFile::remove(path + QStringLiteral(".preview.png"));
        }
    }
    return true;
}

bool ResearchStore::review(const QStringList &ids, const QString &status, const QString &reason)
{
    if (!QStringList{"pending", "approved", "rejected"}.contains(status) || ids.isEmpty())
    { m_error = tr("Choose references and a valid review decision."); return false; }
    for (const auto &id : ids)
        if (reference(id).isEmpty()) { m_error = tr("A selected reference no longer exists."); return false; }
    auto next = m_data;
    auto rejectedMap = next.value("rejectedUrls").toObject();
    auto refs = references();
    for (int i = 0; i < refs.size(); ++i)
    {
        auto r = refs[i].toObject();
        if (!ids.contains(r.value("id").toString())) continue;
        auto history = r.value("history").toArray();
        history.append(QJsonObject{{"status", status}, {"reason", reason.trimmed()}, {"at", now()}, {"actor", "human"}});
        r.insert("history", history);
        r.insert("status", status);
        if (status == QLatin1String("approved") && r.value("pickedBy").toString().isEmpty())
        {
            r.insert("pickedBy", QStringLiteral("human"));
        }
        r.insert("reviewReason", reason.trimmed());
        r.insert("reviewedAt", now());
        refs[i] = r;

        const QString acc = r.value("accountId").toString();
        const QString normUrl = canonicalUrl(r.value("url").toString());
        if (!acc.isEmpty() && !normUrl.isEmpty())
        {
            QStringList accRejected;
            for (const auto &v : rejectedMap.value(acc).toArray())
            {
                const QString u = canonicalUrl(v.toString());
                if (!u.isEmpty() && !accRejected.contains(u))
                {
                    accRejected << u;
                }
            }
            if (status == QLatin1String("rejected"))
            {
                if (!accRejected.contains(normUrl))
                {
                    accRejected << normUrl;
                }
            }
            else
            {
                accRejected.removeAll(normUrl);
            }
            QJsonArray updatedArr;
            for (const QString &u : accRejected)
            {
                updatedArr.append(u);
            }
            rejectedMap.insert(acc, updatedArr);
        }
    }
    next.insert("references", refs);
    next.insert("rejectedUrls", rejectedMap);
    return save(next);
}

bool ResearchStore::aiApproveReference(const QString &id, const QJsonObject &aiPickerMeta, const QString &reason)
{
    if (m_readOnly || id.isEmpty())
    {
        return false;
    }
    auto next = m_data;
    auto refs = references();
    for (int i = 0; i < refs.size(); ++i)
    {
        auto r = refs[i].toObject();
        if (r.value("id").toString() != id)
        {
            continue;
        }
        const QString curStatus = r.value("status").toString();
        if (curStatus == QLatin1String("approved")
            || curStatus == QLatin1String("rejected")
            || curStatus == QLatin1String("auto_discarded"))
        {
            return false;
        }
        const QString ts = now();
        auto history = r.value("history").toArray();
        history.append(QJsonObject{
            {"status", QStringLiteral("ai_approved")},
            {"reason", reason.trimmed()},
            {"at", ts},
            {"actor", QStringLiteral("ai_picker")}
        });
        r.insert("history", history);
        r.insert("status", QStringLiteral("ai_approved"));
        r.insert("pickedBy", QStringLiteral("ai"));
        r.insert("aiPicker", aiPickerMeta);
        r.insert("reviewReason", reason.trimmed());
        r.insert("reviewedAt", ts);
        r.insert("updatedAt", ts);
        refs[i] = r;
        next.insert("references", refs);
        return save(next);
    }
    m_error = tr("Reference no longer exists.");
    return false;
}

bool ResearchStore::attachPostProcessedMedia(const QString &id, const QString &localMedia, const QString &instruction)
{
    if (m_readOnly || reference(id).isEmpty())
    {
        m_error = tr("Reference no longer exists.");
        return false;
    }
    const QString suffix = QFileInfo(localMedia).suffix().toLower();
    if (!QStringList{"jpg", "jpeg", "png", "webp"}.contains(suffix))
    {
        m_error = tr("Post-processed media must be an image.");
        return false;
    }
    const QString relative = QStringLiteral("media/") + uuid() + QLatin1Char('.') + suffix;
    if (!m_dir.mkpath(QStringLiteral("media")) || !QFile::copy(localMedia, m_dir.filePath(relative)))
    {
        m_error = tr("Could not copy post-processed media into the workspace.");
        return false;
    }
    auto refs = references();
    for (int i = 0; i < refs.size(); ++i)
    {
        auto r = refs[i].toObject();
        if (r.value("id").toString() != id)
        {
            continue;
        }
        const QString curMedia = r.value("media").toString();
        const QString curSuffix = QFileInfo(curMedia).suffix().toLower();
        const bool curIsVideo = QStringList{"mp4", "mov", "webm"}.contains(curSuffix);
        if (r.value("originalMedia").toString().isEmpty() && !curMedia.isEmpty())
        {
            r.insert("originalMedia", curMedia);
        }
        if (curIsVideo)
        {
            // Keep the video as primary media so motion frames remain extractable,
            // while storing the post-processed keyframe & instruction for starting-frame generation!
            r.insert("postProcessedFrameMedia", relative);
        }
        else
        {
            r.insert("media", relative);
        }
        auto aiMeta = r.value("aiPicker").toObject();
        aiMeta.insert("postProcessed", true);
        if (!instruction.trimmed().isEmpty())
        {
            aiMeta.insert("postProcessInstruction", instruction.trimmed());
        }
        r.insert("aiPicker", aiMeta);
        const QString ts = now();
        auto history = r.value("history").toArray();
        history.append(QJsonObject{
            {"status", r.value("status").toString()},
            {"reason", tr("AI post-processed source image: %1").arg(instruction.trimmed())},
            {"at", ts},
            {"actor", QStringLiteral("ai_picker")}
        });
        r.insert("history", history);
        r.insert("updatedAt", ts);
        refs[i] = r;
        break;
    }
    auto next = m_data;
    next.insert("references", refs);
    if (save(next))
    {
        return true;
    }
    QFile::remove(m_dir.filePath(relative));
    return false;
}

bool ResearchStore::recordAiSkippedUrls(const QString &accountId, const QStringList &urls)
{
    if (m_readOnly || QUuid(accountId).isNull() || urls.isEmpty())
    {
        return false;
    }
    auto next = m_data;
    auto skippedMap = next.value("aiSkippedUrls").toObject();
    QStringList existing;
    for (const auto &v : skippedMap.value(accountId).toArray())
    {
        const QString u = canonicalUrl(v.toString());
        if (!u.isEmpty() && !existing.contains(u))
        {
            existing << u;
        }
    }
    bool addedAny = false;
    for (const QString &raw : urls)
    {
        const QString norm = canonicalUrl(raw);
        if (!norm.isEmpty() && !existing.contains(norm))
        {
            existing << norm;
            addedAny = true;
        }
    }
    if (!addedAny)
    {
        return true;
    }
    // Cap history to most recent 2,000 skipped URLs per account so research.json stays lean
    while (existing.size() > 2000)
    {
        existing.removeFirst();
    }
    skippedMap.insert(accountId, QJsonArray::fromStringList(existing));
    next.insert("aiSkippedUrls", skippedMap);
    return save(next);
}

int ResearchStore::autoDiscardReferences(const QHash<QString, QString> &reasonsByRefId)
{
    if (m_readOnly || reasonsByRefId.isEmpty())
    {
        return 0;
    }
    auto next = m_data;
    auto refs = references();
    int discardedCount = 0;
    for (int i = 0; i < refs.size(); ++i)
    {
        auto r = refs[i].toObject();
        const QString id = r.value("id").toString();
        if (!reasonsByRefId.contains(id))
        {
            continue;
        }
        const QString curStatus = r.value("status").toString();
        // Never overwrite human rejection ("rejected") and keep already auto-discarded items idempotent
        if (curStatus == QLatin1String("rejected") || curStatus == QLatin1String("auto_discarded"))
        {
            continue;
        }
        const QString reason = reasonsByRefId.value(id).trimmed();
        const QString ts = now();
        auto history = r.value("history").toArray();
        history.append(QJsonObject{
            {"status", QStringLiteral("auto_discarded")},
            {"reason", reason},
            {"at", ts},
            {"actor", QStringLiteral("auto_stats")}
        });
        r.insert("history", history);
        r.insert("status", QStringLiteral("auto_discarded"));
        r.insert("reviewReason", reason);
        r.insert("autoDiscardedAt", ts);
        r.insert("updatedAt", ts);
        refs[i] = r;
        ++discardedCount;
    }
    if (discardedCount == 0)
    {
        return 0;
    }
    next.insert("references", refs);
    return save(next) ? discardedCount : 0;
}

bool ResearchStore::reloadIfChangedOnDisk()
{
    if (m_readOnly)
    {
        return false;
    }
    QFile file(m_dir.filePath("research.json"));
    if (!file.exists())
    {
        return false;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const QByteArray bytes = file.readAll();
    const QByteArray diskRev = digest(bytes);
    if (diskRev == m_revision)
    {
        return false;
    }
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseErr);
    const QJsonObject obj = doc.object();
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()
        || obj.value("schemaVersion").toInt() != 1
        || !obj.value("profiles").isObject()
        || !obj.value("products").isArray()
        || !obj.value("references").isArray())
    {
        return false;
    }
    m_data = obj;
    m_revision = diskRev;
    loadWorkspaceScope();
    emit changed();
    return true;
}

bool ResearchStore::isRejectedUrl(const QString &accountId, const QString &url) const
{
    const QString norm = canonicalUrl(url);
    if (accountId.isEmpty() || norm.isEmpty())
    {
        return false;
    }
    for (const auto &v : m_data.value("rejectedUrls").toObject().value(accountId).toArray())
    {
        if (canonicalUrl(v.toString()) == norm)
        {
            return true;
        }
    }
    for (const auto &v : references())
    {
        const auto r = v.toObject();
        const QString st = r.value("status").toString();
        if (r.value("accountId").toString() == accountId
            && (st == QLatin1String("rejected") || st == QLatin1String("auto_discarded"))
            && canonicalUrl(r.value("url").toString()) == norm)
        {
            return true;
        }
    }
    return false;
}

QStringList ResearchStore::excludedSpyUrls(const QString &accountId) const
{
    QSet<QString> seen;
    if (accountId.isEmpty())
    {
        return {};
    }
    for (const auto &v : m_data.value("rejectedUrls").toObject().value(accountId).toArray())
    {
        const QString u = canonicalUrl(v.toString());
        if (!u.isEmpty())
        {
            seen.insert(u);
        }
    }
    for (const auto &v : m_data.value("aiSkippedUrls").toObject().value(accountId).toArray())
    {
        const QString u = canonicalUrl(v.toString());
        if (!u.isEmpty())
        {
            seen.insert(u);
        }
    }
    for (const auto &v : references())
    {
        const auto r = v.toObject();
        if (r.value("accountId").toString() == accountId)
        {
            const QString u = canonicalUrl(r.value("url").toString());
            if (!u.isEmpty())
            {
                seen.insert(u);
            }
        }
    }
    return seen.values();
}

QJsonObject ResearchStore::spyContextPayload(const QString &accountId, const QString &platformId) const
{
    QSet<QString> savedSet;
    QSet<QString> rejectedSet;
    if (!accountId.isEmpty())
    {
        for (const auto &v : m_data.value("rejectedUrls").toObject().value(accountId).toArray())
        {
            const QString u = canonicalUrl(v.toString());
            if (!u.isEmpty())
            {
                rejectedSet.insert(u);
            }
        }
        for (const auto &v : m_data.value("aiSkippedUrls").toObject().value(accountId).toArray())
        {
            const QString u = canonicalUrl(v.toString());
            if (!u.isEmpty())
            {
                rejectedSet.insert(u);
            }
        }
        for (const auto &v : references())
        {
            const auto r = v.toObject();
            if (r.value("accountId").toString() != accountId)
            {
                continue;
            }
            const QString u = canonicalUrl(r.value("url").toString());
            if (u.isEmpty())
            {
                continue;
            }
            const QString st = r.value("status").toString();
            if (st == QLatin1String("rejected") || st == QLatin1String("auto_discarded"))
            {
                rejectedSet.insert(u);
            }
            else
            {
                savedSet.insert(u);
            }
        }
    }
    for (const QString &rj : rejectedSet)
    {
        savedSet.remove(rj);
    }
    QSet<QString> excludedSet = savedSet;
    excludedSet.unite(rejectedSet);

    QStringList favHandles;
    QStringList favUrls;
    for (const auto &v : influencers(accountId, platformId))
    {
        const auto inf = v.toObject();
        const QString h = inf.value("handle").toString().trimmed();
        const QString u = inf.value("url").toString().trimmed();
        if (!h.isEmpty() && !favHandles.contains(h, Qt::CaseInsensitive))
        {
            favHandles << h;
        }
        if (!u.isEmpty() && !favUrls.contains(u))
        {
            favUrls << u;
        }
    }

    return QJsonObject{
        {QStringLiteral("saved"), QJsonArray::fromStringList(savedSet.values())},
        {QStringLiteral("rejected"), QJsonArray::fromStringList(rejectedSet.values())},
        {QStringLiteral("excluded"), QJsonArray::fromStringList(excludedSet.values())},
        {QStringLiteral("favorite_handles"), QJsonArray::fromStringList(favHandles)},
        {QStringLiteral("favorite_urls"), QJsonArray::fromStringList(favUrls)}
    };
}

QString ResearchStore::normalizeInfluencerHandle(const QString &handleOrUrl, const QString &platformId)
{
    QString raw = handleOrUrl.trimmed();
    if (raw.isEmpty())
    {
        return {};
    }
    if (!raw.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        && !raw.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)
        && !raw.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)
        && raw.contains(QLatin1Char('/'))
        && (raw.contains(QLatin1String("tiktok."), Qt::CaseInsensitive)
            || raw.contains(QLatin1String("pinterest."), Qt::CaseInsensitive)
            || raw.contains(QLatin1String("instagram."), Qt::CaseInsensitive)
            || raw.contains(QLatin1String("youtube."), Qt::CaseInsensitive)))
    {
        raw = QStringLiteral("https://") + raw;
    }

    if (raw.startsWith(QLatin1String("file://"), Qt::CaseInsensitive))
    {
        const QUrl fileUrl(raw);
        const QString base = QFileInfo(fileUrl.path()).completeBaseName().trimmed();
        return base.isEmpty() ? QString{} : (QStringLiteral("@") + base);
    }

    if (raw.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || raw.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
    {
        const QUrl url(raw);
        const QString host = url.host().toLower();
        const QStringList segs = url.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (segs.isEmpty())
        {
            return {};
        }
        const QString seg0 = segs.first().trimmed();
        if (host.contains(QLatin1String("tiktok.")) || platformId == QLatin1String("tiktok"))
        {
            if (seg0.startsWith(QLatin1Char('@')) && seg0.size() > 1)
            {
                return seg0;
            }
            return {};
        }
        if (host.contains(QLatin1String("pinterest.")) || platformId == QLatin1String("pinterest"))
        {
            static const QSet<QString> kReserved{
                QStringLiteral("pin"), QStringLiteral("search"), QStringLiteral("ideas"),
                QStringLiteral("today"), QStringLiteral("explore"), QStringLiteral("login"),
                QStringLiteral("settings"), QStringLiteral("business"), QStringLiteral("_")
            };
            QString clean = seg0;
            if (clean.startsWith(QLatin1Char('@'))) clean.remove(0, 1);
            if (!clean.isEmpty() && !kReserved.contains(clean.toLower()))
            {
                return QStringLiteral("@") + clean;
            }
            return {};
        }
        if (host.contains(QLatin1String("instagram.")) || platformId == QLatin1String("instagram"))
        {
            static const QSet<QString> kReserved{
                QStringLiteral("p"), QStringLiteral("reel"), QStringLiteral("reels"),
                QStringLiteral("explore"), QStringLiteral("stories"), QStringLiteral("accounts"),
                QStringLiteral("direct"), QStringLiteral("tv")
            };
            QString clean = seg0;
            if (clean.startsWith(QLatin1Char('@'))) clean.remove(0, 1);
            if (!clean.isEmpty() && !kReserved.contains(clean.toLower()))
            {
                return QStringLiteral("@") + clean;
            }
            return {};
        }
        if (host.contains(QLatin1String("youtube.")) || platformId == QLatin1String("youtube"))
        {
            if (seg0.startsWith(QLatin1Char('@')) && seg0.size() > 1)
            {
                return seg0;
            }
            if ((seg0 == QLatin1String("c") || seg0 == QLatin1String("user") || seg0 == QLatin1String("channel"))
                && segs.size() >= 2 && !segs.at(1).trimmed().isEmpty())
            {
                return QStringLiteral("@") + segs.at(1).trimmed();
            }
            return {};
        }
        QString fallback = seg0;
        if (fallback.startsWith(QLatin1Char('@'))) fallback.remove(0, 1);
        return fallback.isEmpty() ? QString{} : (QStringLiteral("@") + fallback);
    }

    while (raw.startsWith(QLatin1Char('@')) || raw.startsWith(QLatin1Char('/')))
    {
        raw.remove(0, 1);
    }
    while (raw.endsWith(QLatin1Char('/')))
    {
        raw.chop(1);
    }
    raw = raw.trimmed();
    static const QRegularExpression kValidHandleRe(QStringLiteral("^[A-Za-z0-9._-]{1,80}$"));
    if (!kValidHandleRe.match(raw).hasMatch())
    {
        return {};
    }
    return QStringLiteral("@") + raw;
}

QString ResearchStore::buildInfluencerUrl(const QString &platformId, const QString &handleOrUrl)
{
    QString raw = handleOrUrl.trimmed();
    if (raw.isEmpty())
    {
        return {};
    }
    if (raw.startsWith(QLatin1String("file://"), Qt::CaseInsensitive))
    {
        return raw;
    }
    if (!raw.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        && !raw.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)
        && raw.contains(QLatin1Char('/'))
        && (raw.contains(QLatin1String("tiktok."), Qt::CaseInsensitive)
            || raw.contains(QLatin1String("pinterest."), Qt::CaseInsensitive)
            || raw.contains(QLatin1String("instagram."), Qt::CaseInsensitive)
            || raw.contains(QLatin1String("youtube."), Qt::CaseInsensitive)))
    {
        raw = QStringLiteral("https://") + raw;
    }

    if (raw.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || raw.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
    {
        const QString norm = canonicalUrl(raw);
        if (norm.isEmpty())
        {
            return {};
        }
        QUrl u(norm);
        const QString host = u.host().toLower();
        const QStringList segs = u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (host.contains(QLatin1String("tiktok.")) && segs.size() >= 2 && segs.first().startsWith(QLatin1Char('@'))
            && (segs.at(1) == QLatin1String("video") || segs.at(1) == QLatin1String("photo")))
        {
            return QStringLiteral("https://www.tiktok.com/") + segs.first();
        }
        return norm;
    }

    const QString handle = normalizeInfluencerHandle(raw, platformId);
    if (handle.isEmpty())
    {
        return {};
    }
    const QString bare = handle.mid(1);
    const QString plat = platformId.trimmed().toLower();
    if (plat == QLatin1String("tiktok"))
    {
        return QStringLiteral("https://www.tiktok.com/@") + bare;
    }
    if (plat == QLatin1String("pinterest"))
    {
        return QStringLiteral("https://www.pinterest.com/") + bare;
    }
    if (plat == QLatin1String("instagram"))
    {
        return QStringLiteral("https://www.instagram.com/") + bare;
    }
    if (plat == QLatin1String("youtube"))
    {
        return QStringLiteral("https://www.youtube.com/@") + bare + QStringLiteral("/shorts");
    }
    return {};
}

QJsonArray ResearchStore::influencers(const QString &accountId, const QString &platformId) const
{
    const QString plat = platformId.trimmed().toLower();
    QList<QJsonObject> items;
    for (const auto &v : m_data.value("influencers").toArray())
    {
        const auto obj = v.toObject();
        if (!accountId.isEmpty() && obj.value("accountId").toString() != accountId)
        {
            continue;
        }
        if (!plat.isEmpty() && obj.value("platform").toString().toLower() != plat)
        {
            continue;
        }
        items.append(obj);
    }

    const auto effectiveLastSeen = [](const QJsonObject &o) {
        const QString c = o.value("lastCheckedAt").toString();
        const QString p = o.value("lastPickedAt").toString();
        return (c >= p) ? c : p;
    };

    std::stable_sort(items.begin(), items.end(), [&](const QJsonObject &a, const QJsonObject &b) {
        const QString sa = effectiveLastSeen(a);
        const QString sb = effectiveLastSeen(b);
        const bool aNever = sa.isEmpty();
        const bool bNever = sb.isEmpty();
        if (aNever != bNever)
        {
            return aNever; // Never checked/picked appears first!
        }
        if (sa != sb)
        {
            return sa < sb; // Oldest checked/picked date first!
        }
        return a.value("handle").toString().compare(b.value("handle").toString(), Qt::CaseInsensitive) < 0;
    });

    QJsonArray out;
    for (const auto &obj : items)
    {
        out.append(obj);
    }
    return out;
}

QJsonObject ResearchStore::influencer(const QString &id) const
{
    for (const auto &v : m_data.value("influencers").toArray())
    {
        if (v.toObject().value("id").toString() == id)
        {
            return v.toObject();
        }
    }
    return {};
}

QString ResearchStore::addInfluencer(const QString &accountId, const QString &platformId,
                                     const QString &handleOrUrl, const QString &notes)
{
    if (QUuid(accountId).isNull())
    {
        m_error = tr("Choose an account first.");
        return {};
    }
    const QString plat = platformId.trimmed().toLower();
    if (!QStringList{"pinterest", "tiktok", "instagram", "youtube"}.contains(plat))
    {
        m_error = tr("Choose a supported social platform.");
        return {};
    }
    const QString url = buildInfluencerUrl(plat, handleOrUrl);
    QString handle = normalizeInfluencerHandle(handleOrUrl, plat);
    if (handle.isEmpty() && !url.isEmpty())
    {
        handle = normalizeInfluencerHandle(url, plat);
    }
    if (url.isEmpty())
    {
        m_error = tr("Enter a valid @handle or influencer profile URL.");
        return {};
    }
    if (handle.isEmpty())
    {
        handle = url;
    }

    auto list = m_data.value("influencers").toArray();
    for (int i = 0; i < list.size(); ++i)
    {
        auto existing = list[i].toObject();
        if (existing.value("accountId").toString() != accountId
            || existing.value("platform").toString().toLower() != plat)
        {
            continue;
        }
        const bool sameUrl = existing.value("url").toString().compare(url, Qt::CaseInsensitive) == 0;
        const bool sameHandle = !handle.startsWith(QLatin1String("http"))
            && existing.value("handle").toString().compare(handle, Qt::CaseInsensitive) == 0;
        if (sameUrl || sameHandle)
        {
            const QString existingId = existing.value("id").toString();
            if (!notes.trimmed().isEmpty() && existing.value("notes").toString() != notes.trimmed())
            {
                existing.insert("notes", notes.trimmed());
                existing.insert("updatedAt", now());
                list[i] = existing;
                auto next = m_data;
                next.insert("influencers", list);
                if (!save(next))
                {
                    return {};
                }
            }
            m_error.clear();
            return existingId;
        }
    }

    const QString id = uuid();
    QJsonObject record{
        {QStringLiteral("id"), id},
        {QStringLiteral("accountId"), accountId},
        {QStringLiteral("platform"), plat},
        {QStringLiteral("handle"), handle},
        {QStringLiteral("url"), url},
        {QStringLiteral("notes"), notes.trimmed()},
        {QStringLiteral("createdAt"), now()},
        {QStringLiteral("lastCheckedAt"), QString{}},
        {QStringLiteral("lastPickedAt"), QString{}},
        {QStringLiteral("pickedCount"), 0}
    };
    list.append(record);
    auto next = m_data;
    next.insert("influencers", list);
    return save(next) ? id : QString{};
}

bool ResearchStore::removeInfluencer(const QString &id)
{
    if (id.isEmpty())
    {
        m_error = tr("Select an influencer to remove.");
        return false;
    }
    QJsonArray remaining;
    bool removed = false;
    for (const auto &v : m_data.value("influencers").toArray())
    {
        const auto obj = v.toObject();
        if (obj.value("id").toString() == id)
        {
            removed = true;
        }
        else
        {
            remaining.append(obj);
        }
    }
    if (!removed)
    {
        m_error = tr("Influencer no longer exists.");
        return false;
    }
    auto next = m_data;
    next.insert("influencers", remaining);
    return save(next);
}

bool ResearchStore::recordInfluencerActivity(const QString &id, bool checked, bool picked,
                                             int newlyPickedCount, const QString &timestampOverride)
{
    if (id.isEmpty() || (!checked && !picked && newlyPickedCount <= 0))
    {
        return false;
    }
    const QString ts = timestampOverride.trimmed().isEmpty() ? now() : timestampOverride.trimmed();
    auto list = m_data.value("influencers").toArray();
    for (int i = 0; i < list.size(); ++i)
    {
        auto obj = list[i].toObject();
        if (obj.value("id").toString() != id)
        {
            continue;
        }
        if (checked)
        {
            obj.insert("lastCheckedAt", ts);
        }
        if (picked)
        {
            obj.insert("lastPickedAt", ts);
        }
        if (newlyPickedCount > 0)
        {
            obj.insert("pickedCount", obj.value("pickedCount").toInt(0) + newlyPickedCount);
        }
        obj.insert("updatedAt", ts);
        list[i] = obj;
        auto next = m_data;
        next.insert("influencers", list);
        return save(next);
    }
    m_error = tr("Influencer no longer exists.");
    return false;
}

int ResearchStore::recordInfluencerPickByAuthorOrUrl(const QString &accountId, const QString &platformId,
                                                     const QString &authorHandle, const QString &postOrProfileUrl,
                                                     bool checked, const QString &timestampOverride)
{
    if (accountId.isEmpty())
    {
        return 0;
    }
    const QString plat = platformId.trimmed().toLower();
    QString normHandle = normalizeInfluencerHandle(authorHandle, plat);
    if (normHandle.isEmpty() && !postOrProfileUrl.isEmpty())
    {
        normHandle = normalizeInfluencerHandle(postOrProfileUrl, plat);
    }
    const QString normUrl = postOrProfileUrl.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)
        ? postOrProfileUrl.trimmed()
        : canonicalUrl(postOrProfileUrl);

    if (normHandle.isEmpty() && normUrl.isEmpty())
    {
        return 0;
    }

    const QString ts = timestampOverride.trimmed().isEmpty() ? now() : timestampOverride.trimmed();
    auto list = m_data.value("influencers").toArray();
    int matched = 0;
    for (int i = 0; i < list.size(); ++i)
    {
        auto obj = list[i].toObject();
        if (obj.value("accountId").toString() != accountId)
        {
            continue;
        }
        if (!plat.isEmpty() && obj.value("platform").toString().toLower() != plat)
        {
            continue;
        }
        const QString infHandle = obj.value("handle").toString().trimmed();
        const QString infUrl = obj.value("url").toString().trimmed();
        const bool handleMatch = !normHandle.isEmpty()
            && !infHandle.isEmpty()
            && infHandle.compare(normHandle, Qt::CaseInsensitive) == 0;
        const bool urlMatch = !normUrl.isEmpty()
            && !infUrl.isEmpty()
            && (normUrl.compare(infUrl, Qt::CaseInsensitive) == 0
                || normUrl.startsWith(infUrl + QLatin1Char('/'), Qt::CaseInsensitive));
        if (!handleMatch && !urlMatch)
        {
            continue;
        }
        if (checked)
        {
            obj.insert("lastCheckedAt", ts);
        }
        obj.insert("lastPickedAt", ts);
        obj.insert("pickedCount", obj.value("pickedCount").toInt(0) + 1);
        obj.insert("updatedAt", ts);
        list[i] = obj;
        ++matched;
    }
    if (matched > 0)
    {
        auto next = m_data;
        next.insert("influencers", list);
        if (!save(next))
        {
            return 0;
        }
    }
    return matched;
}

bool ResearchStore::recordAssessment(const QString &id, const QJsonObject &assessment)
{
    auto refs = references();
    for (int i = 0; i < refs.size(); ++i)
    {
        auto r = refs[i].toObject();
        if (r.value("id").toString() != id) continue;
        auto history = r.value("assessments").toArray();
        auto result = assessment;
        result.insert("at", now());
        history.append(result);
        r.insert("assessments", history);
        refs[i] = r;
        auto next = m_data;
        next.insert("references", refs);
        return save(next);
    }
    m_error = tr("Reference no longer exists."); return false;
}

bool ResearchStore::recordSpySession(const QString &accountId, const QJsonObject &session)
{
    if (QUuid(accountId).isNull())
    {
        m_error = tr("Choose an account first.");
        return false;
    }
    auto next = m_data;
    auto sessions = next.value("spySessions").toObject();
    auto entry = session;
    entry.insert("at", now());
    sessions.insert(accountId, entry);
    next.insert("spySessions", sessions);
    return save(next);
}

QJsonObject ResearchStore::lastSpySession(const QString &accountId) const
{
    return m_data.value("spySessions").toObject().value(accountId).toObject();
}

QString ResearchStore::mediaPath(const QJsonObject &r) const
{
    const QString relative = r.value("media").toString();
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || QDir::cleanPath(relative).startsWith("..")) return {};
    return m_dir.filePath(relative);
}

QString ResearchStore::originalMediaPath(const QJsonObject &r) const
{
    const QString relative = r.value("originalMedia").toString();
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || QDir::cleanPath(relative).startsWith("..")) return {};
    return m_dir.filePath(relative);
}

QString ResearchStore::productRestriction(const QJsonObject &product, const QJsonObject &profile)
{
    if (product.isEmpty()) return tr("Product is no longer available in the imported catalog.");
    if (product.value(QStringLiteral("isManual")).toBool(false)) return {};
    if (!includes(profile.value("brands").toArray(), product.value("brand").toString())) return tr("Brand is not allowed for this account.");
    for (const auto &category : product.value("categories").toArray())
        if (includes(profile.value("categories").toArray(), category.toString())) return {};
    return tr("Category is not allowed for this account.");
}

QString ResearchStore::productDisplayName(const QJsonObject &product)
{
    const QString custom = product.value(QStringLiteral("customName")).toString().trimmed();
    if (!custom.isEmpty())
    {
        return custom;
    }
    return product.value(QStringLiteral("title")).toString().trimmed();
}

QString ResearchStore::productEffectiveType(const QJsonObject &product)
{
    const QString custom = product.value(QStringLiteral("customProductType")).toString().trimmed();
    if (!custom.isEmpty())
    {
        return custom;
    }
    const QString combined = (product.value(QStringLiteral("title")).toString()
                              + QLatin1Char(' ')
                              + product.value(QStringLiteral("category")).toString()).toLower();
    if (combined.contains(QLatin1String("thigh")) || combined.contains(QLatin1String("over-the-knee"))
        || combined.contains(QLatin1String("boot")) || combined.contains(QLatin1String("stiefel")))
    {
        return QStringLiteral("Boots");
    }
    if (combined.contains(QLatin1String("sandal")) || combined.contains(QLatin1String("mule")))
    {
        return QStringLiteral("Sandals");
    }
    if (combined.contains(QLatin1String("pump")) || combined.contains(QLatin1String("stiletto"))
        || combined.contains(QLatin1String("heel")) || combined.contains(QLatin1String("slingback"))
        || combined.contains(QLatin1String("platform")))
    {
        return QStringLiteral("Heels");
    }
    const QString cat = product.value(QStringLiteral("category")).toString().trimmed();
    return cat.isEmpty() ? QStringLiteral("Heels") : cat;
}

double ResearchStore::productEffectivePrice(const QJsonObject &product, QString *outCurrency)
{
    const double customPrice = product.value(QStringLiteral("customPrice")).toDouble(-1.0);
    if (std::isfinite(customPrice) && customPrice > 0.0)
    {
        if (outCurrency)
        {
            const QString c = product.value(QStringLiteral("customCurrency")).toString().trimmed().toUpper();
            const QString fallback = product.value(QStringLiteral("currency")).toString().trimmed().toUpper();
            *outCurrency = !c.isEmpty() ? c : (!fallback.isEmpty() ? fallback : QStringLiteral("EUR"));
        }
        return customPrice;
    }
    const double importedPrice = product.value(QStringLiteral("price")).toDouble(-1.0);
    if (std::isfinite(importedPrice) && importedPrice > 0.0)
    {
        if (outCurrency)
        {
            const QString c = product.value(QStringLiteral("customCurrency")).toString().trimmed().toUpper();
            const QString importedCur = product.value(QStringLiteral("currency")).toString().trimmed().toUpper();
            *outCurrency = !c.isEmpty() ? c : (!importedCur.isEmpty() ? importedCur : QStringLiteral("EUR"));
        }
        return importedPrice;
    }
    if (outCurrency)
    {
        outCurrency->clear();
    }
    return -1.0;
}

QString ResearchStore::productFormattedPrice(const QJsonObject &product)
{
    QString currency;
    const double price = productEffectivePrice(product, &currency);
    if (!std::isfinite(price) || price <= 0.0)
    {
        return {};
    }
    const bool isWhole = std::abs(price - std::round(price)) < 0.005;
    const QString numStr = isWhole ? QString::number(qRound(price)) : QString::number(price, 'f', 2);
    if (currency == QLatin1String("EUR"))
    {
        return numStr + QStringLiteral(" €");
    }
    if (currency == QLatin1String("USD"))
    {
        return QStringLiteral("$") + numStr;
    }
    if (currency == QLatin1String("GBP"))
    {
        return QStringLiteral("£") + numStr;
    }
    if (currency == QLatin1String("CAD"))
    {
        return QStringLiteral("CA$") + numStr;
    }
    return currency.isEmpty() ? numStr : (numStr + QLatin1Char(' ') + currency);
}

QString ResearchStore::regionForMarketplace(const QString &marketplaceId)
{
    const QString mp = marketplaceId.trimmed().toUpper();
    if (mp.isEmpty())
    {
        return {};
    }
    static const QHash<QString, QString> kMap{
        // Europe
        {QStringLiteral("A13V1IB3VIYZZH"), QStringLiteral("Europe")}, // FR
        {QStringLiteral("A1PA6795UKMFR9"), QStringLiteral("Europe")}, // DE
        {QStringLiteral("APJ6JRA9NG5V4"),  QStringLiteral("Europe")}, // IT
        {QStringLiteral("A1RKKUPIHCS9HS"), QStringLiteral("Europe")}, // ES
        {QStringLiteral("A1F83G8C2ARO7P"), QStringLiteral("Europe")}, // UK
        {QStringLiteral("A1805IZSGTT6HS"), QStringLiteral("Europe")}, // NL
        {QStringLiteral("AMEN7PMS3EDWL"),  QStringLiteral("Europe")}, // BE
        {QStringLiteral("A2NODRKZP88ZB9"), QStringLiteral("Europe")}, // SE
        {QStringLiteral("A1C3SOZRARQ6R3"), QStringLiteral("Europe")}, // PL
        {QStringLiteral("A28R8C7NBKEWEA"), QStringLiteral("Europe")}, // IE
        {QStringLiteral("A33AVAJ2PDY3EV"), QStringLiteral("Europe")}, // TR
        // Americas
        {QStringLiteral("ATVPDKIKX0DER"),  QStringLiteral("Americas")}, // US
        {QStringLiteral("A2EUQ1WTGCTBG2"), QStringLiteral("Americas")}, // CA
        {QStringLiteral("A1AM78C64UM0Y8"), QStringLiteral("Americas")}, // MX
        {QStringLiteral("A2Q3Y263D00KWC"), QStringLiteral("Americas")}, // BR
        // Middle East
        {QStringLiteral("A2VIGQ35RCS4UG"), QStringLiteral("Middle East")}, // AE
        {QStringLiteral("A17E79C6D8DWNP"), QStringLiteral("Middle East")}, // SA
        {QStringLiteral("ARBP9OOSHTCHU"),  QStringLiteral("Middle East")}, // EG
        // Asia
        {QStringLiteral("A1VC38T7YXB528"), QStringLiteral("Asia")}, // JP
        {QStringLiteral("A39IBJ37TRP1C6"), QStringLiteral("Asia")}, // AU
        {QStringLiteral("A19VAU5U5O7RUS"), QStringLiteral("Asia")}, // SG
        {QStringLiteral("A21TJRUUN4KGV"),  QStringLiteral("Asia")}, // IN
    };
    return kMap.value(mp);
}

QStringList ResearchStore::allProductRegions()
{
    return {
        QStringLiteral("Europe"),
        QStringLiteral("Middle East"),
        QStringLiteral("Americas"),
        QStringLiteral("Asia")
    };
}
