#ifndef PANEPRODUCTS_H
#define PANEPRODUCTS_H

#include <QHash>
#include <QJsonObject>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QWidget>

class ProductFilterWidget;
class QLabel;
class QPushButton;
class QSplitter;
class QTableWidget;
class ResearchStore;

// Dedicated Products management tab with 2 tables separated by a horizontal splitter:
//   - Left table: Available Amazon catalog products matching ProductFilterWidget
//                 (once selected, a product is removed from this table and moved to the right table)
//   - Right table: Selected Products (curated mix of approved Amazon products + manually added products
//                  of any category, e.g. Coat) — this exact list powers Story Video Generation!
class PaneProducts : public QWidget
{
    Q_OBJECT

public:
    explicit PaneProducts(ResearchStore *store, QWidget *parent = nullptr);
    ~PaneProducts() override = default;

    ProductFilterWidget *filterWidget() const { return m_filterWidget; }

public slots:
    void refreshProducts();

private:
    void _onSelectFromAvailable();
    void _onSelectAllFiltered();
    void _onRemoveFromSelected();
    void _onAddManualProduct();
    void _onEditActiveProduct();
    void _updatePreviewPanel();

    QStringList _selectedRowIds(QTableWidget *table) const;
    QString _currentRowId(QTableWidget *table) const;
    void _populateAvailableTable(const QList<QJsonObject> &rows);
    void _populateSelectedTable(const QList<QJsonObject> &rows);

    ResearchStore *m_store = nullptr;
    ProductFilterWidget *m_filterWidget = nullptr;

    QSplitter *m_tablesSplitter = nullptr;

    // Left table: Available (unselected) Amazon products
    QLabel *m_labelAvailableHeader = nullptr;
    QPushButton *m_btnSelectAmazon = nullptr;
    QPushButton *m_btnSelectAllFiltered = nullptr;
    QTableWidget *m_tableAvailable = nullptr;

    // Right table: Selected products (approved Amazon + manual products)
    QLabel *m_labelSelectedHeader = nullptr;
    QPushButton *m_btnAddManual = nullptr;
    QPushButton *m_btnRemoveSelected = nullptr;
    QPushButton *m_btnEditSelected = nullptr;
    QTableWidget *m_tableSelected = nullptr;

    // Bottom compact preview strip for whichever product is currently focused
    QLabel *m_labelPreviewImage = nullptr;
    QLabel *m_labelPreviewTitle = nullptr;
    QLabel *m_labelPreviewMeta = nullptr;
    QLabel *m_labelPreviewLink = nullptr;
    QPushButton *m_btnPreviewAction = nullptr;
    QPushButton *m_btnPreviewEdit = nullptr;

    QHash<QString, QPixmap> m_thumbCache;
    QHash<QString, QJsonObject> m_availableById;
    QHash<QString, QJsonObject> m_selectedById;
    QString m_activeProductId;
    bool m_activeIsSelectedTable = false;
    bool m_updatingUi = false;
};

#endif // PANEPRODUCTS_H
