#ifndef RESEARCHSTORE_H
#define RESEARCHSTORE_H

#include <QObject>
#include <QHash>
#include <QJsonObject>
#include <QJsonArray>
#include <QDir>

class ResearchStore : public QObject
{
    Q_OBJECT
public:
    explicit ResearchStore(const QString &workspace, QObject *parent = nullptr);
    QJsonObject profile(const QString &accountId) const;
    bool setProfile(const QString &accountId, const QJsonObject &profile);
    QString workspaceDirPath() const { return m_workspaceDir.absolutePath(); }
    QString workspaceSettingsPath() const { return m_workspaceDir.filePath(QStringLiteral("settings.ini")); }
    QString workspaceBrand() const { return m_workspaceBrand; }
    QStringList workspaceCategories() const { return m_workspaceCategories; }
    QString workspaceLanguage() const { return m_workspaceLanguage; }
    // Workspace major product type for MCP & strategy selection
    // ("heels" | "shoes" | "pumps" | "boots" | "dresses" | "coats" | "sets" | "all").
    QString workspaceMajorProductType() const { return m_workspaceMajorProductType; }
    QString workspaceMcpEndpoint() const { return m_workspaceMcpEndpoint; }
    QString workspaceMcpToken() const { return m_workspaceMcpToken; }
    bool hasWorkspaceScope() const { return !m_workspaceBrand.isEmpty() || !m_workspaceCategories.isEmpty(); }
    bool setWorkspaceScope(const QString &brand,
                           const QStringList &defaultCategories,
                           const QString &language = {},
                           const QString &majorProductType = {},
                           const QString &mcpEndpoint = {},
                           const QString &mcpToken = {},
                           bool updateMcpFields = false);
    bool setWorkspaceMcpConfig(const QString &majorProductType,
                               const QString &mcpEndpoint,
                               const QString &mcpToken = {});
    bool setWorkspaceLanguage(const QString &language);
    bool autoInferWorkspaceScopeFromProfilesIfUnset();
    bool matchesWorkspaceScope(const QJsonObject &product) const;
    QJsonArray allStoredProducts() const { return m_data.value("products").toArray(); }
    QJsonArray products() const;
    QJsonArray manualProducts() const;
    QJsonArray allProductsWithManual() const;
    QJsonArray unselectedAmazonProducts() const;
    QJsonArray selectedProducts() const;
    QJsonArray curatedProducts() const;
    bool hasExplicitCuration() const;
    bool isProductCurated(const QString &id) const;
    bool setProductCurated(const QString &id, bool curated);
    bool setProductsCurated(const QStringList &ids, bool curated);
    QString addManualProduct(const QString &name,
                             const QString &category,
                             const QString &localImagePath,
                             const QString &productUrl = {},
                             double price = -1.0,
                             const QString &currency = QStringLiteral("EUR"),
                             const QString &brand = {},
                             const QString &sku = {});
    bool removeManualProduct(const QString &id);
    QString lastProductDirectory() const { return m_data.value("lastProductDirectory").toString(); }
    QJsonArray references() const { return m_data.value("references").toArray(); }
    QJsonObject product(const QString &id) const;
    QJsonObject productCustomization(const QString &id) const;
    bool updateProductCustomization(const QString &id, const QJsonObject &fields);
    QJsonObject reference(const QString &id) const;
    bool replaceProducts(const QJsonArray &products, const QString &sourceDirectory);
    QString addReference(const QString &accountId, const QString &url, const QString &title,
                         const QString &localMedia = {});
    bool updateReference(const QString &id, const QJsonObject &fields);
    bool attachMedia(const QString &id, const QString &localMedia, bool resetStatus = true);
    bool removeReferences(const QStringList &ids);
    bool review(const QStringList &ids, const QString &status, const QString &reason);
    bool aiApproveReference(const QString &id, const QJsonObject &aiPickerMeta, const QString &reason);
    bool attachPostProcessedMedia(const QString &id, const QString &localMedia, const QString &instruction);
    bool recordAiSkippedUrls(const QString &accountId, const QStringList &urls);
    int autoDiscardReferences(const QHash<QString, QString> &reasonsByRefId);
    bool reloadIfChangedOnDisk();
    bool isRejectedUrl(const QString &accountId, const QString &url) const;
    QStringList excludedSpyUrls(const QString &accountId) const;
    QJsonObject spyContextPayload(const QString &accountId, const QString &platformId = {}) const;
    QJsonArray influencers(const QString &accountId = {}, const QString &platformId = {}) const;
    QJsonObject influencer(const QString &id) const;
    QString addInfluencer(const QString &accountId, const QString &platformId,
                          const QString &handleOrUrl, const QString &notes = {});
    bool removeInfluencer(const QString &id);
    bool recordInfluencerActivity(const QString &id, bool checked, bool picked,
                                  int newlyPickedCount = 0, const QString &timestampOverride = {});
    int recordInfluencerPickByAuthorOrUrl(const QString &accountId, const QString &platformId,
                                          const QString &authorHandle, const QString &postOrProfileUrl,
                                          bool checked = false, const QString &timestampOverride = {});
    bool recordAssessment(const QString &referenceId, const QJsonObject &assessment);
    bool recordSpySession(const QString &accountId, const QJsonObject &session);
    QJsonObject lastSpySession(const QString &accountId) const;
    QString mediaPath(const QJsonObject &reference) const;
    QString originalMediaPath(const QJsonObject &reference) const;
    QString lastError() const { return m_error; }
    QDir directory() const { return m_dir; }
    static QString canonicalUrl(const QString &url);
    static QString normalizeInfluencerHandle(const QString &handleOrUrl, const QString &platformId = {});
    static QString buildInfluencerUrl(const QString &platformId, const QString &handleOrUrl);
    static QString productRestriction(const QJsonObject &product, const QJsonObject &profile);
    static QString productDisplayName(const QJsonObject &product);
    static QString productEffectiveType(const QJsonObject &product);
    static double productEffectivePrice(const QJsonObject &product, QString *outCurrency = nullptr);
    static QString productFormattedPrice(const QJsonObject &product);
    static QString regionForMarketplace(const QString &marketplaceId);
    static QStringList allProductRegions();

signals:
    void changed();

private:
    void loadWorkspaceScope();
    QJsonObject resolveManualProduct(const QJsonObject &raw) const;
    QDir m_workspaceDir;
    QDir m_dir;
    QString m_workspaceBrand;
    QStringList m_workspaceCategories;
    QString m_workspaceLanguage = QStringLiteral("English (US)");
    QString m_workspaceMajorProductType = QStringLiteral("all");
    QString m_workspaceMcpEndpoint;
    QString m_workspaceMcpToken;
    QJsonObject m_data;
    QByteArray m_revision;
    QString m_error;
    bool m_readOnly = false;
    bool save(const QJsonObject &next);
};

#endif
