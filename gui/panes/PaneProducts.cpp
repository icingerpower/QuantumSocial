#include "PaneProducts.h"

#include "gui/DialogEditProductDetails.h"
#include "gui/ProductFilterWidget.h"
#include "model/research/ResearchStore.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QImageReader>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace {

QPixmap loadThumb(const QString &path, int w, int h)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
    {
        return {};
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (orig.isValid() && (orig.width() > w * 2 || orig.height() > h * 2))
    {
        reader.setScaledSize(orig.scaled(w, h, Qt::KeepAspectRatio));
    }
    const QImage img = reader.read();
    if (img.isNull())
    {
        return {};
    }
    return QPixmap::fromImage(img.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

} // namespace

PaneProducts::PaneProducts(ResearchStore *store, QWidget *parent)
    : QWidget(parent)
    , m_store(store)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // 1. Pricing-style ProductFilterWidget (filters the Available Amazon Products table)
    m_filterWidget = new ProductFilterWidget(this);
    m_filterWidget->setObjectName(QStringLiteral("paneProductsFilterWidget"));
    if (m_store)
    {
        m_filterWidget->setWorkspaceBrand(m_store->workspaceBrand());
        m_filterWidget->configurePersistenceFile(
            m_store->workspaceSettingsPath(),
            QStringLiteral("productsFilter"));
        m_filterWidget->loadCurrentPreset();
    }
    root->addWidget(m_filterWidget);

    // 2. Two tables separated by a horizontal QSplitter:
    //    Left  = Available Amazon Products (filtered; selected items are removed from here)
    //    Right = Selected Products (approved Amazon + manually added products)
    m_tablesSplitter = new QSplitter(Qt::Horizontal, this);
    m_tablesSplitter->setObjectName(QStringLiteral("splitterProductsTables"));
    m_tablesSplitter->setChildrenCollapsible(false);

    // --- Left Pane: Available Amazon Products ---
    auto *leftPanel = new QWidget(m_tablesSplitter);
    auto *leftLay = new QVBoxLayout(leftPanel);
    leftLay->setContentsMargins(0, 0, 4, 0);
    leftLay->setSpacing(4);

    auto *leftBar = new QHBoxLayout;
    leftBar->setSpacing(6);
    m_labelAvailableHeader = new QLabel(tr("Available Amazon Products"), leftPanel);
    m_labelAvailableHeader->setObjectName(QStringLiteral("labelProductsAvailableHeader"));
    m_labelAvailableHeader->setStyleSheet(QStringLiteral("font-weight: 700; color: #e5e7eb;"));
    m_labelAvailableHeader->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_btnSelectAmazon = new QPushButton(tr("→ Select"), leftPanel);
    m_btnSelectAmazon->setObjectName(QStringLiteral("buttonProductsSelectAmazon"));
    m_btnSelectAmazon->setToolTip(tr("Move selected Amazon product(s) to Selected Products (removes from Available)"));
    m_btnSelectAmazon->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 3px 10px; border-radius: 4px; }"));

    m_btnSelectAllFiltered = new QPushButton(tr("⇒ Select All Filtered"), leftPanel);
    m_btnSelectAllFiltered->setObjectName(QStringLiteral("buttonProductsSelectAllFiltered"));
    m_btnSelectAllFiltered->setToolTip(tr("Move all currently filtered Amazon products into Selected Products"));

    leftBar->addWidget(m_labelAvailableHeader, 1);
    leftBar->addWidget(m_btnSelectAmazon);
    leftBar->addWidget(m_btnSelectAllFiltered);
    leftLay->addLayout(leftBar);

    m_tableAvailable = new QTableWidget(0, 5, leftPanel);
    m_tableAvailable->setObjectName(QStringLiteral("tableProductsAvailable"));
    m_tableAvailable->setHorizontalHeaderLabels({
        tr("Amazon Product"), tr("Category"), tr("Price"), tr("SKU / ASIN"), tr("Region")
    });
    m_tableAvailable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableAvailable->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tableAvailable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableAvailable->setAlternatingRowColors(true);
    m_tableAvailable->setIconSize(QSize(36, 36));
    m_tableAvailable->verticalHeader()->setVisible(false);
    m_tableAvailable->verticalHeader()->setDefaultSectionSize(44);
    m_tableAvailable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tableAvailable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tableAvailable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tableAvailable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tableAvailable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_tableAvailable->setToolTip(tr("Double-click any Amazon product (or click → Select) to move it into Selected Products."));
    leftLay->addWidget(m_tableAvailable, 1);
    m_tablesSplitter->addWidget(leftPanel);

    // --- Right Pane: Selected Products (Approved Amazon + Manual Products) ---
    auto *rightPanel = new QWidget(m_tablesSplitter);
    auto *rightLay = new QVBoxLayout(rightPanel);
    rightLay->setContentsMargins(4, 0, 0, 0);
    rightLay->setSpacing(4);

    auto *rightBar = new QHBoxLayout;
    rightBar->setSpacing(6);
    m_labelSelectedHeader = new QLabel(tr("Selected Products (Amazon && Manual)"), rightPanel);
    m_labelSelectedHeader->setObjectName(QStringLiteral("labelProductsSelectedHeader"));
    m_labelSelectedHeader->setStyleSheet(QStringLiteral("font-weight: 700; color: #93c5fd;"));
    m_labelSelectedHeader->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_btnAddManual = new QPushButton(tr("+ Add Manual…"), rightPanel);
    m_btnAddManual->setObjectName(QStringLiteral("buttonProductsAddManual"));
    m_btnAddManual->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 700; padding: 3px 10px; border-radius: 4px; }"));
    m_btnAddManual->setToolTip(
        tr("Add a manual product (including a new category such as Coat) with image, link, and name."));

    m_btnEditSelected = new QPushButton(tr("Edit…"), rightPanel);
    m_btnEditSelected->setObjectName(QStringLiteral("buttonProductsEdit"));
    m_btnEditSelected->setEnabled(false);

    m_btnRemoveSelected = new QPushButton(tr("← Remove"), rightPanel);
    m_btnRemoveSelected->setObjectName(QStringLiteral("buttonProductsRemoveSelected"));
    m_btnRemoveSelected->setToolTip(
        tr("Amazon products return to Available Amazon Products; manual products are deleted."));
    m_btnRemoveSelected->setEnabled(false);

    rightBar->addWidget(m_labelSelectedHeader, 1);
    rightBar->addWidget(m_btnAddManual);
    rightBar->addWidget(m_btnEditSelected);
    rightBar->addWidget(m_btnRemoveSelected);
    rightLay->addLayout(rightBar);

    m_tableSelected = new QTableWidget(0, 5, rightPanel);
    m_tableSelected->setObjectName(QStringLiteral("tableProductsSelected"));
    m_tableSelected->setHorizontalHeaderLabels({
        tr("Selected Product"), tr("Source"), tr("Category"), tr("Price"), tr("Link")
    });
    m_tableSelected->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableSelected->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tableSelected->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableSelected->setAlternatingRowColors(true);
    m_tableSelected->setIconSize(QSize(36, 36));
    m_tableSelected->verticalHeader()->setVisible(false);
    m_tableSelected->verticalHeader()->setDefaultSectionSize(44);
    m_tableSelected->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tableSelected->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tableSelected->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tableSelected->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tableSelected->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Interactive);
    m_tableSelected->setColumnWidth(4, 150);
    m_tableSelected->setToolTip(tr("Only products listed here appear in Story Video Generation. Double-click to edit name/price/link."));
    rightLay->addWidget(m_tableSelected, 1);
    m_tablesSplitter->addWidget(rightPanel);

    m_tablesSplitter->setStretchFactor(0, 1);
    m_tablesSplitter->setStretchFactor(1, 1);
    m_tablesSplitter->setSizes({560, 560});
    root->addWidget(m_tablesSplitter, 1);

    // 3. Compact bottom preview strip (leaves full width to both tables!)
    auto *previewStrip = new QFrame(this);
    previewStrip->setFrameShape(QFrame::StyledPanel);
    previewStrip->setMaximumHeight(92);
    auto *prevLay = new QHBoxLayout(previewStrip);
    prevLay->setContentsMargins(6, 4, 6, 4);
    prevLay->setSpacing(10);

    m_labelPreviewImage = new QLabel(tr("No photo"), previewStrip);
    m_labelPreviewImage->setFixedSize(76, 76);
    m_labelPreviewImage->setAlignment(Qt::AlignCenter);
    m_labelPreviewImage->setStyleSheet(QStringLiteral(
        "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 5px; color: #9ca3af; font-size: 10px; }"));
    prevLay->addWidget(m_labelPreviewImage);

    auto *infoCol = new QVBoxLayout;
    infoCol->setSpacing(2);
    m_labelPreviewTitle = new QLabel(tr("Select any product in either table to preview details"), previewStrip);
    m_labelPreviewTitle->setStyleSheet(QStringLiteral("font-weight: 700; font-size: 12px;"));
    m_labelPreviewMeta = new QLabel(previewStrip);
    m_labelPreviewMeta->setStyleSheet(QStringLiteral("color: #d1d5db; font-size: 11px;"));
    m_labelPreviewLink = new QLabel(previewStrip);
    m_labelPreviewLink->setOpenExternalLinks(true);
    m_labelPreviewLink->setStyleSheet(QStringLiteral("font-size: 11px;"));
    infoCol->addWidget(m_labelPreviewTitle);
    infoCol->addWidget(m_labelPreviewMeta);
    infoCol->addWidget(m_labelPreviewLink);
    infoCol->addStretch(1);
    prevLay->addLayout(infoCol, 1);

    auto *prevBtns = new QVBoxLayout;
    prevBtns->setSpacing(4);
    m_btnPreviewAction = new QPushButton(tr("→ Select"), previewStrip);
    m_btnPreviewAction->setEnabled(false);
    m_btnPreviewEdit = new QPushButton(tr("Edit Name / Price / Link…"), previewStrip);
    m_btnPreviewEdit->setEnabled(false);
    prevBtns->addWidget(m_btnPreviewAction);
    prevBtns->addWidget(m_btnPreviewEdit);
    prevLay->addLayout(prevBtns);
    root->addWidget(previewStrip);

    // Signal wiring
    connect(m_filterWidget, &ProductFilterWidget::filterChanged, this, &PaneProducts::refreshProducts);
    connect(m_btnSelectAmazon, &QPushButton::clicked, this, &PaneProducts::_onSelectFromAvailable);
    connect(m_btnSelectAllFiltered, &QPushButton::clicked, this, &PaneProducts::_onSelectAllFiltered);
    connect(m_btnRemoveSelected, &QPushButton::clicked, this, &PaneProducts::_onRemoveFromSelected);
    connect(m_btnAddManual, &QPushButton::clicked, this, &PaneProducts::_onAddManualProduct);
    connect(m_btnEditSelected, &QPushButton::clicked, this, &PaneProducts::_onEditActiveProduct);
    connect(m_btnPreviewEdit, &QPushButton::clicked, this, &PaneProducts::_onEditActiveProduct);
    connect(m_btnPreviewAction, &QPushButton::clicked, this, [this]() {
        if (m_activeProductId.isEmpty()) return;
        if (m_activeIsSelectedTable) _onRemoveFromSelected();
        else _onSelectFromAvailable();
    });

    connect(m_tableAvailable, &QTableWidget::itemSelectionChanged, this, [this]() {
        if (m_updatingUi) return;
        const QString pid = _currentRowId(m_tableAvailable);
        if (!pid.isEmpty())
        {
            m_activeProductId = pid;
            m_activeIsSelectedTable = false;
        }
        _updatePreviewPanel();
    });
    connect(m_tableAvailable, &QTableWidget::itemDoubleClicked, this, [this](QTableWidgetItem *) {
        _onSelectFromAvailable();
    });

    connect(m_tableSelected, &QTableWidget::itemSelectionChanged, this, [this]() {
        if (m_updatingUi) return;
        const QString pid = _currentRowId(m_tableSelected);
        if (!pid.isEmpty())
        {
            m_activeProductId = pid;
            m_activeIsSelectedTable = true;
        }
        _updatePreviewPanel();
    });
    connect(m_tableSelected, &QTableWidget::itemDoubleClicked, this, [this](QTableWidgetItem *) {
        const QString pid = _currentRowId(m_tableSelected);
        if (!pid.isEmpty())
        {
            m_activeProductId = pid;
            m_activeIsSelectedTable = true;
            _onEditActiveProduct();
        }
    });

    if (m_store)
    {
        connect(m_store, &ResearchStore::changed, this, &PaneProducts::refreshProducts);
    }
    refreshProducts();
}

void PaneProducts::refreshProducts()
{
    if (!m_store || !m_tableAvailable || !m_tableSelected)
    {
        return;
    }
    m_updatingUi = true;

    m_filterWidget->setWorkspaceBrand(m_store->workspaceBrand());

    const QJsonArray unselectedAmazon = m_store->unselectedAmazonProducts();
    const QJsonArray selectedAll = m_store->selectedProducts();

    // Populate ProductTypeSelector from available Amazon products (plus any categories in store)
    QSet<QString> availableTypes;
    for (const QJsonValue &v : m_store->products())
    {
        const QJsonObject p = v.toObject();
        const QString cat = p.value(QStringLiteral("category")).toString().trimmed();
        if (!cat.isEmpty()) availableTypes.insert(cat);
        for (const QJsonValue &cv : p.value(QStringLiteral("categories")).toArray())
        {
            const QString c = cv.toString().trimmed();
            if (!c.isEmpty()) availableTypes.insert(c);
        }
        const QString customType = p.value(QStringLiteral("customProductType")).toString().trimmed();
        if (!customType.isEmpty()) availableTypes.insert(customType);
    }
    m_filterWidget->setAvailableTypes(availableTypes);

    // Filter Table 1 (Available Amazon Products — excludes anything already selected!)
    QList<QJsonObject> availRows;
    m_availableById.clear();
    for (const QJsonValue &v : unselectedAmazon)
    {
        const QJsonObject p = v.toObject();
        if (m_filterWidget && !m_filterWidget->matchesProduct(p))
        {
            continue;
        }
        availRows.append(p);
        m_availableById.insert(p.value(QStringLiteral("id")).toString(), p);
    }
    m_filterWidget->setMatchCount(availRows.size(), unselectedAmazon.size());

    // Build Table 2 (Selected Products = Approved Amazon + Manual Products)
    QList<QJsonObject> selRows;
    m_selectedById.clear();
    int selAmazonCount = 0;
    int selManualCount = 0;
    for (const QJsonValue &v : selectedAll)
    {
        const QJsonObject p = v.toObject();
        if (p.value(QStringLiteral("isManual")).toBool(false)) ++selManualCount;
        else ++selAmazonCount;
        selRows.append(p);
        m_selectedById.insert(p.value(QStringLiteral("id")).toString(), p);
    }

    _populateAvailableTable(availRows);
    _populateSelectedTable(selRows);

    if (m_labelAvailableHeader)
    {
        m_labelAvailableHeader->setText(
            tr("Available Amazon Products (%1 shown · %2 remaining)")
                .arg(availRows.size()).arg(unselectedAmazon.size()));
    }
    if (m_labelSelectedHeader)
    {
        m_labelSelectedHeader->setText(
            tr("Selected Products (%1: %2 Amazon + %3 Manual)")
                .arg(selRows.size()).arg(selAmazonCount).arg(selManualCount));
    }
    if (m_btnSelectAllFiltered)
    {
        m_btnSelectAllFiltered->setEnabled(!availRows.isEmpty());
    }

    // Keep preview tracking valid after moves/removals
    if (m_activeIsSelectedTable && !m_selectedById.contains(m_activeProductId))
    {
        m_activeProductId = selRows.isEmpty() ? QString{} : selRows.first().value(QStringLiteral("id")).toString();
    }
    else if (!m_activeIsSelectedTable && !m_availableById.contains(m_activeProductId))
    {
        if (m_selectedById.contains(m_activeProductId))
        {
            m_activeIsSelectedTable = true;
        }
        else
        {
            m_activeProductId = availRows.isEmpty() ? QString{} : availRows.first().value(QStringLiteral("id")).toString();
        }
    }

    m_updatingUi = false;
    _updatePreviewPanel();
}

void PaneProducts::_populateAvailableTable(const QList<QJsonObject> &rows)
{
    const QSignalBlocker block(m_tableAvailable);
    m_tableAvailable->setRowCount(rows.size());
    for (int r = 0; r < rows.size(); ++r)
    {
        const QJsonObject &p = rows[r];
        const QString pid = p.value(QStringLiteral("id")).toString();
        const QString dispName = ResearchStore::productDisplayName(p);
        const QString typeStr = ResearchStore::productEffectiveType(p);
        const QString priceStr = ResearchStore::productFormattedPrice(p);
        const QString sku = p.value(QStringLiteral("sku")).toString().trimmed();
        const QString asin = p.value(QStringLiteral("asin")).toString().trimmed();
        const QString skuCol = !sku.isEmpty() ? sku : asin;
        const QString region = ResearchStore::regionForMarketplace(p.value(QStringLiteral("marketplace")).toString());
        const QString imgPath = p.value(QStringLiteral("localImage")).toString();

        auto *nameItem = new QTableWidgetItem(dispName);
        nameItem->setData(Qt::UserRole, pid);
        if (!imgPath.isEmpty())
        {
            if (!m_thumbCache.contains(imgPath))
            {
                m_thumbCache.insert(imgPath, loadThumb(imgPath, 36, 36));
            }
            const QPixmap pm = m_thumbCache.value(imgPath);
            if (!pm.isNull()) nameItem->setIcon(QIcon(pm));
        }
        m_tableAvailable->setItem(r, 0, nameItem);
        m_tableAvailable->setItem(r, 1, new QTableWidgetItem(typeStr));
        m_tableAvailable->setItem(r, 2, new QTableWidgetItem(priceStr));
        m_tableAvailable->setItem(r, 3, new QTableWidgetItem(skuCol));
        m_tableAvailable->setItem(r, 4, new QTableWidgetItem(region));
    }
}

void PaneProducts::_populateSelectedTable(const QList<QJsonObject> &rows)
{
    const QSignalBlocker block(m_tableSelected);
    m_tableSelected->setRowCount(rows.size());
    for (int r = 0; r < rows.size(); ++r)
    {
        const QJsonObject &p = rows[r];
        const QString pid = p.value(QStringLiteral("id")).toString();
        const bool isManual = p.value(QStringLiteral("isManual")).toBool(false);
        const QString dispName = ResearchStore::productDisplayName(p);
        const QString typeStr = ResearchStore::productEffectiveType(p);
        const QString priceStr = ResearchStore::productFormattedPrice(p);
        const QString link = p.value(QStringLiteral("productUrl")).toString().trimmed();
        const QString imgPath = p.value(QStringLiteral("localImage")).toString();

        auto *nameItem = new QTableWidgetItem(dispName);
        nameItem->setData(Qt::UserRole, pid);
        if (!imgPath.isEmpty())
        {
            if (!m_thumbCache.contains(imgPath))
            {
                m_thumbCache.insert(imgPath, loadThumb(imgPath, 36, 36));
            }
            const QPixmap pm = m_thumbCache.value(imgPath);
            if (!pm.isNull()) nameItem->setIcon(QIcon(pm));
        }
        m_tableSelected->setItem(r, 0, nameItem);

        auto *srcItem = new QTableWidgetItem(isManual ? tr("Manual") : tr("Amazon"));
        srcItem->setForeground(isManual ? QColor(245, 158, 11) : QColor(147, 197, 253));
        m_tableSelected->setItem(r, 1, srcItem);

        m_tableSelected->setItem(r, 2, new QTableWidgetItem(typeStr));
        m_tableSelected->setItem(r, 3, new QTableWidgetItem(priceStr));
        m_tableSelected->setItem(r, 4, new QTableWidgetItem(link));
    }
}

void PaneProducts::_onSelectFromAvailable()
{
    if (!m_store) return;
    QStringList ids = _selectedRowIds(m_tableAvailable);
    if (ids.isEmpty() && !m_activeIsSelectedTable && m_availableById.contains(m_activeProductId))
    {
        ids << m_activeProductId;
    }
    if (ids.isEmpty()) return;
    m_activeProductId = ids.first();
    m_activeIsSelectedTable = true;
    m_store->setProductsCurated(ids, true);
}

void PaneProducts::_onSelectAllFiltered()
{
    if (!m_store || m_availableById.isEmpty()) return;
    m_store->setProductsCurated(m_availableById.keys(), true);
}

void PaneProducts::_onRemoveFromSelected()
{
    if (!m_store) return;
    QStringList ids = _selectedRowIds(m_tableSelected);
    if (ids.isEmpty() && m_activeIsSelectedTable && m_selectedById.contains(m_activeProductId))
    {
        ids << m_activeProductId;
    }
    if (ids.isEmpty()) return;

    QStringList amazonIds;
    QStringList manualIds;
    for (const QString &id : ids)
    {
        const QJsonObject p = m_selectedById.value(id);
        if (p.value(QStringLiteral("isManual")).toBool(false))
        {
            manualIds << id;
        }
        else
        {
            amazonIds << id;
        }
    }

    if (!amazonIds.isEmpty())
    {
        m_store->setProductsCurated(amazonIds, false);
    }

    if (!manualIds.isEmpty())
    {
        const QString prompt = (manualIds.size() == 1)
            ? tr("Delete manually added product \"%1\"?")
                  .arg(ResearchStore::productDisplayName(m_selectedById.value(manualIds.first())))
            : tr("Delete %1 manually added products?").arg(manualIds.size());
        if (QMessageBox::question(this, tr("Delete Manual Product"), prompt) == QMessageBox::Yes)
        {
            for (const QString &mid : manualIds)
            {
                m_store->removeManualProduct(mid);
            }
        }
    }
}

void PaneProducts::_onAddManualProduct()
{
    if (!m_store)
    {
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Add Manual Product"));
    dlg.setMinimumWidth(520);
    auto *root = new QVBoxLayout(&dlg);
    root->setSpacing(8);

    auto *intro = new QLabel(
        tr("Add a custom product (including a new category such as Coat, Handbag, or Dress) with its image, link, and name. "
           "It is added directly to Selected Products."),
        &dlg);
    intro->setWordWrap(true);
    root->addWidget(intro);

    auto *topRow = new QHBoxLayout;
    auto *thumbPreview = new QLabel(tr("Image\npreview"), &dlg);
    thumbPreview->setFixedSize(112, 112);
    thumbPreview->setAlignment(Qt::AlignCenter);
    thumbPreview->setStyleSheet(QStringLiteral(
        "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 6px; color: #9ca3af; }"));
    topRow->addWidget(thumbPreview);

    auto *form = new QFormLayout;
    form->setSpacing(6);

    auto *editName = new QLineEdit(&dlg);
    editName->setObjectName(QStringLiteral("editManualProductName"));
    editName->setPlaceholderText(tr("e.g. Camel Wool Trench Coat"));
    form->addRow(tr("Product name*:"), editName);

    auto *comboCategory = new QComboBox(&dlg);
    comboCategory->setObjectName(QStringLiteral("comboManualProductCategory"));
    comboCategory->setEditable(true);
    comboCategory->setInsertPolicy(QComboBox::NoInsert);
    QSet<QString> catSuggestions{
        QStringLiteral("Coat"), QStringLiteral("Jacket"), QStringLiteral("Dress"),
        QStringLiteral("Handbag"), QStringLiteral("Heels"), QStringLiteral("Boots"),
        QStringLiteral("Sandals"), QStringLiteral("Accessories")
    };
    for (const QJsonValue &v : m_store->allProductsWithManual())
    {
        const QJsonObject p = v.toObject();
        const QString c = p.value(QStringLiteral("category")).toString().trimmed();
        if (!c.isEmpty()) catSuggestions.insert(c);
        const QString ct = p.value(QStringLiteral("customProductType")).toString().trimmed();
        if (!ct.isEmpty()) catSuggestions.insert(ct);
    }
    QStringList sortedCats = catSuggestions.values();
    sortedCats.sort(Qt::CaseInsensitive);
    for (const QString &c : sortedCats)
    {
        comboCategory->addItem(c);
    }
    comboCategory->setCurrentText(QStringLiteral("Coat"));
    form->addRow(tr("Category*:"), comboCategory);

    auto *imgRow = new QHBoxLayout;
    auto *editImage = new QLineEdit(&dlg);
    editImage->setObjectName(QStringLiteral("editManualProductImage"));
    editImage->setPlaceholderText(tr("Select local product photo (.jpg, .png, .webp)…"));
    auto *btnBrowse = new QPushButton(tr("Browse…"), &dlg);
    imgRow->addWidget(editImage, 1);
    imgRow->addWidget(btnBrowse);
    form->addRow(tr("Product image*:"), imgRow);

    auto *editLink = new QLineEdit(&dlg);
    editLink->setObjectName(QStringLiteral("editManualProductLink"));
    editLink->setPlaceholderText(tr("https://pradize.com/... or affiliate / product URL"));
    form->addRow(tr("Product link:"), editLink);

    auto *priceRow = new QHBoxLayout;
    auto *spinPrice = new QDoubleSpinBox(&dlg);
    spinPrice->setObjectName(QStringLiteral("spinManualProductPrice"));
    spinPrice->setRange(0.0, 99999.99);
    spinPrice->setDecimals(2);
    spinPrice->setSpecialValueText(tr("Optional"));
    auto *comboCurrency = new QComboBox(&dlg);
    comboCurrency->addItems({QStringLiteral("EUR"), QStringLiteral("USD"), QStringLiteral("GBP"), QStringLiteral("CAD")});
    priceRow->addWidget(spinPrice, 1);
    priceRow->addWidget(comboCurrency);
    form->addRow(tr("Price (optional):"), priceRow);

    auto *extraRow = new QHBoxLayout;
    auto *editBrand = new QLineEdit(&dlg);
    editBrand->setText(m_store->workspaceBrand());
    editBrand->setPlaceholderText(tr("Brand (optional)"));
    auto *editSku = new QLineEdit(&dlg);
    editSku->setPlaceholderText(tr("SKU (optional)"));
    extraRow->addWidget(editBrand, 1);
    extraRow->addWidget(editSku, 1);
    form->addRow(tr("Brand / SKU:"), extraRow);

    topRow->addLayout(form, 1);
    root->addLayout(topRow);

    auto updateThumb = [thumbPreview, editImage]() {
        const QPixmap pm = loadThumb(editImage->text().trimmed(), 106, 106);
        if (!pm.isNull())
        {
            thumbPreview->setText(QString{});
            thumbPreview->setPixmap(pm);
        }
        else
        {
            thumbPreview->setPixmap(QPixmap{});
            thumbPreview->setText(QObject::tr("Image\npreview"));
        }
    };
    connect(editImage, &QLineEdit::textChanged, &dlg, [updateThumb](const QString &) { updateThumb(); });
    connect(btnBrowse, &QPushButton::clicked, &dlg, [&dlg, editImage]() {
        const QString path = QFileDialog::getOpenFileName(
            &dlg, QObject::tr("Select Product Image"), QString{},
            QObject::tr("Images (*.png *.jpg *.jpeg *.webp)"));
        if (!path.isEmpty())
        {
            editImage->setText(path);
        }
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    if (auto *saveBtn = buttons->button(QDialogButtonBox::Save))
    {
        saveBtn->setText(tr("Add Product"));
    }
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, [&]() {
        const QString id = m_store->addManualProduct(
            editName->text(),
            comboCategory->currentText(),
            editImage->text(),
            editLink->text(),
            spinPrice->value() > 0.0 ? spinPrice->value() : -1.0,
            comboCurrency->currentText(),
            editBrand->text(),
            editSku->text());
        if (id.isEmpty())
        {
            QMessageBox::warning(&dlg, tr("Could not add product"), m_store->lastError());
            return;
        }
        m_activeProductId = id;
        m_activeIsSelectedTable = true;
        dlg.accept();
    });
    root->addWidget(buttons);

    dlg.exec();
}

void PaneProducts::_onEditActiveProduct()
{
    if (!m_store || m_activeProductId.isEmpty())
    {
        return;
    }
    const QJsonObject prod = m_store->product(m_activeProductId);
    if (prod.isEmpty())
    {
        return;
    }
    DialogEditProductDetails dlg(prod, this);
    if (dlg.exec() != QDialog::Accepted)
    {
        return;
    }
    if (!m_store->updateProductCustomization(m_activeProductId, dlg.customizationFields()))
    {
        QMessageBox::warning(this, tr("Could not save product details"), m_store->lastError());
    }
}

QStringList PaneProducts::_selectedRowIds(QTableWidget *table) const
{
    QStringList ids;
    if (!table) return ids;
    QSet<int> rows;
    for (const auto *it : table->selectedItems())
    {
        rows.insert(it->row());
    }
    for (int r : rows)
    {
        if (auto *first = table->item(r, 0))
        {
            const QString pid = first->data(Qt::UserRole).toString();
            if (!pid.isEmpty()) ids.append(pid);
        }
    }
    return ids;
}

QString PaneProducts::_currentRowId(QTableWidget *table) const
{
    if (!table) return {};
    const int row = table->currentRow();
    if (row < 0 || row >= table->rowCount()) return {};
    if (auto *first = table->item(row, 0))
    {
        return first->data(Qt::UserRole).toString();
    }
    return {};
}

void PaneProducts::_updatePreviewPanel()
{
    const bool hasAvailSel = !_selectedRowIds(m_tableAvailable).isEmpty();
    const bool hasRightSel = !_selectedRowIds(m_tableSelected).isEmpty();
    if (m_btnSelectAmazon) m_btnSelectAmazon->setEnabled(hasAvailSel);
    if (m_btnRemoveSelected) m_btnRemoveSelected->setEnabled(hasRightSel);

    const QJsonObject p = m_activeIsSelectedTable
        ? m_selectedById.value(m_activeProductId)
        : m_availableById.value(m_activeProductId);
    const bool hasProd = !p.isEmpty();

    if (m_btnEditSelected) m_btnEditSelected->setEnabled(hasProd);
    if (m_btnPreviewEdit) m_btnPreviewEdit->setEnabled(hasProd);
    if (m_btnPreviewAction)
    {
        m_btnPreviewAction->setEnabled(hasProd);
        m_btnPreviewAction->setText(m_activeIsSelectedTable ? tr("← Remove from Selected") : tr("→ Select Product"));
    }

    if (!hasProd)
    {
        m_labelPreviewImage->setPixmap(QPixmap{});
        m_labelPreviewImage->setText(tr("No photo"));
        m_labelPreviewTitle->setText(tr("Select any product in either table to preview details"));
        m_labelPreviewMeta->clear();
        m_labelPreviewLink->clear();
        return;
    }

    const QString imgPath = p.value(QStringLiteral("localImage")).toString();
    const QPixmap pm = loadThumb(imgPath, 72, 72);
    if (!pm.isNull())
    {
        m_labelPreviewImage->setText(QString{});
        m_labelPreviewImage->setPixmap(pm);
    }
    else
    {
        m_labelPreviewImage->setPixmap(QPixmap{});
        m_labelPreviewImage->setText(tr("No photo"));
    }

    const bool isManual = p.value(QStringLiteral("isManual")).toBool(false);
    m_labelPreviewTitle->setText(ResearchStore::productDisplayName(p));
    QStringList parts;
    parts << (isManual ? tr("Manual") : tr("Amazon"));
    parts << (m_activeIsSelectedTable ? tr("Selected ✓") : tr("Available"));
    const QString brand = p.value(QStringLiteral("brand")).toString().trimmed();
    const QString cat = ResearchStore::productEffectiveType(p);
    const QString price = ResearchStore::productFormattedPrice(p);
    const QString sku = p.value(QStringLiteral("sku")).toString().trimmed();
    if (!brand.isEmpty()) parts << brand;
    if (!cat.isEmpty()) parts << cat;
    if (!price.isEmpty()) parts << price;
    if (!sku.isEmpty()) parts << sku;
    m_labelPreviewMeta->setText(parts.join(QStringLiteral(" · ")));

    const QString url = p.value(QStringLiteral("productUrl")).toString().trimmed();
    if (!url.isEmpty())
    {
        m_labelPreviewLink->setText(
            QStringLiteral("<a href=\"%1\" style=\"color:#93c5fd;\">%2</a>")
                .arg(url.toHtmlEscaped(), url.toHtmlEscaped()));
    }
    else
    {
        m_labelPreviewLink->setText(tr("<span style='color:#9ca3af;'>No product link set</span>"));
    }
}
