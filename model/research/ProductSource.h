#ifndef PRODUCTSOURCE_H
#define PRODUCTSOURCE_H

#include <QJsonArray>
#include <QMap>
#include <QStringList>

// Sources produce snapshots; they never modify the source working directory.
class ProductSource
{
public:
    struct ScopeFilter
    {
        QString brand;
        QStringList allowedCategories;
    };
    struct Result
    {
        QJsonArray products;
        int archivedRecords = 0;
        int skippedWithoutAPlus = 0;
        int skippedByWorkspaceScope = 0;
        QString error;
    };
    struct CatalogFacets
    {
        QStringList brands;
        QStringList categories;
        QString error;
    };
    virtual ~ProductSource() = default;
    virtual QString id() const = 0;
    virtual QString name() const = 0;
    virtual Result read(const QString &directory) const { return read(directory, ScopeFilter{}); }
    virtual Result read(const QString &directory, const ScopeFilter &scope) const = 0;
    virtual CatalogFacets discoverFacets(const QString &directory, const QString &brandFilter = {}) const
    {
        Q_UNUSED(directory);
        Q_UNUSED(brandFilter);
        return {};
    }
    static const QMap<QString, const ProductSource *> &all();
    class Recorder
    {
    public:
        explicit Recorder(const ProductSource *source);
    };
};

#endif
