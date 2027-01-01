#include "PaneSettings.h"
#include "ui_PaneSettings.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include "AvailableCliTable.h"
#include "gui/ProductTypeSelector.h"
#include "model/research/McpCatalogClient.h"
#include "model/research/ProductSource.h"
#include "model/research/ResearchStore.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"

PaneSettings::PaneSettings(TableGenerationSettings *generationSettings,
                           AvailableCliTable *availableClis,
                           QWidget *parent,
                           ResearchStore *researchStore)
    : QWidget(parent)
    , ui(new Ui::PaneSettings)
    , m_generationSettings(generationSettings)
    , m_availableClis(availableClis ? availableClis : new AvailableCliTable(this))
    , m_researchStore(researchStore)
{
    ui->setupUi(this);

    if (m_researchStore)
    {
        _buildWorkspaceScopeUi();
        connect(m_researchStore, &ResearchStore::changed,
                this, &PaneSettings::_refreshWorkspaceScopeUi);
        _refreshWorkspaceScopeUi();
    }

    ui->tableViewClis->setModel(m_availableClis);
    ui->tableViewClis->horizontalHeader()->setStretchLastSection(true);
    ui->tableViewClis->resizeColumnToContents(AvailableCliTable::ColName);

    _buildRoutingUi();

    ui->tableViewGenerationSettings->setModel(m_generationSettings);
    ui->tableViewGenerationSettings->horizontalHeader()->setSectionResizeMode(
        TableGenerationSettings::IND_SETTING, QHeaderView::Stretch);
    ui->tableViewGenerationSettings->resizeColumnToContents(
        TableGenerationSettings::IND_GENERATOR);

    if (m_generationSettings)
    {
        connect(m_generationSettings, &TableGenerationSettings::routingChanged,
                this, &PaneSettings::_refreshRoutingUi);
        _refreshRoutingUi();
    }
}

PaneSettings::~PaneSettings()
{
    delete ui;
}

void PaneSettings::_buildWorkspaceScopeUi()
{
    auto *group = new QGroupBox(
        tr("Workspace Brand, Language && Default Categories (One Brand && One Language per Working Directory)"),
        this);
    group->setObjectName(QStringLiteral("groupWorkspaceScope"));
    auto *groupLayout = new QVBoxLayout(group);

    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("Brand:"), group));

    m_comboWorkspaceBrand = new QComboBox(group);
    m_comboWorkspaceBrand->setObjectName(QStringLiteral("comboWorkspaceBrand"));
    m_comboWorkspaceBrand->setEditable(true);
    m_comboWorkspaceBrand->setInsertPolicy(QComboBox::NoInsert);
    m_comboWorkspaceBrand->setMinimumContentsLength(12);
    m_comboWorkspaceBrand->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    if (auto *le = m_comboWorkspaceBrand->lineEdit())
    {
        le->setPlaceholderText(tr("Single brand (e.g. Pradize)"));
    }
    m_comboWorkspaceBrand->setToolTip(
        tr("Each working directory is bound to one and only one brand so imported catalog products stay relevant."));
    row->addWidget(m_comboWorkspaceBrand, 1);

    row->addWidget(new QLabel(tr("Language:"), group));
    m_comboWorkspaceLanguage = new QComboBox(group);
    m_comboWorkspaceLanguage->setObjectName(QStringLiteral("comboWorkspaceLanguage"));
    m_comboWorkspaceLanguage->setEditable(true);
    m_comboWorkspaceLanguage->setInsertPolicy(QComboBox::NoInsert);
    m_comboWorkspaceLanguage->setMinimumContentsLength(11);
    m_comboWorkspaceLanguage->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboWorkspaceLanguage->addItems({
        QStringLiteral("English (US)"),
        QStringLiteral("English (UK)"),
        QStringLiteral("French"),
        QStringLiteral("Spanish"),
        QStringLiteral("German"),
        QStringLiteral("Italian"),
        QStringLiteral("Portuguese")
    });
    m_comboWorkspaceLanguage->setToolTip(
        tr("Single language for this working directory. All actor voices, spoken dialogue, subtitles, hooks, and captions are always produced in this language."));
    row->addWidget(m_comboWorkspaceLanguage, 1);

    row->addWidget(new QLabel(tr("Categories:"), group));
    m_selectorWorkspaceCategories = new ProductTypeSelector(group);
    m_selectorWorkspaceCategories->setObjectName(QStringLiteral("selectorWorkspaceCategories"));
    m_selectorWorkspaceCategories->setToolTip(
        tr("Optional default product categories for this working directory. Leave as All to include every category of the selected brand."));
    row->addWidget(m_selectorWorkspaceCategories, 1);

    m_btnSaveWorkspaceScope = new QPushButton(tr("Save Workspace"), group);
    m_btnSaveWorkspaceScope->setObjectName(QStringLiteral("buttonSaveWorkspaceScope"));
    row->addWidget(m_btnSaveWorkspaceScope);

    m_btnReimportScopedCatalog = new QPushButton(tr("Re-import Catalog"), group);
    m_btnReimportScopedCatalog->setObjectName(QStringLiteral("buttonReimportScopedCatalog"));
    m_btnReimportScopedCatalog->setToolTip(
        tr("Re-reads the configured AmazonTemplate3 working directory using this workspace's brand and optional categories."));
    row->addWidget(m_btnReimportScopedCatalog);

    groupLayout->addLayout(row);

    auto *mcpRow = new QHBoxLayout;
    mcpRow->addWidget(new QLabel(tr("Major Product Type:"), group));
    m_comboWorkspaceMajorProductType = new QComboBox(group);
    m_comboWorkspaceMajorProductType->setObjectName(QStringLiteral("comboWorkspaceMajorProductType"));
    for (const auto &opt : McpCatalogClient::majorProductTypeOptions())
    {
        m_comboWorkspaceMajorProductType->addItem(opt.second, opt.first);
    }
    m_comboWorkspaceMajorProductType->setToolTip(
        tr("Primary product focus for this working directory (used by MCP auto-selection). "
           "Strategies without 'Pick all product types' enabled stay focused on this major type (e.g. mostly Heels)."));
    mcpRow->addWidget(m_comboWorkspaceMajorProductType, 1);

    mcpRow->addWidget(new QLabel(tr("MCP Endpoint:"), group));
    m_editWorkspaceMcpEndpoint = new QLineEdit(group);
    m_editWorkspaceMcpEndpoint->setObjectName(QStringLiteral("editWorkspaceMcpEndpoint"));
    m_editWorkspaceMcpEndpoint->setPlaceholderText(QStringLiteral("https://pradize.com/mcp/v1/"));
    m_editWorkspaceMcpEndpoint->setToolTip(
        tr("Store MCP Streamable-HTTP catalog endpoint (e.g. https://pradize.com/mcp/v1/)."));
    mcpRow->addWidget(m_editWorkspaceMcpEndpoint, 1);

    mcpRow->addWidget(new QLabel(tr("MCP Token (optional):"), group));
    m_editWorkspaceMcpToken = new QLineEdit(group);
    m_editWorkspaceMcpToken->setObjectName(QStringLiteral("editWorkspaceMcpToken"));
    m_editWorkspaceMcpToken->setEchoMode(QLineEdit::Password);
    m_editWorkspaceMcpToken->setPlaceholderText(tr("pmcp_... (leave blank for anonymous)"));
    m_editWorkspaceMcpToken->setToolTip(
        tr("Optional read-only Bearer token (e.g. from https://pradize.com/admin/mcp/) for exact sales metrics and 600 req/hr rate limits. Stored locally in settings.ini."));
    mcpRow->addWidget(m_editWorkspaceMcpToken, 1);
    groupLayout->addLayout(mcpRow);

    m_labelWorkspaceScopeStatus = new QLabel(group);
    m_labelWorkspaceScopeStatus->setObjectName(QStringLiteral("labelWorkspaceScopeStatus"));
    m_labelWorkspaceScopeStatus->setWordWrap(true);
    groupLayout->addWidget(m_labelWorkspaceScopeStatus);

    if (auto *vLayout = qobject_cast<QVBoxLayout *>(layout()))
    {
        vLayout->insertWidget(0, group);
    }

    connect(m_comboWorkspaceBrand, &QComboBox::currentTextChanged,
            this, [this](const QString &) {
        if (!m_updatingWorkspaceUi)
        {
            _refreshWorkspaceCategoryChoices();
        }
    });
    connect(m_btnSaveWorkspaceScope, &QPushButton::clicked,
            this, &PaneSettings::_saveWorkspaceScope);
    connect(m_btnReimportScopedCatalog, &QPushButton::clicked,
            this, &PaneSettings::_reimportScopedCatalog);
}

void PaneSettings::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!m_externalFacetsLoaded)
    {
        _ensureExternalFacetsLoaded();
    }
}

void PaneSettings::_ensureExternalFacetsLoaded()
{
    m_externalFacetsLoaded = true;
    if (!m_researchStore)
    {
        return;
    }
    const QString srcDir = m_researchStore->lastProductDirectory().trimmed();
    if (srcDir.isEmpty() || !QDir(srcDir).exists() || srcDir == m_cachedFacetsDir)
    {
        return;
    }
    if (const auto *source = ProductSource::all().value(QStringLiteral("amazon-template3")))
    {
        const auto facets = source->discoverFacets(srcDir);
        m_cachedFacetsDir = srcDir;
        m_cachedExternalBrands = facets.brands;
        m_cachedExternalCategories = facets.categories;
        _refreshWorkspaceScopeUi();
    }
}

void PaneSettings::_refreshWorkspaceCategoryChoices()
{
    if (!m_researchStore || !m_selectorWorkspaceCategories || !m_comboWorkspaceBrand)
    {
        return;
    }
    const QString chosenBrand = m_comboWorkspaceBrand->currentText().trimmed();
    QSet<QString> categories;
    for (const QJsonValue &v : m_researchStore->allStoredProducts())
    {
        const QJsonObject p = v.toObject();
        const QString b = p.value(QStringLiteral("brand")).toString().trimmed();
        if (!chosenBrand.isEmpty() && b.compare(chosenBrand, Qt::CaseInsensitive) != 0)
        {
            continue;
        }
        const QString singleCat = p.value(QStringLiteral("category")).toString().trimmed();
        if (!singleCat.isEmpty())
        {
            categories.insert(singleCat);
        }
        for (const QJsonValue &cv : p.value(QStringLiteral("categories")).toArray())
        {
            const QString c = cv.toString().trimmed();
            if (!c.isEmpty())
            {
                categories.insert(c);
            }
        }
    }
    for (const QString &cat : m_cachedExternalCategories)
    {
        if (!cat.trimmed().isEmpty())
        {
            categories.insert(cat.trimmed());
        }
    }
    const QSignalBlocker block(m_selectorWorkspaceCategories);
    m_selectorWorkspaceCategories->setChoices(categories);
}

void PaneSettings::_refreshWorkspaceScopeUi()
{
    if (!m_researchStore || !m_comboWorkspaceBrand || !m_selectorWorkspaceCategories)
    {
        return;
    }
    m_updatingWorkspaceUi = true;

    QSet<QString> brands;
    for (const QJsonValue &v : m_researchStore->allStoredProducts())
    {
        const QString b = v.toObject().value(QStringLiteral("brand")).toString().trimmed();
        if (!b.isEmpty())
        {
            brands.insert(b);
        }
    }
    const QString srcDir = m_researchStore->lastProductDirectory().trimmed();
    for (const QString &b : m_cachedExternalBrands)
    {
        if (!b.trimmed().isEmpty())
        {
            brands.insert(b.trimmed());
        }
    }
    const QString currentBrand = m_researchStore->workspaceBrand();
    if (!currentBrand.isEmpty())
    {
        brands.insert(currentBrand);
    }

    QStringList sortedBrands = brands.values();
    sortedBrands.sort(Qt::CaseInsensitive);

    {
        const QSignalBlocker block(m_comboWorkspaceBrand);
        m_comboWorkspaceBrand->clear();
        m_comboWorkspaceBrand->addItem(QString{});
        for (const QString &b : sortedBrands)
        {
            m_comboWorkspaceBrand->addItem(b, b);
        }
        m_comboWorkspaceBrand->setCurrentText(currentBrand);
    }

    _refreshWorkspaceCategoryChoices();
    if (m_comboWorkspaceLanguage)
    {
        const QSignalBlocker block(m_comboWorkspaceLanguage);
        m_comboWorkspaceLanguage->setCurrentText(m_researchStore->workspaceLanguage());
    }
    {
        const QSignalBlocker block(m_selectorWorkspaceCategories);
        m_selectorWorkspaceCategories->setSelectedValues(m_researchStore->workspaceCategories());
    }
    if (m_comboWorkspaceMajorProductType)
    {
        const QSignalBlocker block(m_comboWorkspaceMajorProductType);
        const int idx = m_comboWorkspaceMajorProductType->findData(m_researchStore->workspaceMajorProductType());
        m_comboWorkspaceMajorProductType->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    if (m_editWorkspaceMcpEndpoint)
    {
        const QSignalBlocker block(m_editWorkspaceMcpEndpoint);
        m_editWorkspaceMcpEndpoint->setText(m_researchStore->workspaceMcpEndpoint());
    }
    if (m_editWorkspaceMcpToken)
    {
        const QSignalBlocker block(m_editWorkspaceMcpToken);
        m_editWorkspaceMcpToken->setText(m_researchStore->workspaceMcpToken());
    }

    const int visibleCount = m_researchStore->products().size();
    const int storedCount = m_researchStore->allStoredProducts().size();
    if (m_btnReimportScopedCatalog)
    {
        m_btnReimportScopedCatalog->setEnabled(!srcDir.isEmpty() && QDir(srcDir).exists());
    }

    if (m_labelWorkspaceScopeStatus)
    {
        const QString brandLabel = currentBrand.isEmpty() ? tr("(Unrestricted — any brand)") : currentBrand;
        const QString langLabel = m_researchStore->workspaceLanguage();
        const QString majorLabel = McpCatalogClient::majorProductTypeLabel(m_researchStore->workspaceMajorProductType());
        const QString mcpLabel = m_researchStore->workspaceMcpEndpoint().isEmpty()
            ? tr("Disabled")
            : (m_researchStore->workspaceMcpToken().isEmpty()
                   ? tr("%1 (anonymous)").arg(m_researchStore->workspaceMcpEndpoint())
                   : tr("%1 (authenticated)").arg(m_researchStore->workspaceMcpEndpoint()));
        const QStringList cats = m_researchStore->workspaceCategories();
        const QString catLabel = cats.isEmpty() ? tr("All categories") : cats.join(QStringLiteral(", "));
        m_labelWorkspaceScopeStatus->setText(
            tr("Active workspace: Brand = %1 · Major Type = %2 · Language = %3 · Categories = %4 · MCP = %5 · Showing %6 of %7 stored catalog products (saved in settings.ini).")
                .arg(brandLabel, majorLabel, langLabel, catLabel, mcpLabel)
                .arg(visibleCount)
                .arg(storedCount));
    }

    m_updatingWorkspaceUi = false;
}

void PaneSettings::_saveWorkspaceScope()
{
    if (!m_researchStore || !m_comboWorkspaceBrand || !m_selectorWorkspaceCategories)
    {
        return;
    }
    const QString brand = m_comboWorkspaceBrand->currentText().trimmed();
    const QString language = m_comboWorkspaceLanguage ? m_comboWorkspaceLanguage->currentText().trimmed() : QString{};
    const QStringList categories = m_selectorWorkspaceCategories->selectedValues();
    const QString majorType = m_comboWorkspaceMajorProductType
        ? m_comboWorkspaceMajorProductType->currentData().toString().trimmed()
        : QString{};
    const QString mcpEndpoint = m_editWorkspaceMcpEndpoint ? m_editWorkspaceMcpEndpoint->text().trimmed() : QString{};
    const QString mcpToken = m_editWorkspaceMcpToken ? m_editWorkspaceMcpToken->text().trimmed() : QString{};
    if (!m_researchStore->setWorkspaceScope(brand, categories, language, majorType, mcpEndpoint, mcpToken, true))
    {
        QMessageBox::warning(this, tr("Workspace scope"), m_researchStore->lastError());
        return;
    }
    _refreshWorkspaceScopeUi();
}

void PaneSettings::_reimportScopedCatalog()
{
    if (!m_researchStore)
    {
        return;
    }
    _saveWorkspaceScope();
    const QString srcDir = m_researchStore->lastProductDirectory().trimmed();
    if (srcDir.isEmpty() || !QDir(srcDir).exists())
    {
        QMessageBox::information(
            this,
            tr("No catalog source configured"),
            tr("Import products once from the Research tab to link an AmazonTemplate3 working directory."));
        return;
    }
    const auto *source = ProductSource::all().value(QStringLiteral("amazon-template3"));
    if (!source)
    {
        return;
    }
    ProductSource::ScopeFilter scope;
    scope.brand = m_researchStore->workspaceBrand();
    scope.allowedCategories = m_researchStore->workspaceCategories();
    const auto result = source->read(srcDir, scope);
    if (!result.error.isEmpty())
    {
        QMessageBox::warning(this, tr("Catalog re-import failed"), result.error);
        return;
    }
    const QString canonicalDir = QFileInfo(srcDir).canonicalFilePath();
    if (!m_researchStore->replaceProducts(result.products, canonicalDir))
    {
        QMessageBox::warning(this, tr("Could not save imported products"), m_researchStore->lastError());
        return;
    }
    _refreshWorkspaceScopeUi();
    if (m_labelWorkspaceScopeStatus)
    {
        m_labelWorkspaceScopeStatus->setText(
            tr("Re-imported %1 product groups for Brand = %2 (skipped %3 records outside workspace scope).")
                .arg(result.products.size())
                .arg(scope.brand.isEmpty() ? tr("Any") : scope.brand)
                .arg(result.skippedByWorkspaceScope));
    }
}

void PaneSettings::_buildRoutingUi()
{
    auto *group = new QGroupBox(
        tr("Video Generator Routing && Quota Failover (saved in working directory)"),
        this);
    group->setObjectName(QStringLiteral("groupVideoRouting"));
    auto *groupLayout = new QVBoxLayout(group);

    auto *topRow = new QHBoxLayout;
    auto *modeLabel = new QLabel(tr("Strategy:"), group);
    m_comboRoutingMode = new QComboBox(group);
    m_comboRoutingMode->setObjectName(QStringLiteral("comboVideoRoutingMode"));
    m_comboRoutingMode->addItem(
        tr("Primary first, then switch to next on quota limit"),
        static_cast<int>(TableGenerationSettings::RoutingMode::SequentialFailover));
    m_comboRoutingMode->addItem(
        tr("Weighted split (ponderated %), switch on quota limit"),
        static_cast<int>(TableGenerationSettings::RoutingMode::WeightedSplit));

    m_btnPresetFailover = new QPushButton(tr("Gemini → Flow on limit"), group);
    m_btnPresetFailover->setObjectName(QStringLiteral("btnPresetFailover"));
    m_btnPresetEqual = new QPushButton(tr("50 / 50 split"), group);
    m_btnPresetEqual->setObjectName(QStringLiteral("btnPresetEqualSplit"));

    topRow->addWidget(modeLabel);
    topRow->addWidget(m_comboRoutingMode, 1);
    topRow->addWidget(m_btnPresetFailover);
    topRow->addWidget(m_btnPresetEqual);
    groupLayout->addLayout(topRow);

    auto *hintLabel = new QLabel(
        tr("Set a weight for each registered video backend (0 disables it in Auto routing). "
           "If the sum is not 100, values are automatically ponderated (e.g. 80 and 80 = 50% / 50%)."),
        group);
    hintLabel->setWordWrap(true);
    groupLayout->addWidget(hintLabel);

    m_tableRoutingWeights = new QTableWidget(0, 3, group);
    m_tableRoutingWeights->setObjectName(QStringLiteral("tableVideoRoutingWeights"));
    m_tableRoutingWeights->setHorizontalHeaderLabels(
        {tr("Video Generator"), tr("Weight (%)"), tr("Effective Share")});
    m_tableRoutingWeights->verticalHeader()->setVisible(false);
    m_tableRoutingWeights->setSelectionMode(QAbstractItemView::NoSelection);
    m_tableRoutingWeights->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableRoutingWeights->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tableRoutingWeights->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tableRoutingWeights->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tableRoutingWeights->setMaximumHeight(140);
    groupLayout->addWidget(m_tableRoutingWeights);

    m_labelRoutingSummary = new QLabel(group);
    m_labelRoutingSummary->setObjectName(QStringLiteral("labelVideoRoutingSummary"));
    m_labelRoutingSummary->setWordWrap(true);
    groupLayout->addWidget(m_labelRoutingSummary);

    // Insert right above the per-backend settings label/table
    if (auto *vLayout = qobject_cast<QVBoxLayout *>(layout()))
    {
        const int insertIdx = vLayout->indexOf(ui->labelInfo);
        if (insertIdx >= 0)
        {
            vLayout->insertWidget(insertIdx, group);
        }
        else
        {
            vLayout->addWidget(group);
        }
    }

    connect(m_comboRoutingMode, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int idx) {
        if (m_updatingRoutingUi || !m_generationSettings || idx < 0)
        {
            return;
        }
        const auto mode = static_cast<TableGenerationSettings::RoutingMode>(
            m_comboRoutingMode->itemData(idx).toInt());
        m_generationSettings->setRoutingMode(mode);
    });

    connect(m_btnPresetFailover, &QPushButton::clicked, this, [this]() {
        if (!m_generationSettings)
        {
            return;
        }
        m_generationSettings->setRoutingMode(
            TableGenerationSettings::RoutingMode::SequentialFailover);
        const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
        for (const QString &id : m_generationSettings->registeredGeneratorIds())
        {
            const auto *gen = allGens.value(id);
            const int defaultWeight = gen ? gen->defaultUsageWeight() : 100;
            m_generationSettings->setUsageWeight(id, defaultWeight > 0 ? 100 : 0);
        }
    });

    connect(m_btnPresetEqual, &QPushButton::clicked, this, [this]() {
        if (!m_generationSettings)
        {
            return;
        }
        m_generationSettings->setRoutingMode(
            TableGenerationSettings::RoutingMode::WeightedSplit);
        const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
        const QStringList ids = m_generationSettings->registeredGeneratorIds();
        QStringList standardIds;
        for (const QString &id : ids)
        {
            const auto *gen = allGens.value(id);
            if (!gen || gen->defaultUsageWeight() > 0)
            {
                standardIds << id;
            }
        }
        const int each = standardIds.isEmpty() ? 50 : qMax(1, 100 / standardIds.size());
        for (const QString &id : ids)
        {
            m_generationSettings->setUsageWeight(id, standardIds.contains(id) ? each : 0);
        }
    });
}

void PaneSettings::_refreshRoutingUi()
{
    if (!m_generationSettings || !m_tableRoutingWeights || !m_comboRoutingMode)
    {
        return;
    }
    m_updatingRoutingUi = true;

    const int modeIdx = m_comboRoutingMode->findData(
        static_cast<int>(m_generationSettings->routingMode()));
    if (modeIdx >= 0)
    {
        const QSignalBlocker blocker(m_comboRoutingMode);
        m_comboRoutingMode->setCurrentIndex(modeIdx);
    }

    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    const QStringList ids = m_generationSettings->registeredGeneratorIds();
    const QMap<QString, double> shares = m_generationSettings->effectivePercentages();

    // Rebuild rows if generator list changed, otherwise update values in-place
    bool needsRebuild = (m_tableRoutingWeights->rowCount() != ids.size());
    if (!needsRebuild)
    {
        for (int r = 0; r < ids.size(); ++r)
        {
            const auto *item = m_tableRoutingWeights->item(r, 0);
            if (!item || item->data(Qt::UserRole).toString() != ids[r])
            {
                needsRebuild = true;
                break;
            }
        }
    }

    if (needsRebuild)
    {
        m_tableRoutingWeights->setRowCount(ids.size());
        for (int r = 0; r < ids.size(); ++r)
        {
            const QString id = ids[r];
            const auto *gen = allGens.value(id);
            auto *nameItem = new QTableWidgetItem(gen ? gen->getName() : id);
            nameItem->setData(Qt::UserRole, id);
            m_tableRoutingWeights->setItem(r, 0, nameItem);

            auto *spin = new QSpinBox(m_tableRoutingWeights);
            spin->setObjectName(QStringLiteral("spinVideoWeight_") + id);
            spin->setRange(0, 10000);
            spin->setSuffix(QStringLiteral(" %"));
            spin->setValue(m_generationSettings->usageWeight(id));
            connect(spin, qOverload<int>(&QSpinBox::valueChanged),
                    this, [this, id](int value) {
                if (!m_updatingRoutingUi && m_generationSettings)
                {
                    m_generationSettings->setUsageWeight(id, value);
                }
            });
            m_tableRoutingWeights->setCellWidget(r, 1, spin);

            auto *shareItem = new QTableWidgetItem;
            shareItem->setTextAlignment(Qt::AlignCenter);
            m_tableRoutingWeights->setItem(r, 2, shareItem);
        }
        const int rowHeight = m_tableRoutingWeights->verticalHeader()->defaultSectionSize();
        const int headerHeight = m_tableRoutingWeights->horizontalHeader()->height();
        m_tableRoutingWeights->setMinimumHeight(
            qMin(140, headerHeight + qMax(1, ids.size()) * rowHeight + 8));
    }

    for (int r = 0; r < ids.size(); ++r)
    {
        const QString id = ids[r];
        const int rawWeight = m_generationSettings->usageWeight(id);
        if (auto *spin = qobject_cast<QSpinBox *>(m_tableRoutingWeights->cellWidget(r, 1)))
        {
            if (spin->value() != rawWeight)
            {
                const QSignalBlocker blocker(spin);
                spin->setValue(rawWeight);
            }
        }
        if (auto *shareItem = m_tableRoutingWeights->item(r, 2))
        {
            const double pct = shares.value(id, 0.0);
            if (rawWeight == 0 && pct <= 0.0)
            {
                shareItem->setText(tr("Disabled (0%)"));
            }
            else
            {
                shareItem->setText(QStringLiteral("%1%").arg(pct, 0, 'f', 1));
            }
        }
    }

    if (m_labelRoutingSummary)
    {
        m_labelRoutingSummary->setText(
            tr("Active Auto routing: %1").arg(m_generationSettings->routingSummary()));
    }

    m_updatingRoutingUi = false;
}
