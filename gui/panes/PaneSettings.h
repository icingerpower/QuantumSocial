#ifndef PANESETTINGS_H
#define PANESETTINGS_H

#include <QWidget>

QT_BEGIN_NAMESPACE
namespace Ui { class PaneSettings; }
QT_END_NAMESPACE

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class AvailableCliTable;
class TableGenerationSettings;

// Settings tab: the AI CLIs found on this machine (common's
// AvailableCliTable, with async availability + membership checks),
// multi-generator video routing / ponderated percentage weights, and the
// per-backend video generation settings table (rows come from each registered
// backend's availableSettings).
class PaneSettings : public QWidget
{
    Q_OBJECT

public:
    explicit PaneSettings(TableGenerationSettings *generationSettings,
                          AvailableCliTable *availableClis = nullptr,
                          QWidget *parent = nullptr);
    ~PaneSettings() override;

private:
    void _buildRoutingUi();
    void _refreshRoutingUi();

    Ui::PaneSettings *ui;
    TableGenerationSettings *m_generationSettings;
    AvailableCliTable *m_availableClis;
    QComboBox *m_comboRoutingMode = nullptr;
    QTableWidget *m_tableRoutingWeights = nullptr;
    QLabel *m_labelRoutingSummary = nullptr;
    QPushButton *m_btnPresetFailover = nullptr;
    QPushButton *m_btnPresetEqual = nullptr;
    bool m_updatingRoutingUi = false;
};

#endif // PANESETTINGS_H
