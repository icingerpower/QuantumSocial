// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "PaneProperties.h"
#include "ui_PaneProperties.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSplitter>
#include <QStandardPaths>
#include <QTextStream>
#include <QTreeView>
#include <QVBoxLayout>

#include "../../../common/workingdirectory/WorkingDirectoryManager.h"

#include "model/TableAccounts.h"
#include "model/properties/TreeProperties.h"
#include "model/videos/SocialStatistics.h"
#include "model/videos/TableVideos.h"

PaneProperties::PaneProperties(TreeProperties *properties, TreeProperties *archive,
                               QWidget *parent)
    : PaneProperties(properties, archive, nullptr, nullptr, parent)
{
}

PaneProperties::PaneProperties(TreeProperties *properties, TreeProperties *archive,
                               TableVideos *videos, TableAccounts *accounts,
                               QWidget *parent,
                               ResearchStore *researchStore)
    : QWidget(parent)
    , ui(new Ui::PaneProperties)
    , m_properties(properties)
    , m_archive(archive)
    , m_videos(videos)
    , m_accounts(accounts)
    , m_researchStore(researchStore)
{
    ui->setupUi(this);

    if (!m_accounts)
    {
        m_accounts = new TableAccounts(
            WorkingDirectoryManager::instance()->workingDir().absolutePath(), this);
    }

    auto *layout = new QVBoxLayout{this};
    auto *label = new QLabel{
        tr("The A/B property catalog — statistics accumulate as generated "
           "videos are published and their stats fetched. \"Origin\" shows "
           "whether a property/value was added manually, suggested by the "
           "CLI, or grounded in analyzed reference images (see \"Bootstrap "
           "from reference images...\" on the Generation page's properties "
           "list, or the working-directory setup step)."), this};
    label->setWordWrap(true);
    layout->addWidget(label);

    auto *splitter = new QSplitter{Qt::Vertical, this};

    auto *activeGroup = new QGroupBox{tr("Active properties"), splitter};
    auto *activeLayout = new QVBoxLayout{activeGroup};
    auto *activeButtonRow = new QHBoxLayout{};
    auto *buttonAddProperty = new QPushButton{tr("Add property..."), activeGroup};
    auto *buttonAddValue = new QPushButton{tr("Add value..."), activeGroup};
    auto *buttonArchive = new QPushButton{tr("Archive"), activeGroup};
    m_buttonRetrieveStatistics = new QPushButton{tr("Retrieve statistics"), activeGroup};
    m_buttonRetrieveStatistics->setObjectName(QStringLiteral("buttonRetrieveStatistics"));
    m_buttonStopRetrieve = new QPushButton{tr("Stop"), activeGroup};
    m_buttonStopRetrieve->setObjectName(QStringLiteral("buttonStopRetrieveProperties"));
    m_buttonStopRetrieve->setVisible(false);
    m_labelRetrieveStatus = new QLabel{activeGroup};
    m_labelRetrieveStatus->setVisible(false);
    m_labelRetrieveStatus->setStyleSheet(QStringLiteral("color: #2563eb; font-weight: 600;"));
    m_progressRetrieve = new QProgressBar{activeGroup};
    m_progressRetrieve->setVisible(false);
    m_progressRetrieve->setMaximumWidth(200);
    connect(buttonAddProperty, &QPushButton::clicked, this, &PaneProperties::_addProperty);
    connect(buttonAddValue, &QPushButton::clicked, this, &PaneProperties::_addValue);
    connect(buttonArchive, &QPushButton::clicked, this, &PaneProperties::_archiveSelected);
    connect(m_buttonRetrieveStatistics, &QPushButton::clicked, this, [this]() {
        if (m_retrieving)
        {
            return;
        }
        m_retrieveStatisticsTask = _retrieveStatistics();
    });
    connect(m_buttonStopRetrieve, &QPushButton::clicked, this, [this]() {
        if (m_retrieveCancelFlag)
        {
            *m_retrieveCancelFlag = true;
        }
        if (m_labelRetrieveStatus)
        {
            m_labelRetrieveStatus->setText(tr("Stopping…"));
        }
    });
    activeButtonRow->addWidget(buttonAddProperty);
    activeButtonRow->addWidget(buttonAddValue);
    activeButtonRow->addWidget(buttonArchive);
    activeButtonRow->addWidget(m_buttonRetrieveStatistics);
    activeButtonRow->addWidget(m_buttonStopRetrieve);
    activeButtonRow->addWidget(m_labelRetrieveStatus, 1);
    activeButtonRow->addWidget(m_progressRetrieve);
    activeButtonRow->addStretch(1);
    activeLayout->addLayout(activeButtonRow);
    m_treeActive = new QTreeView{activeGroup};
    activeLayout->addWidget(m_treeActive);
    splitter->addWidget(activeGroup);

    auto *archiveGroup = new QGroupBox{tr("Archived properties"), splitter};
    auto *archiveLayout = new QVBoxLayout{archiveGroup};
    auto *archiveButtonRow = new QHBoxLayout{};
    auto *buttonDelete = new QPushButton{tr("Delete permanently"), archiveGroup};
    connect(buttonDelete, &QPushButton::clicked, this, &PaneProperties::_deleteArchived);
    archiveButtonRow->addWidget(buttonDelete);
    archiveButtonRow->addStretch(1);
    archiveLayout->addLayout(archiveButtonRow);
    m_treeArchive = new QTreeView{archiveGroup};
    archiveLayout->addWidget(m_treeArchive);
    splitter->addWidget(archiveGroup);

    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 1);
    layout->addWidget(splitter, 1);

    _setupTree(m_treeActive, m_properties);
    _setupTree(m_treeArchive, m_archive);
}

PaneProperties::~PaneProperties()
{
    delete ui;
}

void PaneProperties::_setupTree(QTreeView *tree, TreeProperties *model)
{
    tree->setModel(model);
    tree->expandAll();
    // ResizeToContents/Stretch sections cannot be dragged by the user at
    // all — Interactive for every column (with sensible starting widths),
    // plus stretchLastSection so the last VISIBLE column still absorbs
    // extra space, keeps every column both sensibly sized AND resizable.
    tree->header()->setSectionResizeMode(QHeaderView::Interactive);
    tree->setColumnWidth(TreeProperties::IND_NAME, 180);
    tree->setColumnWidth(TreeProperties::IND_PROMPT, 260);
    tree->setColumnWidth(TreeProperties::IND_ORIGIN, 95);
    tree->setColumnWidth(TreeProperties::IND_VIDEO_COUNT, 65);
    SocialStatistics::applyColumnWidths(tree->header(), TreeProperties::IND_FIRST_STAT);
    tree->header()->setStretchLastSection(true);
    tree->setColumnHidden(TreeProperties::IND_GENERATED, true);
    tree->setColumnHidden(TreeProperties::IND_STATS, true);
    QObject::connect(model, &TreeProperties::modelReset, tree, &QTreeView::expandAll);
    QObject::connect(model, &TreeProperties::rowsInserted, tree, &QTreeView::expandAll);
}

QCoro::Task<void> PaneProperties::_retrieveStatistics()
{
    if (m_retrieving)
    {
        co_return;
    }
    m_retrieving = true;
    m_retrieveCancelFlag = std::make_shared<bool>(false);
    const QPointer<PaneProperties> self(this);
    m_buttonRetrieveStatistics->setEnabled(false);
    m_buttonStopRetrieve->setVisible(true);
    m_labelRetrieveStatus->setVisible(true);
    m_labelRetrieveStatus->setText(tr("Step 1/2: Fetching public statistics…"));
    m_progressRetrieve->setVisible(true);
    m_progressRetrieve->setRange(0, 0);

    const auto onProgress = [self](int current, int total, const QString &stage) {
        if (!self)
        {
            return;
        }
        if (self->m_labelRetrieveStatus && !stage.isEmpty())
        {
            self->m_labelRetrieveStatus->setText(stage);
        }
        if (self->m_progressRetrieve)
        {
            if (total > 0)
            {
                self->m_progressRetrieve->setRange(0, total);
                self->m_progressRetrieve->setValue(qBound(0, current, total));
            }
            else
            {
                self->m_progressRetrieve->setRange(0, 0);
            }
        }
    };

    co_await SocialStatistics::retrieveFromAccounts(
        m_accounts,
        m_videos,
        this,
        nullptr,
        nullptr,
        m_researchStore,
        true,
        true,
        {},
        m_retrieveCancelFlag,
        QString{},
        onProgress);

    if (!self)
    {
        co_return;
    }
    m_retrieving = false;
    m_buttonRetrieveStatistics->setEnabled(true);
    m_buttonStopRetrieve->setVisible(false);
    m_progressRetrieve->setVisible(false);
}

void PaneProperties::_addProperty()
{
    const QString name = QInputDialog::getText(this, tr("Add property"),
        tr("Property name (e.g. \"Background\"):"));
    if (name.trimmed().isEmpty())
    {
        return;
    }
    m_treeActive->setCurrentIndex(m_properties->addProperty(name.trimmed()));
}

void PaneProperties::_addValue()
{
    QModelIndex property = m_treeActive->currentIndex().siblingAtColumn(0);
    if (!property.isValid())
    {
        QMessageBox::information(this, tr("No property selected"),
            tr("Select a property (or one of its values) in the active "
               "list first."));
        return;
    }
    if (property.data(TreeProperties::RoleIsValue).toBool())
    {
        property = property.parent();
    }
    const QString name = QInputDialog::getText(this, tr("Add value"),
        tr("Value name (e.g. \"Street background\"):"));
    if (name.trimmed().isEmpty())
    {
        return;
    }
    const QString fragment = QInputDialog::getMultiLineText(this,
        tr("Add value"), tr("Prompt fragment injected into generation:"));
    const QModelIndex value
        = m_properties->addValue(property, name.trimmed(), fragment.trimmed());
    m_treeActive->expand(property);
    m_treeActive->setCurrentIndex(value);
}

void PaneProperties::_archiveSelected()
{
    const QModelIndex index = m_treeActive->currentIndex().siblingAtColumn(0);
    if (!index.isValid())
    {
        QMessageBox::information(this, tr("Nothing selected"),
            tr("Select a property or value in the active list first."));
        return;
    }
    m_properties->archiveTo(*m_archive, index);
}

void PaneProperties::_deleteArchived()
{
    const QModelIndex index = m_treeArchive->currentIndex().siblingAtColumn(0);
    if (!index.isValid())
    {
        QMessageBox::information(this, tr("Nothing selected"),
            tr("Select a property or value in the archived list first."));
        return;
    }
    if (QMessageBox::question(this, tr("Delete?"),
            tr("Delete \"%1\" permanently? This cannot be undone.")
                .arg(index.data().toString()))
        == QMessageBox::Yes)
    {
        m_archive->removeNode(index);
    }
}
