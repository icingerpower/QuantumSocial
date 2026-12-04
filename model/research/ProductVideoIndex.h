#ifndef PRODUCTVIDEOINDEX_H
#define PRODUCTVIDEOINDEX_H

#include <QDir>
#include <QJsonObject>
#include <QString>
#include <QStringList>

// Maintains easy-to-scan SKU/ASIN -> video metadata both inside every
// generation folder (<shortCode>/product.json + enriched creative_dna.json)
// and in a single top-level working-directory index (<workingDir>/product_videos.json).
//
// All paths stored in product_videos.json are relative to <workingDir> using
// forward slashes so working directories stay portable across machines.
class ProductVideoIndex
{
public:
    struct SyncResult
    {
        int generationsScanned = 0;
        int productMetadataWritten = 0;
        int creativeDnaUpdated = 0;
        int indexedVideos = 0;
        int indexedSkus = 0;
        int indexedAsins = 0;
        bool indexWritten = false;
        QString error;
    };

    static const QString PRODUCT_METADATA_FILENAME;
    static const QString INDEX_FILENAME;

    // Extracts all deduplicated, sorted SKUs from a product object (both
    // top-level "sku" and every "variants[*].sku", plus "skus" if present).
    static QStringList extractProductSkus(const QJsonObject &product);
    // Extracts all deduplicated, sorted ASINs from a product object (both
    // top-level "asin" and every "variants[*].asin", plus "asins" if present).
    static QStringList extractProductAsins(const QJsonObject &product);

    // Returns the top-level video filenames (*.mp4, *.mov, *.webm, *.mkv) in generationDir.
    static QStringList generationVideoFiles(const QDir &generationDir);
    // Returns the top-level image filenames (*.png, *.jpg, *.jpeg, *.webp) in generationDir.
    static QStringList generationImageFiles(const QDir &generationDir);

    // Adds productSku, productSkus, productAsin, productAsins fields to a
    // creative_dna JSON object (in memory) from a product object.
    static void applyProductFieldsToDna(QJsonObject &dna, const QJsonObject &product);

    // Writes/updates <generationDir>/product.json and enriches
    // <generationDir>/creative_dna.json (if it exists) with SKU/ASIN fields.
    // Returns true if product.json was written or already up to date.
    static bool writeGenerationMetadata(const QDir &generationDir,
                                        const QJsonObject &product,
                                        const QString &shortCode,
                                        const QString &projectId,
                                        const QString &createdAt = QString{},
                                        bool *outProductWritten = nullptr,
                                        bool *outDnaUpdated = nullptr);

    // Recursively scans <workingDir>/projects/generations/*/* and legacy
    // <workingDir>/projects/*/generations/*, backfills/updates product.json
    // and creative_dna.json, and rebuilds <workingDir>/product_videos.json.
    static SyncResult syncWorkingDirectory(const QString &workingDirectory);
};

#endif // PRODUCTVIDEOINDEX_H
