// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "PaneStatistics.h"
#include "ui_PaneStatistics.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "../../../common/workingdirectory/WorkingDirectoryManager.h"

#include "model/TableAccounts.h"
#include "model/TableProjects.h"
#include "model/research/InspirationAdaptationMethod.h"
#include "model/videos/SocialStatistics.h"
#include "model/videos/StatisticsScheduler.h"
#include "model/videos/TableVideoStatistics.h"
#include "model/videos/TableVideos.h"

PaneStatistics::PaneStatistics(TableVideos *videos, StatisticsScheduler *scheduler,
                               QWidget *parent)
    : PaneStatistics(videos, scheduler, nullptr, nullptr, parent)
{
}

PaneStatistics::PaneStatistics(TableVideos *videos, StatisticsScheduler *scheduler,
                               TableAccounts *accounts, TableProjects *projects,
                               QWidget *parent,
                               PreferredHashtags *hashtags,
                               FavoriteHooks *favoriteHooks,
                               ResearchStore *researchStore)
    : QWidget(parent)
    , ui(new Ui::PaneStatistics)
    , m_videos(videos)
    , m_scheduler(scheduler)
    , m_accounts(accounts)
    , m_projects(projects)
    , m_hashtags(hashtags)
    , m_favoriteHooks(favoriteHooks)
    , m_researchStore(researchStore)
    , m_model(nullptr)
{
    ui->setupUi(this);

    const QString workDir = WorkingDirectoryManager::instance()->workingDir().absolutePath();
    if (!m_accounts)
    {
        m_accounts = new TableAccounts(workDir, this);
    }
    if (!m_projects)
    {
        m_projects = new TableProjects(workDir, this);
    }

    m_model = new TableVideoStatistics(m_videos, m_projects, this);
    ui->tableViewStatistics->setModel(m_model);
    ui->tableViewStatistics->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableViewStatistics->verticalHeader()->setVisible(false);
    ui->tableViewStatistics->verticalHeader()->setMinimumSectionSize(
        TableVideoStatistics::PREVIEW_HEIGHT + 8);
    ui->tableViewStatistics->verticalHeader()->setDefaultSectionSize(
        TableVideoStatistics::PREVIEW_HEIGHT + 8);
    ui->tableViewStatistics->verticalHeader()->setSectionResizeMode(
        QHeaderView::ResizeToContents);

    QHeaderView *header = ui->tableViewStatistics->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->resizeSection(TableVideoStatistics::IND_PREVIEW, 140);
    header->resizeSection(TableVideoStatistics::IND_NAME, 200);
    header->resizeSection(TableVideoStatistics::IND_TYPE, 110);
    header->resizeSection(TableVideoStatistics::IND_CREATED, 140);
    SocialStatistics::applyColumnWidths(header, TableVideoStatistics::IND_FIRST_STAT);
    header->setStretchLastSection(true);

    ui->tableViewStatistics->setSortingEnabled(true);
    ui->tableViewStatistics->sortByColumn(TableVideoStatistics::IND_VIEWS, Qt::DescendingOrder);

    connect(ui->buttonRetrieve, &QPushButton::clicked, this, [this]() {
        if (m_retrieving)
        {
            return;
        }
        m_retrieveStatisticsTask = _retrieveStatistics();
    });

    m_btnStopRetrieve = new QPushButton(tr("Stop"), this);
    m_btnStopRetrieve->setObjectName(QStringLiteral("buttonStopRetrieveStats"));
    m_btnStopRetrieve->setVisible(false);
    m_btnStopRetrieve->setToolTip(tr("Stop the running Step-2 creator analytics fetch (preserves Step-1 public stats)."));
    ui->horizontalLayout->insertWidget(1, m_btnStopRetrieve);
    connect(m_btnStopRetrieve, &QPushButton::clicked, this, [this]() {
        if (m_retrieveCancelFlag)
        {
            *m_retrieveCancelFlag = true;
        }
        if (m_lblRetrieveStatus)
        {
            m_lblRetrieveStatus->setText(tr("Stopping analytics retrieval…"));
        }
    });

    auto *btnOpenPost = new QPushButton(tr("Open Post in Browser"), this);
    btnOpenPost->setObjectName(QStringLiteral("buttonOpenStatPostInBrowser"));
    btnOpenPost->setToolTip(tr("Open the selected published post URL (or double-click any row) in your browser."));
    ui->horizontalLayout->insertWidget(2, btnOpenPost);
    connect(btnOpenPost, &QPushButton::clicked, this, &PaneStatistics::_openSelectedPostInBrowser);
    connect(ui->tableViewStatistics, &QTableView::doubleClicked,
            this, [this](const QModelIndex &) { _openSelectedPostInBrowser(); });

    m_chkAutoArchiveStrategies = new QCheckBox(
        tr("Auto-archive strategies below average after 8 tests (≥24h, no top-10% hit)"), this);
    m_chkAutoArchiveStrategies->setObjectName(QStringLiteral("checkAutoArchiveStrategies"));
    m_chkAutoArchiveStrategies->setToolTip(
        tr("When checked (default), any adaptation strategy whose ≥8 mature (≥24h) test posts perform below the "
           "account ≥24h average AND produce 0 top-10% breakout hits is automatically archived.\n"
           "Archived strategies stay visible below with full statistics and a \"Put in test again\" button."));
    m_chkAutoArchiveStrategies->setChecked(SocialStatistics::isAutoArchiveStrategiesEnabled());
    ui->horizontalLayout->insertWidget(3, m_chkAutoArchiveStrategies);

    m_retrieveProgressBox = new QWidget(this);
    m_retrieveProgressBox->setObjectName(QStringLiteral("widgetRetrieveStatsProgress"));
    m_retrieveProgressBox->setVisible(false);
    auto *progBoxLayout = new QVBoxLayout(m_retrieveProgressBox);
    progBoxLayout->setContentsMargins(2, 2, 2, 2);
    progBoxLayout->setSpacing(4);

    auto *progRow = new QHBoxLayout;
    progRow->setSpacing(8);
    m_lblRetrieveStatus = new QLabel(m_retrieveProgressBox);
    m_lblRetrieveStatus->setObjectName(QStringLiteral("labelRetrieveStatsStatus"));
    m_lblRetrieveStatus->setWordWrap(false);
    m_lblRetrieveStatus->setStyleSheet(QStringLiteral("color: #2563eb; font-weight: 600;"));
    progRow->addWidget(m_lblRetrieveStatus, 1);

    m_progressRetrieve = new QProgressBar(m_retrieveProgressBox);
    m_progressRetrieve->setObjectName(QStringLiteral("progressRetrieveStats"));
    m_progressRetrieve->setMinimumWidth(180);
    m_progressRetrieve->setMaximumWidth(280);
    m_progressRetrieve->setFormat(QStringLiteral("%v / %m (%p%)"));
    progRow->addWidget(m_progressRetrieve);

    m_btnToggleRetrieveLog = new QPushButton(tr("Hide Log"), m_retrieveProgressBox);
    m_btnToggleRetrieveLog->setObjectName(QStringLiteral("buttonToggleRetrieveLog"));
    m_btnToggleRetrieveLog->setCheckable(true);
    m_btnToggleRetrieveLog->setChecked(true);
    progRow->addWidget(m_btnToggleRetrieveLog);
    progBoxLayout->addLayout(progRow);

    m_retrieveLogConsole = new QPlainTextEdit(m_retrieveProgressBox);
    m_retrieveLogConsole->setObjectName(QStringLiteral("plainTextRetrieveStatsLog"));
    m_retrieveLogConsole->setReadOnly(true);
    m_retrieveLogConsole->setMaximumBlockCount(400);
    m_retrieveLogConsole->setFixedHeight(115);
    m_retrieveLogConsole->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    progBoxLayout->addWidget(m_retrieveLogConsole);

    connect(m_btnToggleRetrieveLog, &QPushButton::toggled, this, [this](bool visible) {
        if (m_retrieveLogConsole)
        {
            m_retrieveLogConsole->setVisible(visible);
        }
        if (m_btnToggleRetrieveLog)
        {
            m_btnToggleRetrieveLog->setText(visible ? tr("Hide Log") : tr("Show Log"));
        }
    });

    ui->verticalLayout->insertWidget(1, m_retrieveProgressBox);
    connect(m_chkAutoArchiveStrategies, &QCheckBox::toggled, this, [this](bool checked) {
        SocialStatistics::setAutoArchiveStrategiesEnabled(checked);
        if (checked && m_videos)
        {
            const auto exp = SocialStatistics::summarizeReferenceExperiment(m_videos);
            SocialStatistics::applyAutoArchiveStrategiesFromExperiment(exp);
        }
        refreshStrategyTables();
    });

    // Replace bare table layout item with a vertical splitter: Published Posts on top,
    // Adaptation Strategies (Active & Archived + "Put in test again") below!
    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->setObjectName(QStringLiteral("splitterStatisticsMain"));
    ui->verticalLayout->removeWidget(ui->tableViewStatistics);
    splitter->addWidget(ui->tableViewStatistics);

    auto *stratPanel = new QGroupBox(tr("Adaptation Strategies — Active Testing && Archived"), splitter);
    stratPanel->setObjectName(QStringLiteral("groupAdaptationStrategies"));
    auto *stratPanelLayout = new QVBoxLayout(stratPanel);
    stratPanelLayout->setContentsMargins(8, 6, 8, 8);
    stratPanelLayout->setSpacing(6);

    m_lblStrategySummary = new QLabel(stratPanel);
    m_lblStrategySummary->setObjectName(QStringLiteral("labelStrategyExperimentSummary"));
    m_lblStrategySummary->setWordWrap(true);
    stratPanelLayout->addWidget(m_lblStrategySummary);

    auto *tablesRow = new QHBoxLayout;
    tablesRow->setSpacing(10);

    // Left: Active & Calibrating Strategies
    auto *activeCol = new QVBoxLayout;
    auto *activeHeaderRow = new QHBoxLayout;
    auto *lblActive = new QLabel(tr("<b>Active && Testing Strategies</b>"), stratPanel);
    m_btnArchiveStrategy = new QPushButton(tr("Archive Selected"), stratPanel);
    m_btnArchiveStrategy->setObjectName(QStringLiteral("buttonArchiveSelectedStrategy"));
    m_btnArchiveStrategy->setEnabled(false);
    activeHeaderRow->addWidget(lblActive);
    activeHeaderRow->addStretch();
    activeHeaderRow->addWidget(m_btnArchiveStrategy);
    activeCol->addLayout(activeHeaderRow);

    m_tableActiveStrategies = new QTableWidget(0, 9, stratPanel);
    m_tableActiveStrategies->setObjectName(QStringLiteral("tableActiveStrategies"));
    m_tableActiveStrategies->setHorizontalHeaderLabels({
        tr("Strategy"),
        tr("Status"),
        tr("Generated"),
        tr("≥24h Tests"),
        tr("Avg Views"),
        tr("Best Views"),
        tr("Women %"),
        tr("+Follows"),
        tr("Top-10% Hits")
    });
    m_tableActiveStrategies->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableActiveStrategies->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tableActiveStrategies->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableActiveStrategies->verticalHeader()->setVisible(false);
    m_tableActiveStrategies->horizontalHeader()->setStretchLastSection(true);
    activeCol->addWidget(m_tableActiveStrategies, 1);
    tablesRow->addLayout(activeCol, 1);

    // Right: Archived Strategies + "Put in test again"
    auto *archCol = new QVBoxLayout;
    auto *archHeaderRow = new QHBoxLayout;
    auto *lblArch = new QLabel(tr("<b>Archived Strategies</b>"), stratPanel);
    m_btnPutInTestAgain = new QPushButton(tr("Put in test again"), stratPanel);
    m_btnPutInTestAgain->setObjectName(QStringLiteral("buttonPutStrategyInTestAgain"));
    m_btnPutInTestAgain->setToolTip(
        tr("Unarchive the selected strategy and start a fresh 8-creative calibration round so you can "
           "test it again on newly selected products while preserving historical statistics."));
    m_btnPutInTestAgain->setEnabled(false);
    archHeaderRow->addWidget(lblArch);
    archHeaderRow->addStretch();
    archHeaderRow->addWidget(m_btnPutInTestAgain);
    archCol->addLayout(archHeaderRow);

    m_tableArchivedStrategies = new QTableWidget(0, 9, stratPanel);
    m_tableArchivedStrategies->setObjectName(QStringLiteral("tableArchivedStrategies"));
    m_tableArchivedStrategies->setHorizontalHeaderLabels({
        tr("Strategy"),
        tr("Round"),
        tr("≥24h Tests"),
        tr("Avg Views"),
        tr("Best Views"),
        tr("Women %"),
        tr("+Follows"),
        tr("Top-10% Hits"),
        tr("Reason")
    });
    m_tableArchivedStrategies->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableArchivedStrategies->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tableArchivedStrategies->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableArchivedStrategies->verticalHeader()->setVisible(false);
    m_tableArchivedStrategies->horizontalHeader()->setStretchLastSection(true);
    archCol->addWidget(m_tableArchivedStrategies, 1);
    tablesRow->addLayout(archCol, 1);

    stratPanelLayout->addLayout(tablesRow, 1);
    splitter->addWidget(stratPanel);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    ui->verticalLayout->addWidget(splitter, 1);

    connect(m_tableActiveStrategies, &QTableWidget::itemSelectionChanged, this, [this]() {
        m_btnArchiveStrategy->setEnabled(m_tableActiveStrategies->currentRow() >= 0);
    });
    connect(m_tableArchivedStrategies, &QTableWidget::itemSelectionChanged, this, [this]() {
        m_btnPutInTestAgain->setEnabled(m_tableArchivedStrategies->currentRow() >= 0
                                        || m_tableArchivedStrategies->rowCount() == 1);
    });
    connect(m_btnArchiveStrategy, &QPushButton::clicked,
            this, &PaneStatistics::_archiveSelectedActiveStrategy);
    connect(m_btnPutInTestAgain, &QPushButton::clicked,
            this, &PaneStatistics::_putSelectedArchivedStrategyInTestAgain);

    m_strategyRefreshTimer = new QTimer(this);
    m_strategyRefreshTimer->setSingleShot(true);
    m_strategyRefreshTimer->setInterval(150);
    connect(m_strategyRefreshTimer, &QTimer::timeout, this, &PaneStatistics::refreshStrategyTables);

    if (m_videos)
    {
        const auto onVideosChanged = [this]() {
            m_strategyTablesDirty = true;
            if (!m_retrieving && isVisible())
            {
                m_strategyRefreshTimer->start();
            }
        };
        connect(m_videos, &QAbstractItemModel::rowsInserted, this, onVideosChanged);
        connect(m_videos, &QAbstractItemModel::rowsRemoved, this, onVideosChanged);
        connect(m_videos, &QAbstractItemModel::dataChanged, this, onVideosChanged);
        connect(m_videos, &QAbstractItemModel::modelReset, this, onVideosChanged);
    }
    m_strategyTablesDirty = true;
}

PaneStatistics::~PaneStatistics()
{
    delete ui;
}

TableVideoStatistics *PaneStatistics::statisticsModel() const
{
    return m_model;
}

QCoro::Task<void> PaneStatistics::_retrieveStatistics()
{
    if (m_retrieving)
    {
        co_return;
    }
    m_retrieving = true;
    m_retrieveCancelFlag = std::make_shared<bool>(false);
    const QPointer<PaneStatistics> self(this);
    ui->buttonRetrieve->setEnabled(false);
    if (m_btnStopRetrieve)
    {
        m_btnStopRetrieve->setVisible(true);
    }
    if (m_retrieveProgressBox)
    {
        m_retrieveProgressBox->setVisible(true);
    }
    if (m_retrieveLogConsole)
    {
        m_retrieveLogConsole->clear();
        m_retrieveLogConsole->setVisible(true);
    }
    if (m_btnToggleRetrieveLog)
    {
        const QSignalBlocker b(m_btnToggleRetrieveLog);
        m_btnToggleRetrieveLog->setChecked(true);
        m_btnToggleRetrieveLog->setText(tr("Hide Log"));
    }
    if (m_progressRetrieve)
    {
        m_progressRetrieve->setRange(0, 0);
        m_progressRetrieve->setFormat(tr("Working…"));
    }
    if (m_lblRetrieveStatus)
    {
        m_lblRetrieveStatus->setStyleSheet(QStringLiteral("color: #2563eb; font-weight: 600;"));
        m_lblRetrieveStatus->setText(tr("Step 1/2: Fetching public statistics…"));
    }

    const auto onLog = [self](const QString &line) {
        if (!self)
        {
            return;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty())
        {
            return;
        }
        if (self->m_retrieveLogConsole)
        {
            self->m_retrieveLogConsole->appendPlainText(
                QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + trimmed);
        }
    };

    const auto onProgress = [self](int current, int total, const QString &stage) {
        if (!self)
        {
            return;
        }
        if (self->m_lblRetrieveStatus && !stage.isEmpty())
        {
            const bool paused = stage.contains(QLatin1String("PAUSED"), Qt::CaseInsensitive);
            self->m_lblRetrieveStatus->setStyleSheet(
                paused ? QStringLiteral("color: #b45309; font-weight: 700;")
                       : QStringLiteral("color: #2563eb; font-weight: 600;"));
            self->m_lblRetrieveStatus->setText(stage);
        }
        if (self->m_progressRetrieve)
        {
            if (total > 0)
            {
                self->m_progressRetrieve->setRange(0, total);
                self->m_progressRetrieve->setValue(qBound(0, current, total));
                self->m_progressRetrieve->setFormat(QStringLiteral("%v / %m (%p%)"));
            }
            else
            {
                self->m_progressRetrieve->setRange(0, 0);
                self->m_progressRetrieve->setFormat(tr("Working…"));
            }
        }
    };

    co_await SocialStatistics::retrieveFromAccounts(
        m_accounts,
        m_videos,
        this,
        m_hashtags,
        m_favoriteHooks,
        m_researchStore,
        true,
        true,
        onLog,
        m_retrieveCancelFlag,
        QString{},
        onProgress);

    if (!self)
    {
        co_return;
    }
    m_retrieving = false;
    ui->buttonRetrieve->setEnabled(true);
    if (m_btnStopRetrieve)
    {
        m_btnStopRetrieve->setVisible(false);
    }
    if (m_progressRetrieve && m_progressRetrieve->maximum() == 0)
    {
        m_progressRetrieve->setRange(0, 1);
        m_progressRetrieve->setValue(1);
        m_progressRetrieve->setFormat(tr("Done"));
    }
    if (m_lblRetrieveStatus && m_retrieveCancelFlag && *m_retrieveCancelFlag)
    {
        m_lblRetrieveStatus->setStyleSheet(QStringLiteral("color: #b45309; font-weight: 600;"));
        m_lblRetrieveStatus->setText(tr("Stopped by user (retrieved stats so far were saved)."));
    }
    else if (m_lblRetrieveStatus)
    {
        m_lblRetrieveStatus->setStyleSheet(QStringLiteral("color: #15803d; font-weight: 600;"));
    }
    refreshStrategyTables();
}

void PaneStatistics::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_strategyTablesDirty)
    {
        refreshStrategyTables();
    }
}

void PaneStatistics::refreshStrategyTables()
{
    if (m_strategyRefreshTimer)
    {
        m_strategyRefreshTimer->stop();
    }
    m_strategyTablesDirty = false;
    if (!m_tableActiveStrategies || !m_tableArchivedStrategies)
    {
        return;
    }
    if (m_chkAutoArchiveStrategies)
    {
        const QSignalBlocker blocker(m_chkAutoArchiveStrategies);
        m_chkAutoArchiveStrategies->setChecked(SocialStatistics::isAutoArchiveStrategiesEnabled());
    }

    const auto summary = SocialStatistics::summarizeReferenceExperiment(m_videos);
    const QHash<QString, int> &diskCounts = summary.generatedCountByStrategy;
    const QHash<QString, SocialStatistics::StrategyExperimentState> states =
        SocialStatistics::loadStrategyExperimentStates();
    const auto &allMethods = InspirationAdaptationMethod::all();

    QHash<QString, SocialStatistics::AdaptationStrategyStats> statsById;
    for (const auto &st : summary.strategyBreakdown)
    {
        statsById.insert(st.strategyId, st);
    }
    // Include registered strategies that have 0 measured posts yet so new/re-tested strategies are visible!
    for (auto it = allMethods.cbegin(); it != allMethods.cend(); ++it)
    {
        const auto *m = it.value();
        if (!m || statsById.contains(m->id()))
        {
            continue;
        }
        const auto stState = states.value(m->id());
        SocialStatistics::AdaptationStrategyStats st;
        st.strategyId = m->id();
        st.calibrationTarget = m->calibrationTargetCount();
        st.generatedCount = diskCounts.value(m->id(), 0);
        st.testRound = qMax(1, stState.testRound);
        st.roundGeneratedCount = qMax(0, st.generatedCount - qMax(0, stState.baselineGeneratedCount));
        st.isArchived = stState.archived;
        st.archiveReason = stState.archiveReason;
        st.archivedAtUtc = stState.archivedAtUtc;
        st.inCalibration = summary.calibratingStrategies.contains(m->id())
            || (!st.isArchived && st.calibrationTarget > 0 && st.roundGeneratedCount < st.calibrationTarget);
        statsById.insert(st.strategyId, st);
    }

    QList<SocialStatistics::AdaptationStrategyStats> activeList;
    QList<SocialStatistics::AdaptationStrategyStats> archivedList;
    for (auto it = statsById.cbegin(); it != statsById.cend(); ++it)
    {
        if (it.value().isArchived)
        {
            archivedList.append(it.value());
        }
        else
        {
            activeList.append(it.value());
        }
    }
    std::sort(activeList.begin(), activeList.end(),
              [](const SocialStatistics::AdaptationStrategyStats &a,
                 const SocialStatistics::AdaptationStrategyStats &b) {
                  if (a.count != b.count) return a.avgViews > b.avgViews;
                  return a.strategyId < b.strategyId;
              });
    std::sort(archivedList.begin(), archivedList.end(),
              [](const SocialStatistics::AdaptationStrategyStats &a,
                 const SocialStatistics::AdaptationStrategyStats &b) {
                  if (a.archivedAtUtc != b.archivedAtUtc) return a.archivedAtUtc > b.archivedAtUtc;
                  return a.strategyId < b.strategyId;
              });

    const auto displayNameFor = [&](const QString &sid) {
        if (const auto *m = allMethods.value(sid, nullptr))
        {
            return QStringLiteral("%1 (%2)").arg(m->name(), sid);
        }
        return sid;
    };

    m_tableActiveStrategies->setRowCount(activeList.size());
    for (int r = 0; r < activeList.size(); ++r)
    {
        const auto &st = activeList[r];
        QString statusText;
        if (summary.winningStrategy == st.strategyId)
        {
            statusText = tr("★ Leader (Round #%1)").arg(st.testRound);
        }
        else if (st.isEarlyStopped)
        {
            statusText = tr("⛔ Early-stopped (%1 flops)").arg(st.lowPerformerCount);
        }
        else if (st.roundGeneratedCount < st.calibrationTarget && st.calibrationTarget > 0)
        {
            statusText = tr("🧪 Testing %1/%2 (Round #%3)")
                             .arg(st.roundGeneratedCount)
                             .arg(st.calibrationTarget)
                             .arg(st.testRound);
        }
        else
        {
            statusText = tr("Active (Round #%1)").arg(st.testRound);
        }

        auto *nameItem = new QTableWidgetItem(displayNameFor(st.strategyId));
        nameItem->setData(Qt::UserRole, st.strategyId);
        m_tableActiveStrategies->setItem(r, 0, nameItem);
        m_tableActiveStrategies->setItem(r, 1, new QTableWidgetItem(statusText));
        m_tableActiveStrategies->setItem(
            r, 2,
            new QTableWidgetItem(st.testRound > 1
                                     ? tr("%1 (%2 total)").arg(st.roundGeneratedCount).arg(st.generatedCount)
                                     : QString::number(st.generatedCount)));
        m_tableActiveStrategies->setItem(
            r, 3,
            new QTableWidgetItem(QStringLiteral("%1/%2 (n=%3)")
                                     .arg(st.mature24hCount)
                                     .arg(st.calibrationTarget)
                                     .arg(st.count)));
        const double shownAvg = st.mature24hCount > 0 ? st.matureAvgViews : st.avgViews;
        m_tableActiveStrategies->setItem(
            r, 4, new QTableWidgetItem(st.count > 0 ? QString::number(qRound64(shownAvg)) : QStringLiteral("—")));
        m_tableActiveStrategies->setItem(
            r, 5, new QTableWidgetItem(st.count > 0 ? QString::number(st.bestViews) : QStringLiteral("—")));
        m_tableActiveStrategies->setItem(
            r, 6, new QTableWidgetItem(st.avgFemalePercent >= 0.0
                                           ? QStringLiteral("%1 %").arg(QString::number(st.avgFemalePercent, 'f', 0))
                                           : QStringLiteral("—")));
        m_tableActiveStrategies->setItem(
            r, 7, new QTableWidgetItem(st.totalFollows > 0
                                           ? QStringLiteral("+%1").arg(st.totalFollows)
                                           : (st.femaleMeasuredCount > 0 ? QStringLiteral("0") : QStringLiteral("—"))));
        m_tableActiveStrategies->setItem(
            r, 8, new QTableWidgetItem(QString::number(st.matureTop10HitCount)));
    }
    m_tableActiveStrategies->resizeColumnsToContents();

    m_tableArchivedStrategies->setRowCount(archivedList.size());
    for (int r = 0; r < archivedList.size(); ++r)
    {
        const auto &st = archivedList[r];
        auto *nameItem = new QTableWidgetItem(displayNameFor(st.strategyId));
        nameItem->setData(Qt::UserRole, st.strategyId);
        nameItem->setToolTip(st.archiveReason);
        const double shownAvg = st.mature24hCount > 0 ? st.matureAvgViews : st.avgViews;
        const QString avgVsAcct = summary.accountMature24hMeanViews > 0.0
            ? tr("%1 (acct %2)").arg(qRound64(shownAvg)).arg(qRound64(summary.accountMature24hMeanViews))
            : QString::number(qRound64(shownAvg));
        auto *reasonItem = new QTableWidgetItem(st.archiveReason);
        reasonItem->setToolTip(st.archiveReason);

        m_tableArchivedStrategies->setItem(r, 0, nameItem);
        m_tableArchivedStrategies->setItem(r, 1, new QTableWidgetItem(tr("Round #%1").arg(st.testRound)));
        m_tableArchivedStrategies->setItem(
            r, 2,
            new QTableWidgetItem(QStringLiteral("%1 (lifetime %2)")
                                     .arg(st.mature24hCount)
                                     .arg(st.count)));
        m_tableArchivedStrategies->setItem(r, 3, new QTableWidgetItem(avgVsAcct));
        m_tableArchivedStrategies->setItem(r, 4, new QTableWidgetItem(QString::number(st.bestViews)));
        m_tableArchivedStrategies->setItem(
            r, 5, new QTableWidgetItem(st.avgFemalePercent >= 0.0
                                           ? QStringLiteral("%1 %").arg(QString::number(st.avgFemalePercent, 'f', 0))
                                           : QStringLiteral("—")));
        m_tableArchivedStrategies->setItem(
            r, 6, new QTableWidgetItem(st.totalFollows > 0
                                           ? QStringLiteral("+%1").arg(st.totalFollows)
                                           : (st.femaleMeasuredCount > 0 ? QStringLiteral("0") : QStringLiteral("—"))));
        m_tableArchivedStrategies->setItem(r, 7, new QTableWidgetItem(QString::number(st.matureTop10HitCount)));
        m_tableArchivedStrategies->setItem(r, 8, reasonItem);
    }
    m_tableArchivedStrategies->resizeColumnsToContents();
    if (!archivedList.isEmpty() && m_tableArchivedStrategies->currentRow() < 0)
    {
        m_tableArchivedStrategies->selectRow(0);
    }
    m_btnArchiveStrategy->setEnabled(m_tableActiveStrategies->currentRow() >= 0);
    m_btnPutInTestAgain->setEnabled(m_tableArchivedStrategies->currentRow() >= 0
                                    || !archivedList.isEmpty());

    if (m_lblStrategySummary)
    {
        QString studioPart;
        if (summary.analyticsMeasuredPosts > 0)
        {
            QStringList sParts;
            if (summary.accountAvgFemalePercent >= 0.0)
            {
                sParts << tr("Avg Women: %1%").arg(QString::number(summary.accountAvgFemalePercent, 'f', 0));
            }
            sParts << tr("New Followers: +%1").arg(summary.totalNewFollowers);
            if (summary.accountAvgWatchSeconds >= 0.0)
            {
                sParts << tr("Avg Watch: %1s").arg(QString::number(summary.accountAvgWatchSeconds, 'f', 1));
            }
            studioPart = tr(" · Creator Studio (%1 posts): %2")
                .arg(summary.analyticsMeasuredPosts)
                .arg(sParts.join(QStringLiteral(", ")));
        }
        m_lblStrategySummary->setText(
            tr("Account ≥24h baseline: %1 post(s), avg %2 views · Top-10% breakout cutoff (≥24h): %3 views · "
               "%4 active strategy(s), %5 archived%6.")
                .arg(summary.totalMature24hPosts)
                .arg(qRound64(summary.accountMature24hMeanViews))
                .arg(summary.accountTop10PctViewsThreshold)
                .arg(activeList.size())
                .arg(archivedList.size())
                .arg(studioPart));
    }
}

void PaneStatistics::_archiveSelectedActiveStrategy()
{
    if (!m_tableActiveStrategies)
    {
        return;
    }
    const int row = m_tableActiveStrategies->currentRow();
    if (row < 0 || !m_tableActiveStrategies->item(row, 0))
    {
        return;
    }
    const QString sid = m_tableActiveStrategies->item(row, 0)->data(Qt::UserRole).toString();
    if (sid.isEmpty())
    {
        return;
    }
    SocialStatistics::setStrategyArchivedManual(
        sid, true, tr("Manually archived from Statistics."));
    refreshStrategyTables();
}

void PaneStatistics::_putSelectedArchivedStrategyInTestAgain()
{
    if (!m_tableArchivedStrategies)
    {
        return;
    }
    int row = m_tableArchivedStrategies->currentRow();
    if (row < 0 && m_tableArchivedStrategies->rowCount() > 0)
    {
        row = 0;
    }
    if (row < 0 || !m_tableArchivedStrategies->item(row, 0))
    {
        return;
    }
    const QString sid = m_tableArchivedStrategies->item(row, 0)->data(Qt::UserRole).toString();
    if (sid.isEmpty())
    {
        return;
    }
    SocialStatistics::putStrategyInTestAgain(sid, m_videos);
    refreshStrategyTables();
}

void PaneStatistics::_openSelectedPostInBrowser()
{
    if (!m_model || !m_videos)
    {
        return;
    }
    const QModelIndex cur = ui->tableViewStatistics->currentIndex();
    if (!cur.isValid())
    {
        QMessageBox::information(this, tr("No post selected"),
            tr("Select a published post in the Statistics table first."));
        return;
    }
    const QUuid vid = m_model->videoIdAt(cur.row());
    const auto *rec = m_videos->recordFromId(vid);
    if (!rec || rec->publications.isEmpty())
    {
        return;
    }
    QString bestUrl;
    for (const auto &pub : rec->publications)
    {
        if (!pub.postUrl.isEmpty() && !pub.postUrl.contains(QLatin1Char('#')))
        {
            bestUrl = pub.postUrl;
            break;
        }
    }
    if (bestUrl.isEmpty())
    {
        bestUrl = rec->publications.first().postUrl;
    }
    if (!bestUrl.isEmpty())
    {
        QDesktopServices::openUrl(QUrl{bestUrl});
    }
}
