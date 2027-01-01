#ifndef PANESETTINGS_H
#define PANESETTINGS_H

#include <QWidget>

QT_BEGIN_NAMESPACE
namespace Ui { class PaneSettings; }
QT_END_NAMESPACE

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QShowEvent;
class QTableWidget;
class AvailableCliTable;
class ProductTypeSelector;
class ResearchStore;
class TableGenerationSettings;

// Settings tab: workspace single-brand + optional default categories binding,
// the AI CLIs found on this machine (common's AvailableCliTable),
// multi-generator video routing / ponderated percentage weights, and the
// per-backend video generation settings table (rows come from each registered
// backend's availableSettings).
class PaneSettings : public QWidget
{
    Q_OBJECT

public:
    explicit PaneSettings(TableGenerationSettings *generationSettings,
                          AvailableCliTable *availableClis = nullptr,
                          QWidget *parent = nullptr,
                          ResearchStore *researchStore = nullptr);
    ~PaneSettings() override;

protected:
    void showEvent(QShowEvent *event) override;

private:
    void _buildWorkspaceScopeUi();
    void _refreshWorkspaceScopeUi();
    void _refreshWorkspaceCategoryChoices();
    void _ensureExternalFacetsLoaded();
    void _saveWorkspaceScope();
    void _reimportScopedCatalog();
    void _buildRoutingUi();
    void _refreshRoutingUi();

    Ui::PaneSettings *ui;
    TableGenerationSettings *m_generationSettings;
    AvailableCliTable *m_availableClis;
    ResearchStore *m_researchStore = nullptr;
    QComboBox *m_comboWorkspaceBrand = nullptr;
    QComboBox *m_comboWorkspaceLanguage = nullptr;
    QComboBox *m_comboWorkspaceMajorProductType = nullptr;
    QLineEdit *m_editWorkspaceMcpEndpoint = nullptr;
    QLineEdit *m_editWorkspaceMcpToken = nullptr;
    ProductTypeSelector *m_selectorWorkspaceCategories = nullptr;
    QPushButton *m_btnSaveWorkspaceScope = nullptr;
    QPushButton *m_btnReimportScopedCatalog = nullptr;
    QLabel *m_labelWorkspaceScopeStatus = nullptr;
    bool m_updatingWorkspaceUi = false;
    bool m_externalFacetsLoaded = false;
    QString m_cachedFacetsDir;
    QStringList m_cachedExternalBrands;
    QStringList m_cachedExternalCategories;
    QComboBox *m_comboRoutingMode = nullptr;
    QTableWidget *m_tableRoutingWeights = nullptr;
    QLabel *m_labelRoutingSummary = nullptr;
    QPushButton *m_btnPresetFailover = nullptr;
    QPushButton *m_btnPresetEqual = nullptr;
    bool m_updatingRoutingUi = false;
};

#endif // PANESETTINGS_H
