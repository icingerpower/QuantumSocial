#include "DialogEditProductDetails.h"

#include "model/research/ResearchStore.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

DialogEditProductDetails::DialogEditProductDetails(const QJsonObject &product, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Edit Product Details"));
    setMinimumWidth(520);

    m_importedPrice = product.value(QStringLiteral("price")).toDouble(-1.0);
    m_importedCurrency = product.value(QStringLiteral("currency")).toString().trimmed().toUpper();
    if (m_importedCurrency.isEmpty())
    {
        m_importedCurrency = QStringLiteral("EUR");
    }

    auto *root = new QVBoxLayout(this);
    root->setSpacing(10);

    // Header: thumbnail + catalog title + imported price summary
    auto *headerRow = new QHBoxLayout;
    auto *thumbLabel = new QLabel(this);
    thumbLabel->setFixedSize(76, 76);
    thumbLabel->setAlignment(Qt::AlignCenter);
    thumbLabel->setStyleSheet(QStringLiteral(
        "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 6px; }"));
    const QString imgPath = product.value(QStringLiteral("localImage")).toString();
    if (!imgPath.isEmpty())
    {
        QImageReader reader(imgPath);
        reader.setAutoTransform(true);
        const QImage img = reader.read();
        if (!img.isNull())
        {
            thumbLabel->setPixmap(QPixmap::fromImage(
                img.scaled(72, 72, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        }
    }
    headerRow->addWidget(thumbLabel);

    auto *infoCol = new QVBoxLayout;
    auto *lblTitle = new QLabel(product.value(QStringLiteral("title")).toString(), this);
    lblTitle->setWordWrap(true);
    lblTitle->setStyleSheet(QStringLiteral("font-weight: 600;"));
    infoCol->addWidget(lblTitle);

    const QString color = product.value(QStringLiteral("color")).toString().trimmed();
    const QString brand = product.value(QStringLiteral("brand")).toString().trimmed();
    QString importedHint = m_importedPrice > 0.0
        ? tr("Imported catalog price: %1 %2").arg(QString::number(m_importedPrice, 'f', 2), m_importedCurrency)
        : tr("Imported catalog price: not found in Amazon cache");
    const QJsonObject byCur = product.value(QStringLiteral("pricesByCurrency")).toObject();
    if (byCur.size() > 1)
    {
        QStringList extras;
        for (auto it = byCur.begin(); it != byCur.end(); ++it)
        {
            extras << QStringLiteral("%1 %2").arg(QString::number(it.value().toDouble(), 'f', 2), it.key());
        }
        importedHint += QStringLiteral(" (%1)").arg(extras.join(QStringLiteral(" · ")));
    }
    auto *lblSub = new QLabel(
        QStringLiteral("%1%2\n%3")
            .arg(brand, color.isEmpty() ? QString{} : QStringLiteral(" · ") + color, importedHint),
        this);
    lblSub->setWordWrap(true);
    lblSub->setStyleSheet(QStringLiteral("color: #9ca3af; font-size: 11px;"));
    infoCol->addWidget(lblSub);
    headerRow->addLayout(infoCol, 1);
    root->addLayout(headerRow);

    auto *form = new QFormLayout;
    form->setSpacing(8);

    m_editCustomName = new QLineEdit(this);
    m_editCustomName->setObjectName(QStringLiteral("editProductCustomName"));
    m_editCustomName->setPlaceholderText(tr("Short memorable name, e.g. Savina (leave blank to use catalog title)"));
    m_editCustomName->setText(product.value(QStringLiteral("customName")).toString());
    form->addRow(tr("Custom product name:"), m_editCustomName);

    m_editProductType = new QLineEdit(this);
    m_editProductType->setObjectName(QStringLiteral("editProductCustomType"));
    m_editProductType->setPlaceholderText(
        tr("Auto: %1 (e.g. Heels, Boots, Sandals)").arg(ResearchStore::productEffectiveType(product)));
    m_editProductType->setText(product.value(QStringLiteral("customProductType")).toString());
    form->addRow(tr("Product type:"), m_editProductType);

    auto *priceRow = new QHBoxLayout;
    m_spinPrice = new QDoubleSpinBox(this);
    m_spinPrice->setObjectName(QStringLiteral("spinProductCustomPrice"));
    m_spinPrice->setRange(0.0, 99999.99);
    m_spinPrice->setDecimals(2);
    m_spinPrice->setSpecialValueText(
        m_importedPrice > 0.0
            ? tr("Use imported (%1)").arg(QString::number(m_importedPrice, 'f', 2))
            : tr("Not set"));
    const double curCustomPrice = product.value(QStringLiteral("customPrice")).toDouble(0.0);
    m_spinPrice->setValue(curCustomPrice > 0.0 ? curCustomPrice : 0.0);

    m_comboCurrency = new QComboBox(this);
    m_comboCurrency->setObjectName(QStringLiteral("comboProductCurrency"));
    m_comboCurrency->addItems({QStringLiteral("EUR"), QStringLiteral("USD"), QStringLiteral("GBP"), QStringLiteral("CAD")});
    const QString effectiveCur = product.value(QStringLiteral("customCurrency")).toString().trimmed().toUpper();
    const int curIdx = m_comboCurrency->findText(effectiveCur.isEmpty() ? m_importedCurrency : effectiveCur);
    if (curIdx >= 0)
    {
        m_comboCurrency->setCurrentIndex(curIdx);
    }

    auto *btnResetPrice = new QPushButton(tr("Use imported"), this);
    btnResetPrice->setEnabled(m_importedPrice > 0.0);
    connect(btnResetPrice, &QPushButton::clicked, this, [this]() {
        m_spinPrice->setValue(0.0);
        const int idx = m_comboCurrency->findText(m_importedCurrency);
        if (idx >= 0)
        {
            m_comboCurrency->setCurrentIndex(idx);
        }
    });

    priceRow->addWidget(m_spinPrice, 1);
    priceRow->addWidget(m_comboCurrency);
    priceRow->addWidget(btnResetPrice);
    form->addRow(tr("Custom price:"), priceRow);

    m_editProductUrl = new QLineEdit(this);
    m_editProductUrl->setObjectName(QStringLiteral("editProductUrl"));
    m_editProductUrl->setPlaceholderText(tr("Optional https://pradize.com/... URL for website-discovery beats"));
    m_editProductUrl->setText(product.value(QStringLiteral("productUrl")).toString());
    form->addRow(tr("Product URL (optional):"), m_editProductUrl);

    root->addLayout(form);

    // Optional gaming-style upgrade hints (team/AI fills per video when left blank)
    auto *upgradeBox = new QGroupBox(tr("Optional Style-Upgrade Overlay Hints (Leave blank to let AI choose per video)"), this);
    auto *upForm = new QFormLayout(upgradeBox);

    m_comboClassification = new QComboBox(upgradeBox);
    m_comboClassification->setObjectName(QStringLiteral("comboProductClassification"));
    m_comboClassification->addItem(tr("(Auto — let creative team choose)"), QString{});
    for (const QString &cls : {QStringLiteral("Classic"), QStringLiteral("Rare"),
                               QStringLiteral("Epic"), QStringLiteral("Legendary")})
    {
        m_comboClassification->addItem(cls, cls);
    }
    const QString savedCls = product.value(QStringLiteral("upgradeClassification")).toString().trimmed();
    const int clsIdx = m_comboClassification->findData(savedCls);
    if (clsIdx >= 0)
    {
        m_comboClassification->setCurrentIndex(clsIdx);
    }
    upForm->addRow(tr("Classification:"), m_comboClassification);

    const QJsonObject savedStats = product.value(QStringLiteral("upgradeStats")).toObject();
    QList<QPair<QString, int>> statEntries;
    for (auto it = savedStats.begin(); it != savedStats.end(); ++it)
    {
        statEntries.append({it.key(), it.value().toInt()});
    }

    auto *stat1Row = new QHBoxLayout;
    m_editStat1Name = new QLineEdit(upgradeBox);
    m_editStat1Name->setPlaceholderText(tr("e.g. Elegance"));
    m_spinStat1Val = new QSpinBox(upgradeBox);
    m_spinStat1Val->setRange(0, 999);
    m_spinStat1Val->setPrefix(QStringLiteral("+"));
    if (statEntries.size() >= 1)
    {
        m_editStat1Name->setText(statEntries[0].first);
        m_spinStat1Val->setValue(statEntries[0].second);
    }
    stat1Row->addWidget(m_editStat1Name, 1);
    stat1Row->addWidget(m_spinStat1Val);
    upForm->addRow(tr("Style stat 1:"), stat1Row);

    auto *stat2Row = new QHBoxLayout;
    m_editStat2Name = new QLineEdit(upgradeBox);
    m_editStat2Name->setPlaceholderText(tr("e.g. Boldness"));
    m_spinStat2Val = new QSpinBox(upgradeBox);
    m_spinStat2Val->setRange(0, 999);
    m_spinStat2Val->setPrefix(QStringLiteral("+"));
    if (statEntries.size() >= 2)
    {
        m_editStat2Name->setText(statEntries[1].first);
        m_spinStat2Val->setValue(statEntries[1].second);
    }
    stat2Row->addWidget(m_editStat2Name, 1);
    stat2Row->addWidget(m_spinStat2Val);
    upForm->addRow(tr("Style stat 2:"), stat2Row);

    root->addWidget(upgradeBox);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

QJsonObject DialogEditProductDetails::customizationFields() const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("customName"), m_editCustomName->text().trimmed());
    fields.insert(QStringLiteral("customProductType"), m_editProductType->text().trimmed());
    fields.insert(QStringLiteral("customPrice"), m_spinPrice->value() > 0.0 ? m_spinPrice->value() : -1.0);
    const QString chosenCur = m_comboCurrency->currentText().trimmed().toUpper();
    fields.insert(QStringLiteral("customCurrency"),
                  (m_spinPrice->value() > 0.0 || chosenCur != m_importedCurrency) ? chosenCur : QString{});
    fields.insert(QStringLiteral("productUrl"), m_editProductUrl->text().trimmed());
    fields.insert(QStringLiteral("upgradeClassification"), m_comboClassification->currentData().toString());

    QJsonObject stats;
    if (!m_editStat1Name->text().trimmed().isEmpty() && m_spinStat1Val->value() > 0)
    {
        stats.insert(m_editStat1Name->text().trimmed(), m_spinStat1Val->value());
    }
    if (!m_editStat2Name->text().trimmed().isEmpty() && m_spinStat2Val->value() > 0)
    {
        stats.insert(m_editStat2Name->text().trimmed(), m_spinStat2Val->value());
    }
    fields.insert(QStringLiteral("upgradeStats"), stats);
    return fields;
}
