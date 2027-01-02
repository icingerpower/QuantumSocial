#ifndef MCPCATALOGCLIENT_H
#define MCPCATALOGCLIENT_H

#include <QCoro/QCoroTask>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

// Streamable-HTTP JSON-RPC 2.0 client for store MCP catalogs (e.g. https://pradize.com/mcp/v1/).
// Supports anonymous discovery (sort="bestsellers", popularity_tier="bestseller"|"popular"|"standard")
// and optional Bearer token authentication (exact store_sales / sales_estimated + higher rate limits).
class McpCatalogClient
{
public:
    struct Config
    {
        QString endpoint = QStringLiteral("https://pradize.com/mcp/v1/");
        QString bearerToken;
        QString workingDir;
        QString brandName = QStringLiteral("Pradize");
        // Workspace major product type key:
        // "heels" | "shoes" | "boots" | "pumps" | "dresses" | "coats" | "sets" | "all"
        QString majorProductType = QStringLiteral("heels");
        // Minimum popularity tier preference: "bestseller" | "popular" | "any"
        QString minPopularityTier = QStringLiteral("popular");
        QString language = QStringLiteral("en");
        int timeoutMs = 35000;
    };

    struct QueryPlan
    {
        QString toolName;      // "search_catalog" | "browse_collection"
        QJsonObject arguments; // Structured arguments (excluding limit/exclude_product_ids)
        QString groupLabel;    // Human-readable bucket (e.g. "Heels", "Knee-High Boots")
    };

    struct SlotSelectionRequest
    {
        int count = 1;
        bool sameProductTypeGroup = false; // e.g. 10 Heels or 4 Knee-High Boots
        bool allowAllProductTypes = false; // true = bypass workspace majorProductType (e.g. full outfits)
        QString targetCategory;            // Optional strategy card targetCategory ("all"|"boots"|"pumps"|"sandals"|"heels")
        QString needHint;                  // Optional keyword/aesthetic hint
        QString forcedProductType;         // Optional explicit MCP product_type override
        int slotSeed = 0;                  // Deterministic rotation seed
        QList<int> excludeMcpIds;          // Already-used or excluded MCP IDs
        bool preferWornImage = false;      // Prefer is_worn=true photo when available
        bool requireWornOnModelImage = false; // Skip products whose images are only studio/overhead flat-lays
        bool avoidExtremeMaleSkew = true;  // Skip extreme >=15cm fetish platform stilettos by default
    };

    struct FetchResult
    {
        QList<QJsonObject> products; // Normalized ResearchStore-compatible product JSON objects
        QList<int> mcpIds;
        QString chosenGroupLabel;
        QString error;
    };

    struct OutfitItem
    {
        QString role;      // "primary" | "footwear" | "bag"
        QString why;
        QString shortTag;  // 2-word gaming tag (e.g. "Évelyne Dress", "Frida Boots")
        QJsonObject product;
    };

    struct OutfitBundle
    {
        int outfitIndex = 0;
        QString themeSummary;
        QString totalPrice;
        QString currency = QStringLiteral("USD");
        QList<OutfitItem> items;
    };

    struct OutfitSelectionRequest
    {
        int outfitCount = 3;
        QStringList primaryCategories; // e.g. {"coat", "dress", "set"}
        QStringList needPrompts;       // Optional per-outfit style brief
        QList<int> excludeMcpIds;
        bool includeBag = false;
        int slotSeed = 0;
    };

    struct OutfitFetchResult
    {
        QList<OutfitBundle> outfits;
        QList<int> allMcpIds;
        QString error;
    };

    // Builds deterministic MCP query plans respecting workspace majorProductType unless
    // allowAllProductTypes is true.
    static QList<QueryPlan> buildQueryPlansForScope(const QString &majorProductType,
                                                    const QString &cardTargetCategory,
                                                    bool allowAllProductTypes,
                                                    int slotSeed = 0,
                                                    bool isWinterSeason = true);

    // Produces a crisp 2-word label for gaming HUD tags (e.g., "Frida Boots", "Évelyne Dress",
    // "Cassiopée Heels", "Alexa Boots").
    static QString makeTwoWordProductTag(const QString &title, const QString &productType = {});

    // Normalizes an MCP ProductSummary/get_product payload into QuantumSocial's standard product JSON.
    static QJsonObject mcpItemToProductJson(const QJsonObject &mcpItem,
                                            const QString &localImagePath,
                                            const QStringList &allLocalImages = {},
                                            const QString &brandName = QStringLiteral("Pradize"));

    // Picks the best image URL from an MCP product object (respecting preferWornImage).
    static QString pickBestImageUrl(const QJsonObject &mcpItem, bool preferWornImage = false);

    // Returns true when an MCP product has at least one non-flatlay on-model/worn lifestyle photo
    // (or has no images metadata array yet, preserving minimal mock/summary compatibility).
    static bool hasCleanWornOnModelImage(const QJsonObject &mcpItem);

    // Classifies a product/plan into a strict silhouette family ("ankle_boots", "tall_boots",
    // "sandals", "pumps_heels", "dresses", "coats", "sets", "bags", "other") so sameProductTypeGroup
    // showcases never mix booties with pumps.
    static QString footwearGroupKey(const QString &productType, const QString &title = {});

    // Collects MCP product IDs already used in recent generations inside workingDir
    // so new runs automatically pass exclude_product_ids for maximum product variety.
    static QSet<int> collectPreviouslyUsedMcpIds(const QString &workingDir, int maxScanCount = 300);

    // Returns canonical major-product-type choices as (key, displayLabel).
    static QList<QPair<QString, QString>> majorProductTypeOptions();
    static QString majorProductTypeLabel(const QString &key);
    static QString inferMajorProductType(const QString &workspaceDirName,
                                         const QStringList &workspaceCategories);

    // Low-level JSON-RPC tools/call invocation.
    static QCoro::Task<QJsonObject> callTool(const Config &cfg,
                                             const QString &toolName,
                                             const QJsonObject &arguments,
                                             QString *outError = nullptr);

    // Downloads & caches an MCP product image under <workingDir>/mcp_cache/products/<id>/.
    static QCoro::Task<QString> ensureCachedImage(const Config &cfg,
                                                  int mcpProductId,
                                                  const QString &imageUrl,
                                                  const QString &suffix = QStringLiteral("primary"));

    // High-level: fetches N fresh, distinct products matching workspace scope + strategy card rules.
    static QCoro::Task<FetchResult> fetchProductsForSlot(const Config &cfg,
                                                         const SlotSelectionRequest &req);

    // High-level: fetches N varied coordinated outfits (garment + matching footwear + optional bag).
    static QCoro::Task<OutfitFetchResult> fetchOutfitsForSlot(const Config &cfg,
                                                              const OutfitSelectionRequest &req);

    // Test hooks for deterministic offline unit tests (cleared by passing empty std::function).
    using MockToolFn = std::function<QJsonObject(const QString &toolName, const QJsonObject &arguments)>;
    using MockImageFn = std::function<QString(int mcpProductId, const QString &imageUrl, const QString &workingDir)>;
    static void setMockTransportForTests(MockToolFn toolFn, MockImageFn imageFn = {});
};

#endif // MCPCATALOGCLIENT_H
