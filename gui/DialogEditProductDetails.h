#ifndef DIALOGEDITPRODUCTDETAILS_H
#define DIALOGEDITPRODUCTDETAILS_H

#include <QDialog>
#include <QJsonObject>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QSpinBox;

// Edits persistent user overrides on an imported ResearchStore product:
// custom short display name (e.g. "Savina"), product type ("Heels"), price &
// currency (with auto-imported Amazon price shown as fallback), optional
// product URL, and optional gaming-style upgrade defaults.
class DialogEditProductDetails : public QDialog
{
    Q_OBJECT

public:
    explicit DialogEditProductDetails(const QJsonObject &product, QWidget *parent = nullptr);
    ~DialogEditProductDetails() override = default;

    QJsonObject customizationFields() const;

private:
    QLineEdit *m_editCustomName = nullptr;
    QLineEdit *m_editProductType = nullptr;
    QDoubleSpinBox *m_spinPrice = nullptr;
    QComboBox *m_comboCurrency = nullptr;
    QLineEdit *m_editProductUrl = nullptr;
    QComboBox *m_comboClassification = nullptr;
    QLineEdit *m_editStat1Name = nullptr;
    QSpinBox *m_spinStat1Val = nullptr;
    QLineEdit *m_editStat2Name = nullptr;
    QSpinBox *m_spinStat2Val = nullptr;
    double m_importedPrice = -1.0;
    QString m_importedCurrency;
};

#endif // DIALOGEDITPRODUCTDETAILS_H
