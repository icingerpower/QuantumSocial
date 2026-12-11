#ifndef PRODUCTFILTERWIDGET_H
#define PRODUCTFILTERWIDGET_H

#include "gui/ProductTypeSelector.h"

#include <QGroupBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;

// Catalog filtering widget matching AmazonTemplate3's Pricing pane (CatalogFilterWidget),
// adapted for QuantumSocial's single-brand workspaces (no color, no brand dropdown, no size).
class ProductFilterWidget : public QGroupBox
{
    Q_OBJECT

public:
    struct Filter
    {
        QString sku;
        QString title;
        QStringList productTypes;
        QString region;
        double minPrice = 0.0;
        double maxPrice = 0.0;
    };

    explicit ProductFilterWidget(QWidget *parent = nullptr);
    ~ProductFilterWidget() override;

    // Persist presets under `<prefix>/filters` and `<prefix>/filterIndex`.
    // Index 0 is always forced to name `"Default"` and cannot be renamed or deleted.
    void configurePersistence(QSettings *settings, const QString &prefix,
                              const QJsonArray &seedPresets = {});
    void configurePersistenceFile(const QString &iniFilePath, const QString &prefix,
                                  const QJsonArray &seedPresets = {});

    void loadCurrentPreset();
    void loadPreset(int index);
    void saveCurrentPreset();
    void resetCurrentFilter();

    Filter currentFilter() const;
    bool hasValidBounds() const;
    QStringList activeFilterSummaryLines() const;
    bool matchesProduct(const QJsonObject &product) const;

    void setAvailableTypes(const QSet<QString> &types);
    void setWorkspaceBrand(const QString &brand);
    void setMatchCount(int matched, int total);
    void insertTopBarWidget(QWidget *widget);

    // Programmatic helpers (useful for UI wiring and automated tests)
    bool addPreset(const QString &name);
    bool renamePreset(int index, const QString &newName);
    bool deletePreset(int index);
    int presetCount() const { return m_filters.size(); }
    int currentPresetIndex() const;
    QString currentPresetName() const;

    QLineEdit *skuLineEdit() const { return m_lineEditSkuToContain; }
    QLineEdit *titleLineEdit() const { return m_lineEditTitle; }
    ProductTypeSelector *productTypeSelector() const { return m_comboBoxProductType; }
    QComboBox *regionComboBox() const { return m_comboBoxRegion; }
    QDoubleSpinBox *minPriceSpinBox() const { return m_spinBoxPriceMin; }
    QDoubleSpinBox *maxPriceSpinBox() const { return m_spinBoxPriceMax; }

signals:
    void filterChanged();

private:
    void onControlEdited();
    void onAddNewFilter();
    void onEditFilters();
    void persistSettings();

    std::unique_ptr<QSettings> m_ownedSettings;
    QSettings *m_settings = nullptr;
    QString m_prefix;
    QJsonArray m_filters;
    bool m_loading = false;

    QHBoxLayout *m_topBarLayout = nullptr;
    QComboBox *m_comboBoxFilters = nullptr;
    QPushButton *m_buttonAddNewFilter = nullptr;
    QPushButton *m_buttonEditFilters = nullptr;
    QLabel *m_labelWorkspaceBrand = nullptr;

    QLineEdit *m_lineEditSkuToContain = nullptr;
    QLineEdit *m_lineEditTitle = nullptr;
    ProductTypeSelector *m_comboBoxProductType = nullptr;
    QComboBox *m_comboBoxRegion = nullptr;

    QDoubleSpinBox *m_spinBoxPriceMin = nullptr;
    QDoubleSpinBox *m_spinBoxPriceMax = nullptr;
    QPushButton *m_buttonResetFilter = nullptr;
    QLabel *m_labelMatchCount = nullptr;
};

#endif // PRODUCTFILTERWIDGET_H
