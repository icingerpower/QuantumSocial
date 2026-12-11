#include "ProductFilterWidget.h"

#include "model/research/ResearchStore.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <cmath>

ProductFilterWidget::ProductFilterWidget(QWidget *parent)
    : QGroupBox(tr("Filtering"), parent)
{
    setObjectName(QStringLiteral("productFilterWidget"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(4);

    // Row 1: Preset selector + Add new + Edit + locked workspace brand badge + spacer + host buttons
    m_topBarLayout = new QHBoxLayout;
    m_topBarLayout->setSpacing(4);
    auto *labelFilter = new QLabel(tr("Filter"), this);
    m_comboBoxFilters = new QComboBox(this);
    m_comboBoxFilters->setObjectName(QStringLiteral("comboBoxFilters"));
    m_comboBoxFilters->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboBoxFilters->setMinimumContentsLength(9);
    m_comboBoxFilters->setMaximumWidth(180);
    m_comboBoxFilters->addItem(QStringLiteral("Default"));
    m_filters.append(QJsonObject{{QStringLiteral("name"), QStringLiteral("Default")}});

    m_buttonAddNewFilter = new QPushButton(tr("Add new"), this);
    m_buttonAddNewFilter->setObjectName(QStringLiteral("buttonAddNewFilter"));
    m_buttonEditFilters = new QPushButton(tr("Edit"), this);
    m_buttonEditFilters->setObjectName(QStringLiteral("buttonEditFilters"));
    m_buttonEditFilters->setToolTip(
        tr("Rename or delete the selected filter preset (Default filter cannot be removed)"));

    m_labelWorkspaceBrand = new QLabel(this);
    m_labelWorkspaceBrand->setObjectName(QStringLiteral("labelWorkspaceBrand"));
    m_labelWorkspaceBrand->setStyleSheet(QStringLiteral(
        "QLabel { background: #1f2937; color: #f59e0b; border: 1px solid #374151; "
        "border-radius: 4px; padding: 1px 6px; font-weight: bold; }"));
    m_labelWorkspaceBrand->setVisible(false);

    m_topBarLayout->addWidget(labelFilter);
    m_topBarLayout->addWidget(m_comboBoxFilters);
    m_topBarLayout->addWidget(m_buttonAddNewFilter);
    m_topBarLayout->addWidget(m_buttonEditFilters);
    m_topBarLayout->addWidget(m_labelWorkspaceBrand);
    m_topBarLayout->addStretch(1);
    root->addLayout(m_topBarLayout);

    // Row 2: SKU + Title + Product type + Region (no Brand dropdown, no Color)
    auto *row2 = new QHBoxLayout;
    row2->setSpacing(4);
    row2->addWidget(new QLabel(tr("SKU"), this));
    m_lineEditSkuToContain = new QLineEdit(this);
    m_lineEditSkuToContain->setObjectName(QStringLiteral("lineEditSkuToContain"));
    m_lineEditSkuToContain->setMinimumWidth(70);
    m_lineEditSkuToContain->setPlaceholderText(tr("SKU or ASIN…"));
    m_lineEditSkuToContain->setToolTip(tr("Part of the SKU or ASIN it should contain"));
    row2->addWidget(m_lineEditSkuToContain, 1);

    row2->addWidget(new QLabel(tr("Title"), this));
    m_lineEditTitle = new QLineEdit(this);
    m_lineEditTitle->setObjectName(QStringLiteral("lineEditTitle"));
    m_lineEditTitle->setMinimumWidth(90);
    m_lineEditTitle->setPlaceholderText(tr("Custom name or title…"));
    m_lineEditTitle->setToolTip(tr("Matches either the custom product name or the imported catalog title"));
    row2->addWidget(m_lineEditTitle, 2);

    row2->addWidget(new QLabel(tr("Type"), this));
    m_comboBoxProductType = new ProductTypeSelector(this);
    m_comboBoxProductType->setObjectName(QStringLiteral("comboBoxProductType"));
    m_comboBoxProductType->setMaximumWidth(160);
    row2->addWidget(m_comboBoxProductType);

    row2->addWidget(new QLabel(tr("Region"), this));
    m_comboBoxRegion = new QComboBox(this);
    m_comboBoxRegion->setObjectName(QStringLiteral("comboBoxRegion"));
    m_comboBoxRegion->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboBoxRegion->setMinimumContentsLength(8);
    m_comboBoxRegion->setMaximumWidth(120);
    m_comboBoxRegion->addItem(tr("All regions"), QString{});
    m_comboBoxRegion->addItem(tr("Europe"), QStringLiteral("Europe"));
    m_comboBoxRegion->addItem(tr("Middle East"), QStringLiteral("Middle East"));
    m_comboBoxRegion->addItem(tr("Americas"), QStringLiteral("Americas"));
    m_comboBoxRegion->addItem(tr("Asia"), QStringLiteral("Asia"));
    m_comboBoxRegion->setToolTip(
        tr("Filter to products present in this region. All regions shows all marketplaces."));
    row2->addWidget(m_comboBoxRegion);
    root->addLayout(row2);

    // Row 3: Min price + Max price + Reset + match count
    auto *row3 = new QHBoxLayout;
    row3->setSpacing(4);
    row3->addWidget(new QLabel(tr("Min price"), this));
    m_spinBoxPriceMin = new QDoubleSpinBox(this);
    m_spinBoxPriceMin->setObjectName(QStringLiteral("spinBoxPriceMin"));
    row3->addWidget(m_spinBoxPriceMin);

    row3->addWidget(new QLabel(tr("Max price"), this));
    m_spinBoxPriceMax = new QDoubleSpinBox(this);
    m_spinBoxPriceMax->setObjectName(QStringLiteral("spinBoxPriceMax"));
    row3->addWidget(m_spinBoxPriceMax);

    for (auto *spin : {m_spinBoxPriceMin, m_spinBoxPriceMax})
    {
        spin->setRange(0.0, 100000000.0);
        spin->setDecimals(2);
        spin->setSpecialValueText(tr("Any"));
        spin->setSuffix(QStringLiteral(" EUR"));
        spin->setMaximumWidth(112);
    }

    m_buttonResetFilter = new QPushButton(tr("Reset"), this);
    m_buttonResetFilter->setObjectName(QStringLiteral("buttonResetFilter"));
    m_buttonResetFilter->setToolTip(tr("Clear all criteria in the active filter preset"));
    row3->addWidget(m_buttonResetFilter);

    row3->addStretch(1);

    m_labelMatchCount = new QLabel(this);
    m_labelMatchCount->setObjectName(QStringLiteral("labelFilterMatchCount"));
    m_labelMatchCount->setStyleSheet(QStringLiteral("color: #9ca3af; font-size: 11px;"));
    row3->addWidget(m_labelMatchCount);
    root->addLayout(row3);

    // Signals
    connect(m_comboBoxFilters, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int idx) {
        if (!m_loading)
        {
            loadPreset(idx);
        }
    });
    connect(m_comboBoxProductType, &ProductTypeSelector::selectionChanged,
            this, &ProductFilterWidget::onControlEdited);
    connect(m_lineEditSkuToContain, &QLineEdit::textChanged,
            this, &ProductFilterWidget::onControlEdited);
    connect(m_lineEditTitle, &QLineEdit::textChanged,
            this, &ProductFilterWidget::onControlEdited);
    connect(m_comboBoxRegion, &QComboBox::currentTextChanged,
            this, &ProductFilterWidget::onControlEdited);
    connect(m_spinBoxPriceMin, qOverload<double>(&QDoubleSpinBox::valueChanged),
            this, &ProductFilterWidget::onControlEdited);
    connect(m_spinBoxPriceMax, qOverload<double>(&QDoubleSpinBox::valueChanged),
            this, &ProductFilterWidget::onControlEdited);

    connect(m_buttonAddNewFilter, &QPushButton::clicked,
            this, &ProductFilterWidget::onAddNewFilter);
    connect(m_buttonEditFilters, &QPushButton::clicked,
            this, &ProductFilterWidget::onEditFilters);
    connect(m_buttonResetFilter, &QPushButton::clicked,
            this, &ProductFilterWidget::resetCurrentFilter);
}

ProductFilterWidget::~ProductFilterWidget() = default;

void ProductFilterWidget::configurePersistenceFile(const QString &iniFilePath, const QString &prefix,
                                                   const QJsonArray &seedPresets)
{
    if (iniFilePath.trimmed().isEmpty())
    {
        m_ownedSettings.reset();
        configurePersistence(nullptr, prefix, seedPresets);
        return;
    }
    m_ownedSettings = std::make_unique<QSettings>(iniFilePath, QSettings::IniFormat);
    configurePersistence(m_ownedSettings.get(), prefix, seedPresets);
}

void ProductFilterWidget::configurePersistence(QSettings *settings, const QString &prefix,
                                               const QJsonArray &seedPresets)
{
    if (settings != m_ownedSettings.get())
    {
        m_ownedSettings.reset();
    }
    m_settings = settings;
    m_prefix = prefix;

    const QSignalBlocker blocker(m_comboBoxFilters);
    m_loading = true;
    m_comboBoxFilters->clear();
    m_filters = m_settings
        ? QJsonDocument::fromJson(m_settings->value(m_prefix + QStringLiteral("/filters")).toByteArray()).array()
        : QJsonArray{};
    if (m_filters.isEmpty())
    {
        if (!seedPresets.isEmpty())
        {
            m_filters = seedPresets;
        }
        else
        {
            m_filters.append(QJsonObject{{QStringLiteral("name"), QStringLiteral("Default")}});
        }
    }

    // Index 0 is always the canonical Default filter.
    auto first = m_filters[0].toObject();
    if (first.value(QStringLiteral("name")).toString() != QStringLiteral("Default"))
    {
        if (first.contains(QStringLiteral("name"))
            && !first.value(QStringLiteral("name")).toString().isEmpty()
            && !seedPresets.isEmpty())
        {
            m_filters.prepend(QJsonObject{{QStringLiteral("name"), QStringLiteral("Default")}});
        }
        else
        {
            first.insert(QStringLiteral("name"), QStringLiteral("Default"));
            m_filters[0] = first;
        }
    }
    else
    {
        first.insert(QStringLiteral("name"), QStringLiteral("Default"));
        m_filters[0] = first;
    }

    for (const auto &f : m_filters)
    {
        m_comboBoxFilters->addItem(f.toObject().value(QStringLiteral("name")).toString());
    }

    const int savedIdx = m_settings ? m_settings->value(m_prefix + QStringLiteral("/filterIndex"), 0).toInt() : 0;
    const int selected = qBound(0, savedIdx, m_filters.size() - 1);
    m_comboBoxFilters->setCurrentIndex(selected);
    m_loading = false;
}

void ProductFilterWidget::loadCurrentPreset()
{
    loadPreset(m_comboBoxFilters->currentIndex());
}

void ProductFilterWidget::loadPreset(int index)
{
    if (index < 0 || index >= m_filters.size())
    {
        return;
    }
    m_loading = true;
    const auto o = m_filters[index].toObject();
    {
        const QSignalBlocker bFilters(m_comboBoxFilters);
        const QSignalBlocker bRegion(m_comboBoxRegion);
        const QSignalBlocker bSku(m_lineEditSkuToContain);
        const QSignalBlocker bTitle(m_lineEditTitle);
        const QSignalBlocker bType(m_comboBoxProductType);
        const QSignalBlocker bMin(m_spinBoxPriceMin);
        const QSignalBlocker bMax(m_spinBoxPriceMax);

        m_comboBoxFilters->setCurrentIndex(index);
        m_comboBoxRegion->setCurrentIndex(
            qMax(0, m_comboBoxRegion->findData(o.value(QStringLiteral("region")).toString())));
        m_lineEditSkuToContain->setText(o.value(QStringLiteral("sku")).toString());
        m_lineEditTitle->setText(o.value(QStringLiteral("title")).toString());

        QStringList types;
        if (o.contains(QStringLiteral("types")))
        {
            for (const auto &value : o.value(QStringLiteral("types")).toArray())
            {
                if (value.isString() && !value.toString().trimmed().isEmpty())
                {
                    types << value.toString().trimmed();
                }
            }
        }
        else if (!o.value(QStringLiteral("type")).toString().trimmed().isEmpty())
        {
            types << o.value(QStringLiteral("type")).toString().trimmed();
        }
        m_comboBoxProductType->setSelectedValues(types);

        m_spinBoxPriceMin->setValue(o.value(QStringLiteral("min")).toDouble(0.0));
        m_spinBoxPriceMax->setValue(o.value(QStringLiteral("max")).toDouble(0.0));
    }
    m_loading = false;
    persistSettings();
    emit filterChanged();
}

void ProductFilterWidget::saveCurrentPreset()
{
    if (m_loading)
    {
        return;
    }
    const int i = m_comboBoxFilters->currentIndex();
    if (i < 0 || i >= m_filters.size())
    {
        return;
    }
    const auto f = currentFilter();
    auto o = m_filters[i].toObject();
    o.insert(QStringLiteral("region"), f.region);
    o.insert(QStringLiteral("sku"), f.sku);
    o.insert(QStringLiteral("title"), f.title);
    o.remove(QStringLiteral("type"));
    o.insert(QStringLiteral("types"), QJsonArray::fromStringList(f.productTypes));
    o.insert(QStringLiteral("min"), f.minPrice);
    o.insert(QStringLiteral("max"), f.maxPrice);
    m_filters[i] = o;
    persistSettings();
}

void ProductFilterWidget::persistSettings()
{
    if (!m_settings || m_prefix.isEmpty())
    {
        return;
    }
    m_settings->setValue(m_prefix + QStringLiteral("/filters"),
                         QJsonDocument(m_filters).toJson(QJsonDocument::Compact));
    m_settings->setValue(m_prefix + QStringLiteral("/filterIndex"),
                         m_comboBoxFilters->currentIndex());
    m_settings->sync();
}

void ProductFilterWidget::resetCurrentFilter()
{
    m_loading = true;
    {
        const QSignalBlocker bRegion(m_comboBoxRegion);
        const QSignalBlocker bSku(m_lineEditSkuToContain);
        const QSignalBlocker bTitle(m_lineEditTitle);
        const QSignalBlocker bType(m_comboBoxProductType);
        const QSignalBlocker bMin(m_spinBoxPriceMin);
        const QSignalBlocker bMax(m_spinBoxPriceMax);

        m_comboBoxRegion->setCurrentIndex(0);
        m_lineEditSkuToContain->clear();
        m_lineEditTitle->clear();
        m_comboBoxProductType->setSelectedValues({});
        m_spinBoxPriceMin->setValue(0.0);
        m_spinBoxPriceMax->setValue(0.0);
    }
    m_loading = false;
    saveCurrentPreset();
    emit filterChanged();
}

ProductFilterWidget::Filter ProductFilterWidget::currentFilter() const
{
    Filter f;
    f.region = m_comboBoxRegion->currentData().toString();
    f.sku = m_lineEditSkuToContain->text().trimmed();
    f.title = m_lineEditTitle->text().trimmed();
    f.productTypes = m_comboBoxProductType->selectedValues();
    f.minPrice = m_spinBoxPriceMin->value();
    f.maxPrice = m_spinBoxPriceMax->value();
    return f;
}

bool ProductFilterWidget::hasValidBounds() const
{
    const auto f = currentFilter();
    if (f.maxPrice > 0.0 && f.minPrice > f.maxPrice)
    {
        return false;
    }
    return true;
}

QStringList ProductFilterWidget::activeFilterSummaryLines() const
{
    const auto f = currentFilter();
    QStringList lines;
    if (!f.region.isEmpty())
    {
        lines << tr("Region: %1").arg(m_comboBoxRegion->currentText());
    }
    if (!f.sku.isEmpty())
    {
        lines << tr("SKU contains: %1").arg(f.sku);
    }
    if (!f.title.isEmpty())
    {
        lines << tr("Title contains: %1").arg(f.title);
    }
    if (!f.productTypes.isEmpty())
    {
        lines << tr("Product type: %1").arg(f.productTypes.join(QStringLiteral(", ")));
    }
    if (f.minPrice > 0.0 || f.maxPrice > 0.0)
    {
        lines << tr("Price: %1 – %2 EUR")
                     .arg(f.minPrice > 0.0 ? QString::number(f.minPrice, 'f', 2) : tr("Any"),
                          f.maxPrice > 0.0 ? QString::number(f.maxPrice, 'f', 2) : tr("Any"));
    }
    return lines;
}

bool ProductFilterWidget::matchesProduct(const QJsonObject &product) const
{
    if (product.isEmpty())
    {
        return false;
    }
    const Filter f = currentFilter();

    if (!f.sku.isEmpty())
    {
        bool skuMatched = false;
        const auto checkSkuLike = [&](const QString &candidate) {
            if (!candidate.isEmpty() && candidate.contains(f.sku, Qt::CaseInsensitive))
            {
                skuMatched = true;
            }
        };
        checkSkuLike(product.value(QStringLiteral("sku")).toString());
        checkSkuLike(product.value(QStringLiteral("asin")).toString());
        if (!skuMatched)
        {
            for (const auto &v : product.value(QStringLiteral("variants")).toArray())
            {
                const QJsonObject var = v.toObject();
                checkSkuLike(var.value(QStringLiteral("sku")).toString());
                checkSkuLike(var.value(QStringLiteral("asin")).toString());
                if (skuMatched)
                {
                    break;
                }
            }
        }
        if (!skuMatched)
        {
            return false;
        }
    }

    if (!f.title.isEmpty())
    {
        const QString disp = ResearchStore::productDisplayName(product);
        const QString title = product.value(QStringLiteral("title")).toString();
        const QString custom = product.value(QStringLiteral("customName")).toString();
        if (!disp.contains(f.title, Qt::CaseInsensitive)
            && !title.contains(f.title, Qt::CaseInsensitive)
            && !custom.contains(f.title, Qt::CaseInsensitive))
        {
            return false;
        }
    }

    if (!f.productTypes.isEmpty())
    {
        bool typeMatched = false;
        const auto checkType = [&](const QString &candidate) {
            const QString clean = candidate.trimmed();
            if (!clean.isEmpty() && f.productTypes.contains(clean, Qt::CaseInsensitive))
            {
                typeMatched = true;
            }
        };
        for (const auto &v : product.value(QStringLiteral("categories")).toArray())
        {
            checkType(v.toString());
        }
        checkType(product.value(QStringLiteral("category")).toString());
        checkType(product.value(QStringLiteral("customProductType")).toString());
        checkType(ResearchStore::productEffectiveType(product));
        if (!typeMatched)
        {
            return false;
        }
    }

    if (!f.region.isEmpty())
    {
        const QString regPrimary = ResearchStore::regionForMarketplace(
            product.value(QStringLiteral("marketplace")).toString());
        const QString regPrice = ResearchStore::regionForMarketplace(
            product.value(QStringLiteral("priceMarketplace")).toString());
        if (regPrimary.compare(f.region, Qt::CaseInsensitive) != 0
            && regPrice.compare(f.region, Qt::CaseInsensitive) != 0)
        {
            return false;
        }
    }

    if (f.minPrice > 0.0 || f.maxPrice > 0.0)
    {
        const double price = ResearchStore::productEffectivePrice(product);
        if (!std::isfinite(price) || price <= 0.0)
        {
            return false;
        }
        if (f.minPrice > 0.0 && price + 1e-6 < f.minPrice)
        {
            return false;
        }
        if (f.maxPrice > 0.0 && price - 1e-6 > f.maxPrice)
        {
            return false;
        }
    }

    return true;
}

void ProductFilterWidget::setAvailableTypes(const QSet<QString> &types)
{
    m_comboBoxProductType->setChoices(types);
}

void ProductFilterWidget::setWorkspaceBrand(const QString &brand)
{
    const QString clean = brand.trimmed();
    if (clean.isEmpty())
    {
        m_labelWorkspaceBrand->setVisible(false);
        m_labelWorkspaceBrand->clear();
    }
    else
    {
        m_labelWorkspaceBrand->setText(tr("Brand: %1").arg(clean));
        m_labelWorkspaceBrand->setToolTip(
            tr("This working directory is locked to brand \"%1\" (change in Settings).").arg(clean));
        m_labelWorkspaceBrand->setVisible(true);
    }
}

void ProductFilterWidget::setMatchCount(int matched, int total)
{
    if (!m_labelMatchCount)
    {
        return;
    }
    if (total <= 0)
    {
        m_labelMatchCount->setText(tr("0 products"));
    }
    else if (matched == total)
    {
        m_labelMatchCount->setText(tr("%1 products").arg(total));
    }
    else
    {
        m_labelMatchCount->setText(tr("%1 / %2 products").arg(matched).arg(total));
    }
}

void ProductFilterWidget::insertTopBarWidget(QWidget *widget)
{
    if (!widget || !m_topBarLayout)
    {
        return;
    }
    m_topBarLayout->addWidget(widget);
}

bool ProductFilterWidget::addPreset(const QString &name)
{
    const QString clean = name.trimmed();
    if (clean.isEmpty() || m_comboBoxFilters->findText(clean, Qt::MatchFixedString) >= 0)
    {
        return false;
    }
    saveCurrentPreset();
    auto f = m_filters[qMax(0, m_comboBoxFilters->currentIndex())].toObject();
    f.insert(QStringLiteral("name"), clean);
    m_filters.append(f);
    {
        const QSignalBlocker block(m_comboBoxFilters);
        m_comboBoxFilters->addItem(clean);
        m_comboBoxFilters->setCurrentIndex(m_filters.size() - 1);
    }
    saveCurrentPreset();
    return true;
}

bool ProductFilterWidget::renamePreset(int index, const QString &newName)
{
    const QString clean = newName.trimmed();
    if (index <= 0 || index >= m_filters.size() || clean.isEmpty())
    {
        return false;
    }
    if (m_comboBoxFilters->findText(clean, Qt::MatchFixedString) >= 0)
    {
        return false;
    }
    auto f = m_filters[index].toObject();
    f.insert(QStringLiteral("name"), clean);
    m_filters[index] = f;
    m_comboBoxFilters->setItemText(index, clean);
    saveCurrentPreset();
    return true;
}

bool ProductFilterWidget::deletePreset(int index)
{
    if (index <= 0 || index >= m_filters.size())
    {
        return false;
    }
    {
        const QSignalBlocker selectionSignals(m_comboBoxFilters);
        m_loading = true;
        m_filters.removeAt(index);
        m_comboBoxFilters->removeItem(index);
        m_comboBoxFilters->setCurrentIndex(0);
        m_loading = false;
    }
    loadPreset(0);
    return true;
}

int ProductFilterWidget::currentPresetIndex() const
{
    return m_comboBoxFilters ? m_comboBoxFilters->currentIndex() : -1;
}

QString ProductFilterWidget::currentPresetName() const
{
    return m_comboBoxFilters ? m_comboBoxFilters->currentText() : QString{};
}

void ProductFilterWidget::onControlEdited()
{
    if (m_loading)
    {
        return;
    }
    saveCurrentPreset();
    emit filterChanged();
}

void ProductFilterWidget::onAddNewFilter()
{
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("New filter"), tr("Name"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || name.isEmpty())
    {
        return;
    }
    if (!addPreset(name))
    {
        QMessageBox::information(this, tr("Filter"), tr("That name already exists."));
    }
}

void ProductFilterWidget::onEditFilters()
{
    QMenu menu;
    auto *rename = menu.addAction(tr("Rename selected filter"));
    auto *remove = menu.addAction(tr("Delete selected filter"));
    const int selected = m_comboBoxFilters->currentIndex();
    rename->setEnabled(selected > 0);
    remove->setEnabled(selected > 0);
    auto *action = menu.exec(m_buttonEditFilters->mapToGlobal(QPoint(0, m_buttonEditFilters->height())));
    if (!action)
    {
        return;
    }
    if (action == rename)
    {
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, tr("Rename filter"), tr("Name"), QLineEdit::Normal,
            m_comboBoxFilters->currentText(), &ok).trimmed();
        if (ok && !name.isEmpty())
        {
            renamePreset(selected, name);
        }
    }
    else if (action == remove)
    {
        deletePreset(selected);
    }
}
