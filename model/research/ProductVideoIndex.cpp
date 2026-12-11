#include "ProductVideoIndex.h"
#include "ResearchStore.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>

const QString ProductVideoIndex::PRODUCT_METADATA_FILENAME = QStringLiteral("product.json");
const QString ProductVideoIndex::INDEX_FILENAME = QStringLiteral("product_videos.json");

namespace {

const QStringList VIDEO_FILTERS{
    QStringLiteral("*.mp4"),
    QStringLiteral("*.mov"),
    QStringLiteral("*.webm"),
    QStringLiteral("*.mkv")
};

const QStringList IMAGE_FILTERS{
    QStringLiteral("*.png"),
    QStringLiteral("*.jpg"),
    QStringLiteral("*.jpeg"),
    QStringLiteral("*.webp")
};

QJsonObject readJsonObject(const QString &path)
{
    QFile file{path};
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    return doc.isObject() ? doc.object() : QJsonObject{};
}

bool writeJsonIfChanged(const QString &path, const QJsonObject &obj, bool *outWritten = nullptr)
{
    const QByteArray bytes = QJsonDocument{obj}.toJson(QJsonDocument::Indented);
    {
        QFile existing{path};
        if (existing.exists() && existing.open(QIODevice::ReadOnly)
            && existing.readAll() == bytes)
        {
            if (outWritten)
            {
                *outWritten = false;
            }
            return true;
        }
    }
    QSaveFile out{path};
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
    {
        if (outWritten)
        {
            *outWritten = false;
        }
        return false;
    }
    if (outWritten)
    {
        *outWritten = true;
    }
    return true;
}

QStringList collectStringSet(const QJsonObject &product,
                             const QString &singleKey,
                             const QString &pluralKey)
{
    QSet<QString> seen;
    const auto add = [&](const QString &value) {
        const QString trimmed = value.trimmed();
        if (!trimmed.isEmpty())
        {
            seen.insert(trimmed);
        }
    };

    add(product.value(singleKey).toString());
    const QJsonArray pluralArr = product.value(pluralKey).toArray();
    for (const QJsonValue &v : pluralArr)
    {
        add(v.toString());
    }
    const QJsonArray variants = product.value(QStringLiteral("variants")).toArray();
    for (const QJsonValue &v : variants)
    {
        if (v.isObject())
        {
            add(v.toObject().value(singleKey).toString());
        }
    }

    QStringList list = seen.values();
    list.sort(Qt::CaseInsensitive);
    return list;
}

QString primaryValue(const QJsonObject &product,
                     const QString &singleKey,
                     const QStringList &allValues)
{
    const QString direct = product.value(singleKey).toString().trimmed();
    if (!direct.isEmpty())
    {
        return direct;
    }
    return allValues.isEmpty() ? QString{} : allValues.first();
}

bool hasProductIdentity(const QJsonObject &product)
{
    if (product.isEmpty())
    {
        return false;
    }
    return !ProductVideoIndex::extractProductSkus(product).isEmpty()
        || !ProductVideoIndex::extractProductAsins(product).isEmpty()
        || !product.value(QStringLiteral("id")).toString().trimmed().isEmpty()
        || !product.value(QStringLiteral("productId")).toString().trimmed().isEmpty();
}

QJsonObject normalizeProductObject(const QJsonObject &raw)
{
    if (raw.isEmpty())
    {
        return {};
    }
    QJsonObject p = raw;
    if (p.value(QStringLiteral("id")).toString().trimmed().isEmpty()
        && !p.value(QStringLiteral("productId")).toString().trimmed().isEmpty())
    {
        p.insert(QStringLiteral("id"), p.value(QStringLiteral("productId")).toString().trimmed());
    }
    return p;
}

QString normalizeRelativePath(const QDir &workingDir, const QString &absPath)
{
    return QDir::cleanPath(workingDir.relativeFilePath(absPath)).replace(QLatin1Char('\\'), QLatin1Char('/'));
}

struct VideoRecordInfo
{
    QString projectId;
    QString generatedDate;
};

QHash<QString, VideoRecordInfo> loadVideosByShortCode(const QDir &workingDir)
{
    QHash<QString, VideoRecordInfo> result;
    const QJsonObject root = readJsonObject(workingDir.filePath(QStringLiteral("videos.json")));
    const QJsonArray arr = root.value(QStringLiteral("videos")).toArray();
    for (const QJsonValue &val : arr)
    {
        const QJsonObject obj = val.toObject();
        const QString code = obj.value(QStringLiteral("shortCode")).toString().trimmed().toUpper();
        if (code.isEmpty())
        {
            continue;
        }
        VideoRecordInfo info;
        info.projectId = obj.value(QStringLiteral("projectId")).toString().trimmed();
        info.generatedDate = obj.value(QStringLiteral("generatedDate")).toString().trimmed();
        result.insert(code, info);
    }
    return result;
}

QHash<QString, QJsonObject> loadResearchProductsById(const QDir &workingDir)
{
    QHash<QString, QJsonObject> result;
    const QJsonObject root = readJsonObject(workingDir.filePath(QStringLiteral("research/research.json")));
    const QJsonArray arr = root.value(QStringLiteral("products")).toArray();
    for (const QJsonValue &val : arr)
    {
        const QJsonObject prod = val.toObject();
        const QString pid = prod.value(QStringLiteral("id")).toString().trimmed();
        if (!pid.isEmpty())
        {
            result.insert(pid, prod);
        }
    }
    return result;
}

QHash<QString, QJsonObject> loadProjectProductsById(const QDir &projectsRoot)
{
    QHash<QString, QJsonObject> result;
    if (!projectsRoot.exists())
    {
        return result;
    }
    for (const QFileInfo &entry : projectsRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        if (entry.fileName() == QLatin1String("generations"))
        {
            continue;
        }
        const QJsonObject ctx = readJsonObject(
            QDir{entry.absoluteFilePath()}.filePath(QStringLiteral("research_context.json")));
        const QJsonObject product = ctx.value(QStringLiteral("product")).toObject();
        if (hasProductIdentity(product))
        {
            result.insert(entry.fileName(), product);
            const QString ctxProjId = ctx.value(QStringLiteral("projectId")).toString().trimmed();
            if (!ctxProjId.isEmpty())
            {
                result.insert(ctxProjId, product);
            }
        }
    }
    return result;
}

QJsonObject findGenerationResearchContext(const QDir &genDir, QString *outSubdirProjectId = nullptr)
{
    const QJsonObject direct = readJsonObject(genDir.filePath(QStringLiteral("research_context.json")));
    if (!direct.isEmpty())
    {
        return direct;
    }
    for (const QFileInfo &sub : genDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
    {
        const QString name = sub.fileName();
        if (outSubdirProjectId && outSubdirProjectId->isEmpty() && !QUuid::fromString(name).isNull())
        {
            *outSubdirProjectId = name;
        }
        const QJsonObject subCtx = readJsonObject(
            QDir{sub.absoluteFilePath()}.filePath(QStringLiteral("research_context.json")));
        if (!subCtx.isEmpty())
        {
            return subCtx;
        }
    }
    return {};
}

QString extractProjectIdFromMultiVideoManifest(const QDir &genDir)
{
    const QJsonObject manifest = readJsonObject(genDir.filePath(QStringLiteral("multi_video_workflow.json")));
    const QString projDir = manifest.value(QStringLiteral("projectDir")).toString().trimmed();
    if (projDir.isEmpty())
    {
        return {};
    }
    const QString base = QFileInfo{QDir::cleanPath(projDir)}.fileName();
    return QUuid::fromString(base).isNull() ? QString{} : base;
}

} // namespace

QStringList ProductVideoIndex::extractProductSkus(const QJsonObject &product)
{
    return collectStringSet(product, QStringLiteral("sku"), QStringLiteral("skus"));
}

QStringList ProductVideoIndex::extractProductAsins(const QJsonObject &product)
{
    return collectStringSet(product, QStringLiteral("asin"), QStringLiteral("asins"));
}

QStringList ProductVideoIndex::generationVideoFiles(const QDir &generationDir)
{
    QStringList names;
    for (const QFileInfo &fi : generationDir.entryInfoList(VIDEO_FILTERS, QDir::Files, QDir::Name))
    {
        names.append(fi.fileName());
    }
    return names;
}

QStringList ProductVideoIndex::generationImageFiles(const QDir &generationDir)
{
    QStringList names;
    for (const QFileInfo &fi : generationDir.entryInfoList(IMAGE_FILTERS, QDir::Files, QDir::Name))
    {
        names.append(fi.fileName());
    }
    return names;
}

void ProductVideoIndex::applyProductFieldsToDna(QJsonObject &dna, const QJsonObject &product)
{
    const QStringList skus = extractProductSkus(product);
    const QStringList asins = extractProductAsins(product);
    const QString primarySku = primaryValue(product, QStringLiteral("sku"), skus);
    const QString primaryAsin = primaryValue(product, QStringLiteral("asin"), asins);

    if (!primarySku.isEmpty())
    {
        dna.insert(QStringLiteral("productSku"), primarySku);
    }
    if (!skus.isEmpty())
    {
        dna.insert(QStringLiteral("productSkus"), QJsonArray::fromStringList(skus));
    }
    if (!primaryAsin.isEmpty())
    {
        dna.insert(QStringLiteral("productAsin"), primaryAsin);
    }
    if (!asins.isEmpty())
    {
        dna.insert(QStringLiteral("productAsins"), QJsonArray::fromStringList(asins));
    }
    const QString customName = product.value(QStringLiteral("customName")).toString().trimmed();
    if (!customName.isEmpty())
    {
        dna.insert(QStringLiteral("productCustomName"), customName);
    }
    const QString displayName = ResearchStore::productDisplayName(product);
    if (!displayName.isEmpty())
    {
        dna.insert(QStringLiteral("productDisplayName"), displayName);
    }
    const QString effType = ResearchStore::productEffectiveType(product);
    if (!effType.isEmpty())
    {
        dna.insert(QStringLiteral("productType"), effType);
    }
    QString currency;
    const double effPrice = ResearchStore::productEffectivePrice(product, &currency);
    if (effPrice > 0.0)
    {
        dna.insert(QStringLiteral("productPrice"), effPrice);
        if (!currency.isEmpty())
        {
            dna.insert(QStringLiteral("productCurrency"), currency);
        }
        dna.insert(QStringLiteral("productFormattedPrice"), ResearchStore::productFormattedPrice(product));
    }
}

bool ProductVideoIndex::writeGenerationMetadata(const QDir &generationDir,
                                                const QJsonObject &rawProduct,
                                                const QString &shortCode,
                                                const QString &projectId,
                                                const QString &createdAt,
                                                bool *outProductWritten,
                                                bool *outDnaUpdated)
{
    if (outProductWritten)
    {
        *outProductWritten = false;
    }
    if (outDnaUpdated)
    {
        *outDnaUpdated = false;
    }

    const QJsonObject product = normalizeProductObject(rawProduct);
    if (!generationDir.exists() || !hasProductIdentity(product))
    {
        return false;
    }

    const QStringList skus = extractProductSkus(product);
    const QStringList asins = extractProductAsins(product);
    const QString primarySku = primaryValue(product, QStringLiteral("sku"), skus);
    const QString primaryAsin = primaryValue(product, QStringLiteral("asin"), asins);
    const QStringList videos = generationVideoFiles(generationDir);
    const QStringList images = generationImageFiles(generationDir);

    const QString metaPath = generationDir.filePath(PRODUCT_METADATA_FILENAME);
    const QJsonObject existingMeta = readJsonObject(metaPath);

    QString effectiveCreatedAt = createdAt.trimmed();
    if (effectiveCreatedAt.isEmpty())
    {
        effectiveCreatedAt = existingMeta.value(QStringLiteral("createdAt")).toString().trimmed();
    }
    if (effectiveCreatedAt.isEmpty())
    {
        const QJsonObject dna = readJsonObject(generationDir.filePath(QStringLiteral("creative_dna.json")));
        effectiveCreatedAt = dna.value(QStringLiteral("createdAt")).toString().trimmed();
    }
    if (effectiveCreatedAt.isEmpty())
    {
        effectiveCreatedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    }

    QJsonObject meta;
    meta.insert(QStringLiteral("schemaVersion"), 1);
    meta.insert(QStringLiteral("shortCode"), shortCode);
    if (!projectId.isEmpty())
    {
        meta.insert(QStringLiteral("projectId"), projectId);
    }
    const QString productId = product.value(QStringLiteral("id")).toString().trimmed();
    if (!productId.isEmpty())
    {
        meta.insert(QStringLiteral("productId"), productId);
    }
    if (!primarySku.isEmpty())
    {
        meta.insert(QStringLiteral("sku"), primarySku);
    }
    meta.insert(QStringLiteral("skus"), QJsonArray::fromStringList(skus));
    if (!primaryAsin.isEmpty())
    {
        meta.insert(QStringLiteral("asin"), primaryAsin);
    }
    meta.insert(QStringLiteral("asins"), QJsonArray::fromStringList(asins));

    for (const QString &field : {QStringLiteral("brand"), QStringLiteral("title"),
                                 QStringLiteral("color"), QStringLiteral("category"),
                                 QStringLiteral("marketplace"), QStringLiteral("source"),
                                 QStringLiteral("sizingFolder")})
    {
        const QString val = product.value(field).toString().trimmed();
        if (!val.isEmpty())
        {
            meta.insert(field, val);
        }
    }
    meta.insert(QStringLiteral("videos"), QJsonArray::fromStringList(videos));
    meta.insert(QStringLiteral("images"), QJsonArray::fromStringList(images));
    meta.insert(QStringLiteral("createdAt"), effectiveCreatedAt);

    const bool ok = writeJsonIfChanged(metaPath, meta, outProductWritten);

    // Enrich creative_dna.json if it exists in this generation folder.
    const QString dnaPath = generationDir.filePath(QStringLiteral("creative_dna.json"));
    if (QFileInfo::exists(dnaPath))
    {
        QJsonObject dna = readJsonObject(dnaPath);
        if (!dna.isEmpty())
        {
            applyProductFieldsToDna(dna, product);
            writeJsonIfChanged(dnaPath, dna, outDnaUpdated);
        }
    }

    return ok;
}

ProductVideoIndex::SyncResult ProductVideoIndex::syncWorkingDirectory(const QString &workingDirectory)
{
    SyncResult result;
    const QDir workingDir{workingDirectory};
    if (!workingDir.exists())
    {
        result.error = QStringLiteral("Working directory does not exist: ") + workingDirectory;
        return result;
    }

    const QDir projectsRoot{workingDir.filePath(QStringLiteral("projects"))};
    const QHash<QString, VideoRecordInfo> videosByCode = loadVideosByShortCode(workingDir);
    const QHash<QString, QJsonObject> researchProductsById = loadResearchProductsById(workingDir);
    const QHash<QString, QJsonObject> projectProductsById = loadProjectProductsById(projectsRoot);

    struct CandidateGen
    {
        QDir dir;
        QString shortCode;
        QString hintProjectId;
    };
    QList<CandidateGen> candidates;
    QSet<QString> seenPaths;

    const auto addCandidate = [&](const QDir &genDir, const QString &shortCode, const QString &hintProjectId) {
        const QString canonical = QFileInfo{genDir.absolutePath()}.canonicalFilePath();
        const QString key = canonical.isEmpty() ? QDir::cleanPath(genDir.absolutePath()) : canonical;
        if (seenPaths.contains(key))
        {
            return;
        }
        seenPaths.insert(key);
        candidates.append(CandidateGen{genDir, shortCode, hintProjectId});
    };

    // 1. Current layout: projects/generations/<projectFolder>/<shortCode>/
    const QDir currentGensRoot{projectsRoot.filePath(QStringLiteral("generations"))};
    if (currentGensRoot.exists())
    {
        for (const QFileInfo &projFolder : currentGensRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        {
            const QDir projGensDir{projFolder.absoluteFilePath()};
            for (const QFileInfo &genEntry : projGensDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            {
                addCandidate(QDir{genEntry.absoluteFilePath()}, genEntry.fileName(), QString{});
            }
        }
    }

    // 2. Legacy layout: projects/<projectId>/generations/<shortCode>/
    if (projectsRoot.exists())
    {
        for (const QFileInfo &projEntry : projectsRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        {
            if (projEntry.fileName() == QLatin1String("generations"))
            {
                continue;
            }
            const QDir legacyGensDir{QDir{projEntry.absoluteFilePath()}.filePath(QStringLiteral("generations"))};
            if (!legacyGensDir.exists())
            {
                continue;
            }
            for (const QFileInfo &genEntry : legacyGensDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            {
                addCandidate(QDir{genEntry.absoluteFilePath()}, genEntry.fileName(), projEntry.fileName());
            }
        }
    }

    QList<QJsonObject> videoEntries;

    for (const CandidateGen &cand : candidates)
    {
        ++result.generationsScanned;

        const QString codeUpper = cand.shortCode.trimmed().toUpper();
        const VideoRecordInfo recInfo = videosByCode.value(codeUpper);

        QString subdirProjectId;
        const QJsonObject genCtx = findGenerationResearchContext(cand.dir, &subdirProjectId);

        QString projectId = genCtx.value(QStringLiteral("projectId")).toString().trimmed();
        if (projectId.isEmpty())
        {
            projectId = recInfo.projectId;
        }
        if (projectId.isEmpty())
        {
            projectId = cand.hintProjectId;
        }
        if (projectId.isEmpty())
        {
            projectId = subdirProjectId;
        }
        if (projectId.isEmpty())
        {
            projectId = extractProjectIdFromMultiVideoManifest(cand.dir);
        }

        // Resolve product metadata from best available source.
        QJsonObject product = genCtx.value(QStringLiteral("product")).toObject();
        if (!hasProductIdentity(product) && !projectId.isEmpty())
        {
            product = projectProductsById.value(projectId);
        }
        const QJsonObject dna = readJsonObject(cand.dir.filePath(QStringLiteral("creative_dna.json")));
        if (!hasProductIdentity(product))
        {
            const QString dnaProdId = dna.value(QStringLiteral("productId")).toString().trimmed();
            if (!dnaProdId.isEmpty())
            {
                product = researchProductsById.value(dnaProdId);
            }
        }
        if (!hasProductIdentity(product))
        {
            const QJsonObject existingProd = readJsonObject(cand.dir.filePath(PRODUCT_METADATA_FILENAME));
            if (hasProductIdentity(existingProd))
            {
                product = normalizeProductObject(existingProd);
            }
        }
        if (!hasProductIdentity(product))
        {
            continue;
        }

        QString createdAt = dna.value(QStringLiteral("createdAt")).toString().trimmed();
        if (createdAt.isEmpty())
        {
            createdAt = recInfo.generatedDate;
        }
        if (createdAt.isEmpty())
        {
            const QJsonObject existingProd = readJsonObject(cand.dir.filePath(PRODUCT_METADATA_FILENAME));
            createdAt = existingProd.value(QStringLiteral("createdAt")).toString().trimmed();
        }
        if (createdAt.isEmpty())
        {
            const QStringList vids = generationVideoFiles(cand.dir);
            if (!vids.isEmpty())
            {
                createdAt = QFileInfo{cand.dir.filePath(vids.first())}.lastModified().toUTC().toString(Qt::ISODate);
            }
        }

        bool prodWritten = false;
        bool dnaUpdated = false;
        writeGenerationMetadata(cand.dir, product, cand.shortCode, projectId, createdAt,
                                &prodWritten, &dnaUpdated);
        if (prodWritten)
        {
            ++result.productMetadataWritten;
        }
        if (dnaUpdated)
        {
            ++result.creativeDnaUpdated;
        }

        const QStringList videos = generationVideoFiles(cand.dir);
        if (videos.isEmpty())
        {
            continue;
        }

        const QStringList skus = extractProductSkus(product);
        const QStringList asins = extractProductAsins(product);
        if (skus.isEmpty() && asins.isEmpty())
        {
            continue;
        }

        const QString relGenDir = normalizeRelativePath(workingDir, cand.dir.absolutePath());
        QJsonArray relVideos;
        for (const QString &v : videos)
        {
            relVideos.append(normalizeRelativePath(workingDir, cand.dir.filePath(v)));
        }

        QJsonObject entry;
        entry.insert(QStringLiteral("shortCode"), cand.shortCode);
        if (!projectId.isEmpty())
        {
            entry.insert(QStringLiteral("projectId"), projectId);
        }
        const QString productId = product.value(QStringLiteral("id")).toString().trimmed();
        if (!productId.isEmpty())
        {
            entry.insert(QStringLiteral("productId"), productId);
        }
        const QString primarySku = primaryValue(product, QStringLiteral("sku"), skus);
        const QString primaryAsin = primaryValue(product, QStringLiteral("asin"), asins);
        if (!primarySku.isEmpty())
        {
            entry.insert(QStringLiteral("sku"), primarySku);
        }
        entry.insert(QStringLiteral("skus"), QJsonArray::fromStringList(skus));
        if (!primaryAsin.isEmpty())
        {
            entry.insert(QStringLiteral("asin"), primaryAsin);
        }
        entry.insert(QStringLiteral("asins"), QJsonArray::fromStringList(asins));
        for (const QString &field : {QStringLiteral("brand"), QStringLiteral("title"),
                                     QStringLiteral("color"), QStringLiteral("category"),
                                     QStringLiteral("marketplace")})
        {
            const QString val = product.value(field).toString().trimmed();
            if (!val.isEmpty())
            {
                entry.insert(field, val);
            }
        }
        entry.insert(QStringLiteral("generationDir"), relGenDir);
        entry.insert(QStringLiteral("videoPath"), relVideos.first().toString());
        entry.insert(QStringLiteral("videos"), relVideos);
        if (!createdAt.isEmpty())
        {
            entry.insert(QStringLiteral("createdAt"), createdAt);
        }

        videoEntries.append(entry);
    }

    // Newest first, tie-break by shortCode descending.
    std::sort(videoEntries.begin(), videoEntries.end(), [](const QJsonObject &a, const QJsonObject &b) {
        const QString ca = a.value(QStringLiteral("createdAt")).toString();
        const QString cb = b.value(QStringLiteral("createdAt")).toString();
        if (ca != cb)
        {
            return ca > cb;
        }
        return a.value(QStringLiteral("shortCode")).toString()
            > b.value(QStringLiteral("shortCode")).toString();
    });

    QMap<QString, QJsonArray> bySkuMap;
    QMap<QString, QJsonArray> byAsinMap;
    QJsonArray videosArr;
    for (const QJsonObject &entry : videoEntries)
    {
        videosArr.append(entry);
        for (const QJsonValue &skuVal : entry.value(QStringLiteral("skus")).toArray())
        {
            bySkuMap[skuVal.toString()].append(entry);
        }
        for (const QJsonValue &asinVal : entry.value(QStringLiteral("asins")).toArray())
        {
            byAsinMap[asinVal.toString()].append(entry);
        }
    }

    QJsonObject bySkuObj;
    for (auto it = bySkuMap.cbegin(); it != bySkuMap.cend(); ++it)
    {
        bySkuObj.insert(it.key(), it.value());
    }
    QJsonObject byAsinObj;
    for (auto it = byAsinMap.cbegin(); it != byAsinMap.cend(); ++it)
    {
        byAsinObj.insert(it.key(), it.value());
    }

    result.indexedVideos = videoEntries.size();
    result.indexedSkus = bySkuObj.size();
    result.indexedAsins = byAsinObj.size();

    const QString indexPath = workingDir.filePath(INDEX_FILENAME);
    const QJsonObject existingIndex = readJsonObject(indexPath);
    const bool payloadChanged = existingIndex.isEmpty()
        || existingIndex.value(QStringLiteral("schemaVersion")).toInt() != 1
        || existingIndex.value(QStringLiteral("videos")).toArray() != videosArr
        || existingIndex.value(QStringLiteral("bySku")).toObject() != bySkuObj
        || existingIndex.value(QStringLiteral("byAsin")).toObject() != byAsinObj;

    if (payloadChanged)
    {
        QJsonObject indexObj;
        indexObj.insert(QStringLiteral("schemaVersion"), 1);
        indexObj.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        indexObj.insert(QStringLiteral("bySku"), bySkuObj);
        indexObj.insert(QStringLiteral("byAsin"), byAsinObj);
        indexObj.insert(QStringLiteral("videos"), videosArr);
        if (!writeJsonIfChanged(indexPath, indexObj, &result.indexWritten))
        {
            result.error = QStringLiteral("Failed to write ") + indexPath;
        }
    }

    return result;
}
