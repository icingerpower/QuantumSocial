// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "PaneWorkflow.h"

#include "../DialogEditProductDetails.h"
#include "../WidgetCreativeReview.h"
#include "AbstractCli.h"
#include "../../../common/workingdirectory/WorkingDirectoryManager.h"
#include "PaneGeneration.h"
#include "PaneResearch.h"
#include "model/FavoriteHooks.h"
#include "model/PreferredHashtags.h"
#include "model/TableAccounts.h"
#include "model/TableProjects.h"
#include "model/accounts/AbstractSocialAccount.h"
#include "model/research/AiInspirationScout.h"
#include "model/research/InspirationAdaptationMethod.h"
#include "model/research/ResearchStore.h"
#include "model/research/StrategyEvolution.h"
#include "model/storytelling/StorySchemas.h"
#include "model/videogen/AbstractGenerationMethod.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videos/SocialStatistics.h"
#include "model/videos/TableVideos.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

QPixmap loadFastProductThumb(const QString &imgPath, int edge)
{
    if (imgPath.isEmpty())
    {
        return {};
    }
    QImageReader reader(imgPath);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (orig.isValid() && (orig.width() > edge * 2 || orig.height() > edge * 2))
    {
        reader.setScaledSize(orig.scaled(edge, edge, Qt::KeepAspectRatio));
    }
    const QImage img = reader.read();
    if (img.isNull())
    {
        return {};
    }
    return QPixmap::fromImage(img.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

QString jsonText(const QJsonObject &obj, const char *key)
{
    return obj.value(QLatin1String(key)).toString().trimmed();
}

} // namespace

PaneWorkflow::PaneWorkflow(TableAccounts *accounts,
                           ResearchStore *researchStore,
                           PaneResearch *paneResearch,
                           PaneGeneration *paneGeneration,
                           PanePublishing *panePublishing,
                           TableVideos *videos,
                           const QList<AbstractCli *> &availableClis,
                           FavoriteHooks *favoriteHooks,
                           QWidget *parent,
                           PreferredHashtags *hashtags)
    : QWidget(parent)
    , m_accounts(accounts)
    , m_store(researchStore)
    , m_paneResearch(paneResearch)
    , m_paneGeneration(paneGeneration)
    , m_panePublishing(panePublishing)
    , m_videos(videos)
    , m_favoriteHooks(favoriteHooks)
    , m_hashtags(hashtags)
    , m_clis(availableClis)
    , m_statsSyncCancelToken(std::make_shared<bool>(false))
    , m_aiScoutCancelToken(std::make_shared<bool>(false))
    , m_aiPlanCancelFlag(std::make_shared<bool>(false))
{
    setObjectName(QStringLiteral("paneWorkflow"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    // Top persistent context + 3-step stepper header
    auto *headerCard = new QFrame(this);
    headerCard->setFrameShape(QFrame::StyledPanel);
    headerCard->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(30, 36, 50, 0.55); border: 1px solid rgba(128, 140, 165, 0.28); border-radius: 8px; }"));
    auto *headerLayout = new QVBoxLayout(headerCard);
    headerLayout->setContentsMargins(10, 8, 10, 8);
    headerLayout->setSpacing(6);

    auto *topContextRow = new QHBoxLayout;
    auto *accLbl = new QLabel(tr("Account:"), headerCard);
    accLbl->setStyleSheet(QStringLiteral("border: none; background: transparent; font-weight: 600;"));
    topContextRow->addWidget(accLbl);

    m_accountCombo = new QComboBox(headerCard);
    m_accountCombo->setObjectName(QStringLiteral("workflowAccountCombo"));
    m_accountCombo->setMinimumContentsLength(24);
    topContextRow->addWidget(m_accountCombo);

    m_headerSummaryLabel = new QLabel(headerCard);
    m_headerSummaryLabel->setObjectName(QStringLiteral("labelWorkflowHeaderSummary"));
    m_headerSummaryLabel->setStyleSheet(QStringLiteral("border: none; background: transparent; color: #93c5fd;"));
    m_headerSummaryLabel->setWordWrap(true);
    topContextRow->addWidget(m_headerSummaryLabel, 1);

    m_btnStopGenerationTop = new QPushButton(tr("■ Stop Generation"), headerCard);
    m_btnStopGenerationTop->setObjectName(QStringLiteral("buttonWorkflowStopGeneration"));
    m_btnStopGenerationTop->setToolTip(
        tr("Stop the active or recurring generation loop permanently (clears crash-resume and scheduled cycles)."));
    m_btnStopGenerationTop->setStyleSheet(QStringLiteral(
        "QPushButton { background: rgba(220, 38, 38, 0.24); border: 1px solid rgba(248, 113, 113, 0.55); "
        "color: #fca5a5; font-weight: 700; padding: 4px 10px; border-radius: 5px; }"
        "QPushButton:disabled { background: transparent; border: 1px solid rgba(128, 140, 165, 0.20); color: #6b7280; }"));

    m_btnStopPublicationTop = new QPushButton(tr("■ Stop Publication"), headerCard);
    m_btnStopPublicationTop->setObjectName(QStringLiteral("buttonWorkflowStopPublication"));
    m_btnStopPublicationTop->setToolTip(
        tr("Stop the active or armed publication queue permanently (cancels scheduled posts and disarms crash-resume)."));
    m_btnStopPublicationTop->setStyleSheet(QStringLiteral(
        "QPushButton { background: rgba(220, 38, 38, 0.24); border: 1px solid rgba(248, 113, 113, 0.55); "
        "color: #fca5a5; font-weight: 700; padding: 4px 10px; border-radius: 5px; }"
        "QPushButton:disabled { background: transparent; border: 1px solid rgba(128, 140, 165, 0.20); color: #6b7280; }"));

    m_btnSyncStats = new QPushButton(tr("↻ Sync Stats"), headerCard);
    m_btnSyncStats->setObjectName(QStringLiteral("buttonWorkflowSyncStats"));
    m_btnSyncStats->setToolTip(
        tr("Fetch latest views, likes, and shares from your social account(s) now so winning inspirations are privileged from their 1st hit and ≥2-flop sources are retired."));
    m_btnClearGeminiChats = new QPushButton(tr("Clear Gemini Chats"), headerCard);
    m_btnClearGeminiChats->setObjectName(QStringLiteral("buttonWorkflowClearGeminiChats"));
    m_btnClearGeminiChats->setToolTip(
        tr("View and delete leftover Gemini chats saved in the local chat link cache (for example after a crash or interrupted run)."));
    auto *btnOpenResearch = new QPushButton(tr("Open Research…"), headerCard);
    btnOpenResearch->setObjectName(QStringLiteral("buttonWorkflowOpenResearch"));
    btnOpenResearch->setToolTip(tr("Switch to the Research tab to import products, edit account rules, or approve inspirations."));
    auto *btnOpenAccounts = new QPushButton(tr("Accounts…"), headerCard);
    btnOpenAccounts->setObjectName(QStringLiteral("buttonWorkflowOpenAccounts"));
    topContextRow->addWidget(m_btnStopGenerationTop);
    topContextRow->addWidget(m_btnStopPublicationTop);
    topContextRow->addWidget(m_btnSyncStats);
    topContextRow->addWidget(m_btnClearGeminiChats);
    topContextRow->addWidget(btnOpenResearch);
    topContextRow->addWidget(btnOpenAccounts);
    headerLayout->addLayout(topContextRow);

    auto *stepBar = new QHBoxLayout;
    stepBar->setSpacing(8);

    const auto makeStepBtn = [headerCard](const QString &text, const QString &objName) {
        auto *btn = new QPushButton(text, headerCard);
        btn->setObjectName(objName);
        btn->setCheckable(true);
        btn->setMinimumHeight(34);
        return btn;
    };
    m_btnStep1 = makeStepBtn(tr("1. Pick Products"), QStringLiteral("buttonWorkflowStep1"));
    m_btnStep2 = makeStepBtn(tr("2. Review Generated Content"), QStringLiteral("buttonWorkflowStep2"));
    m_btnStep3 = makeStepBtn(tr("3. Start Auto-Publish Jobs"), QStringLiteral("buttonWorkflowStep3"));

    auto *arrow12 = new QLabel(QStringLiteral("→"), headerCard);
    arrow12->setStyleSheet(QStringLiteral("border: none; background: transparent; font-weight: bold; color: #9ca3af;"));
    auto *arrow23 = new QLabel(QStringLiteral("→"), headerCard);
    arrow23->setStyleSheet(QStringLiteral("border: none; background: transparent; font-weight: bold; color: #9ca3af;"));

    stepBar->addWidget(m_btnStep1, 1);
    stepBar->addWidget(arrow12);
    stepBar->addWidget(m_btnStep2, 1);
    stepBar->addWidget(arrow23);
    stepBar->addWidget(m_btnStep3, 1);
    headerLayout->addLayout(stepBar);

    root->addWidget(headerCard);

    // Stacked 3-step pages (each wrapped in a frameless scroll area so no step can inflate
    // MainWindow's minimum width/height beyond standard desktop screens).
    auto wrapStepScroll = [this](QWidget *stepWidget) -> QScrollArea * {
        auto *sa = new QScrollArea(m_stepStack);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setWidget(stepWidget);
        return sa;
    };
    m_stepStack = new QStackedWidget(this);
    m_stepStack->setObjectName(QStringLiteral("stackedWorkflowSteps"));
    m_stepStack->addWidget(wrapStepScroll(_buildStep1Page()));
    m_stepStack->addWidget(wrapStepScroll(_buildStep2Page()));
    m_stepStack->addWidget(wrapStepScroll(_buildStep3Page()));
    root->addWidget(m_stepStack, 1);

    m_genDaemonTimer = new QTimer(this);
    m_genDaemonTimer->setSingleShot(true);
    connect(m_genDaemonTimer, &QTimer::timeout, this, &PaneWorkflow::_onGenerationDaemonTimerTick);

    m_headerBadgesTimer = new QTimer(this);
    m_headerBadgesTimer->setSingleShot(true);
    m_headerBadgesTimer->setInterval(100);
    connect(m_headerBadgesTimer, &QTimer::timeout, this, &PaneWorkflow::_updateHeaderAndStepBadges);

    m_prodSearchDebounceTimer = new QTimer(this);
    m_prodSearchDebounceTimer->setSingleShot(true);
    m_prodSearchDebounceTimer->setInterval(120);
    connect(m_prodSearchDebounceTimer, &QTimer::timeout, this, &PaneWorkflow::refreshStep1Products);

    connect(m_btnStopGenerationTop, &QPushButton::clicked, this, &PaneWorkflow::stopGenerationWorkflow);
    connect(m_btnStopPublicationTop, &QPushButton::clicked, this, &PaneWorkflow::stopPublicationWorkflow);
    connect(m_btnSyncStats, &QPushButton::clicked, this, &PaneWorkflow::syncAccountStatisticsNow);
    connect(m_btnClearGeminiChats, &QPushButton::clicked, this, &PaneWorkflow::openClearGeminiChatsDialog);
    connect(btnOpenResearch, &QPushButton::clicked, this, &PaneWorkflow::openResearchTabRequested);
    connect(btnOpenAccounts, &QPushButton::clicked, this, &PaneWorkflow::openAccountsTabRequested);

    connect(m_btnStep1, &QPushButton::clicked, this, [this]() { setCurrentStep(0); });
    connect(m_btnStep2, &QPushButton::clicked, this, [this]() { setCurrentStep(1); });
    connect(m_btnStep3, &QPushButton::clicked, this, [this]() { setCurrentStep(2); });

    connect(m_accountCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updatingUi)
        {
            return;
        }
        _syncResearchAccountSelection();
        refreshStep1Products();
        _updateHeaderAndStepBadges();
    });

    if (m_accounts)
    {
        connect(m_accounts, &QAbstractItemModel::modelReset, this, &PaneWorkflow::refreshAll);
        connect(m_accounts, &QAbstractItemModel::rowsInserted, this, &PaneWorkflow::refreshAll);
        connect(m_accounts, &QAbstractItemModel::rowsRemoved, this, &PaneWorkflow::refreshAll);
        connect(m_accounts, &QAbstractItemModel::dataChanged, this, &PaneWorkflow::refreshAll);
    }
    if (m_store)
    {
        connect(m_store, &ResearchStore::changed, this, [this]() {
            refreshStep1Products();
            _updateHeaderAndStepBadges();
        });
    }
    if (m_paneResearch)
    {
        connect(m_paneResearch, &PaneResearch::newlyImportedProductsChecked,
                this, [this](const QStringList &productIds) {
            for (const QString &pid : productIds)
            {
                if (!pid.trimmed().isEmpty())
                {
                    m_checkedProductIds.insert(pid.trimmed());
                }
            }
            refreshStep1Products();
            _updateHeaderAndStepBadges();
        });
    }
    if (m_videos)
    {
        connect(m_videos, &QAbstractItemModel::rowsInserted, this, [this]() {
            _scheduleHeaderBadgesRefresh();
        });
        connect(m_videos, &QAbstractItemModel::rowsRemoved, this, [this]() {
            _scheduleHeaderBadgesRefresh();
        });
        connect(m_videos, &QAbstractItemModel::dataChanged, this, [this]() {
            _scheduleHeaderBadgesRefresh();
        });
    }
    if (m_paneGeneration)
    {
        connect(m_paneGeneration, &PaneGeneration::autoBatchStarted, this, [this](int total) {
            if (m_limitBanner)
            {
                m_limitBanner->setVisible(false);
            }
            m_genProgressBox->setVisible(true);
            m_genProgressBar->setRange(0, qMax(1, total));
            m_genProgressBar->setValue(0);
            m_btnCancelGen->setEnabled(true);
            m_btnCancelGen->setVisible(true);
            m_btnGenerateAndNext->setEnabled(false);
            if (m_btnGenerateLoop) m_btnGenerateLoop->setEnabled(false);
        });
        connect(m_paneGeneration, &PaneGeneration::pausedAutoBatchChanged, this, [this]() {
            _updateLimitBanner();
            _updateHeaderAndStepBadges();
        });
        connect(m_paneGeneration, &PaneGeneration::autoBatchProgress, this,
                [this](int completed, int total, const QString &msg) {
            m_genProgressBox->setVisible(true);
            if (total > 0)
            {
                m_genProgressBar->setRange(0, total);
                m_genProgressBar->setValue(completed);
            }
            const QString compact = msg.simplified();
            m_genStatusLabel->setText(compact.size() > 160
                ? (compact.left(159) + QStringLiteral("…"))
                : compact);
            m_genLogConsole->appendPlainText(
                QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + msg);
        });
        connect(m_paneGeneration, &PaneGeneration::creativeGenerated, this, [this](const QString &) {
            if (m_step2Initialized)
            {
                refreshStep2Candidates(true);
            }
            _updateHeaderAndStepBadges();
        });
        connect(m_paneGeneration, &PaneGeneration::autoBatchFinished, this,
                [this](int completed, int total, bool cancelled, const QString &errorMsg) {
            m_btnCancelGen->setEnabled(false);
            m_btnCancelGen->setVisible(false);
            m_genProgressBar->setRange(0, qMax(1, total));
            m_genProgressBar->setValue(completed);

            const bool hitLimitPause = !errorMsg.isEmpty() || (m_paneGeneration && m_paneGeneration->hasPausedAutoBatch());
            if (m_genDaemonActive && !cancelled)
            {
                if (!hitLimitPause)
                {
                    ++m_genDaemonCyclesCompleted;
                    const int genThisCall = m_paneGeneration && m_paneGeneration->lastAutoBatchGeneratedCount() > 0
                        ? m_paneGeneration->lastAutoBatchGeneratedCount()
                        : completed;
                    m_genDaemonPassGenerated += qMax(0, genThisCall);
                    const bool cappedMidPass = m_paneGeneration && m_paneGeneration->lastAutoBatchReachedWindowCap();
                    const bool reachedPassTarget = (m_genDaemonPassTotal > 0 && m_genDaemonPassGenerated >= m_genDaemonPassTotal);
                    const bool stillMidPass = cappedMidPass && !reachedPassTarget;
                    if (stillMidPass)
                    {
                        m_genDaemonNextProdIdx = m_paneGeneration->lastAutoBatchNextProductIndex();
                        m_genDaemonNextSlotIdx = m_paneGeneration->lastAutoBatchNextSlotIndex();
                    }
                    else
                    {
                        ++m_genDaemonPassesCompleted;
                        m_genDaemonNextProdIdx = 0;
                        m_genDaemonNextSlotIdx = 0;
                        m_genDaemonPassGenerated = 0;
                        if (m_genDaemonContinuousLoop)
                        {
                            ++m_genDaemonProductOffset;
                            m_genDaemonNeedsPassRefresh = true;
                        }
                    }

                    if (!stillMidPass && !m_genDaemonContinuousLoop)
                    {
                        // Finite multi-window campaign finished all target creatives -> stop automatically!
                        const int finishedTotal = m_genDaemonPassTotal > 0 ? m_genDaemonPassTotal : qMax(completed, total);
                        const int windowsUsed = m_genDaemonCyclesCompleted;
                        m_genDaemonActive = false;
                        m_genDaemonNeedsPassRefresh = false;
                        m_genDaemonNextCycleUtc = QDateTime{};
                        if (m_genDaemonTimer)
                        {
                            m_genDaemonTimer->stop();
                        }
                        _armContinuousStatsTimer();
                        _saveGenerationDaemonState();
                        m_genStatusLabel->setText(
                            tr("✓ Target reached: all %1/%1 creative(s) generated across %2 window(s) — stopped automatically.")
                                .arg(finishedTotal)
                                .arg(qMax(1, windowsUsed)));
                    }
                    else
                    {
                        m_genDaemonNextCycleUtc = QDateTime::currentDateTimeUtc().addSecs(
                            qint64(qMax(1, m_genDaemonIntervalHours)) * 3600);
                        const QString nextLocalStr = m_genDaemonNextCycleUtc.toLocalTime().toString(QStringLiteral("HH:mm"));
                        if (m_genDaemonPassTotal > m_genDaemonMaxPerWindow && m_genDaemonMaxPerWindow > 0)
                        {
                            int fmtCnt = 0;
                            if (m_genDaemonBatchSpec.value(QStringLiteral("includeImage")).toBool()) ++fmtCnt;
                            if (m_genDaemonBatchSpec.value(QStringLiteral("includeCarousel")).toBool()) ++fmtCnt;
                            if (m_genDaemonBatchSpec.value(QStringLiteral("includeVideo")).toBool()) ++fmtCnt;
                            if (AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"))
                                && m_genDaemonBatchSpec.value(QStringLiteral("includeStoryVideo")).toBool())
                            {
                                ++fmtCnt;
                            }
                            const int slotsPerEntry = qMax(1, m_genDaemonBatchSpec.value(QStringLiteral("generationsPerProduct")).toInt(1))
                                * qMax(1, fmtCnt);
                            const int doneInPass = stillMidPass
                                ? qBound(0, qMax(m_genDaemonPassGenerated, m_genDaemonNextProdIdx * slotsPerEntry + m_genDaemonNextSlotIdx), m_genDaemonPassTotal)
                                : m_genDaemonPassTotal;
                            const int passDisp = stillMidPass ? (m_genDaemonPassesCompleted + 1) : m_genDaemonPassesCompleted;
                            if (stillMidPass)
                            {
                                m_genStatusLabel->setText(
                                    tr("✓ Window #%1 finished (%2/%3 saved · %4/%5 in pass #%6) — next ≤%7 scheduled at %8%9.")
                                        .arg(m_genDaemonCyclesCompleted)
                                        .arg(completed)
                                        .arg(total)
                                        .arg(doneInPass)
                                        .arg(m_genDaemonPassTotal)
                                        .arg(qMax(1, passDisp))
                                        .arg(m_genDaemonMaxPerWindow)
                                        .arg(nextLocalStr,
                                             m_genDaemonContinuousLoop
                                                 ? tr(" (Auto-Loop)")
                                                 : tr(" (will stop at %1/%1)").arg(m_genDaemonPassTotal)));
                            }
                            else
                            {
                                m_genStatusLabel->setText(
                                    tr("✓ Pass #%1 complete (%2/%2 saved) — Pass #%3 starts at %4 (will sync latest stats, evolve strategies && re-pick products).")
                                        .arg(m_genDaemonPassesCompleted)
                                        .arg(m_genDaemonPassTotal)
                                        .arg(m_genDaemonPassesCompleted + 1)
                                        .arg(nextLocalStr));
                            }
                        }
                        else
                        {
                            m_genStatusLabel->setText(
                                tr("✓ Pass #%1 finished (%2/%3 saved) — next auto-improve pass scheduled at %4 (sync stats, evolve strategies && re-pick products).")
                                    .arg(m_genDaemonPassesCompleted)
                                    .arg(completed)
                                    .arg(total)
                                    .arg(nextLocalStr));
                        }
                        _saveGenerationDaemonState();
                        _armGenerationDaemonTimer();
                    }
                }
                else
                {
                    // Limit/quota hit while daemon is active: retry automatically at next interval (max 1h)
                    const qint64 retrySecs = qMin<qint64>(qint64(qMax(1, m_genDaemonIntervalHours)) * 3600, 3600);
                    m_genDaemonNextCycleUtc = QDateTime::currentDateTimeUtc().addSecs(retrySecs);
                    m_genStatusLabel->setText(
                        tr("⚠ Limit reached (%1/%2 saved) — auto-resuming at %3: %4")
                            .arg(completed)
                            .arg(total)
                            .arg(m_genDaemonNextCycleUtc.toLocalTime().toString(QStringLiteral("HH:mm")), errorMsg));
                    _saveGenerationDaemonState();
                    _armGenerationDaemonTimer();
                }
            }
            else if (!errorMsg.isEmpty())
            {
                m_genStatusLabel->setText(tr("⚠ Limit reached (%1/%2 saved): %3")
                    .arg(completed).arg(total).arg(errorMsg));
            }
            else if (cancelled)
            {
                m_genStatusLabel->setText(tr("Stopped (%1/%2 creative(s) saved).").arg(completed).arg(total));
            }
            else
            {
                m_genStatusLabel->setText(tr("Finished: %1/%2 creative(s) generated!").arg(completed).arg(total));
            }
            _updateLimitBanner();
            _updateStep1SummaryAndButtons();
            _updateHeaderAndStepBadges();

            const bool shouldAdvance = m_triggeredBatchFromWorkflow && completed > 0 && !cancelled && !hitLimitPause
                && currentStep() == 0;
            m_triggeredBatchFromWorkflow = false;
            if (completed > 0)
            {
                refreshStep2Candidates(m_step2Initialized);
            }
            if (shouldAdvance)
            {
                setCurrentStep(1);
            }
        });
        connect(m_paneGeneration, &PaneGeneration::videoRegenerationQueueChanged, this,
                [this](int pendingCount, const QString &activeShortCode) {
            if (m_step2RegenStatusLabel)
            {
                if (pendingCount > 0)
                {
                    m_step2RegenStatusLabel->setStyleSheet(QStringLiteral(
                        "background: rgba(217, 119, 6, 0.16); border: 1px solid rgba(251, 191, 36, 0.45); "
                        "color: #fde68a; border-radius: 6px; padding: 6px 10px; font-weight: 600;"));
                    const QString pausedReason = m_paneGeneration->pausedVideoRegenerationReason();
                    if (!pausedReason.isEmpty() && !m_paneGeneration->isVideoRegenerationRunning()
                        && !m_paneGeneration->isAutoBatchRunning())
                    {
                        m_step2RegenStatusLabel->setText(
                            tr("⚠ Regeneration paused on video limit (%1 queued): %2").arg(pendingCount).arg(pausedReason));
                    }
                    else if (!activeShortCode.isEmpty())
                    {
                        m_step2RegenStatusLabel->setText(
                            tr("↻ Regenerating %1 in background (%2 queued)…").arg(activeShortCode).arg(pendingCount));
                    }
                    else
                    {
                        m_step2RegenStatusLabel->setText(
                            tr("↻ %1 video regeneration(s) queued in async workflow…").arg(pendingCount));
                    }
                    m_step2RegenStatusLabel->setVisible(true);
                }
            }
            if (!m_paneGeneration->isAutoBatchRunning())
            {
                if (pendingCount > 0 && m_paneGeneration->isVideoRegenerationRunning())
                {
                    m_genProgressBox->setVisible(true);
                    m_genProgressBar->setRange(0, 0);
                    m_btnCancelGen->setEnabled(true);
                    m_btnCancelGen->setVisible(true);
                }
                else if (pendingCount == 0 && !m_syncingStats && !m_scoutingAi)
                {
                    m_btnCancelGen->setEnabled(false);
                    m_btnCancelGen->setVisible(false);
                    m_genProgressBar->setRange(0, 1);
                    m_genProgressBar->setValue(1);
                }
            }
            if (pendingCount == 0 && activeShortCode.isEmpty() && m_genDaemonActive)
            {
                _armGenerationDaemonTimer();
            }
            _updateLimitBanner();
            _updateStep1SummaryAndButtons();
            _updateHeaderAndStepBadges();
        });
        connect(m_paneGeneration, &PaneGeneration::videoRegenerationProgress, this,
                [this](const QString &origCode, const QString &msg) {
            const QString line = tr("[Regenerate %1] %2").arg(origCode, msg);
            if (m_genLogConsole)
            {
                m_genLogConsole->appendPlainText(
                    QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + line);
            }
            const QString compact = line.simplified();
            const QString clipped = compact.size() > 160 ? (compact.left(159) + QStringLiteral("…")) : compact;
            if (m_genStatusLabel && !m_paneGeneration->isAutoBatchRunning())
            {
                m_genProgressBox->setVisible(true);
                m_genStatusLabel->setText(clipped);
            }
            if (m_step2RegenStatusLabel)
            {
                const int pending = m_paneGeneration->pendingVideoRegenerationCount();
                m_step2RegenStatusLabel->setStyleSheet(QStringLiteral(
                    "background: rgba(217, 119, 6, 0.16); border: 1px solid rgba(251, 191, 36, 0.45); "
                    "color: #fde68a; border-radius: 6px; padding: 6px 10px; font-weight: 600;"));
                m_step2RegenStatusLabel->setText(pending > 1
                    ? tr("↻ %1 (%2 queued)").arg(clipped).arg(pending)
                    : tr("↻ %1").arg(clipped));
                m_step2RegenStatusLabel->setVisible(true);
            }
        });
        connect(m_paneGeneration, &PaneGeneration::videoRegenerationCompleted, this,
                [this](const QString &origCode, const QString &newCode) {
            const QString msg = tr("✓ Regenerated %1 → %2 (added to Step 2 review list).").arg(origCode, newCode);
            if (m_genLogConsole)
            {
                m_genLogConsole->appendPlainText(
                    QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + msg);
            }
            if (m_genStatusLabel && !m_paneGeneration->isAutoBatchRunning())
            {
                m_genStatusLabel->setText(msg);
            }
            if (m_step2RegenStatusLabel)
            {
                const int remaining = m_paneGeneration->pendingVideoRegenerationCount();
                if (remaining == 0)
                {
                    m_step2RegenStatusLabel->setStyleSheet(QStringLiteral(
                        "background: rgba(22, 163, 74, 0.16); border: 1px solid rgba(74, 222, 128, 0.45); "
                        "color: #86efac; border-radius: 6px; padding: 6px 10px; font-weight: 600;"));
                    m_step2RegenStatusLabel->setText(msg);
                    m_step2RegenStatusLabel->setVisible(true);
                }
            }
            _updateHeaderAndStepBadges();
        });
        connect(m_paneGeneration, &PaneGeneration::videoRegenerationFailed, this,
                [this](const QString &origCode, const QString &errMsg, bool pausedOnLimit) {
            const QString msg = pausedOnLimit
                ? tr("⚠ Regeneration of %1 paused on video limit: %2").arg(origCode, errMsg)
                : tr("⚠ Regeneration of %1 failed: %2").arg(origCode, errMsg);
            if (m_genLogConsole)
            {
                m_genLogConsole->appendPlainText(
                    QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + msg);
            }
            if (m_genStatusLabel && !m_paneGeneration->isAutoBatchRunning())
            {
                m_genStatusLabel->setText(msg);
            }
            if (m_step2RegenStatusLabel)
            {
                m_step2RegenStatusLabel->setStyleSheet(QStringLiteral(
                    "background: rgba(220, 38, 38, 0.18); border: 1px solid rgba(248, 113, 113, 0.50); "
                    "color: #fca5a5; border-radius: 6px; padding: 6px 10px; font-weight: 600;"));
                m_step2RegenStatusLabel->setText(msg);
                m_step2RegenStatusLabel->setVisible(true);
            }
            if (pausedOnLimit && m_genDaemonActive && !m_paneGeneration->isAutoBatchRunning())
            {
                const qint64 retrySecs = qMin<qint64>(qint64(qMax(1, m_genDaemonIntervalHours)) * 3600, 3600);
                m_genDaemonNextCycleUtc = QDateTime::currentDateTimeUtc().addSecs(retrySecs);
                _saveGenerationDaemonState();
                _armGenerationDaemonTimer();
            }
            _updateLimitBanner();
            _updateStep1SummaryAndButtons();
            _updateHeaderAndStepBadges();
        });
    }
    if (m_panePublishing)
    {
        connect(m_panePublishing, &PanePublishing::logLineAppended, this, [this](const QString &line) {
            if (m_publishLogConsole)
            {
                m_publishLogConsole->appendPlainText(line);
            }
        });
        connect(m_panePublishing, &PanePublishing::queueUpdated, this, [this]() {
            if (m_step2Initialized && currentStep() == 1)
            {
                refreshStep2Candidates(true);
            }
            _refreshStep3QueueTable();
            _updateStep3Buttons();
            _updateHeaderAndStepBadges();
        });
        connect(m_panePublishing, &PanePublishing::statusTextChanged, this, [this](const QString &txt) {
            if (m_publishStatusLabel && (m_panePublishing->isJobRunning() || m_panePublishing->isPublicationArmed()))
            {
                m_publishStatusLabel->setText(txt);
            }
        });
        connect(m_panePublishing, &PanePublishing::jobStateChanged, this, [this](bool) {
            if (m_publishStatusLabel)
            {
                m_publishStatusLabel->setText(m_panePublishing->statusText());
            }
            _armContinuousStatsTimer();
            _refreshStep3QueueTable();
            _updateStep3Buttons();
            _updateHeaderAndStepBadges();
        });
    }

    refreshAll();
    setCurrentStep(0);
    QTimer::singleShot(50, this, &PaneWorkflow::restoreGenerationDaemon);
}

PaneWorkflow::~PaneWorkflow()
{
    if (m_statsSyncCancelToken)
    {
        *m_statsSyncCancelToken = true;
    }
    if (m_aiScoutCancelToken)
    {
        *m_aiScoutCancelToken = true;
    }
    if (m_aiPlanCancelFlag)
    {
        *m_aiPlanCancelFlag = true;
    }
}

void PaneWorkflow::_populatePolicyFallbackCliCombo(const QString &previousSelection)
{
    if (!m_comboPolicyFallbackCli)
    {
        return;
    }
    const QSignalBlocker blocker(m_comboPolicyFallbackCli);
    m_comboPolicyFallbackCli->clear();
    m_comboPolicyFallbackCli->addItem(tr("Disabled (stay on primary)"), QString{});
    for (AbstractCli *cli : m_clis)
    {
        if (!cli)
        {
            continue;
        }
        const bool isGrok = cli->getName().contains(QLatin1String("Grok"), Qt::CaseInsensitive)
            || cli->getExecutable().compare(QLatin1String("grok"), Qt::CaseInsensitive) == 0;
        if (cli->canGenImages() || cli->canGenVideoFromImages() || cli->canGenVideosFromText() || isGrok)
        {
            m_comboPolicyFallbackCli->addItem(cli->getName(), cli->getName());
        }
    }

    int targetIdx = -1;
    if (!previousSelection.isEmpty())
    {
        targetIdx = m_comboPolicyFallbackCli->findData(previousSelection);
    }

    if (targetIdx < 0)
    {
        QSettings appSettings;
        QSettings uiSettings = m_store
            ? QSettings(m_store->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat)
            : QSettings();
        bool hasSavedChoice = false;
        QString savedName;
        if (uiSettings.contains(QStringLiteral("autoBatch/policyFallbackCli")))
        {
            hasSavedChoice = true;
            savedName = uiSettings.value(QStringLiteral("autoBatch/policyFallbackCli")).toString().trimmed();
        }
        else if (appSettings.contains(QStringLiteral("generation/policyFallbackCli")))
        {
            hasSavedChoice = true;
            savedName = appSettings.value(QStringLiteral("generation/policyFallbackCli")).toString().trimmed();
        }

        if (hasSavedChoice)
        {
            targetIdx = savedName.isEmpty() ? 0 : m_comboPolicyFallbackCli->findData(savedName);
        }
    }

    if (targetIdx < 0)
    {
        // First-run default: auto-pick Grok when available, otherwise stay Disabled.
        targetIdx = m_comboPolicyFallbackCli->findData(QStringLiteral("Grok"));
        if (targetIdx < 0)
        {
            for (int i = 1; i < m_comboPolicyFallbackCli->count(); ++i)
            {
                if (m_comboPolicyFallbackCli->itemData(i).toString().startsWith(
                        QLatin1String("Grok"), Qt::CaseInsensitive))
                {
                    targetIdx = i;
                    break;
                }
            }
        }
        if (targetIdx < 0)
        {
            targetIdx = 0;
        }
    }

    m_comboPolicyFallbackCli->setCurrentIndex(targetIdx);
    if (m_spinPolicyFallbackAfter)
    {
        m_spinPolicyFallbackAfter->setEnabled(!m_comboPolicyFallbackCli->currentData().toString().isEmpty());
    }
}

void PaneWorkflow::setAvailableClis(const QList<AbstractCli *> &clis)
{
    m_clis = clis;
    QSettings appSettings;
    QSettings uiSettings(QStringLiteral("QuantumSocial"), QStringLiteral("PaneWorkflow"));

    if (m_comboPromptCli)
    {
        const QString prev = m_comboPromptCli->currentText().trimmed();
        QSignalBlocker blocker(m_comboPromptCli);
        m_comboPromptCli->clear();
        int defaultPromptIdx = 0;
        bool foundTextOnlyFallback = false;
        for (AbstractCli *cli : m_clis)
        {
            if (!cli) continue;
            if (!foundTextOnlyFallback && !cli->canGenImages())
            {
                defaultPromptIdx = m_comboPromptCli->count();
                foundTextOnlyFallback = true;
            }
            m_comboPromptCli->addItem(cli->getName(), QVariant::fromValue(cli));
        }
        if (m_comboPromptCli->count() == 0)
        {
            m_comboPromptCli->addItem(tr("(No AI CLI detected)"), QVariant{});
            m_comboPromptCli->setEnabled(false);
        }
        else
        {
            m_comboPromptCli->setEnabled(true);
            int idx = prev.isEmpty() ? -1 : m_comboPromptCli->findText(prev);
            if (idx < 0)
            {
                const QString savedPromptCli = uiSettings.value(
                    QStringLiteral("autoBatch/promptCli"),
                    appSettings.value(QStringLiteral("generation/promptCli")).toString()).toString();
                idx = m_comboPromptCli->findText(savedPromptCli);
            }
            m_comboPromptCli->setCurrentIndex(idx >= 0 ? idx : defaultPromptIdx);
        }
    }

    if (m_comboImageCli)
    {
        const QString prev = m_comboImageCli->currentText().trimmed();
        QSignalBlocker blocker(m_comboImageCli);
        m_comboImageCli->clear();
        for (AbstractCli *cli : m_clis)
        {
            if (cli && cli->canGenImages())
            {
                m_comboImageCli->addItem(cli->getName(), QVariant::fromValue(cli));
            }
        }
        if (m_comboImageCli->count() == 0)
        {
            m_comboImageCli->addItem(tr("(No image-capable CLI detected)"), QVariant{});
            m_comboImageCli->setEnabled(false);
        }
        else
        {
            m_comboImageCli->setEnabled(true);
            int idx = prev.isEmpty() ? -1 : m_comboImageCli->findText(prev);
            if (idx < 0)
            {
                const QString savedImageCli = uiSettings.value(
                    QStringLiteral("autoBatch/imageCli"),
                    appSettings.value(QStringLiteral("generation/imageCli")).toString()).toString();
                idx = m_comboImageCli->findText(savedImageCli);
            }
            m_comboImageCli->setCurrentIndex(idx >= 0 ? idx : 0);
        }
    }

    if (m_comboPolicyFallbackCli)
    {
        const QString prevFallback = m_comboPolicyFallbackCli->currentData().toString().trimmed();
        _populatePolicyFallbackCliCombo(prevFallback);
    }
}

QWidget *PaneWorkflow::_buildStep1Page()
{
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("pageWorkflowStep1"));
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);

    auto *splitter = new QSplitter(Qt::Horizontal, page);
    pageLayout->addWidget(splitter, 1);

    // Left: Product selection + live product photo preview
    auto *leftBox = new QGroupBox(tr("Step 1A — Pick Eligible Products to Generate For"), splitter);
    auto *leftLayout = new QVBoxLayout(leftBox);

    auto *filterRow = new QHBoxLayout;
    m_prodSearchEdit = new QLineEdit(leftBox);
    m_prodSearchEdit->setObjectName(QStringLiteral("editWorkflowProductSearch"));
    m_prodSearchEdit->setPlaceholderText(tr("Filter products by color, title, ASIN, or category…"));
    m_prodSearchEdit->setClearButtonEnabled(true);
    filterRow->addWidget(m_prodSearchEdit, 1);

    m_chkOnlySelectedProducts = new QCheckBox(tr("Only checked"), leftBox);
    m_chkOnlySelectedProducts->setObjectName(QStringLiteral("checkWorkflowOnlySelected"));
    filterRow->addWidget(m_chkOnlySelectedProducts);

    m_btnCheckAllProducts = new QPushButton(tr("Check all"), leftBox);
    m_btnCheckAllProducts->setObjectName(QStringLiteral("buttonWorkflowCheckAllProducts"));
    m_btnClearProducts = new QPushButton(tr("Clear"), leftBox);
    m_btnClearProducts->setObjectName(QStringLiteral("buttonWorkflowClearProducts"));
    auto *btnRefreshCatalog = new QPushButton(tr("↻ Refresh"), leftBox);
    btnRefreshCatalog->setObjectName(QStringLiteral("buttonWorkflowRefreshProducts"));
    btnRefreshCatalog->setToolTip(
        tr("Re-scan your AmazonTemplate3 directory for newly added A+ products "
           "(displays a preview dialog with images if any new products are found)."));
    connect(btnRefreshCatalog, &QPushButton::clicked, this, [this]() {
        if (m_paneResearch && m_paneResearch->hasConfiguredProductDirectory())
        {
            _syncResearchAccountSelection();
            m_paneResearch->importProducts();
        }
        else
        {
            emit openResearchTabRequested();
        }
    });
    filterRow->addWidget(m_btnCheckAllProducts);
    filterRow->addWidget(m_btnClearProducts);
    filterRow->addWidget(btnRefreshCatalog);
    leftLayout->addLayout(filterRow);

    auto *listAndPreviewRow = new QHBoxLayout;
    m_productList = new QListWidget(leftBox);
    m_productList->setObjectName(QStringLiteral("listWorkflowProducts"));
    m_productList->setIconSize(QSize(48, 48));
    listAndPreviewRow->addWidget(m_productList, 1);

    auto *prodPreviewBox = new QFrame(leftBox);
    prodPreviewBox->setFrameShape(QFrame::StyledPanel);
    prodPreviewBox->setFixedWidth(190);
    auto *prodPreviewLayout = new QVBoxLayout(prodPreviewBox);
    prodPreviewLayout->setContentsMargins(6, 6, 6, 6);
    m_prodPreviewImg = new QLabel(prodPreviewBox);
    m_prodPreviewImg->setObjectName(QStringLiteral("labelWorkflowProductPreview"));
    m_prodPreviewImg->setAlignment(Qt::AlignCenter);
    m_prodPreviewImg->setFixedSize(174, 174);
    m_prodPreviewImg->setStyleSheet(QStringLiteral(
        "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 8px; }"));
    m_prodPreviewCaption = new QLabel(prodPreviewBox);
    m_prodPreviewCaption->setWordWrap(true);
    m_prodPreviewCaption->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    m_prodPreviewCaption->setStyleSheet(QStringLiteral("font-size: 11px;"));
    m_btnEditStep1Product = new QPushButton(tr("Edit name / price…"), prodPreviewBox);
    m_btnEditStep1Product->setObjectName(QStringLiteral("buttonWorkflowEditProductDetails"));
    m_btnEditStep1Product->setEnabled(false);
    connect(m_btnEditStep1Product, &QPushButton::clicked, this, &PaneWorkflow::_editSelectedStep1Product);
    prodPreviewLayout->addWidget(m_prodPreviewImg);
    prodPreviewLayout->addWidget(m_prodPreviewCaption, 1);
    prodPreviewLayout->addWidget(m_btnEditStep1Product);
    listAndPreviewRow->addWidget(prodPreviewBox);

    leftLayout->addLayout(listAndPreviewRow, 1);

    m_selectedProductsLabel = new QLabel(leftBox);
    m_selectedProductsLabel->setObjectName(QStringLiteral("labelWorkflowSelectedProducts"));
    leftLayout->addWidget(m_selectedProductsLabel);
    splitter->addWidget(leftBox);

    // Right: Creative batch options + inline progress (wrapped in frameless scroll area so Step 1
    // never inflates MainWindow's minimum width/height beyond standard desktop screens!)
    auto *rightScroll = new QScrollArea(splitter);
    rightScroll->setWidgetResizable(true);
    rightScroll->setFrameShape(QFrame::NoFrame);
    rightScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    rightScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto *rightBox = new QGroupBox(tr("Step 1B — Batch Formats && Inline Generation"), rightScroll);
    auto *rightLayout = new QVBoxLayout(rightBox);

    m_inspirationsInfoLabel = new QLabel(rightBox);
    m_inspirationsInfoLabel->setObjectName(QStringLiteral("labelWorkflowInspirationsInfo"));
    m_inspirationsInfoLabel->setWordWrap(true);
    m_inspirationsInfoLabel->setStyleSheet(QStringLiteral(
        "background: rgba(59, 130, 246, 0.12); border: 1px solid rgba(59, 130, 246, 0.30); "
        "border-radius: 6px; padding: 6px 8px;"));
    rightLayout->addWidget(m_inspirationsInfoLabel);

    QSettings uiSettings = m_store
        ? QSettings(m_store->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat)
        : QSettings();
    QSettings appSettings;

    auto *form = new QFormLayout;
    m_spinGenPerProduct = new QSpinBox(rightBox);
    m_spinGenPerProduct->setObjectName(QStringLiteral("spinWorkflowGenPerProduct"));
    m_spinGenPerProduct->setRange(1, 50);
    m_spinGenPerProduct->setToolTip(
        tr("Number of creatives generated for EACH checked format below per selected product "
           "(e.g. 2 with Video + Carousel checked = 2 videos + 2 carousels per product)."));
    m_spinGenPerProduct->setValue(uiSettings.value(QStringLiteral("autoBatch/generationsPerProduct"), 2).toInt());
    form->addRow(tr("Generations per product (each format):"), m_spinGenPerProduct);

    auto *prodSrcRow = new QHBoxLayout;
    prodSrcRow->setContentsMargins(0, 0, 0, 0);
    prodSrcRow->setSpacing(6);
    m_comboProductSource = new QComboBox(rightBox);
    m_comboProductSource->setObjectName(QStringLiteral("comboWorkflowProductSource"));
    m_comboProductSource->addItem(tr("Hybrid (Selected + MCP Outfits/Pairs)"), QStringLiteral("hybrid"));
    m_comboProductSource->addItem(tr("MCP Auto-Discovery (Pradize Bestsellers)"), QStringLiteral("mcp_auto"));
    m_comboProductSource->addItem(tr("Manual Selected Products Only"), QStringLiteral("manual"));
    const QString savedProdSrc = uiSettings.value(
        QStringLiteral("autoBatch/productSource"), QStringLiteral("hybrid")).toString();
    const int psIdx = m_comboProductSource->findData(savedProdSrc);
    m_comboProductSource->setCurrentIndex(psIdx >= 0 ? psIdx : 0);
    m_comboProductSource->setToolTip(
        tr("Choose whether products come from your checked list, Hybrid (checked hero + MCP companions/outfits), "
           "or pure MCP Auto-Discovery.\n"
           "MCP obeys this working directory's Major Product Type (Settings tab, e.g. mostly Heels) "
           "unless a strategy enables 'Pick all product types' (such as full outfit strategies)."));
    m_spinMcpProductCount = new QSpinBox(rightBox);
    m_spinMcpProductCount->setObjectName(QStringLiteral("spinWorkflowMcpProductCount"));
    m_spinMcpProductCount->setRange(1, 100);
    m_spinMcpProductCount->setSuffix(tr(" MCP prod(s)"));
    m_spinMcpProductCount->setValue(uiSettings.value(QStringLiteral("autoBatch/mcpProductCount"), 3).toInt());
    m_spinMcpProductCount->setEnabled(m_comboProductSource->currentData().toString() == QLatin1String("mcp_auto"));
    prodSrcRow->addWidget(m_comboProductSource, 1);
    prodSrcRow->addWidget(m_spinMcpProductCount);
    form->addRow(tr("Product source (MCP):"), prodSrcRow);

    auto *repeatRow = new QHBoxLayout;
    repeatRow->setContentsMargins(0, 0, 0, 0);
    m_chkRepeatGeneration = new QCheckBox(tr("Pace in windows every"), rightBox);
    m_chkRepeatGeneration->setObjectName(QStringLiteral("checkWorkflowRepeatEveryHours"));
    m_chkRepeatGeneration->setToolTip(
        tr("Splits a large campaign (e.g. 30 creatives) into paced windows of at most M creatives every H hours.\n"
           "• Use \"Generate N & Stop\" to finish all N creatives across windows and then stop automatically.\n"
           "• Use \"∞ Auto-Loop\" to keep going pass after pass — syncing latest stats, evolving strategies, and re-picking products after every pass."));
    m_chkRepeatGeneration->setChecked(uiSettings.value(QStringLiteral("autoBatch/repeatEveryHoursEnabled"), false).toBool());
    m_spinRepeatHours = new QSpinBox(rightBox);
    m_spinRepeatHours->setObjectName(QStringLiteral("spinWorkflowRepeatHours"));
    m_spinRepeatHours->setRange(1, 168);
    m_spinRepeatHours->setSuffix(tr(" hour(s)"));
    m_spinRepeatHours->setValue(uiSettings.value(QStringLiteral("autoBatch/repeatIntervalHours"), 6).toInt());
    auto *lblMaxCap = new QLabel(tr("· max"), rightBox);
    m_spinMaxPerWindow = new QSpinBox(rightBox);
    m_spinMaxPerWindow->setObjectName(QStringLiteral("spinWorkflowMaxPerWindow"));
    m_spinMaxPerWindow->setRange(1, 500);
    m_spinMaxPerWindow->setSuffix(tr(" / window"));
    m_spinMaxPerWindow->setToolTip(
        tr("Exact creative target generated in each window until the pass target is completed.\n"
           "Example: 30 creatives total with 10 / window every 6 hours -> Window 1 saves 10, Window 2 saves 10 more, Window 3 saves the final 10."));
    m_spinMaxPerWindow->setValue(qMax(1, uiSettings.value(QStringLiteral("autoBatch/maxCreativesPerWindow"), 10).toInt()));
    repeatRow->addWidget(m_chkRepeatGeneration);
    repeatRow->addWidget(m_spinRepeatHours);
    repeatRow->addWidget(lblMaxCap);
    repeatRow->addWidget(m_spinMaxPerWindow);
    repeatRow->addStretch();
    form->addRow(tr("Window pacing:"), repeatRow);

    m_comboPromptCli = new QComboBox(rightBox);
    m_comboPromptCli->setObjectName(QStringLiteral("comboWorkflowPromptCli"));
    m_comboPromptCli->setToolTip(
        tr("AI CLI used to plan creative prompts, write hooks & captions, and run quality checks."));
    int defaultPromptIdx = 0;
    bool foundTextOnlyFallback = false;
    for (AbstractCli *cli : m_clis)
    {
        if (!cli) continue;
        if (!foundTextOnlyFallback && !cli->canGenImages())
        {
            defaultPromptIdx = m_comboPromptCli->count();
            foundTextOnlyFallback = true;
        }
        m_comboPromptCli->addItem(cli->getName(), QVariant::fromValue(cli));
    }
    if (m_comboPromptCli->count() == 0)
    {
        m_comboPromptCli->addItem(tr("(No AI CLI detected)"), QVariant{});
        m_comboPromptCli->setEnabled(false);
    }
    else
    {
        const QString savedPromptCli = uiSettings.value(
            QStringLiteral("autoBatch/promptCli"),
            appSettings.value(QStringLiteral("generation/promptCli")).toString()).toString();
        const int pIdx = m_comboPromptCli->findText(savedPromptCli);
        m_comboPromptCli->setCurrentIndex(pIdx >= 0 ? pIdx : defaultPromptIdx);
    }
    form->addRow(tr("Content / prompt CLI:"), m_comboPromptCli);

    m_comboImageCli = new QComboBox(rightBox);
    m_comboImageCli->setObjectName(QStringLiteral("comboWorkflowImageCli"));
    m_comboImageCli->setToolTip(
        tr("Image-capable AI CLI used for product swaps, video starting frames, 4-slide carousels, and single images."));
    for (AbstractCli *cli : m_clis)
    {
        if (cli && cli->canGenImages())
        {
            m_comboImageCli->addItem(cli->getName(), QVariant::fromValue(cli));
        }
    }
    if (m_comboImageCli->count() == 0)
    {
        m_comboImageCli->addItem(tr("(No image-capable CLI detected)"), QVariant{});
        m_comboImageCli->setEnabled(false);
    }
    else
    {
        const QString savedImageCli = uiSettings.value(
            QStringLiteral("autoBatch/imageCli"),
            appSettings.value(QStringLiteral("generation/imageCli")).toString()).toString();
        const int iIdx = m_comboImageCli->findText(savedImageCli);
        if (iIdx >= 0)
        {
            m_comboImageCli->setCurrentIndex(iIdx);
        }
    }
    form->addRow(tr("Image generation CLI:"), m_comboImageCli);

    m_comboAspectFormat = new QComboBox(rightBox);
    m_comboAspectFormat->setObjectName(QStringLiteral("comboWorkflowAspectFormat"));
    m_comboAspectFormat->addItems({
        QStringLiteral("vertical (9:16)"),
        QStringLiteral("square (1:1)"),
        QStringLiteral("horizontal (16:9)")
    });
    const QString savedFmt = uiSettings.value(QStringLiteral("autoBatch/videoFormat"),
                                              QStringLiteral("vertical (9:16)")).toString();
    const int fmtIdx = m_comboAspectFormat->findText(savedFmt);
    if (fmtIdx >= 0) m_comboAspectFormat->setCurrentIndex(fmtIdx);
    form->addRow(tr("Aspect ratio:"), m_comboAspectFormat);

    auto *videoRow = new QHBoxLayout;
    m_chkFormatVideo = new QCheckBox(tr("Short-form Video (.mp4)"), rightBox);
    m_chkFormatVideo->setObjectName(QStringLiteral("checkWorkflowFormatVideo"));
    m_chkFormatVideo->setChecked(uiSettings.value(QStringLiteral("autoBatch/includeVideo"), true).toBool());
    m_comboVideoGen = new QComboBox(rightBox);
    m_comboVideoGen->setObjectName(QStringLiteral("comboWorkflowVideoGenerator"));
    m_comboVideoGen->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboVideoGen->setMinimumContentsLength(14);
    m_comboVideoGen->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto autoLabel = [this]() {
        const auto *genSettings = m_paneGeneration ? m_paneGeneration->generationSettings() : nullptr;
        return genSettings
            ? tr("Auto — %1").arg(genSettings->routingSummary())
            : tr("Auto (Settings routing & failover)");
    };
    m_comboVideoGen->addItem(autoLabel(), QStringLiteral("auto"));
    const auto &allVidGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    const QStringList orderedVidGenIds = (m_paneGeneration && m_paneGeneration->generationSettings())
        ? m_paneGeneration->generationSettings()->registeredGeneratorIds()
        : allVidGens.keys();
    for (const QString &genId : orderedVidGenIds)
    {
        if (auto *gen = allVidGens.value(genId))
        {
            m_comboVideoGen->addItem(gen->getName(), genId);
        }
    }
    if (m_paneGeneration && m_paneGeneration->generationSettings())
    {
        connect(m_paneGeneration->generationSettings(), &TableGenerationSettings::routingChanged,
                this, [this, autoLabel]() {
            if (!m_comboVideoGen)
            {
                return;
            }
            const int autoIdx = m_comboVideoGen->findData(QStringLiteral("auto"));
            if (autoIdx >= 0)
            {
                m_comboVideoGen->setItemText(autoIdx, autoLabel());
            }
        });
    }
    QString savedGenId = uiSettings.value(QStringLiteral("autoBatch/videoGeneratorId"),
                                          QStringLiteral("auto")).toString();
    if (!uiSettings.value(QStringLiteral("autoBatch/videoGeneratorRoutingInitialized"), false).toBool()
        && (savedGenId.isEmpty() || savedGenId == QLatin1String("gemini-browser")))
    {
        savedGenId = QStringLiteral("auto");
    }
    const int genIdx = m_comboVideoGen->findData(savedGenId);
    if (genIdx >= 0) m_comboVideoGen->setCurrentIndex(genIdx);
    m_comboVideoGen->setEnabled(m_chkFormatVideo->isChecked() && m_comboVideoGen->count() > 0);
    connect(m_chkFormatVideo, &QCheckBox::toggled, m_comboVideoGen, &QWidget::setEnabled);
    videoRow->addWidget(m_chkFormatVideo);
    videoRow->addWidget(m_comboVideoGen, 1);
    form->addRow(tr("Formats:"), videoRow);

    auto *fallbackRow = new QHBoxLayout;
    fallbackRow->setContentsMargins(0, 0, 0, 0);
    fallbackRow->setSpacing(6);
    m_comboPolicyFallbackCli = new QComboBox(rightBox);
    m_comboPolicyFallbackCli->setObjectName(QStringLiteral("comboWorkflowPolicyFallbackCli"));
    m_comboPolicyFallbackCli->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboPolicyFallbackCli->setMinimumContentsLength(14);
    m_comboPolicyFallbackCli->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_comboPolicyFallbackCli->setToolTip(tr(
        "Fallback CLI (default: Grok) automatically used for BOTH video and image generation "
        "after the primary backend hits the configured number of policy blocks or consecutive failures."));
    auto *lblFallbackAfter = new QLabel(tr("after"), rightBox);
    m_spinPolicyFallbackAfter = new QSpinBox(rightBox);
    m_spinPolicyFallbackAfter->setObjectName(QStringLiteral("spinWorkflowPolicyFallbackAfter"));
    m_spinPolicyFallbackAfter->setRange(1, 10);
    m_spinPolicyFallbackAfter->setValue(qBound(1, uiSettings.value(
        QStringLiteral("autoBatch/policyFallbackAfter"),
        appSettings.value(QStringLiteral("generation/policyFallbackAfter"), 3)).toInt(), 10));
    m_spinPolicyFallbackAfter->setSuffix(tr(" fail(s)"));
    m_spinPolicyFallbackAfter->setToolTip(tr(
        "Number of policy blocks or image/video generation failures on the primary backend before "
        "switching automatically to the fallback CLI (default: 3). Applies to both video and image generation."));
    _populatePolicyFallbackCliCombo();
    fallbackRow->addWidget(m_comboPolicyFallbackCli, 1);
    fallbackRow->addWidget(lblFallbackAfter);
    fallbackRow->addWidget(m_spinPolicyFallbackAfter);
    form->addRow(tr("Policy retry fallback (video + image):"), fallbackRow);

    m_chkFormatCarousel = new QCheckBox(tr("Photo Carousel / Slideshow (2–4 Slides, Multi-Product && Outfits)"), rightBox);
    m_chkFormatCarousel->setObjectName(QStringLiteral("checkWorkflowFormatCarousel"));
    m_chkFormatCarousel->setChecked(uiSettings.value(QStringLiteral("autoBatch/includeCarousel"), true).toBool());
    form->addRow(QString{}, m_chkFormatCarousel);

    m_chkCarouselOverlay = new QCheckBox(tr("Overlay catchy hook text onto carousel slides"), rightBox);
    m_chkCarouselOverlay->setObjectName(QStringLiteral("checkWorkflowCarouselOverlay"));
    m_chkCarouselOverlay->setChecked(uiSettings.value(QStringLiteral("autoBatch/carouselHookOverlay"), true).toBool());
    m_chkCarouselOverlay->setEnabled(m_chkFormatCarousel->isChecked());
    connect(m_chkFormatCarousel, &QCheckBox::toggled, m_chkCarouselOverlay, &QWidget::setEnabled);
    form->addRow(QString{}, m_chkCarouselOverlay);

    m_chkFormatImage = new QCheckBox(tr("Single Editorial Image → 5s Slow-Zoom Video (Quote / 4-Pair Grid)"), rightBox);
    m_chkFormatImage->setObjectName(QStringLiteral("checkWorkflowFormatImage"));
    m_chkFormatImage->setChecked(uiSettings.value(QStringLiteral("autoBatch/includeImage"), false).toBool());
    form->addRow(QString{}, m_chkFormatImage);

    const bool storyAutoGenAvailable
        = AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"));
    m_chkFormatStoryVideo = new QCheckBox(
        tr("🎬 Storytelling Video (Google Flow multi-shot, optional upgrade card)"), rightBox);
    m_chkFormatStoryVideo->setObjectName(QStringLiteral("checkWorkflowFormatStoryVideo"));
    m_chkFormatStoryVideo->setToolTip(
        tr("Produces multi-shot storytelling videos piece-by-piece using Google Flow + Vision QA. "
           "Off by default so you can test Storytelling first in the Generation tab before adding it to automated runs."));
    m_chkFormatStoryVideo->setChecked(
        storyAutoGenAvailable
        && uiSettings.value(QStringLiteral("autoBatch/includeStoryVideo"), false).toBool());
    m_chkFormatStoryVideo->setEnabled(storyAutoGenAvailable);
    m_chkFormatStoryVideo->setVisible(storyAutoGenAvailable);
    if (storyAutoGenAvailable)
    {
        form->addRow(QString{}, m_chkFormatStoryVideo);
    }

    m_storyOptionsRow = new QWidget(rightBox);
    m_storyOptionsRow->setObjectName(QStringLiteral("widgetWorkflowStoryOptions"));
    auto *storyOptVBox = new QVBoxLayout(m_storyOptionsRow);
    storyOptVBox->setContentsMargins(16, 0, 0, 2);
    storyOptVBox->setSpacing(4);

    auto *storyOptRow1 = new QHBoxLayout;
    storyOptRow1->setContentsMargins(0, 0, 0, 0);
    storyOptRow1->setSpacing(6);

    m_comboStoryTemplate = new QComboBox(m_storyOptionsRow);
    m_comboStoryTemplate->setObjectName(QStringLiteral("comboWorkflowStoryTemplate"));
    m_comboStoryTemplate->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboStoryTemplate->setMinimumContentsLength(12);
    m_comboStoryTemplate->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_comboStoryTemplate->addItem(tr("Template: Auto-Mix"), QStringLiteral("mix"));
    for (const auto &tpl : Storytelling::availableTemplates())
    {
        m_comboStoryTemplate->addItem(tpl.name, tpl.id);
    }
    const QString savedStoryTpl = uiSettings.value(QStringLiteral("autoBatch/storyTemplateId"), QStringLiteral("mix")).toString();
    const int tplIdx = m_comboStoryTemplate->findData(savedStoryTpl);
    if (tplIdx >= 0) m_comboStoryTemplate->setCurrentIndex(tplIdx);
    storyOptRow1->addWidget(m_comboStoryTemplate, 1);

    m_comboStoryUpgradePolicy = new QComboBox(m_storyOptionsRow);
    m_comboStoryUpgradePolicy->setObjectName(QStringLiteral("comboWorkflowStoryUpgradePolicy"));
    m_comboStoryUpgradePolicy->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboStoryUpgradePolicy->setMinimumContentsLength(12);
    m_comboStoryUpgradePolicy->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_comboStoryUpgradePolicy->addItem(tr("Card: A/B Test (None / Luxury / Hybrid)"), QStringLiteral("ab_test"));
    m_comboStoryUpgradePolicy->addItem(tr("Card: None (pure story)"), QStringLiteral("none"));
    m_comboStoryUpgradePolicy->addItem(tr("Card: Hybrid Luxury-Gamer"), QStringLiteral("luxury_gaming"));
    m_comboStoryUpgradePolicy->addItem(tr("Card: Quiet Luxury Editorial"), QStringLiteral("luxury_upgrade"));
    m_comboStoryUpgradePolicy->addItem(tr("Card: Gaming RPG"), QStringLiteral("gaming_rpg"));
    const QString savedUpgradePol = uiSettings.value(
        QStringLiteral("autoBatch/storyUpgradePolicy"), QStringLiteral("ab_test")).toString();
    const int upgIdx = m_comboStoryUpgradePolicy->findData(savedUpgradePol);
    if (upgIdx >= 0) m_comboStoryUpgradePolicy->setCurrentIndex(upgIdx);
    storyOptRow1->addWidget(m_comboStoryUpgradePolicy, 1);
    storyOptVBox->addLayout(storyOptRow1);

    auto *storyOptRow2 = new QHBoxLayout;
    storyOptRow2->setContentsMargins(0, 0, 0, 0);
    storyOptRow2->setSpacing(10);
    m_chkStoryShowPrice = new QCheckBox(tr("Show price"), m_storyOptionsRow);
    m_chkStoryShowPrice->setObjectName(QStringLiteral("checkWorkflowStoryShowPrice"));
    m_chkStoryShowPrice->setChecked(uiSettings.value(QStringLiteral("autoBatch/storyShowPrice"), true).toBool());
    storyOptRow2->addWidget(m_chkStoryShowPrice);

    m_chkStoryTeaserMode = new QCheckBox(tr("Teaser-first (~30%)"), m_storyOptionsRow);
    m_chkStoryTeaserMode->setObjectName(QStringLiteral("checkWorkflowStoryTeaserMode"));
    m_chkStoryTeaserMode->setToolTip(
        tr("Generates only the first ~30% (opening teaser) first so you can validate performance before completing the remaining ~70% from Step 2."));
    m_chkStoryTeaserMode->setChecked(uiSettings.value(QStringLiteral("autoBatch/storyTeaserMode"), true).toBool());
    storyOptRow2->addWidget(m_chkStoryTeaserMode);
    storyOptRow2->addStretch(1);
    storyOptVBox->addLayout(storyOptRow2);

    m_storyOptionsRow->setEnabled(m_chkFormatStoryVideo->isChecked());
    connect(m_chkFormatStoryVideo, &QCheckBox::toggled, m_storyOptionsRow, &QWidget::setEnabled);
    auto updateVideoComboEnabled = [this]() {
        if (m_comboVideoGen)
        {
            const bool needVideoGen = (m_chkFormatVideo && m_chkFormatVideo->isChecked())
                || (m_chkFormatStoryVideo && m_chkFormatStoryVideo->isChecked());
            m_comboVideoGen->setEnabled(needVideoGen && m_comboVideoGen->count() > 0);
        }
    };
    connect(m_chkFormatVideo, &QCheckBox::toggled, this, updateVideoComboEnabled);
    connect(m_chkFormatStoryVideo, &QCheckBox::toggled, this, updateVideoComboEnabled);
    updateVideoComboEnabled();
    m_storyOptionsRow->setVisible(storyAutoGenAvailable);
    if (storyAutoGenAvailable)
    {
        form->addRow(QString{}, m_storyOptionsRow);
    }

    m_chkAutoSyncStats = new QCheckBox(
        tr("Auto-sync latest account statistics before generating"), rightBox);
    m_chkAutoSyncStats->setObjectName(QStringLiteral("checkWorkflowAutoSyncStats"));
    m_chkAutoSyncStats->setToolTip(
        tr("Automatically scans your account for newly published posts or stale (>30 min) stats before Step 1 generation so yesterday's winners are immediately privileged."));
    m_chkAutoSyncStats->setChecked(uiSettings.value(QStringLiteral("autoBatch/autoSyncStats"), true).toBool());
    form->addRow(QString{}, m_chkAutoSyncStats);

    auto *stratArchiveRow = new QHBoxLayout;
    stratArchiveRow->setContentsMargins(0, 0, 0, 0);
    stratArchiveRow->setSpacing(6);
    m_chkAutoArchiveStrategies = new QCheckBox(
        tr("Auto-archive strategies below average after 8 tests (≥24h, no top-10% hit)"), rightBox);
    m_chkAutoArchiveStrategies->setObjectName(QStringLiteral("checkWorkflowAutoArchiveStrategies"));
    m_chkAutoArchiveStrategies->setToolTip(
        tr("Checked by default: once a strategy accumulates ≥8 mature (≥24h) test posts whose average is below "
           "your account's ≥24h average AND none of those posts reached the top 10% after 24 hours, "
           "the strategy is archived automatically.\n"
           "Click \"Strategies & Archive…\" (or open the Statistics tab) anytime to inspect archived strategies and click \"Put in test again\"."));
    m_chkAutoArchiveStrategies->setChecked(SocialStatistics::isAutoArchiveStrategiesEnabled());
    m_btnManageStrategies = new QPushButton(tr("🧪 Strategies && Archive…"), rightBox);
    m_btnManageStrategies->setObjectName(QStringLiteral("buttonWorkflowManageStrategies"));
    m_btnManageStrategies->setToolTip(
        tr("Inspect active, calibrating, and archived strategies with ≥24h statistics and \"Put in test again\" on new products."));
    stratArchiveRow->addWidget(m_chkAutoArchiveStrategies, 1);
    stratArchiveRow->addWidget(m_btnManageStrategies);
    form->addRow(QString{}, stratArchiveRow);

    m_chkNewStrategiesOnly = new QCheckBox(
        tr("🧪 New strategies only (100% active trials, least-tested first)"), rightBox);
    m_chkNewStrategiesOnly->setObjectName(QStringLiteral("checkWorkflowNewStrategiesOnly"));
    m_chkNewStrategiesOnly->setToolTip(
        tr("When checked, skips proven-winner slots and tests ONLY active trial strategies (automatically enabling "
           "all new v3 strategies if not yet registered and rotating strictly least-tested first across cycles)."));
    m_chkNewStrategiesOnly->setChecked(uiSettings.value(QStringLiteral("autoBatch/newStrategiesOnly"), false).toBool());
    form->addRow(QString{}, m_chkNewStrategiesOnly);

    auto *aiPickerBox = new QVBoxLayout;
    aiPickerBox->setContentsMargins(0, 2, 0, 2);
    aiPickerBox->setSpacing(4);

    auto *aiRow1 = new QHBoxLayout;
    aiRow1->setContentsMargins(0, 0, 0, 0);
    aiRow1->setSpacing(6);
    m_chkAiPicker = new QCheckBox(tr("🤖 AI picks inspirations"), rightBox);
    m_chkAiPicker->setObjectName(QStringLiteral("checkWorkflowAiPicker"));
    m_chkAiPicker->setToolTip(
        tr("Autonomously scouts Pinterest & TikTok (keywords + registered accounts), visually evaluates product match, "
           "female appeal & product spotlight, optionally post-processes face/text/background, and competes 50/50 against "
           "your human picks — earning up to 80% share if AI beats you on published views!"));
    m_comboAiShareMode = new QComboBox(rightBox);
    m_comboAiShareMode->setObjectName(QStringLiteral("comboWorkflowAiShareMode"));
    m_comboAiShareMode->addItem(tr("Auto (50/50 → 20–80% by stats)"), QStringLiteral("auto"));
    m_comboAiShareMode->addItem(tr("Manual override:"), QStringLiteral("manual"));

    m_sliderAiShare = new QSlider(Qt::Horizontal, rightBox);
    m_sliderAiShare->setObjectName(QStringLiteral("sliderWorkflowAiShare"));
    m_sliderAiShare->setRange(0, 100);
    m_sliderAiShare->setValue(50);
    m_sliderAiShare->setMinimumWidth(75);
    m_sliderAiShare->setToolTip(tr("Share of generated creatives using AI-picked inspirations (0% = Human only, 50% = Half/Half, 100% = AI only)."));

    m_spinAiSharePct = new QSpinBox(rightBox);
    m_spinAiSharePct->setObjectName(QStringLiteral("spinWorkflowAiSharePct"));
    m_spinAiSharePct->setRange(0, 100);
    m_spinAiSharePct->setSuffix(tr("% AI"));
    m_spinAiSharePct->setValue(50);

    aiRow1->addWidget(m_chkAiPicker);
    aiRow1->addWidget(m_comboAiShareMode);
    aiRow1->addWidget(m_sliderAiShare, 1);
    aiRow1->addWidget(m_spinAiSharePct);
    aiPickerBox->addLayout(aiRow1);

    auto *aiRow2 = new QHBoxLayout;
    aiRow2->setContentsMargins(0, 0, 0, 0);
    aiRow2->setSpacing(6);
    m_btnAiScoutSettings = new QPushButton(tr("⚙ Accounts && Scout Rules…"), rightBox);
    m_btnAiScoutSettings->setObjectName(QStringLiteral("buttonWorkflowAiScoutSettings"));
    m_btnAiScoutSettings->setToolTip(
        tr("Choose platforms (Pinterest / TikTok), register social accounts for the AI to browse, and configure autonomous image post-processing."));
    m_btnAiScoutNow = new QPushButton(tr("🔍 Scout AI Picks Now"), rightBox);
    m_btnAiScoutNow->setObjectName(QStringLiteral("buttonWorkflowAiScoutNow"));
    m_btnAiScoutNow->setToolTip(
        tr("Run an immediate AI scouting & visual evaluation pass on Pinterest / TikTok right now."));
    aiRow2->addWidget(m_btnAiScoutSettings);
    aiRow2->addWidget(m_btnAiScoutNow);
    aiRow2->addStretch();
    aiPickerBox->addLayout(aiRow2);

    form->addRow(tr("AI Picker:"), aiPickerBox);

    rightLayout->addLayout(form);

    // Limit reached / paused batch decision panel (hidden unless a batch paused on quota/limit)
    m_limitBanner = new QFrame(rightBox);
    m_limitBanner->setObjectName(QStringLiteral("widgetWorkflowLimitBanner"));
    m_limitBanner->setFrameShape(QFrame::StyledPanel);
    m_limitBanner->setStyleSheet(QStringLiteral(
        "QFrame#widgetWorkflowLimitBanner { background: rgba(217, 119, 6, 0.20); "
        "border: 1px solid rgba(251, 191, 36, 0.65); border-radius: 6px; }"));
    auto *limitLayout = new QVBoxLayout(m_limitBanner);
    limitLayout->setContentsMargins(10, 8, 10, 8);
    limitLayout->setSpacing(6);

    m_limitBannerLabel = new QLabel(m_limitBanner);
    m_limitBannerLabel->setObjectName(QStringLiteral("labelWorkflowLimitReason"));
    m_limitBannerLabel->setWordWrap(true);
    m_limitBannerLabel->setStyleSheet(QStringLiteral("border: none; background: transparent; color: #fde68a; font-weight: 600;"));
    limitLayout->addWidget(m_limitBannerLabel);

    auto *limitBtns = new QHBoxLayout;
    limitBtns->setSpacing(6);
    m_btnPauseAndPublish = new QPushButton(tr("⏸ Publish Now && Resume Later →"), m_limitBanner);
    m_btnPauseAndPublish->setObjectName(QStringLiteral("buttonWorkflowPauseAndPublish"));
    m_btnPauseAndPublish->setToolTip(
        tr("Move temporarily to Step 2 / Step 3 to publish already-generated creatives while keeping the remaining slots paused so you can come back and resume later."));
    m_btnPauseAndPublish->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 700; padding: 5px 10px; border-radius: 5px; }"));

    m_btnStopAndPublish = new QPushButton(tr("⏹ Stop Batch && Publish →"), m_limitBanner);
    m_btnStopAndPublish->setObjectName(QStringLiteral("buttonWorkflowStopAndPublish"));
    m_btnStopAndPublish->setToolTip(
        tr("Stop and discard the remaining slots permanently, then move to Step 2 to publish what was already generated."));
    m_btnStopAndPublish->setStyleSheet(QStringLiteral(
        "QPushButton { background: rgba(220, 38, 38, 0.28); border: 1px solid rgba(248, 113, 113, 0.60); "
        "color: #fca5a5; font-weight: 700; padding: 5px 10px; border-radius: 5px; }"));

    m_btnResumeBatch = new QPushButton(tr("▶ Resume Remaining"), m_limitBanner);
    m_btnResumeBatch->setObjectName(QStringLiteral("buttonWorkflowResumeBatch"));
    m_btnResumeBatch->setToolTip(
        tr("Resume generating the remaining creatives from where the batch paused (uses the currently selected CLIs above)."));
    m_btnResumeBatch->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 5px 10px; border-radius: 5px; }"));

    limitBtns->addWidget(m_btnPauseAndPublish);
    limitBtns->addWidget(m_btnStopAndPublish);
    limitBtns->addWidget(m_btnResumeBatch);
    limitLayout->addLayout(limitBtns);
    m_limitBanner->setVisible(false);
    rightLayout->addWidget(m_limitBanner);

    // Inline generation progress box
    m_genProgressBox = new QWidget(rightBox);
    m_genProgressBox->setObjectName(QStringLiteral("widgetWorkflowGenProgress"));
    auto *progLayout = new QVBoxLayout(m_genProgressBox);
    progLayout->setContentsMargins(0, 6, 0, 0);

    auto *progHeader = new QHBoxLayout;
    m_genStatusLabel = new QLabel(tr("Ready to generate."), m_genProgressBox);
    m_genStatusLabel->setObjectName(QStringLiteral("labelWorkflowGenStatus"));
    m_genStatusLabel->setWordWrap(true);
    m_genStatusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_btnCancelGen = new QPushButton(tr("Cancel Generation"), m_genProgressBox);
    m_btnCancelGen->setObjectName(QStringLiteral("buttonWorkflowCancelGen"));
    m_btnCancelGen->setStyleSheet(QStringLiteral("color: #e89774; font-weight: 600;"));
    m_btnCancelGen->setVisible(false);
    progHeader->addWidget(m_genStatusLabel, 1);
    progHeader->addWidget(m_btnCancelGen);
    progLayout->addLayout(progHeader);

    m_genProgressBar = new QProgressBar(m_genProgressBox);
    m_genProgressBar->setObjectName(QStringLiteral("progressWorkflowGeneration"));
    m_genProgressBar->setRange(0, 1);
    m_genProgressBar->setValue(0);
    progLayout->addWidget(m_genProgressBar);

    m_genLogConsole = new QPlainTextEdit(m_genProgressBox);
    m_genLogConsole->setObjectName(QStringLiteral("textWorkflowGenLog"));
    m_genLogConsole->setReadOnly(true);
    m_genLogConsole->setMaximumBlockCount(3000);
    m_genLogConsole->setStyleSheet(QStringLiteral("QPlainTextEdit { font-family: monospace; font-size: 11px; }"));
    progLayout->addWidget(m_genLogConsole, 1);

    rightLayout->addWidget(m_genProgressBox, 1);
    rightScroll->setWidget(rightBox);
    splitter->addWidget(rightScroll);
    splitter->setSizes({620, 500});

    // Bottom action bar of Step 1
    auto *bottomBar = new QHBoxLayout;
    m_btnSkipToStep2 = new QPushButton(tr("Skip to Step 2: Review Existing Content →"), page);
    m_btnSkipToStep2->setObjectName(QStringLiteral("buttonWorkflowSkipToStep2"));
    m_btnSkipToStep2->setMinimumHeight(36);

    m_btnGenerateAndNext = new QPushButton(tr("✨ Generate Selected Products && Stop →"), page);
    m_btnGenerateAndNext->setObjectName(QStringLiteral("buttonWorkflowGenerate"));
    m_btnGenerateAndNext->setMinimumHeight(36);
    m_btnGenerateAndNext->setToolTip(
        tr("Generate the exact target number of creatives (paced across windows if enabled), then stop automatically once the full count is reached."));
    m_btnGenerateAndNext->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 700; padding: 6px 14px; border-radius: 6px; }"
        "QPushButton:disabled { background: #374151; color: #9ca3af; }"));

    m_btnGenerateLoop = new QPushButton(tr("∞ Auto-Loop (Sync Stats, Evolve && Repeat)"), page);
    m_btnGenerateLoop->setObjectName(QStringLiteral("buttonWorkflowGenerateLoop"));
    m_btnGenerateLoop->setMinimumHeight(36);
    m_btnGenerateLoop->setToolTip(
        tr("Continuous self-improving loop until you click \"■ Stop Generation\":\n"
           "1) Generates up to M creatives per window every H hours until the full N-creative pass is done.\n"
           "2) After each full pass (e.g. 30/30), retrieves latest account statistics, evolves & prunes strategies from the stats, re-picks fresh products, and starts the next pass automatically."));
    m_btnGenerateLoop->setStyleSheet(QStringLiteral(
        "QPushButton { background: #4f46e5; border: 1px solid #818cf8; color: white; font-weight: 700; padding: 6px 14px; border-radius: 6px; }"
        "QPushButton:disabled { background: #374151; border-color: #4b5563; color: #9ca3af; }"));

    bottomBar->addStretch();
    bottomBar->addWidget(m_btnSkipToStep2);
    bottomBar->addWidget(m_btnGenerateAndNext);
    bottomBar->addWidget(m_btnGenerateLoop);
    pageLayout->addLayout(bottomBar);

    // Step 1 signal connections
    connect(m_prodSearchEdit, &QLineEdit::textChanged, this, [this]() {
        if (m_prodSearchDebounceTimer)
        {
            m_prodSearchDebounceTimer->start();
        }
        else
        {
            refreshStep1Products();
        }
    });
    connect(m_chkOnlySelectedProducts, &QCheckBox::toggled, this, [this]() { refreshStep1Products(); });
    connect(m_btnCheckAllProducts, &QPushButton::clicked, this, [this]() {
        m_updatingUi = true;
        for (int i = 0; i < m_productList->count(); ++i)
        {
            auto *it = m_productList->item(i);
            it->setCheckState(Qt::Checked);
            m_checkedProductIds.insert(it->data(Qt::UserRole).toString());
        }
        m_updatingUi = false;
        if (m_chkOnlySelectedProducts->isChecked())
        {
            refreshStep1Products();
        }
        else
        {
            _updateHeaderAndStepBadges();
        }
    });
    connect(m_btnClearProducts, &QPushButton::clicked, this, [this]() {
        m_checkedProductIds.clear();
        m_updatingUi = true;
        for (int i = 0; i < m_productList->count(); ++i)
        {
            m_productList->item(i)->setCheckState(Qt::Unchecked);
        }
        m_updatingUi = false;
        if (m_chkOnlySelectedProducts->isChecked())
        {
            refreshStep1Products();
        }
        else
        {
            _updateHeaderAndStepBadges();
        }
    });
    connect(m_productList, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
        if (m_updatingUi || !it)
        {
            return;
        }
        const QString pid = it->data(Qt::UserRole).toString();
        if (it->checkState() == Qt::Checked)
        {
            m_checkedProductIds.insert(pid);
        }
        else
        {
            m_checkedProductIds.remove(pid);
        }
        _updateHeaderAndStepBadges();
    });
    connect(m_productList, &QListWidget::currentRowChanged, this, [this](int) {
        _updateStep1ProductPreview();
    });

    connect(m_spinGenPerProduct, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        _updateStep1SummaryAndButtons();
    });
    if (m_comboProductSource)
    {
        connect(m_comboProductSource, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (m_spinMcpProductCount)
            {
                m_spinMcpProductCount->setEnabled(
                    m_comboProductSource->currentData().toString() == QLatin1String("mcp_auto"));
            }
            _saveStep1Settings();
            _updateStep1SummaryAndButtons();
        });
    }
    if (m_spinMcpProductCount)
    {
        connect(m_spinMcpProductCount, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
            _saveStep1Settings();
            _updateStep1SummaryAndButtons();
        });
    }
    connect(m_comboPromptCli, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (auto *cli = m_comboPromptCli->currentData().value<AbstractCli *>())
        {
            QSettings().setValue(QStringLiteral("generation/promptCli"), cli->getName());
            if (m_paneGeneration)
            {
                m_paneGeneration->setSelectedPromptCli(cli->getName());
            }
            if (m_store)
            {
                QSettings s(m_store->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat);
                s.setValue(QStringLiteral("autoBatch/promptCli"), cli->getName());
            }
        }
        _updateStep1SummaryAndButtons();
    });
    connect(m_comboImageCli, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (auto *cli = m_comboImageCli->currentData().value<AbstractCli *>())
        {
            QSettings().setValue(QStringLiteral("generation/imageCli"), cli->getName());
            if (m_store)
            {
                QSettings s(m_store->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat);
                s.setValue(QStringLiteral("autoBatch/imageCli"), cli->getName());
            }
        }
        _updateStep1SummaryAndButtons();
    });
    connect(m_chkFormatVideo, &QCheckBox::toggled, this, [this](bool) { _updateStep1SummaryAndButtons(); });
    if (m_comboPolicyFallbackCli)
    {
        connect(m_comboPolicyFallbackCli, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            const QString chosen = m_comboPolicyFallbackCli->currentData().toString().trimmed();
            if (m_spinPolicyFallbackAfter)
            {
                m_spinPolicyFallbackAfter->setEnabled(!chosen.isEmpty());
            }
            QSettings().setValue(QStringLiteral("generation/policyFallbackCli"), chosen);
            _saveStep1Settings();
        });
    }
    if (m_spinPolicyFallbackAfter)
    {
        connect(m_spinPolicyFallbackAfter, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int val) {
            QSettings().setValue(QStringLiteral("generation/policyFallbackAfter"), qBound(1, val, 10));
            _saveStep1Settings();
        });
    }
    connect(m_chkFormatCarousel, &QCheckBox::toggled, this, [this](bool) { _updateStep1SummaryAndButtons(); });
    connect(m_chkFormatImage, &QCheckBox::toggled, this, [this](bool) { _updateStep1SummaryAndButtons(); });
    connect(m_chkFormatStoryVideo, &QCheckBox::toggled, this, [this](bool) {
        _saveStep1Settings();
        _updateStep1SummaryAndButtons();
    });
    connect(m_comboStoryTemplate, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        _saveStep1Settings();
    });
    connect(m_comboStoryUpgradePolicy, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        _saveStep1Settings();
    });
    connect(m_chkStoryShowPrice, &QCheckBox::toggled, this, [this](bool) { _saveStep1Settings(); });
    connect(m_chkStoryTeaserMode, &QCheckBox::toggled, this, [this](bool) { _saveStep1Settings(); });
    if (m_chkNewStrategiesOnly)
    {
        connect(m_chkNewStrategiesOnly, &QCheckBox::toggled, this, [this](bool) {
            _saveStep1Settings();
            _updateStep1SummaryAndButtons();
        });
    }
    connect(m_chkRepeatGeneration, &QCheckBox::toggled, this, [this](bool) {
        _saveStep1Settings();
        _updateStep1SummaryAndButtons();
    });
    connect(m_spinRepeatHours, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        _saveStep1Settings();
        if (m_genDaemonActive)
        {
            m_genDaemonIntervalHours = m_spinRepeatHours->value();
            _saveGenerationDaemonState();
            _updateHeaderAndStepBadges();
        }
        else
        {
            _updateStep1SummaryAndButtons();
        }
    });
    connect(m_spinMaxPerWindow, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        _saveStep1Settings();
        if (m_genDaemonActive)
        {
            m_genDaemonMaxPerWindow = qMax(1, m_spinMaxPerWindow->value());
            _saveGenerationDaemonState();
            _updateHeaderAndStepBadges();
        }
        else
        {
            _updateStep1SummaryAndButtons();
        }
    });
    connect(m_chkAutoSyncStats, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_store)
        {
            QSettings s(m_store->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat);
            s.setValue(QStringLiteral("autoBatch/autoSyncStats"), checked);
        }
    });
    connect(m_chkAutoArchiveStrategies, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_updatingUi) return;
        SocialStatistics::setAutoArchiveStrategiesEnabled(checked);
        if (checked && m_videos)
        {
            const auto exp = SocialStatistics::summarizeReferenceExperiment(m_videos);
            SocialStatistics::applyAutoArchiveStrategiesFromExperiment(exp);
        }
        refreshStep1Products();
    });
    connect(m_btnManageStrategies, &QPushButton::clicked, this, &PaneWorkflow::openStrategyArchiveDialog);
    connect(m_chkAiPicker, &QCheckBox::toggled, this, [this](bool) {
        if (m_updatingUi) return;
        _persistAiPickerControlsToProfile();
        _syncAiPickerControlsFromProfile();
        refreshStep1Products();
        _updateHeaderAndStepBadges();
    });
    connect(m_comboAiShareMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updatingUi) return;
        _persistAiPickerControlsToProfile();
        _syncAiPickerControlsFromProfile();
        refreshStep1Products();
        _updateHeaderAndStepBadges();
    });
    connect(m_sliderAiShare, &QSlider::valueChanged, this, [this](int val) {
        if (m_updatingUi) return;
        {
            const QSignalBlocker b(m_spinAiSharePct);
            m_spinAiSharePct->setValue(val);
        }
        _persistAiPickerControlsToProfile();
        refreshStep1Products();
    });
    connect(m_spinAiSharePct, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int val) {
        if (m_updatingUi) return;
        {
            const QSignalBlocker b(m_sliderAiShare);
            m_sliderAiShare->setValue(val);
        }
        _persistAiPickerControlsToProfile();
        refreshStep1Products();
    });
    connect(m_btnAiScoutSettings, &QPushButton::clicked, this, &PaneWorkflow::openAiScoutSettingsDialog);
    connect(m_btnAiScoutNow, &QPushButton::clicked, this, &PaneWorkflow::scoutAiInspirationsNow);

    connect(m_btnCancelGen, &QPushButton::clicked, this, &PaneWorkflow::stopGenerationWorkflow);
    connect(m_btnPauseAndPublish, &QPushButton::clicked, this, [this]() {
        // Keep paused batch checkpoint intact so user can return to Step 1 or Generation tab to resume later!
        refreshStep2Candidates(false);
        setCurrentStep(1);
    });
    connect(m_btnStopAndPublish, &QPushButton::clicked, this, [this]() {
        if (m_paneGeneration)
        {
            m_paneGeneration->discardPausedAutoBatch();
        }
        _updateLimitBanner();
        _updateHeaderAndStepBadges();
        refreshStep2Candidates(false);
        setCurrentStep(1);
    });
    connect(m_btnResumeBatch, &QPushButton::clicked, this, [this]() {
        if (!m_paneGeneration || m_paneGeneration->isAutoBatchRunning()
            || m_paneGeneration->isVideoRegenerationRunning())
        {
            return;
        }
        _saveStep1Settings();
        QString promptCliName;
        QString imageCliName;
        if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
        {
            promptCliName = pCli->getName();
        }
        if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
        {
            imageCliName = iCli->getName();
        }
        if (m_paneGeneration->hasPausedAutoBatch())
        {
            m_triggeredBatchFromWorkflow = true;
            if (!m_paneGeneration->resumePausedAutoBatch(promptCliName, imageCliName))
            {
                m_triggeredBatchFromWorkflow = false;
            }
        }
        else if (m_paneGeneration->hasPendingVideoRegenerations())
        {
            m_paneGeneration->resumePendingVideoRegenerations(promptCliName, imageCliName);
        }
    });
    connect(m_btnSkipToStep2, &QPushButton::clicked, this, [this]() {
        refreshStep2Candidates(true);
        setCurrentStep(1);
    });
    connect(m_btnGenerateAndNext, &QPushButton::clicked, this, &PaneWorkflow::startStep1Generation);
    connect(m_btnGenerateLoop, &QPushButton::clicked, this, &PaneWorkflow::startStep1ContinuousLoopGeneration);

    _updateLimitBanner();
    return page;
}

QWidget *PaneWorkflow::_buildStep2Page()
{
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("pageWorkflowStep2"));
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);

    QSettings settings;

    // Top filter + AI select bar
    auto *topBar = new QHBoxLayout;
    topBar->addWidget(new QLabel(tr("Max age:"), page));
    m_spinMaxDaysOld = new QSpinBox(page);
    m_spinMaxDaysOld->setObjectName(QStringLiteral("spinWorkflowMaxDaysOld"));
    m_spinMaxDaysOld->setRange(0, 365);
    m_spinMaxDaysOld->setSpecialValueText(tr("All ages"));
    m_spinMaxDaysOld->setSuffix(tr(" day(s)"));
    m_spinMaxDaysOld->setValue(settings.value(QStringLiteral("publishing/maxGenerationAgeDays"), 10).toInt());
    topBar->addWidget(m_spinMaxDaysOld);

    topBar->addSpacing(8);
    topBar->addWidget(new QLabel(tr("Posts to select:"), page));
    m_spinTargetPosts = new QSpinBox(page);
    m_spinTargetPosts->setObjectName(QStringLiteral("spinWorkflowTargetPosts"));
    m_spinTargetPosts->setRange(1, 100);
    m_spinTargetPosts->setValue(settings.value(QStringLiteral("publishing/totalPosts"), 6).toInt());
    topBar->addWidget(m_spinTargetPosts);

    topBar->addSpacing(8);
    topBar->addWidget(new QLabel(tr("AI Planner:"), page));
    m_comboPlannerCli = new QComboBox(page);
    m_comboPlannerCli->setObjectName(QStringLiteral("comboWorkflowPlannerCli"));
    for (AbstractCli *cli : m_clis)
    {
        if (cli)
        {
            m_comboPlannerCli->addItem(cli->getName(), QVariant::fromValue(cli));
        }
    }
    if (m_comboPlannerCli->count() == 0)
    {
        m_comboPlannerCli->addItem(tr("(Built-in diversity planner)"), QVariant{});
    }
    else
    {
        const QString lastCli = settings.value(QStringLiteral("publishing/lastPlannerCli")).toString();
        const int idx = m_comboPlannerCli->findText(lastCli);
        if (idx >= 0) m_comboPlannerCli->setCurrentIndex(idx);
    }
    topBar->addWidget(m_comboPlannerCli);

    m_btnAiSelect = new QPushButton(tr("✨ AI Select && Order Best"), page);
    m_btnAiSelect->setObjectName(QStringLiteral("buttonWorkflowAiSelect"));
    m_btnAiSelect->setStyleSheet(QStringLiteral("font-weight: 600; padding: 4px 10px;"));
    topBar->addWidget(m_btnAiSelect);

    topBar->addStretch();

    m_btnRefreshCandidates = new QPushButton(tr("↻ Refresh Disk"), page);
    m_btnRefreshCandidates->setObjectName(QStringLiteral("buttonWorkflowRefreshCandidates"));
    topBar->addWidget(m_btnRefreshCandidates);

    pageLayout->addLayout(topBar);

    m_step2RegenStatusLabel = new QLabel(page);
    m_step2RegenStatusLabel->setObjectName(QStringLiteral("labelWorkflowStep2RegenStatus"));
    m_step2RegenStatusLabel->setWordWrap(true);
    m_step2RegenStatusLabel->setVisible(false);
    pageLayout->addWidget(m_step2RegenStatusLabel);

    // Embedded creative review widget (shared with PanePublishing!)
    m_reviewWidget = new WidgetCreativeReview(page);
    m_reviewWidget->setObjectName(QStringLiteral("widgetWorkflowCreativeReview"));
    m_reviewWidget->setDeleteButtonVisible(true);
    m_reviewWidget->setRegenerateButtonVisible(true);
    pageLayout->addWidget(m_reviewWidget, 1);

    // Bottom navigation bar
    auto *bottomBar = new QHBoxLayout;
    m_btnBackToStep1 = new QPushButton(tr("← Back to Step 1: Pick Products"), page);
    m_btnBackToStep1->setObjectName(QStringLiteral("buttonWorkflowBackToStep1"));
    m_btnBackToStep1->setMinimumHeight(36);

    m_btnOpenStoryContinuation = new QPushButton(tr("🎬 Fix Part / Generate Part 2…"), page);
    m_btnOpenStoryContinuation->setObjectName(QStringLiteral("buttonWorkflowOpenStory"));
    m_btnOpenStoryContinuation->setMinimumHeight(36);
    m_btnOpenStoryContinuation->setToolTip(
        tr("Opens the selected storytelling creative directly in the Shot Filmstrip & Patch UI "
           "to surgically fix a failed shot OR generate & upload standalone Part 2 after good Part 1 interactions."));

    m_btnAddSelectedToQueue = new QPushButton(tr("➕ Add Selected to Publish Queue"), page);
    m_btnAddSelectedToQueue->setObjectName(QStringLiteral("buttonWorkflowAddToQueue"));
    m_btnAddSelectedToQueue->setMinimumHeight(36);
    m_btnAddSelectedToQueue->setToolTip(
        tr("Immediately append the checked creative(s) into the live crash-safe Publish Queue "
           "(starts publishing automatically and lets you keep adding more little by little as new generations finish)."));
    m_btnAddSelectedToQueue->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 700; padding: 6px 16px; border-radius: 6px; }"
        "QPushButton:disabled { background: #374151; color: #9ca3af; }"));

    m_btnContinueToStep3 = new QPushButton(tr("Continue to Step 3: Auto-Publish →"), page);
    m_btnContinueToStep3->setObjectName(QStringLiteral("buttonWorkflowToStep3"));
    m_btnContinueToStep3->setMinimumHeight(36);
    m_btnContinueToStep3->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 6px 16px; border-radius: 6px; }"
        "QPushButton:disabled { background: #374151; color: #9ca3af; }"));

    bottomBar->addWidget(m_btnBackToStep1);
    bottomBar->addWidget(m_btnOpenStoryContinuation);
    bottomBar->addStretch();
    bottomBar->addWidget(m_btnAddSelectedToQueue);
    bottomBar->addWidget(m_btnContinueToStep3);
    pageLayout->addLayout(bottomBar);

    connect(m_spinMaxDaysOld, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        if (!m_updatingUi)
        {
            refreshStep2Candidates(false);
        }
    });
    connect(m_spinTargetPosts, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        if (!m_updatingUi)
        {
            refreshStep2Candidates(false);
        }
    });
    connect(m_btnRefreshCandidates, &QPushButton::clicked, this, [this]() {
        refreshStep2Candidates(false);
    });
    connect(m_btnAiSelect, &QPushButton::clicked, this, &PaneWorkflow::runAiSelectInStep2);
    connect(m_reviewWidget, &WidgetCreativeReview::selectionChanged, this,
            [this](int checked, int) {
        m_showingCompletedPublishQueue = false;
        if (m_btnAddSelectedToQueue)
        {
            m_btnAddSelectedToQueue->setEnabled(checked > 0);
            m_btnAddSelectedToQueue->setText(checked > 0
                ? tr("➕ Add %1 Selected to Publish Queue").arg(checked)
                : tr("➕ Add Selected to Publish Queue"));
        }
        m_btnContinueToStep3->setEnabled(checked > 0);
        m_btnContinueToStep3->setText(checked > 0
            ? tr("Continue to Step 3: Auto-Publish (%1 selected) →").arg(checked)
            : tr("Select at least 1 creative to continue"));
        _updateHeaderAndStepBadges();
        if (currentStep() == 2)
        {
            _refreshStep3QueueTable();
            _updateStep3Buttons();
        }
    });
    connect(m_btnAddSelectedToQueue, &QPushButton::clicked, this, &PaneWorkflow::addSelectedStep2ToPublishQueue);
    connect(m_reviewWidget, &WidgetCreativeReview::regenerateCandidateRequested, this,
            [this](const QString &shortCode) {
        regenerateVideoByShortCode(shortCode);
    });
    connect(m_reviewWidget, &WidgetCreativeReview::deleteCandidateRequested, this,
            [this](const QString &shortCode) {
        deleteCreativeByShortCode(shortCode, true);
    });
    connect(m_btnBackToStep1, &QPushButton::clicked, this, [this]() {
        m_reviewWidget->stopPlayback();
        setCurrentStep(0);
    });
    connect(m_btnOpenStoryContinuation, &QPushButton::clicked, this, &PaneWorkflow::_openSelectedStep2Story);
    connect(m_btnContinueToStep3, &QPushButton::clicked, this, [this]() {
        m_reviewWidget->stopPlayback();
        setCurrentStep(2);
    });

    return page;
}

QWidget *PaneWorkflow::_buildStep3Page()
{
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("pageWorkflowStep3"));
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);

    QSettings settings;

    auto *mainSplitter = new QSplitter(Qt::Horizontal, page);
    pageLayout->addWidget(mainSplitter, 1);

    // Left: Target accounts + Spacing mode radio buttons + Start / Stop controls
    auto *leftBox = new QGroupBox(tr("Step 3A — Target Accounts && Wait Spacing"), mainSplitter);
    auto *leftLayout = new QVBoxLayout(leftBox);

    auto *accRow = new QHBoxLayout;
    accRow->addWidget(new QLabel(tr("Publish to social account(s):"), leftBox));
    accRow->addStretch();
    m_btnReconnectBrowser = new QPushButton(tr("Reconnect…"), leftBox);
    m_btnReconnectBrowser->setObjectName(QStringLiteral("buttonWorkflowReconnectBrowser"));
    m_btnReconnectBrowser->setToolTip(tr("Open Chrome on the selected account's profile to log in or verify the active account."));
    accRow->addWidget(m_btnReconnectBrowser);
    leftLayout->addLayout(accRow);

    m_publishAccountsList = new QListWidget(leftBox);
    m_publishAccountsList->setObjectName(QStringLiteral("listWorkflowPublishAccounts"));
    m_publishAccountsList->setMaximumHeight(115);
    leftLayout->addWidget(m_publishAccountsList);

    auto *form = new QFormLayout;
    m_spinPostsPerDay = new QSpinBox(leftBox);
    m_spinPostsPerDay->setObjectName(QStringLiteral("spinWorkflowPostsPerDay"));
    m_spinPostsPerDay->setRange(1, 24);
    m_spinPostsPerDay->setValue(settings.value(QStringLiteral("publishing/postsPerDay"), 3).toInt());
    form->addRow(tr("Max posts per day:"), m_spinPostsPerDay);

    auto *spacingBox = new QWidget(leftBox);
    auto *spacingLayout = new QVBoxLayout(spacingBox);
    spacingLayout->setContentsMargins(0, 0, 0, 0);
    spacingLayout->setSpacing(4);

    m_radioDaytime12h = new QRadioButton(spacingBox);
    m_radioDaytime12h->setObjectName(QStringLiteral("radioWorkflowSpacingDaytime12h"));
    m_radioEven24h = new QRadioButton(spacingBox);
    m_radioEven24h->setObjectName(QStringLiteral("radioWorkflowSpacingEven24h"));

    auto *fixedRow = new QHBoxLayout;
    fixedRow->setContentsMargins(0, 0, 0, 0);
    m_radioFixedInterval = new QRadioButton(tr("Fixed interval per account:"), spacingBox);
    m_radioFixedInterval->setObjectName(QStringLiteral("radioWorkflowSpacingFixed"));
    m_spinFixedMinutes = new QSpinBox(spacingBox);
    m_spinFixedMinutes->setObjectName(QStringLiteral("spinWorkflowFixedMinutes"));
    m_spinFixedMinutes->setRange(5, 1440);
    m_spinFixedMinutes->setSingleStep(15);
    m_spinFixedMinutes->setSuffix(tr(" min"));
    m_spinFixedMinutes->setValue(settings.value(QStringLiteral("publishing/fixedIntervalMinutes"), 60).toInt());
    fixedRow->addWidget(m_radioFixedInterval);
    fixedRow->addWidget(m_spinFixedMinutes);
    fixedRow->addStretch();

    const QString savedSpacing = settings.value(QStringLiteral("publishing/spacingMode"),
                                                QStringLiteral("daytime12h")).toString();
    if (savedSpacing == QLatin1String("even24h"))
    {
        m_radioEven24h->setChecked(true);
    }
    else if (savedSpacing == QLatin1String("fixed"))
    {
        m_radioFixedInterval->setChecked(true);
    }
    else
    {
        m_radioDaytime12h->setChecked(true);
    }
    m_spinFixedMinutes->setEnabled(m_radioFixedInterval->isChecked());
    connect(m_radioFixedInterval, &QRadioButton::toggled, m_spinFixedMinutes, &QWidget::setEnabled);

    const auto updateSpacingLabels = [this]() {
        const int n = qMax(1, m_spinPostsPerDay->value());
        const int dayMins = qMax(15, 720 / n);
        const int evenMins = qMax(15, 1440 / n);
        m_radioDaytime12h->setText(
            tr("Active daytime spread (12h / %1 = ~%2 min apart + overnight pause)")
                .arg(n).arg(dayMins));
        const double evenHours = double(evenMins) / 60.0;
        m_radioEven24h->setText(
            tr("Even 24h spread (24h / %1 = %2 min / %3h apart)")
                .arg(n).arg(evenMins).arg(QString::number(evenHours, 'f', (evenMins % 60 == 0) ? 0 : 1)));
    };
    updateSpacingLabels();

    spacingLayout->addWidget(m_radioDaytime12h);
    spacingLayout->addWidget(m_radioEven24h);
    spacingLayout->addLayout(fixedRow);
    form->addRow(tr("Wait between posts:"), spacingBox);

    m_chkSuggestedSound = new QCheckBox(
        tr("Mute original video audio && add #1 suggested TikTok sound"), leftBox);
    m_chkSuggestedSound->setObjectName(QStringLiteral("checkWorkflowSuggestedSound"));
    m_chkSuggestedSound->setChecked(settings.value(QStringLiteral("publishing/useSuggestedSound"), true).toBool());
    form->addRow(QString{}, m_chkSuggestedSound);

    m_chkDryRun = new QCheckBox(
        tr("Dry-run test mode (fill Chrome upload form, stop before clicking Post)"), leftBox);
    m_chkDryRun->setObjectName(QStringLiteral("checkWorkflowDryRun"));
    m_chkDryRun->setChecked(settings.value(QStringLiteral("publishing/dryRun"), false).toBool());
    form->addRow(QString{}, m_chkDryRun);

    leftLayout->addLayout(form);
    leftLayout->addStretch();

    m_btnStartPublish = new QPushButton(tr("🚀 Start Auto-Publish Job"), leftBox);
    m_btnStartPublish->setObjectName(QStringLiteral("buttonWorkflowStartPublish"));
    m_btnStartPublish->setMinimumHeight(38);
    m_btnStartPublish->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 8px 14px; border-radius: 6px; }"
        "QPushButton:disabled { background: #374151; color: #9ca3af; }"));
    leftLayout->addWidget(m_btnStartPublish);

    m_btnResumePublish = new QPushButton(tr("🔄 Retry Failed && Resume"), leftBox);
    m_btnResumePublish->setObjectName(QStringLiteral("buttonWorkflowResumePublish"));
    m_btnResumePublish->setMinimumHeight(34);
    m_btnResumePublish->setStyleSheet(QStringLiteral(
        "QPushButton { background: #d97706; color: white; font-weight: 700; padding: 6px 12px; border-radius: 6px; }"
        "QPushButton:disabled { background: #374151; color: #9ca3af; }"));
    m_btnResumePublish->setToolTip(
        tr("Re-queue all Failed and Stopped items from the current queue with fresh spacing and resume immediately."));
    m_btnResumePublish->setVisible(false);
    leftLayout->addWidget(m_btnResumePublish);

    auto *jobCtlRow = new QHBoxLayout;
    m_btnPublishNextNow = new QPushButton(tr("Publish Next Now"), leftBox);
    m_btnPublishNextNow->setObjectName(QStringLiteral("buttonWorkflowPublishNextNow"));
    m_btnStopPublish = new QPushButton(tr("Stop Job"), leftBox);
    m_btnStopPublish->setObjectName(QStringLiteral("buttonWorkflowStopPublish"));
    m_btnStopPublish->setStyleSheet(QStringLiteral("color: #e89774; font-weight: 600;"));
    auto *btnDebugDir = new QPushButton(tr("Open Debug Folder"), leftBox);
    jobCtlRow->addWidget(m_btnPublishNextNow);
    jobCtlRow->addWidget(m_btnStopPublish);
    jobCtlRow->addWidget(btnDebugDir);
    leftLayout->addLayout(jobCtlRow);

    mainSplitter->addWidget(leftBox);

    // Right: Live schedule preview / running queue + diagnostic console
    auto *rightBox = new QGroupBox(tr("Step 3B — Scheduled Queue && Live Diagnostic Logs"), mainSplitter);
    auto *rightLayout = new QVBoxLayout(rightBox);

    m_publishStatusLabel = new QLabel(tr("Ready — review your scheduled queue below and click Start Auto-Publish Job."), rightBox);
    m_publishStatusLabel->setObjectName(QStringLiteral("labelWorkflowPublishStatus"));
    m_publishStatusLabel->setWordWrap(true);
    m_publishStatusLabel->setStyleSheet(QStringLiteral(
        "background: rgba(128, 140, 160, 0.12); border: 1px solid rgba(128, 140, 160, 0.28); "
        "border-radius: 5px; padding: 6px 8px;"));
    rightLayout->addWidget(m_publishStatusLabel);

    auto *queueLogSplitter = new QSplitter(Qt::Vertical, rightBox);
    m_publishQueueTable = new QTableWidget(0, 7, queueLogSplitter);
    m_publishQueueTable->setObjectName(QStringLiteral("tableWorkflowPublishQueue"));
    m_publishQueueTable->setHorizontalHeaderLabels({
        tr("#"), tr("Code"), tr("Format"), tr("Product"),
        tr("Target Account"), tr("Scheduled Time"), tr("Status / Overlay")
    });
    m_publishQueueTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_publishQueueTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_publishQueueTable->verticalHeader()->setVisible(false);
    m_publishQueueTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_publishQueueTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_publishQueueTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_publishQueueTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Interactive);
    m_publishQueueTable->horizontalHeader()->resizeSection(3, 190);
    m_publishQueueTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Interactive);
    m_publishQueueTable->horizontalHeader()->resizeSection(4, 190);
    m_publishQueueTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    m_publishQueueTable->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Stretch);
    queueLogSplitter->addWidget(m_publishQueueTable);

    m_publishLogConsole = new QPlainTextEdit(queueLogSplitter);
    m_publishLogConsole->setObjectName(QStringLiteral("textWorkflowPublishLogs"));
    m_publishLogConsole->setReadOnly(true);
    m_publishLogConsole->setMaximumBlockCount(5000);
    m_publishLogConsole->setPlaceholderText(tr("Browser upload progress, TikTok text overlay, sound attachment, and live diagnostic logs stream here…"));
    m_publishLogConsole->setStyleSheet(QStringLiteral("QPlainTextEdit { font-family: monospace; font-size: 11px; }"));
    queueLogSplitter->addWidget(m_publishLogConsole);
    queueLogSplitter->setSizes({260, 220});

    rightLayout->addWidget(queueLogSplitter, 1);
    mainSplitter->addWidget(rightBox);
    mainSplitter->setSizes({440, 680});

    // Bottom navigation bar
    auto *bottomBar = new QHBoxLayout;
    m_btnBackToStep2 = new QPushButton(tr("← Back to Step 2: Review Content"), page);
    m_btnBackToStep2->setObjectName(QStringLiteral("buttonWorkflowBackToStep2"));
    m_btnBackToStep2->setMinimumHeight(36);
    bottomBar->addWidget(m_btnBackToStep2);
    bottomBar->addStretch();
    pageLayout->addLayout(bottomBar);

    const auto onScheduleParamEdited = [this, updateSpacingLabels]() {
        if (m_updatingUi)
        {
            return;
        }
        m_showingCompletedPublishQueue = false;
        updateSpacingLabels();
        if (m_reviewWidget)
        {
            m_reviewWidget->updateScheduleConfig(_currentPublishConfig());
        }
        _refreshStep3QueueTable();
        _updateStep3Buttons();
    };

    connect(m_publishAccountsList, &QListWidget::itemChanged, this, [onScheduleParamEdited](QListWidgetItem *) {
        onScheduleParamEdited();
    });
    connect(m_spinPostsPerDay, QOverload<int>::of(&QSpinBox::valueChanged), this, [onScheduleParamEdited](int) {
        onScheduleParamEdited();
    });
    connect(m_radioDaytime12h, &QRadioButton::toggled, this, [onScheduleParamEdited](bool) {
        onScheduleParamEdited();
    });
    connect(m_radioEven24h, &QRadioButton::toggled, this, [onScheduleParamEdited](bool) {
        onScheduleParamEdited();
    });
    connect(m_radioFixedInterval, &QRadioButton::toggled, this, [onScheduleParamEdited](bool) {
        onScheduleParamEdited();
    });
    connect(m_spinFixedMinutes, QOverload<int>::of(&QSpinBox::valueChanged), this, [onScheduleParamEdited](int) {
        onScheduleParamEdited();
    });

    connect(m_btnReconnectBrowser, &QPushButton::clicked, this, [this]() {
        if (!m_panePublishing)
        {
            return;
        }
        QString targetUrl;
        if (auto *cur = m_publishAccountsList->currentItem())
        {
            targetUrl = cur->data(Qt::UserRole + 2).toString();
        }
        if (targetUrl.isEmpty())
        {
            for (int i = 0; i < m_publishAccountsList->count(); ++i)
            {
                if (m_publishAccountsList->item(i)->checkState() == Qt::Checked)
                {
                    targetUrl = m_publishAccountsList->item(i)->data(Qt::UserRole + 2).toString();
                    break;
                }
            }
        }
        m_panePublishing->reconnectBrowserSession(targetUrl);
    });
    connect(m_btnStartPublish, &QPushButton::clicked, this, &PaneWorkflow::startStep3PublishJob);
    connect(m_btnResumePublish, &QPushButton::clicked, this, [this]() {
        if (!m_panePublishing) return;
        const int resumed = m_panePublishing->resumeFailedOrStoppedQueue();
        if (resumed > 0)
        {
            m_showingCompletedPublishQueue = false;
            _refreshStep3QueueTable();
            _updateStep3Buttons();
            _updateHeaderAndStepBadges();
        }
    });
    connect(m_btnPublishNextNow, &QPushButton::clicked, this, [this]() {
        if (m_panePublishing) m_panePublishing->publishNextNow();
    });
    connect(m_btnStopPublish, &QPushButton::clicked, this, &PaneWorkflow::stopPublicationWorkflow);
    connect(btnDebugDir, &QPushButton::clicked, this, [this]() {
        if (m_panePublishing) m_panePublishing->openDebugLogsFolder();
    });
    connect(m_btnBackToStep2, &QPushButton::clicked, this, [this]() {
        setCurrentStep(1);
    });

    return page;
}

int PaneWorkflow::currentStep() const
{
    return m_stepStack ? m_stepStack->currentIndex() : 0;
}

void PaneWorkflow::setCurrentStep(int stepIndex)
{
    const int clamped = qBound(0, stepIndex, 2);
    if (clamped != 1 && m_reviewWidget)
    {
        m_reviewWidget->stopPlayback();
    }
    if (clamped == 1)
    {
        refreshStep2Candidates(m_step2Initialized);
    }
    else if (clamped == 2)
    {
        if (!m_step2Initialized)
        {
            refreshStep2Candidates(false);
        }
        refreshStep3AccountsAndPreview();
    }

    m_stepStack->setCurrentIndex(clamped);

    const auto styleStep = [](QPushButton *btn, bool active) {
        if (!btn) return;
        btn->setChecked(active);
        btn->setStyleSheet(active
            ? QStringLiteral(
                  "QPushButton { background: #2563eb; color: white; font-weight: 700; "
                  "border: 1px solid #60a5fa; border-radius: 6px; padding: 6px 12px; }")
            : QStringLiteral(
                  "QPushButton { background: rgba(55, 65, 81, 0.55); color: #e5e7eb; font-weight: 600; "
                  "border: 1px solid rgba(107, 114, 128, 0.45); border-radius: 6px; padding: 6px 12px; }"));
    };
    styleStep(m_btnStep1, clamped == 0);
    styleStep(m_btnStep2, clamped == 1);
    styleStep(m_btnStep3, clamped == 2);
    _updateHeaderAndStepBadges();
}

void PaneWorkflow::refreshAll()
{
    const QString prevAccountId = _selectedAccountId();
    m_updatingUi = true;
    m_accountCombo->clear();
    if (m_accounts)
    {
        for (int i = 0; i < m_accounts->rowCount(); ++i)
        {
            const QString label = m_accounts->data(m_accounts->index(i, TableAccounts::IND_TYPE)).toString()
                + QStringLiteral(" — ")
                + m_accounts->data(m_accounts->index(i, TableAccounts::IND_URL)).toString();
            m_accountCombo->addItem(label, m_accounts->accountId(i).toString(QUuid::WithoutBraces));
        }
    }
    const int idx = m_accountCombo->findData(prevAccountId);
    if (idx >= 0)
    {
        m_accountCombo->setCurrentIndex(idx);
    }
    m_updatingUi = false;

    _syncResearchAccountSelection();
    refreshStep1Products();
    refreshStep3AccountsAndPreview();
    if (m_step2Initialized || currentStep() == 1)
    {
        refreshStep2Candidates(m_step2Initialized);
    }
    _updateHeaderAndStepBadges();
}

QString PaneWorkflow::_selectedAccountId() const
{
    return m_accountCombo ? m_accountCombo->currentData().toString() : QString{};
}

void PaneWorkflow::_syncResearchAccountSelection()
{
    if (!m_paneResearch)
    {
        return;
    }
    if (auto *resCombo = m_paneResearch->findChild<QComboBox *>(QStringLiteral("researchAccount")))
    {
        const int idx = resCombo->findData(_selectedAccountId());
        if (idx >= 0 && resCombo->currentIndex() != idx)
        {
            resCombo->setCurrentIndex(idx);
        }
    }
}

void PaneWorkflow::refreshStep1Products()
{
    if (!m_store || !m_productList)
    {
        return;
    }

    const QString curAccount = _selectedAccountId();
    const QJsonObject profile = m_store->profile(curAccount);
    const QJsonArray allProducts = m_store->curatedProducts();

    QList<QJsonObject> eligible;
    for (const QJsonValue &v : allProducts)
    {
        const QJsonObject p = v.toObject();
        if (ResearchStore::productRestriction(p, profile).isEmpty()
            && !jsonText(p, "localImage").isEmpty()
            && QFileInfo::exists(jsonText(p, "localImage")))
        {
            eligible.append(p);
        }
    }

    QSet<QString> validEligibleIds;
    for (const auto &p : eligible)
    {
        validEligibleIds.insert(jsonText(p, "id"));
    }
    m_checkedProductIds.intersect(validEligibleIds);
    if (m_checkedProductIds.isEmpty() && !eligible.isEmpty())
    {
        m_checkedProductIds.insert(jsonText(eligible.first(), "id"));
    }

    _syncAiPickerControlsFromProfile();
    if (m_chkAutoArchiveStrategies)
    {
        const QSignalBlocker blocker(m_chkAutoArchiveStrategies);
        m_chkAutoArchiveStrategies->setChecked(SocialStatistics::isAutoArchiveStrategiesEnabled());
    }
    if (m_btnManageStrategies)
    {
        int archCnt = 0;
        const auto states = SocialStatistics::loadStrategyExperimentStates();
        for (auto it = states.cbegin(); it != states.cend(); ++it)
        {
            if (it.value().archived)
            {
                ++archCnt;
            }
        }
        m_btnManageStrategies->setText(
            archCnt > 0
                ? tr("📦 Archived Strategies (%1)…").arg(archCnt)
                : tr("🧪 Strategies && Archive…"));
    }
    const auto aiCfg = AiInspirationScout::Config::fromProfile(profile);

    int approvedRefCount = 0;
    int aiApprovedRefCount = 0;
    int autoDiscardedRefCount = 0;
    QSet<QString> approvedRefIds;
    QSet<QString> aiApprovedRefIds;
    for (const QJsonValue &v : m_store->references())
    {
        const QJsonObject r = v.toObject();
        if (jsonText(r, "accountId") != curAccount)
        {
            continue;
        }
        const QString st = jsonText(r, "status");
        if (st == QLatin1String("approved"))
        {
            ++approvedRefCount;
            approvedRefIds.insert(jsonText(r, "id"));
        }
        else if (st == QLatin1String("ai_approved"))
        {
            ++aiApprovedRefCount;
            aiApprovedRefIds.insert(jsonText(r, "id"));
        }
        else if (st == QLatin1String("auto_discarded"))
        {
            ++autoDiscardedRefCount;
        }
    }

    int winnerApprovedCount = 0;
    int retiredApprovedCount = 0;
    SocialStatistics::ReferenceExperimentSummary refExp;
    if ((approvedRefCount > 0 || aiApprovedRefCount > 0 || aiCfg.enabled) && m_videos)
    {
        refExp = SocialStatistics::summarizeReferenceExperiment(m_videos);
        for (const auto &rp : refExp.references)
        {
            if (!approvedRefIds.contains(rp.referenceId) && !aiApprovedRefIds.contains(rp.referenceId))
            {
                continue;
            }
            if (rp.isWinner)
            {
                ++winnerApprovedCount;
            }
            else if (rp.isRetired)
            {
                ++retiredApprovedCount;
            }
        }
    }

    const int totalAutoDiscardedOrPendingRetire = autoDiscardedRefCount + retiredApprovedCount;

    if (curAccount.isEmpty())
    {
        m_inspirationsInfoLabel->setText(
            tr("Add a social account first (click \"Accounts…\" at top right)."));
    }
    else if (allProducts.isEmpty())
    {
        m_inspirationsInfoLabel->setText(
            tr("No product catalog imported yet — click \"Open Research…\" above to import your products."));
    }
    else if (eligible.isEmpty())
    {
        m_inspirationsInfoLabel->setText(
            tr("0 products match this account's brand/category rules — click \"Open Research…\" → \"Account rules…\" to allow your products."));
    }
    else if (aiCfg.enabled)
    {
        const int effAiPct = (aiCfg.splitMode == QLatin1String("manual"))
            ? qBound(0, aiCfg.manualAiSharePct, 100)
            : (m_videos ? refExp.recommendedAiSharePct : 50);
        const QString splitTag = (aiCfg.splitMode == QLatin1String("manual"))
            ? tr("Manual split: %1% AI / %2% Human").arg(effAiPct).arg(100 - effAiPct)
            : refExp.originLeagueSummary();
        m_inspirationsInfoLabel->setText(
            tr("🧑 %1 human pick(s) · 🤖 %2 AI pick(s) active (★ %3 proven winner(s)) — %4")
                .arg(approvedRefCount)
                .arg(aiApprovedRefCount)
                .arg(winnerApprovedCount)
                .arg(splitTag));
    }
    else if (approvedRefCount > 0 || totalAutoDiscardedOrPendingRetire > 0)
    {
        const int activeApprovedCount = qMax(0, approvedRefCount - retiredApprovedCount);
        if (winnerApprovedCount > 0 || totalAutoDiscardedOrPendingRetire > 0)
        {
            const QString discardedPart = totalAutoDiscardedOrPendingRetire > 0
                ? tr(", %1 auto-discarded after ≥4 flops across ≥2 products").arg(totalAutoDiscardedOrPendingRetire)
                : QString{};
            m_inspirationsInfoLabel->setText(
                tr("✓ %1 active inspiration(s) ready (★ %2 proven winner(s) privileged at 80%%3) — "
                   "privileging sources from their 1st win & auto-discarding sources on stats sync after ≥4 flops across ≥2 products.")
                    .arg(activeApprovedCount)
                    .arg(winnerApprovedCount)
                    .arg(discardedPart));
        }
        else
        {
            m_inspirationsInfoLabel->setText(
                tr("✓ %1 approved inspiration(s) ready for this account — QuantumSocial privileges any source "
                   "from its 1st winning post (80% winners, 20% exploration) and auto-discards sources after ≥4 low-performing posts across ≥2 products.")
                    .arg(approvedRefCount));
        }
    }
    else
    {
        m_inspirationsInfoLabel->setText(
            tr("0 approved inspirations yet — will generate fresh editorial A/B creatives from your product photos "
               "(open Research anytime to approve Pinterest/TikTok inspirations!)."));
    }

    const QString needle = m_prodSearchEdit ? m_prodSearchEdit->text().trimmed() : QString{};
    const bool onlyChecked = m_chkOnlySelectedProducts && m_chkOnlySelectedProducts->isChecked();

    std::stable_sort(eligible.begin(), eligible.end(),
                     [this](const QJsonObject &a, const QJsonObject &b) {
                         const bool ca = m_checkedProductIds.contains(jsonText(a, "id"));
                         const bool cb = m_checkedProductIds.contains(jsonText(b, "id"));
                         return ca != cb ? ca : false;
                     });

    m_updatingUi = true;
    const QString prevSelectedPid = m_productList->currentItem()
        ? m_productList->currentItem()->data(Qt::UserRole).toString()
        : QString{};
    m_productList->clear();

    int restoreRow = 0;
    for (const QJsonObject &p : eligible)
    {
        const QString pid = jsonText(p, "id");
        const bool isChecked = m_checkedProductIds.contains(pid);
        if (onlyChecked && !isChecked)
        {
            continue;
        }
        const QString color = jsonText(p, "color");
        const QString title = jsonText(p, "title");
        const QString customName = jsonText(p, "customName");
        const QString priceLabel = ResearchStore::productFormattedPrice(p);
        const QString asin = jsonText(p, "asin");
        QStringList catParts;
        for (const QJsonValue &cv : p.value(QStringLiteral("categories")).toArray())
        {
            catParts << cv.toString();
        }
        if (!jsonText(p, "category").isEmpty())
        {
            catParts << jsonText(p, "category");
        }
        const QString category = catParts.join(QLatin1Char(' '));
        QString label;
        if (!customName.isEmpty())
        {
            label = customName + QStringLiteral(" · ")
                + (!color.isEmpty() ? color + QStringLiteral(" — ") : QString{}) + title;
        }
        else
        {
            label = (!color.isEmpty() ? color + QStringLiteral(" — ") : QString{}) + title;
        }
        if (!priceLabel.isEmpty())
        {
            label += QStringLiteral("  [%1]").arg(priceLabel);
        }

        if (!needle.isEmpty())
        {
            const QString hay = label + QLatin1Char(' ') + customName + QLatin1Char(' ') + priceLabel
                + QLatin1Char(' ') + asin + QLatin1Char(' ') + category;
            if (!hay.contains(needle, Qt::CaseInsensitive))
            {
                continue;
            }
        }

        const QString imgPath = jsonText(p, "localImage");
        auto *item = new QListWidgetItem(label, m_productList);
        item->setData(Qt::UserRole, pid);
        item->setData(Qt::UserRole + 1, imgPath);
        QPixmap thumb;
        if (!imgPath.isEmpty())
        {
            auto itThumb = m_productThumbCache.constFind(imgPath);
            if (itThumb != m_productThumbCache.cend())
            {
                thumb = itThumb.value();
            }
            else
            {
                thumb = loadFastProductThumb(imgPath, 48);
                if (m_productThumbCache.size() >= 500)
                {
                    m_productThumbCache.clear();
                }
                m_productThumbCache.insert(imgPath, thumb);
            }
        }
        if (!thumb.isNull())
        {
            item->setIcon(QIcon(thumb));
        }
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(isChecked ? Qt::Checked : Qt::Unchecked);
        if (pid == prevSelectedPid)
        {
            restoreRow = m_productList->count() - 1;
        }
    }
    if (m_productList->count() > 0)
    {
        m_productList->setCurrentRow(restoreRow);
    }
    m_btnCheckAllProducts->setText(tr("Check all (%1)").arg(eligible.size()));
    m_updatingUi = false;

    _updateStep1ProductPreview();
    _updateStep1SummaryAndButtons();
}

void PaneWorkflow::_updateStep1ProductPreview()
{
    auto *cur = m_productList ? m_productList->currentItem() : nullptr;
    if (!cur)
    {
        m_prodPreviewImg->setPixmap(QPixmap{});
        m_prodPreviewImg->setText(tr("No product"));
        m_prodPreviewCaption->clear();
        if (m_btnEditStep1Product) m_btnEditStep1Product->setEnabled(false);
        return;
    }
    if (m_btnEditStep1Product) m_btnEditStep1Product->setEnabled(true);
    const QString imgPath = cur->data(Qt::UserRole + 1).toString();
    const QPixmap big = loadFastProductThumb(imgPath, 168);
    if (!big.isNull())
    {
        m_prodPreviewImg->setText(QString{});
        m_prodPreviewImg->setPixmap(big);
    }
    else
    {
        m_prodPreviewImg->setPixmap(QPixmap{});
        m_prodPreviewImg->setText(tr("No preview"));
    }
    const QString pid = cur->data(Qt::UserRole).toString();
    const QJsonObject prod = m_store ? m_store->product(pid) : QJsonObject{};
    if (!prod.isEmpty())
    {
        const QString disp = ResearchStore::productDisplayName(prod);
        const QString priceStr = ResearchStore::productFormattedPrice(prod);
        const QString caption = priceStr.isEmpty()
            ? disp.left(95)
            : QStringLiteral("%1\n%2").arg(disp.left(75), priceStr);
        m_prodPreviewCaption->setText(caption);
    }
    else
    {
        m_prodPreviewCaption->setText(cur->text().left(95));
    }
}

void PaneWorkflow::_editSelectedStep1Product()
{
    auto *cur = m_productList ? m_productList->currentItem() : nullptr;
    if (!cur || !m_store)
    {
        return;
    }
    const QString pid = cur->data(Qt::UserRole).toString();
    const QJsonObject prod = m_store->product(pid);
    if (prod.isEmpty())
    {
        return;
    }
    DialogEditProductDetails dlg(prod, this);
    if (dlg.exec() != QDialog::Accepted)
    {
        return;
    }
    if (!m_store->updateProductCustomization(pid, dlg.customizationFields()))
    {
        QMessageBox::warning(this, tr("Could not save product details"), m_store->lastError());
        return;
    }
    refreshStep1Products();
}

void PaneWorkflow::_openSelectedStep2Story()
{
    if (!m_reviewWidget || !m_paneGeneration)
    {
        return;
    }
    const QString sc = m_reviewWidget->currentShortCode();
    if (sc.isEmpty())
    {
        QMessageBox::information(this, tr("No Creative Selected"),
            tr("Click a storytelling creative in the table first to open its Story Studio."));
        return;
    }
    m_reviewWidget->stopPlayback();
    if (!m_paneGeneration->openStoryContinuationForShortCode(sc))
    {
        QMessageBox::information(this, tr("Not a Storytelling Creative"),
            tr("Creative %1 does not have a Story Production manifest (story_production.json).\n"
               "Only storytelling videos created from Story Studio or the Storytelling Video format can be opened here.")
                .arg(sc));
        return;
    }
    refreshStep2Candidates(true);
}

QStringList PaneWorkflow::_checkedStep1ProductIds() const
{
    QStringList ids;
    for (const QString &pid : m_checkedProductIds)
    {
        if (!pid.trimmed().isEmpty())
        {
            ids << pid;
        }
    }
    ids.sort();
    return ids;
}

void PaneWorkflow::_updateStep1SummaryAndButtons()
{
    const QString prodSource = m_comboProductSource
        ? m_comboProductSource->currentData().toString()
        : QStringLiteral("manual");
    const bool mcpAutoMode = (prodSource == QLatin1String("mcp_auto"));
    const int checkedCount = mcpAutoMode
        ? (m_spinMcpProductCount ? m_spinMcpProductCount->value() : 3)
        : m_checkedProductIds.size();
    int formatCount = 0;
    if (m_chkFormatVideo && m_chkFormatVideo->isChecked()) ++formatCount;
    if (m_chkFormatCarousel && m_chkFormatCarousel->isChecked()) ++formatCount;
    if (m_chkFormatImage && m_chkFormatImage->isChecked()) ++formatCount;
    if (m_chkFormatStoryVideo && m_chkFormatStoryVideo->isChecked()) ++formatCount;
    const bool anyFormat = formatCount > 0;
    const bool hasPromptCli = m_comboPromptCli
        && m_comboPromptCli->currentData().value<AbstractCli *>() != nullptr;
    const bool hasImageCli = m_comboImageCli
        && m_comboImageCli->currentData().value<AbstractCli *>() != nullptr;
    const int perFormat = m_spinGenPerProduct ? m_spinGenPerProduct->value() : 1;
    const int totalToGen = checkedCount * perFormat * formatCount;
    const bool batchRunning = (m_paneGeneration
                               && (m_paneGeneration->isAutoBatchRunning()
                                   || m_paneGeneration->isVideoRegenerationRunning()))
        || m_syncingStats
        || m_scoutingAi;

    if (m_btnSyncStats)
    {
        m_btnSyncStats->setEnabled(!batchRunning && m_accounts && m_accounts->rowCount() > 0);
    }
    if (m_btnAiScoutNow)
    {
        m_btnAiScoutNow->setEnabled(!batchRunning && hasPromptCli && !_selectedAccountId().isEmpty());
    }

    const bool repeatEnabled = m_chkRepeatGeneration && m_chkRepeatGeneration->isChecked();
    const int repeatHours = m_spinRepeatHours ? m_spinRepeatHours->value() : 6;
    const int maxPerWindow = m_spinMaxPerWindow ? qMax(1, m_spinMaxPerWindow->value()) : 10;
    const bool windowCapped = repeatEnabled && totalToGen > maxPerWindow;
    const bool loopWindowCapped = totalToGen > maxPerWindow;
    const QString srcPrefix = mcpAutoMode ? tr("MCP Auto:") : tr("Selected:");

    if (m_selectedProductsLabel)
    {
        if (windowCapped)
        {
            const int windowsPerPass = (totalToGen + maxPerWindow - 1) / maxPerWindow;
            m_selectedProductsLabel->setText(
                tr("%1 %2 product(s) × %3 per format × %4 format(s) = %5 creative(s) total · capped at %6 per %7h window (%8 windows/pass)")
                    .arg(srcPrefix).arg(checkedCount).arg(perFormat).arg(formatCount).arg(totalToGen)
                    .arg(maxPerWindow).arg(repeatHours).arg(windowsPerPass));
        }
        else
        {
            m_selectedProductsLabel->setText(
                tr("%1 %2 product(s) × %3 per format × %4 format(s) = %5 creative(s) to generate")
                    .arg(srcPrefix).arg(checkedCount).arg(perFormat).arg(formatCount).arg(totalToGen));
        }
        m_selectedProductsLabel->setStyleSheet(checkedCount > 0
            ? QStringLiteral("color: #8fd19e; font-weight: 600;")
            : QStringLiteral("color: #e89774; font-weight: 600;"));
    }
    const bool canLaunch = !batchRunning && checkedCount > 0 && anyFormat
        && hasPromptCli && hasImageCli && !_selectedAccountId().isEmpty();
    if (m_btnGenerateAndNext)
    {
        m_btnGenerateAndNext->setEnabled(canLaunch);
        if (!hasPromptCli || !hasImageCli)
        {
            m_btnGenerateAndNext->setText(tr("Select valid Content && Image CLIs above"));
        }
        else
        {
            m_btnGenerateAndNext->setText(checkedCount > 0
                ? (windowCapped
                       ? tr("▶ Generate %1 && Stop (%2 / %3h) →")
                             .arg(totalToGen).arg(maxPerWindow).arg(repeatHours)
                       : tr("✨ Generate %1 Creative(s) && Stop →").arg(totalToGen))
                : tr("Select at least 1 product to generate"));
        }
    }
    if (m_btnGenerateLoop)
    {
        m_btnGenerateLoop->setEnabled(canLaunch);
        if (!hasPromptCli || !hasImageCli)
        {
            m_btnGenerateLoop->setText(tr("∞ Auto-Loop"));
        }
        else
        {
            m_btnGenerateLoop->setText(checkedCount > 0
                ? (loopWindowCapped
                       ? tr("∞ Auto-Loop: Generate %1 Now (of %2) · Every %3h (Stats && Evolve)")
                             .arg(maxPerWindow).arg(totalToGen).arg(repeatHours)
                       : tr("∞ Auto-Loop: Generate %1 Creative(s) && Repeat Every %2h (Stats && Evolve)")
                             .arg(totalToGen).arg(repeatHours))
                : tr("∞ Auto-Loop (Select product first)"));
        }
    }

    if (m_panePublishing && m_btnSkipToStep2)
    {
        const auto existing = m_panePublishing->collectEligibleCreatives(
            m_spinMaxDaysOld ? m_spinMaxDaysOld->value() : 10, true);
        m_btnSkipToStep2->setText(existing.isEmpty()
            ? tr("Go to Step 2: Review Content →")
            : tr("Skip to Step 2: Review %1 Existing Creative(s) →").arg(existing.size()));
    }
}

void PaneWorkflow::_saveStep1Settings() const
{
    if (!m_store)
    {
        return;
    }
    QSettings settings(m_store->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("autoBatch/generationsPerProduct"), m_spinGenPerProduct->value());
    if (m_comboProductSource)
    {
        settings.setValue(QStringLiteral("autoBatch/productSource"), m_comboProductSource->currentData().toString());
    }
    if (m_spinMcpProductCount)
    {
        settings.setValue(QStringLiteral("autoBatch/mcpProductCount"), m_spinMcpProductCount->value());
    }
    if (m_chkNewStrategiesOnly)
    {
        settings.setValue(QStringLiteral("autoBatch/newStrategiesOnly"), m_chkNewStrategiesOnly->isChecked());
    }
    if (m_chkRepeatGeneration)
    {
        settings.setValue(QStringLiteral("autoBatch/repeatEveryHoursEnabled"), m_chkRepeatGeneration->isChecked());
    }
    if (m_spinRepeatHours)
    {
        settings.setValue(QStringLiteral("autoBatch/repeatIntervalHours"), m_spinRepeatHours->value());
    }
    if (m_spinMaxPerWindow)
    {
        settings.setValue(QStringLiteral("autoBatch/maxCreativesPerWindow"), m_spinMaxPerWindow->value());
    }
    if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
    {
        settings.setValue(QStringLiteral("autoBatch/promptCli"), pCli->getName());
        QSettings().setValue(QStringLiteral("generation/promptCli"), pCli->getName());
    }
    if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
    {
        settings.setValue(QStringLiteral("autoBatch/imageCli"), iCli->getName());
        QSettings().setValue(QStringLiteral("generation/imageCli"), iCli->getName());
    }
    settings.setValue(QStringLiteral("autoBatch/includeVideo"), m_chkFormatVideo->isChecked());
    settings.setValue(QStringLiteral("autoBatch/includeCarousel"), m_chkFormatCarousel->isChecked());
    settings.setValue(QStringLiteral("autoBatch/carouselHookOverlay"), m_chkCarouselOverlay->isChecked());
    settings.setValue(QStringLiteral("autoBatch/includeImage"), m_chkFormatImage->isChecked());
    if (m_chkFormatStoryVideo)
    {
        settings.setValue(QStringLiteral("autoBatch/includeStoryVideo"), m_chkFormatStoryVideo->isChecked());
    }
    if (m_comboStoryTemplate)
    {
        settings.setValue(QStringLiteral("autoBatch/storyTemplateId"), m_comboStoryTemplate->currentData().toString());
    }
    if (m_comboStoryUpgradePolicy)
    {
        settings.setValue(QStringLiteral("autoBatch/storyUpgradePolicy"), m_comboStoryUpgradePolicy->currentData().toString());
    }
    if (m_chkStoryShowPrice)
    {
        settings.setValue(QStringLiteral("autoBatch/storyShowPrice"), m_chkStoryShowPrice->isChecked());
    }
    if (m_chkStoryTeaserMode)
    {
        settings.setValue(QStringLiteral("autoBatch/storyTeaserMode"), m_chkStoryTeaserMode->isChecked());
    }
    if (m_chkAutoSyncStats)
    {
        settings.setValue(QStringLiteral("autoBatch/autoSyncStats"), m_chkAutoSyncStats->isChecked());
    }
    settings.setValue(QStringLiteral("autoBatch/videoFormat"), m_comboAspectFormat->currentText());
    settings.setValue(QStringLiteral("autoBatch/videoGeneratorId"), m_comboVideoGen->currentData().toString());
    settings.setValue(QStringLiteral("autoBatch/videoGeneratorRoutingInitialized"), true);
    if (m_comboPolicyFallbackCli)
    {
        const QString fbCli = m_comboPolicyFallbackCli->currentData().toString().trimmed();
        settings.setValue(QStringLiteral("autoBatch/policyFallbackCli"), fbCli);
        QSettings().setValue(QStringLiteral("generation/policyFallbackCli"), fbCli);
    }
    if (m_spinPolicyFallbackAfter)
    {
        const int fbAfter = qBound(1, m_spinPolicyFallbackAfter->value(), 10);
        settings.setValue(QStringLiteral("autoBatch/policyFallbackAfter"), fbAfter);
        QSettings().setValue(QStringLiteral("generation/policyFallbackAfter"), fbAfter);
    }
}

bool PaneWorkflow::needsStatsSyncBeforeGeneration() const
{
    if (!m_accounts || m_accounts->rowCount() == 0 || !m_videos)
    {
        return false;
    }
    bool hasAnySupportedAccount = false;
    for (int r = 0; r < m_accounts->rowCount(); ++r)
    {
        const QString typeStr = m_accounts->data(m_accounts->index(r, TableAccounts::IND_TYPE)).toString();
        const QString urlStr = m_accounts->data(m_accounts->index(r, TableAccounts::IND_URL)).toString().trimmed();
        AbstractSocialAccount *acc = SocialStatistics::resolveSocialAccount(typeStr);
        if (acc && acc->supportsAccountVideoStatistics() && !urlStr.isEmpty())
        {
            hasAnySupportedAccount = true;
            break;
        }
    }
    if (!hasAnySupportedAccount)
    {
        return false;
    }
    if (SocialStatistics::isStatisticsRetrievalDue(
            m_accounts, SocialStatistics::kAutoStatsSyncIntervalSeconds, m_videos))
    {
        return true;
    }

    int publishedCount = 0;
    QDateTime latestFetchUtc;
    for (int r = 0; r < m_videos->rowCount(); ++r)
    {
        const auto *rec = m_videos->recordAt(r);
        if (!rec || (!rec->published && rec->publications.isEmpty()))
        {
            continue;
        }
        ++publishedCount;
        if (rec->publications.isEmpty())
        {
            return true;
        }
        for (const auto &pub : rec->publications)
        {
            if (pub.snapshots.isEmpty())
            {
                return true;
            }
            for (const auto &snap : pub.snapshots)
            {
                if (snap.fetchDate.isValid())
                {
                    const QDateTime fUtc = snap.fetchDate.toUTC();
                    if (!latestFetchUtc.isValid() || fUtc > latestFetchUtc)
                    {
                        latestFetchUtc = fUtc;
                    }
                }
            }
        }
    }
    if (publishedCount == 0)
    {
        return false;
    }
    if (!latestFetchUtc.isValid())
    {
        return true;
    }
    return latestFetchUtc.secsTo(QDateTime::currentDateTimeUtc()) > 1800;
}

void PaneWorkflow::syncAccountStatisticsNow()
{
    if (m_syncingStats || (m_paneGeneration && m_paneGeneration->isAutoBatchRunning()))
    {
        return;
    }
    m_statsSyncTask = std::make_unique<QCoro::Task<void>>(_syncStatsCoroutine(false));
}

QCoro::Task<void> PaneWorkflow::_syncStatsCoroutine(bool startGenerationAfter, bool allowInteractiveLogin)
{
    if (!m_accounts || !m_videos || m_syncingStats)
    {
        co_return;
    }
    m_syncingStats = true;
    m_statsSyncCancelled = false;
    m_statsSyncCancelToken = std::make_shared<bool>(false);
    const auto cancelToken = m_statsSyncCancelToken;
    const QPointer<PaneWorkflow> self(this);

    if (m_btnSyncStats)
    {
        m_btnSyncStats->setText(tr("↻ Syncing Stats…"));
    }
    m_genProgressBox->setVisible(true);
    m_genProgressBar->setRange(0, 0);
    m_btnCancelGen->setEnabled(true);
    m_btnCancelGen->setVisible(true);
    m_genStatusLabel->setText(tr("Step 1/2: Syncing public statistics · Step 2/2: Logged-in Creator Analytics…"));
    m_genLogConsole->appendPlainText(
        QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
        + tr("↻ Syncing latest published post statistics (Step 1: Public -> Step 2: Creator Analytics)…"));
    _updateStep1SummaryAndButtons();

    const auto onStatsLog = [self](const QString &line) {
        if (!self)
        {
            return;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty())
        {
            return;
        }
        if (self->m_genLogConsole)
        {
            self->m_genLogConsole->appendPlainText(
                QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + trimmed);
        }
    };

    const auto onStatsProgress = [self](int current, int total, const QString &stage) {
        if (!self)
        {
            return;
        }
        if (self->m_genStatusLabel && !stage.isEmpty())
        {
            self->m_genStatusLabel->setText(stage);
        }
        if (self->m_genProgressBar)
        {
            if (total > 0)
            {
                self->m_genProgressBar->setRange(0, total);
                self->m_genProgressBar->setValue(qBound(0, current, total));
            }
            else
            {
                self->m_genProgressBar->setRange(0, 0);
            }
        }
    };

    co_await SocialStatistics::retrieveFromAccounts(
        m_accounts,
        m_videos,
        nullptr,
        m_hashtags,
        m_favoriteHooks,
        m_store,
        true,
        allowInteractiveLogin,
        onStatsLog,
        cancelToken,
        QString{},
        onStatsProgress);

    if (!self || (cancelToken && *cancelToken))
    {
        co_return;
    }

    m_syncingStats = false;
    if (m_btnSyncStats)
    {
        m_btnSyncStats->setText(tr("↻ Sync Stats"));
    }
    m_genProgressBar->setRange(0, 1);
    m_genProgressBar->setValue(1);
    m_btnCancelGen->setVisible(false);

    int autoDiscardedTotal = 0;
    if (m_store)
    {
        for (const QJsonValue &v : m_store->references())
        {
            if (jsonText(v.toObject(), "status") == QLatin1String("auto_discarded"))
            {
                ++autoDiscardedTotal;
            }
        }
    }

    const auto refExp = SocialStatistics::summarizeReferenceExperiment(m_videos);
    const QString discardLogPart = autoDiscardedTotal > 0
        ? tr(" · %1 source(s) marked auto-discarded").arg(autoDiscardedTotal)
        : QString{};
    m_genLogConsole->appendPlainText(
        QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
        + tr("✓ Statistics synced — %1%2").arg(refExp.humanSummary(), discardLogPart));
    m_genStatusLabel->setText(tr("Statistics synced."));

    refreshStep1Products();
    _updateHeaderAndStepBadges();

    if (startGenerationAfter && !m_statsSyncCancelled)
    {
        if (m_genDaemonNeedsPassRefresh)
        {
            _evolveStrategiesAfterPassAndLog();
            m_genDaemonNeedsPassRefresh = false;
            _saveGenerationDaemonState();
        }
        if (_needsAiScoutBeforeBatch())
        {
            m_aiScoutTask = std::make_unique<QCoro::Task<void>>(_runAiScoutCoroutine(true));
            co_return;
        }
        _launchStep1AutoBatchNow();
    }
}

void PaneWorkflow::_syncAiPickerControlsFromProfile()
{
    if (!m_store || !m_chkAiPicker || !m_comboAiShareMode || !m_sliderAiShare || !m_spinAiSharePct)
    {
        return;
    }
    const QJsonObject profile = m_store->profile(_selectedAccountId());
    const auto cfg = AiInspirationScout::Config::fromProfile(profile);
    const bool isManual = (cfg.splitMode == QLatin1String("manual"));
    const int dispPct = isManual
        ? cfg.manualAiSharePct
        : (m_videos ? SocialStatistics::summarizeReferenceExperiment(m_videos).recommendedAiSharePct : 50);

    const QSignalBlocker b1(m_chkAiPicker);
    const QSignalBlocker b2(m_comboAiShareMode);
    const QSignalBlocker b3(m_sliderAiShare);
    const QSignalBlocker b4(m_spinAiSharePct);

    m_chkAiPicker->setChecked(cfg.enabled);
    const int modeIdx = m_comboAiShareMode->findData(cfg.splitMode);
    if (modeIdx >= 0) m_comboAiShareMode->setCurrentIndex(modeIdx);
    m_sliderAiShare->setValue(dispPct);
    m_spinAiSharePct->setValue(dispPct);

    m_comboAiShareMode->setEnabled(cfg.enabled);
    m_sliderAiShare->setEnabled(cfg.enabled && isManual);
    m_spinAiSharePct->setEnabled(cfg.enabled && isManual);
}

void PaneWorkflow::_persistAiPickerControlsToProfile()
{
    const QString accId = _selectedAccountId();
    if (!m_store || accId.isEmpty() || !m_chkAiPicker)
    {
        return;
    }
    QJsonObject profile = m_store->profile(accId);
    auto cfg = AiInspirationScout::Config::fromProfile(profile);
    cfg.enabled = m_chkAiPicker->isChecked();
    cfg.splitMode = m_comboAiShareMode
        ? m_comboAiShareMode->currentData().toString()
        : QStringLiteral("auto");
    if (cfg.splitMode == QLatin1String("manual") && m_spinAiSharePct)
    {
        cfg.manualAiSharePct = qBound(0, m_spinAiSharePct->value(), 100);
    }
    cfg.writeToProfile(profile);
    m_store->setProfile(accId, profile);
}

bool PaneWorkflow::_needsAiScoutBeforeBatch() const
{
    const QString accId = _selectedAccountId();
    if (!m_store || accId.isEmpty())
    {
        return false;
    }
    const auto cfg = AiInspirationScout::Config::fromProfile(m_store->profile(accId));
    if (!cfg.enabled)
    {
        return false;
    }
    if (AiInspirationScout::effectiveAiSharePct(cfg, m_videos) <= 0)
    {
        return false;
    }
    const int activeAi = AiInspirationScout::activeAiReferenceCount(m_store, accId);
    return activeAi < cfg.minActiveAiPool;
}

void PaneWorkflow::scoutAiInspirationsNow()
{
    if (m_scoutingAi || m_syncingStats || (m_paneGeneration && m_paneGeneration->isAutoBatchRunning()))
    {
        return;
    }
    m_aiScoutTask = std::make_unique<QCoro::Task<void>>(_runAiScoutCoroutine(false));
}

QCoro::Task<void> PaneWorkflow::_runAiScoutCoroutine(bool startGenerationAfter)
{
    const QString accId = _selectedAccountId();
    AbstractCli *promptCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr;
    AbstractCli *imageCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr;
    if (!m_store || accId.isEmpty() || !promptCli || m_scoutingAi)
    {
        if (startGenerationAfter)
        {
            _launchStep1AutoBatchNow();
        }
        co_return;
    }

    m_scoutingAi = true;
    m_aiScoutCancelToken = std::make_shared<bool>(false);
    const auto cancelToken = m_aiScoutCancelToken;
    const QPointer<PaneWorkflow> self(this);

    if (m_btnAiScoutNow)
    {
        m_btnAiScoutNow->setText(tr("🔍 Scouting…"));
    }
    m_genProgressBox->setVisible(true);
    m_genProgressBar->setRange(0, 0);
    m_btnCancelGen->setEnabled(true);
    m_btnCancelGen->setVisible(true);
    m_genStatusLabel->setText(tr("🤖 AI Scout browsing social feeds & visually evaluating inspirations…"));
    _updateStep1SummaryAndButtons();
    _updateHeaderAndStepBadges();

    auto cfg = AiInspirationScout::Config::fromProfile(m_store->profile(accId));
    cfg.spyUrlOverride = m_scoutSpyUrlOverride;
    const QStringList checkedIds = _checkedStep1ProductIds();

    std::function<void(const QString &)> logCb = [self](const QString &line) {
        if (!self) return;
        self->m_genStatusLabel->setText(line);
        self->m_genLogConsole->appendPlainText(
            QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + line);
    };

    const auto scoutRes = co_await AiInspirationScout::runScoutPass(
        m_store, accId, checkedIds, cfg, promptCli, imageCli, m_videos, std::move(logCb), cancelToken);

    if (!self || (cancelToken && *cancelToken))
    {
        co_return;
    }

    m_scoutingAi = false;
    if (m_btnAiScoutNow)
    {
        m_btnAiScoutNow->setText(tr("🔍 Scout AI Picks Now"));
    }
    m_genProgressBar->setRange(0, 1);
    m_genProgressBar->setValue(1);
    m_btnCancelGen->setVisible(false);
    m_genStatusLabel->setText(scoutRes.pickedCount > 0
        ? tr("✓ AI Scout picked %1 new inspiration(s) (%2 post-processed).").arg(scoutRes.pickedCount).arg(scoutRes.postProcessedCount)
        : (scoutRes.errorMessage.isEmpty() ? tr("AI Scout finished (0 new picks).") : scoutRes.errorMessage));

    refreshStep1Products();
    _updateHeaderAndStepBadges();

    if (startGenerationAfter)
    {
        _launchStep1AutoBatchNow();
    }
}

void PaneWorkflow::openStrategyArchiveDialog()
{
    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("dialogStrategyArchive"));
    dlg.setWindowTitle(tr("Adaptation Strategies — Testing & Archive"));
    dlg.resize(980, 520);

    auto *rootLayout = new QVBoxLayout(&dlg);
    auto *chkAuto = new QCheckBox(
        tr("Auto-archive strategies below average after 8 tests (≥24h, no top-10% hit)"), &dlg);
    chkAuto->setObjectName(QStringLiteral("checkDialogAutoArchiveStrategies"));
    chkAuto->setChecked(SocialStatistics::isAutoArchiveStrategiesEnabled());
    rootLayout->addWidget(chkAuto);

    auto *lblSummary = new QLabel(&dlg);
    lblSummary->setWordWrap(true);
    rootLayout->addWidget(lblSummary);

    auto *tablesRow = new QHBoxLayout;
    tablesRow->setSpacing(10);

    auto *activeCol = new QVBoxLayout;
    auto *activeHdr = new QHBoxLayout;
    activeHdr->addWidget(new QLabel(tr("<b>Active && Testing Strategies</b>"), &dlg));
    activeHdr->addStretch();
    auto *btnEnableV3 = new QPushButton(tr("✨ Enable New v3 Strategies"), &dlg);
    btnEnableV3->setObjectName(QStringLiteral("buttonDialogEnableV3Strategies"));
    btnEnableV3->setToolTip(
        tr("Adds the 9 new MCP, narrative, gaming-tag, career-outfit, and winner-video-reuse strategy cards to strategies.json."));
    activeHdr->addWidget(btnEnableV3);
    auto *btnArchSel = new QPushButton(tr("Archive Selected"), &dlg);
    btnArchSel->setObjectName(QStringLiteral("buttonDialogArchiveStrategy"));
    btnArchSel->setEnabled(false);
    activeHdr->addWidget(btnArchSel);
    activeCol->addLayout(activeHdr);

    auto *tblActive = new QTableWidget(0, 6, &dlg);
    tblActive->setObjectName(QStringLiteral("tableDialogActiveStrategies"));
    tblActive->setHorizontalHeaderLabels({
        tr("Strategy"), tr("Status"), tr("Generated"), tr("≥24h Tests"), tr("Avg Views"), tr("Top-10% Hits")
    });
    tblActive->setSelectionBehavior(QAbstractItemView::SelectRows);
    tblActive->setSelectionMode(QAbstractItemView::SingleSelection);
    tblActive->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tblActive->verticalHeader()->setVisible(false);
    tblActive->horizontalHeader()->setStretchLastSection(true);
    activeCol->addWidget(tblActive, 1);
    tablesRow->addLayout(activeCol, 1);

    auto *archCol = new QVBoxLayout;
    auto *archHdr = new QHBoxLayout;
    archHdr->addWidget(new QLabel(tr("<b>Archived Strategies</b>"), &dlg));
    archHdr->addStretch();
    auto *btnPutBack = new QPushButton(tr("Put in test again"), &dlg);
    btnPutBack->setObjectName(QStringLiteral("buttonDialogPutStrategyInTestAgain"));
    btnPutBack->setEnabled(false);
    archHdr->addWidget(btnPutBack);
    archCol->addLayout(archHdr);

    auto *tblArchived = new QTableWidget(0, 6, &dlg);
    tblArchived->setObjectName(QStringLiteral("tableDialogArchivedStrategies"));
    tblArchived->setHorizontalHeaderLabels({
        tr("Strategy"), tr("Round"), tr("≥24h Tests"), tr("Avg Views"), tr("Top-10% Hits"), tr("Reason")
    });
    tblArchived->setSelectionBehavior(QAbstractItemView::SelectRows);
    tblArchived->setSelectionMode(QAbstractItemView::SingleSelection);
    tblArchived->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tblArchived->verticalHeader()->setVisible(false);
    tblArchived->horizontalHeader()->setStretchLastSection(true);
    archCol->addWidget(tblArchived, 1);
    tablesRow->addLayout(archCol, 1);

    rootLayout->addLayout(tablesRow, 1);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    rootLayout->addWidget(btns);

    const auto populate = [&]() {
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
        for (auto it = allMethods.cbegin(); it != allMethods.cend(); ++it)
        {
            const auto *m = it.value();
            if (!m || statsById.contains(m->id())) continue;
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
            statsById.insert(st.strategyId, st);
        }

        QList<SocialStatistics::AdaptationStrategyStats> activeList, archivedList;
        for (auto it = statsById.cbegin(); it != statsById.cend(); ++it)
        {
            if (it.value().isArchived) archivedList.append(it.value());
            else activeList.append(it.value());
        }

        tblActive->setRowCount(activeList.size());
        for (int r = 0; r < activeList.size(); ++r)
        {
            const auto &st = activeList[r];
            const auto *m = allMethods.value(st.strategyId, nullptr);
            const QString label = m ? QStringLiteral("%1 (%2)").arg(m->name(), st.strategyId) : st.strategyId;
            QString statusText = summary.winningStrategy == st.strategyId
                ? tr("★ Leader (R#%1)").arg(st.testRound)
                : (st.roundGeneratedCount < st.calibrationTarget && st.calibrationTarget > 0
                       ? tr("🧪 Testing %1/%2 (R#%3)").arg(st.roundGeneratedCount).arg(st.calibrationTarget).arg(st.testRound)
                       : tr("Active (R#%1)").arg(st.testRound));
            auto *ni = new QTableWidgetItem(label);
            ni->setData(Qt::UserRole, st.strategyId);
            tblActive->setItem(r, 0, ni);
            tblActive->setItem(r, 1, new QTableWidgetItem(statusText));
            tblActive->setItem(r, 2, new QTableWidgetItem(QString::number(st.roundGeneratedCount)));
            tblActive->setItem(r, 3, new QTableWidgetItem(QStringLiteral("%1/%2").arg(st.mature24hCount).arg(st.calibrationTarget)));
            const double avgV = st.mature24hCount > 0 ? st.matureAvgViews : st.avgViews;
            tblActive->setItem(r, 4, new QTableWidgetItem(st.count > 0 ? QString::number(qRound64(avgV)) : QStringLiteral("—")));
            tblActive->setItem(r, 5, new QTableWidgetItem(QString::number(st.matureTop10HitCount)));
        }
        tblActive->resizeColumnsToContents();

        tblArchived->setRowCount(archivedList.size());
        for (int r = 0; r < archivedList.size(); ++r)
        {
            const auto &st = archivedList[r];
            const auto *m = allMethods.value(st.strategyId, nullptr);
            const QString label = m ? QStringLiteral("%1 (%2)").arg(m->name(), st.strategyId) : st.strategyId;
            auto *ni = new QTableWidgetItem(label);
            ni->setData(Qt::UserRole, st.strategyId);
            const double avgV = st.mature24hCount > 0 ? st.matureAvgViews : st.avgViews;
            tblArchived->setItem(r, 0, ni);
            tblArchived->setItem(r, 1, new QTableWidgetItem(tr("Round #%1").arg(st.testRound)));
            tblArchived->setItem(r, 2, new QTableWidgetItem(QString::number(st.mature24hCount)));
            tblArchived->setItem(r, 3, new QTableWidgetItem(QString::number(qRound64(avgV))));
            tblArchived->setItem(r, 4, new QTableWidgetItem(QString::number(st.matureTop10HitCount)));
            tblArchived->setItem(r, 5, new QTableWidgetItem(st.archiveReason));
        }
        tblArchived->resizeColumnsToContents();
        if (!archivedList.isEmpty() && tblArchived->currentRow() < 0)
        {
            tblArchived->selectRow(0);
        }
        btnArchSel->setEnabled(tblActive->currentRow() >= 0);
        btnPutBack->setEnabled(tblArchived->currentRow() >= 0 || !archivedList.isEmpty());
        lblSummary->setText(
            tr("Account ≥24h baseline: %1 post(s), avg %2 views · Top-10% cutoff (≥24h): %3 views · %4 active, %5 archived.")
                .arg(summary.totalMature24hPosts)
                .arg(qRound64(summary.accountMature24hMeanViews))
                .arg(summary.accountTop10PctViewsThreshold)
                .arg(activeList.size())
                .arg(archivedList.size()));
    };

    connect(tblActive, &QTableWidget::itemSelectionChanged, &dlg, [&]() {
        btnArchSel->setEnabled(tblActive->currentRow() >= 0);
    });
    connect(tblArchived, &QTableWidget::itemSelectionChanged, &dlg, [&]() {
        btnPutBack->setEnabled(tblArchived->currentRow() >= 0 || tblArchived->rowCount() == 1);
    });
    connect(chkAuto, &QCheckBox::toggled, &dlg, [&](bool checked) {
        SocialStatistics::setAutoArchiveStrategiesEnabled(checked);
        if (checked && m_videos)
        {
            const auto exp = SocialStatistics::summarizeReferenceExperiment(m_videos);
            SocialStatistics::applyAutoArchiveStrategiesFromExperiment(exp);
        }
        populate();
        refreshStep1Products();
    });
    connect(btnEnableV3, &QPushButton::clicked, &dlg, [&]() {
        const QString wd = m_store ? m_store->workspaceDirPath()
                                   : WorkingDirectoryManager::instance()->workingDir().absolutePath();
        const int added = StrategyEvolution::registerAdvancedTrialCards(wd);
        QMessageBox::information(
            &dlg,
            tr("v3 Strategies"),
            added > 0
                ? tr("Activated %1 new v3 strategy card(s) in strategies.json (10-product showcases, delayed man reveal, gaming glow-up, sisterhood quotes, 2s gaming tags, career outfits, 2x2 winner grid & hybrid remix).").arg(added)
                : tr("All 9 v3 strategy cards are already registered in strategies.json."));
        populate();
        refreshStep1Products();
    });
    connect(btnArchSel, &QPushButton::clicked, &dlg, [&]() {
        const int r = tblActive->currentRow();
        if (r < 0 || !tblActive->item(r, 0)) return;
        SocialStatistics::setStrategyArchivedManual(
            tblActive->item(r, 0)->data(Qt::UserRole).toString(),
            true,
            tr("Manually archived from Workflow."));
        populate();
        refreshStep1Products();
    });
    connect(btnPutBack, &QPushButton::clicked, &dlg, [&]() {
        int r = tblArchived->currentRow();
        if (r < 0 && tblArchived->rowCount() > 0) r = 0;
        if (r < 0 || !tblArchived->item(r, 0)) return;
        SocialStatistics::putStrategyInTestAgain(
            tblArchived->item(r, 0)->data(Qt::UserRole).toString(),
            m_videos);
        populate();
        refreshStep1Products();
    });

    populate();
    dlg.exec();
    refreshStep1Products();
}

void PaneWorkflow::openAiScoutSettingsDialog()
{
    const QString accId = _selectedAccountId();
    if (!m_store || accId.isEmpty())
    {
        QMessageBox::information(this, tr("Choose account"), tr("Select a social account at top-left first."));
        return;
    }

    QJsonObject profile = m_store->profile(accId);
    auto cfg = AiInspirationScout::Config::fromProfile(profile);

    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("dialogAiScoutSettings"));
    dlg.setWindowTitle(tr("AI Inspiration Scout & Registered Accounts"));
    dlg.resize(760, 560);

    auto *rootLayout = new QVBoxLayout(&dlg);
    auto *intro = new QLabel(
        tr("Configure how the AI scouts Pinterest & TikTok, which registered accounts/boards it browses alongside "
           "product keywords, and autonomous source image post-processing (face unification, text removal, background cleanup)."),
        &dlg);
    intro->setWordWrap(true);
    rootLayout->addWidget(intro);

    auto *form = new QFormLayout;
    auto *platRow = new QHBoxLayout;
    auto *chkPin = new QCheckBox(tr("Pinterest"), &dlg);
    chkPin->setObjectName(QStringLiteral("checkAiScoutPinterest"));
    chkPin->setChecked(cfg.browsePinterest);
    auto *chkTt = new QCheckBox(tr("TikTok"), &dlg);
    chkTt->setObjectName(QStringLiteral("checkAiScoutTikTok"));
    chkTt->setChecked(cfg.browseTikTok);
    platRow->addWidget(chkPin);
    platRow->addWidget(chkTt);
    platRow->addStretch();
    form->addRow(tr("Social platforms:"), platRow);

    auto *srcRow = new QHBoxLayout;
    auto *chkKw = new QCheckBox(tr("Search product keywords"), &dlg);
    chkKw->setObjectName(QStringLiteral("checkAiScoutKeywords"));
    chkKw->setChecked(cfg.browseKeywords);
    auto *chkAccs = new QCheckBox(tr("Browse registered accounts below"), &dlg);
    chkAccs->setObjectName(QStringLiteral("checkAiScoutAccounts"));
    chkAccs->setChecked(cfg.browseRegisteredAccounts);
    srcRow->addWidget(chkKw);
    srcRow->addWidget(chkAccs);
    srcRow->addStretch();
    form->addRow(tr("Discovery modes:"), srcRow);

    auto *chkPostProc = new QCheckBox(
        tr("Let AI decide & post-process picked images when needed (unify model face, remove text, refine background…)"),
        &dlg);
    chkPostProc->setObjectName(QStringLiteral("checkAiScoutPostProcess"));
    chkPostProc->setChecked(cfg.allowAiPostProcess);
    form->addRow(tr("Source post-process:"), chkPostProc);

    auto *poolRow = new QHBoxLayout;
    auto *spinMinPool = new QSpinBox(&dlg);
    spinMinPool->setObjectName(QStringLiteral("spinAiScoutMinPool"));
    spinMinPool->setRange(1, 100);
    spinMinPool->setValue(cfg.minActiveAiPool);
    auto *spinMaxPicks = new QSpinBox(&dlg);
    spinMaxPicks->setObjectName(QStringLiteral("spinAiScoutMaxPicks"));
    spinMaxPicks->setRange(1, 20);
    spinMaxPicks->setValue(cfg.maxPicksPerRun);
    poolRow->addWidget(new QLabel(tr("Auto-scout when active AI pool <"), &dlg));
    poolRow->addWidget(spinMinPool);
    poolRow->addSpacing(12);
    poolRow->addWidget(new QLabel(tr("Max picks / run:"), &dlg));
    poolRow->addWidget(spinMaxPicks);
    poolRow->addStretch();
    form->addRow(tr("Pool & batch limits:"), poolRow);

    auto *editGuidance = new QLineEdit(cfg.customStyleGuidance, &dlg);
    editGuidance->setObjectName(QStringLiteral("editAiScoutGuidance"));
    editGuidance->setPlaceholderText(tr("Optional aesthetic hint (e.g. Parisian street style, poised editorial model, warm daylight)…"));
    form->addRow(tr("Style guidance:"), editGuidance);
    rootLayout->addLayout(form);

    // Registered Accounts / Boards table
    auto *accBox = new QGroupBox(tr("Registered Accounts / Profiles for AI to Browse (Pinterest & TikTok)"), &dlg);
    auto *accLayout = new QVBoxLayout(accBox);

    auto *accTable = new QTableWidget(0, 4, accBox);
    accTable->setObjectName(QStringLiteral("tableAiScoutAccounts"));
    accTable->setHorizontalHeaderLabels({tr("Platform"), tr("Handle"), tr("URL"), tr("Activity")});
    accTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    accTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    accTable->verticalHeader()->setVisible(false);
    accTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    accTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    accTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    accTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    accLayout->addWidget(accTable, 1);

    auto *addRow = new QHBoxLayout;
    auto *comboAddPlat = new QComboBox(accBox);
    comboAddPlat->setObjectName(QStringLiteral("comboAiScoutAddPlatform"));
    comboAddPlat->addItem(tr("Pinterest"), QStringLiteral("pinterest"));
    comboAddPlat->addItem(tr("TikTok"), QStringLiteral("tiktok"));
    auto *editAddHandle = new QLineEdit(accBox);
    editAddHandle->setObjectName(QStringLiteral("editAiScoutAddHandle"));
    editAddHandle->setPlaceholderText(tr("@handle or full profile / board URL…"));
    auto *editAddNote = new QLineEdit(accBox);
    editAddNote->setObjectName(QStringLiteral("editAiScoutAddNote"));
    editAddNote->setPlaceholderText(tr("Optional note…"));
    auto *btnAddAcc = new QPushButton(tr("+ Add Account"), accBox);
    btnAddAcc->setObjectName(QStringLiteral("buttonAiScoutAddAccount"));
    auto *btnRemoveAcc = new QPushButton(tr("Remove Selected"), accBox);
    btnRemoveAcc->setObjectName(QStringLiteral("buttonAiScoutRemoveAccount"));
    addRow->addWidget(comboAddPlat);
    addRow->addWidget(editAddHandle, 2);
    addRow->addWidget(editAddNote, 1);
    addRow->addWidget(btnAddAcc);
    addRow->addWidget(btnRemoveAcc);
    accLayout->addLayout(addRow);
    rootLayout->addWidget(accBox, 1);

    const auto reloadAccountsTable = [&]() {
        accTable->setRowCount(0);
        for (const QString &plat : {QStringLiteral("pinterest"), QStringLiteral("tiktok")})
        {
            for (const QJsonValue &v : m_store->influencers(accId, plat))
            {
                const QJsonObject inf = v.toObject();
                const int r = accTable->rowCount();
                accTable->insertRow(r);
                auto *platItem = new QTableWidgetItem(plat == QLatin1String("pinterest") ? tr("Pinterest") : tr("TikTok"));
                platItem->setData(Qt::UserRole, inf.value(QStringLiteral("id")).toString());
                accTable->setItem(r, 0, platItem);
                accTable->setItem(r, 1, new QTableWidgetItem(inf.value(QStringLiteral("handle")).toString()));
                accTable->setItem(r, 2, new QTableWidgetItem(inf.value(QStringLiteral("url")).toString()));
                accTable->setItem(r, 3, new QTableWidgetItem(PaneResearch::formatInfluencerOptionLabel(inf).section(QStringLiteral(" — "), 1)));
            }
        }
    };
    reloadAccountsTable();

    connect(btnAddAcc, &QPushButton::clicked, &dlg, [&]() {
        const QString handleOrUrl = editAddHandle->text().trimmed();
        if (handleOrUrl.isEmpty()) return;
        const QString plat = comboAddPlat->currentData().toString();
        const QString addedId = m_store->addInfluencer(accId, plat, handleOrUrl, editAddNote->text().trimmed());
        if (addedId.isEmpty())
        {
            QMessageBox::warning(&dlg, tr("Invalid account"), m_store->lastError());
            return;
        }
        editAddHandle->clear();
        editAddNote->clear();
        reloadAccountsTable();
    });
    connect(btnRemoveAcc, &QPushButton::clicked, &dlg, [&]() {
        const auto rows = accTable->selectionModel()->selectedRows();
        for (const QModelIndex &idx : rows)
        {
            if (auto *it = accTable->item(idx.row(), 0))
            {
                m_store->removeInfluencer(it->data(Qt::UserRole).toString());
            }
        }
        reloadAccountsTable();
    });

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    rootLayout->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted)
    {
        return;
    }

    QJsonObject updatedProfile = m_store->profile(accId);
    auto updatedCfg = AiInspirationScout::Config::fromProfile(updatedProfile);
    updatedCfg.browsePinterest = chkPin->isChecked();
    updatedCfg.browseTikTok = chkTt->isChecked();
    if (!updatedCfg.browsePinterest && !updatedCfg.browseTikTok)
    {
        updatedCfg.browsePinterest = true;
    }
    updatedCfg.browseKeywords = chkKw->isChecked();
    updatedCfg.browseRegisteredAccounts = chkAccs->isChecked();
    if (!updatedCfg.browseKeywords && !updatedCfg.browseRegisteredAccounts)
    {
        updatedCfg.browseKeywords = true;
    }
    updatedCfg.allowAiPostProcess = chkPostProc->isChecked();
    updatedCfg.minActiveAiPool = spinMinPool->value();
    updatedCfg.maxPicksPerRun = spinMaxPicks->value();
    updatedCfg.customStyleGuidance = editGuidance->text().trimmed();
    updatedCfg.writeToProfile(updatedProfile);
    m_store->setProfile(accId, updatedProfile);

    _syncAiPickerControlsFromProfile();
    refreshStep1Products();
    _updateHeaderAndStepBadges();
}

void PaneWorkflow::startStep1Generation()
{
    _startStep1GenerationInternal(/*continuousLoop=*/false);
}

void PaneWorkflow::startStep1ContinuousLoopGeneration()
{
    _startStep1GenerationInternal(/*continuousLoop=*/true);
}

void PaneWorkflow::_evolveStrategiesAfterPassAndLog()
{
    if (!m_videos)
    {
        return;
    }
    const QString wd = m_store ? m_store->workspaceDirPath()
                               : WorkingDirectoryManager::instance()->workingDir().absolutePath();
    const auto exp = SocialStatistics::summarizeReferenceExperiment(m_videos);
    const bool autoArch = m_chkAutoArchiveStrategies
        ? m_chkAutoArchiveStrategies->isChecked()
        : SocialStatistics::isAutoArchiveStrategiesEnabled();
    if (autoArch)
    {
        SocialStatistics::applyAutoArchiveStrategiesFromExperiment(exp);
    }
    const auto evo = StrategyEvolution::evaluateAndEvolve(wd, exp, true);
    if (m_genLogConsole)
    {
        m_genLogConsole->appendPlainText(
            QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
            + tr("🧬 Auto-Loop strategy refresh from latest stats: %1")
                  .arg(evo.summaryLine.isEmpty() ? tr("evaluated & updated active strategy pool.") : evo.summaryLine));
    }
}

void PaneWorkflow::_startStep1GenerationInternal(bool continuousLoop)
{
    if (!m_paneResearch || !m_paneGeneration)
    {
        return;
    }
    if (m_syncingStats || m_scoutingAi || m_paneGeneration->isAutoBatchRunning()
        || m_paneGeneration->isVideoRegenerationRunning())
    {
        return;
    }
    _syncResearchAccountSelection();
    if (continuousLoop && m_chkRepeatGeneration && !m_chkRepeatGeneration->isChecked())
    {
        const QSignalBlocker b(m_chkRepeatGeneration);
        m_chkRepeatGeneration->setChecked(true);
    }
    _saveStep1Settings();

    const QStringList chosenIds = _checkedStep1ProductIds();
    const bool mcpAutoMode = m_comboProductSource
        && m_comboProductSource->currentData().toString() == QLatin1String("mcp_auto");
    if (chosenIds.isEmpty() && !mcpAutoMode)
    {
        return;
    }

    int formatCount = 0;
    if (m_chkFormatVideo && m_chkFormatVideo->isChecked()) ++formatCount;
    if (m_chkFormatCarousel && m_chkFormatCarousel->isChecked()) ++formatCount;
    if (m_chkFormatImage && m_chkFormatImage->isChecked()) ++formatCount;
    if (m_chkFormatStoryVideo && m_chkFormatStoryVideo->isChecked()) ++formatCount;
    const int effProdCount = mcpAutoMode
        ? (m_spinMcpProductCount ? qMax(1, m_spinMcpProductCount->value()) : 3)
        : chosenIds.size();
    const int totalToGen = effProdCount * qMax(1, m_spinGenPerProduct ? m_spinGenPerProduct->value() : 1) * qMax(1, formatCount);
    const int maxPerWin = m_spinMaxPerWindow ? qMax(1, m_spinMaxPerWindow->value()) : 10;
    const bool pacedFinite = !continuousLoop && m_chkRepeatGeneration && m_chkRepeatGeneration->isChecked()
        && totalToGen > maxPerWin;

    m_genDaemonActive = continuousLoop || pacedFinite;
    m_genDaemonContinuousLoop = continuousLoop;
    m_genDaemonNeedsPassRefresh = false;
    m_genDaemonIntervalHours = m_spinRepeatHours ? m_spinRepeatHours->value() : 6;
    m_genDaemonMaxPerWindow = maxPerWin;
    m_genDaemonCyclesCompleted = 0;
    m_genDaemonProductOffset = 0;
    m_genDaemonNextProdIdx = 0;
    m_genDaemonNextSlotIdx = 0;
    m_genDaemonPassTotal = 0;
    m_genDaemonPassGenerated = 0;
    m_genDaemonPassesCompleted = 0;
    m_genDaemonNextCycleUtc = QDateTime{};
    if (m_genDaemonTimer)
    {
        m_genDaemonTimer->stop();
    }
    _armContinuousStatsTimer();
    _saveGenerationDaemonState();
    _updateHeaderAndStepBadges();

    m_genLogConsole->clear();
    if (m_chkAutoSyncStats && m_chkAutoSyncStats->isChecked() && needsStatsSyncBeforeGeneration())
    {
        m_statsSyncTask = std::make_unique<QCoro::Task<void>>(_syncStatsCoroutine(true));
        return;
    }
    if (_needsAiScoutBeforeBatch())
    {
        m_aiScoutTask = std::make_unique<QCoro::Task<void>>(_runAiScoutCoroutine(true));
        return;
    }

    _launchStep1AutoBatchNow();
}

QJsonObject PaneWorkflow::_buildUnrolledDaemonSpec(const QStringList &chosenIds) const
{
    const QString prodSource = m_comboProductSource
        ? m_comboProductSource->currentData().toString()
        : QStringLiteral("hybrid");
    const bool mcpAutoMode = (prodSource == QLatin1String("mcp_auto"));
    if (!m_paneResearch || (chosenIds.isEmpty() && !mcpAutoMode))
    {
        return QJsonObject{};
    }
    QStringList orderedIds = chosenIds;
    if (m_genDaemonProductOffset > 0 && orderedIds.size() > 1)
    {
        const int shift = m_genDaemonProductOffset % orderedIds.size();
        orderedIds = orderedIds.mid(shift) + orderedIds.mid(0, shift);
    }
    QJsonObject spec = m_paneResearch->buildAutoBatchSpec(
        orderedIds,
        /*generationsPerProduct=*/1,
        m_chkFormatImage->isChecked(),
        m_chkFormatCarousel->isChecked(),
        m_chkFormatVideo->isChecked(),
        m_chkCarouselOverlay->isChecked(),
        m_comboAspectFormat->currentText(),
        m_comboVideoGen->currentData().toString());
    if (spec.isEmpty())
    {
        return spec;
    }
    QJsonArray baseProducts = spec.value(QStringLiteral("products")).toArray();
    if (mcpAutoMode)
    {
        const int mcpCount = m_spinMcpProductCount ? qMax(1, m_spinMcpProductCount->value()) : 3;
        QJsonArray mcpPlaceholders;
        for (int i = 0; i < mcpCount; ++i)
        {
            mcpPlaceholders.append(QJsonObject{
                {QStringLiteral("id"), QStringLiteral("mcp_auto_slot_%1").arg(i + 1)},
                {QStringLiteral("title"), QStringLiteral("MCP Auto Product #%1").arg(i + 1)},
                {QStringLiteral("mcpAutoPlaceholder"), true}
            });
        }
        baseProducts = mcpPlaceholders;
    }
    const int rounds = qMax(1, m_spinGenPerProduct ? m_spinGenPerProduct->value() : 1);
    QJsonArray unrolledProducts;
    for (int r = 0; r < rounds; ++r)
    {
        for (const QJsonValue &pv : baseProducts)
        {
            QJsonObject pObj = pv.toObject();
            pObj.insert(QStringLiteral("roundOrdinal"), r);
            unrolledProducts.append(pObj);
        }
    }
    spec.insert(QStringLiteral("products"), unrolledProducts);
    spec.insert(QStringLiteral("generationsPerProduct"), 1);
    if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
    {
        spec.insert(QStringLiteral("promptCli"), pCli->getName());
    }
    if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
    {
        spec.insert(QStringLiteral("imageCli"), iCli->getName());
    }
    if (m_comboPolicyFallbackCli)
    {
        spec.insert(QStringLiteral("policyFallbackCli"),
                    m_comboPolicyFallbackCli->currentData().toString().trimmed());
    }
    if (m_spinPolicyFallbackAfter)
    {
        spec.insert(QStringLiteral("policyFallbackAfter"),
                    qBound(1, m_spinPolicyFallbackAfter->value(), 10));
    }
    spec.insert(QStringLiteral("includeStoryVideo"),
                AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"))
                    && m_chkFormatStoryVideo && m_chkFormatStoryVideo->isChecked());
    spec.insert(QStringLiteral("storyTemplateId"),
                m_comboStoryTemplate ? m_comboStoryTemplate->currentData().toString() : QStringLiteral("mix"));
    spec.insert(QStringLiteral("storyUpgradePolicy"),
                m_comboStoryUpgradePolicy ? m_comboStoryUpgradePolicy->currentData().toString() : QStringLiteral("ab_test"));
    spec.insert(QStringLiteral("storyShowPrice"), !m_chkStoryShowPrice || m_chkStoryShowPrice->isChecked());
    spec.insert(QStringLiteral("storyTeaserMode"), !m_chkStoryTeaserMode || m_chkStoryTeaserMode->isChecked());
    spec.insert(QStringLiteral("autoArchiveStrategies"),
                m_chkAutoArchiveStrategies
                    ? m_chkAutoArchiveStrategies->isChecked()
                    : SocialStatistics::isAutoArchiveStrategiesEnabled());
    spec.insert(QStringLiteral("newStrategiesOnly"),
                m_chkNewStrategiesOnly && m_chkNewStrategiesOnly->isChecked());
    spec.insert(QStringLiteral("productSelectionSource"), prodSource);
    spec.insert(QStringLiteral("mcpProductCount"), m_spinMcpProductCount ? m_spinMcpProductCount->value() : 3);
    if (m_store)
    {
        spec.insert(QStringLiteral("mcpEndpoint"), m_store->workspaceMcpEndpoint());
        spec.insert(QStringLiteral("mcpToken"), m_store->workspaceMcpToken());
        spec.insert(QStringLiteral("workspaceMajorProductType"), m_store->workspaceMajorProductType());
        spec.insert(QStringLiteral("workspaceBrand"), m_store->workspaceBrand());
    }
    spec.insert(QStringLiteral("suppressModalProgressDialog"), true);
    return spec;
}

void PaneWorkflow::_launchStep1AutoBatchNow()
{
    if (!m_paneResearch || !m_paneGeneration || m_paneGeneration->isAutoBatchRunning())
    {
        return;
    }
    const QStringList chosenIds = _checkedStep1ProductIds();
    const QString prodSource = m_comboProductSource
        ? m_comboProductSource->currentData().toString()
        : QStringLiteral("hybrid");
    const bool mcpAutoMode = (prodSource == QLatin1String("mcp_auto"));
    QJsonObject spec;
    if (m_genDaemonActive)
    {
        if (!chosenIds.isEmpty() || mcpAutoMode)
        {
            spec = _buildUnrolledDaemonSpec(chosenIds);
        }
        else if (!m_genDaemonBatchSpec.isEmpty())
        {
            spec = m_genDaemonBatchSpec;
        }
    }
    else if (!chosenIds.isEmpty() || mcpAutoMode)
    {
        if (mcpAutoMode)
        {
            spec = _buildUnrolledDaemonSpec(chosenIds);
            if (!spec.isEmpty())
            {
                int fmtCount = 0;
                if (spec.value(QStringLiteral("includeImage")).toBool()) ++fmtCount;
                if (spec.value(QStringLiteral("includeCarousel")).toBool()) ++fmtCount;
                if (spec.value(QStringLiteral("includeVideo")).toBool()) ++fmtCount;
                if (spec.value(QStringLiteral("includeStoryVideo")).toBool()) ++fmtCount;
                const int targetTotal = spec.value(QStringLiteral("products")).toArray().size() * qMax(1, fmtCount);
                spec.insert(QStringLiteral("maxCreativesThisRun"), targetTotal);
                spec.insert(QStringLiteral("enforceWindowTarget"), true);
            }
        }
        else
        {
            spec = m_paneResearch->buildAutoBatchSpec(
                chosenIds,
                m_spinGenPerProduct->value(),
                m_chkFormatImage->isChecked(),
                m_chkFormatCarousel->isChecked(),
                m_chkFormatVideo->isChecked(),
                m_chkCarouselOverlay->isChecked(),
                m_comboAspectFormat->currentText(),
                m_comboVideoGen->currentData().toString());
            if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
            {
                spec.insert(QStringLiteral("promptCli"), pCli->getName());
            }
            if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
            {
                spec.insert(QStringLiteral("imageCli"), iCli->getName());
            }
            spec.insert(QStringLiteral("includeStoryVideo"),
                    AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"))
                        && m_chkFormatStoryVideo && m_chkFormatStoryVideo->isChecked());
            spec.insert(QStringLiteral("storyTemplateId"),
                        m_comboStoryTemplate ? m_comboStoryTemplate->currentData().toString() : QStringLiteral("mix"));
            spec.insert(QStringLiteral("storyUpgradePolicy"),
                        m_comboStoryUpgradePolicy ? m_comboStoryUpgradePolicy->currentData().toString() : QStringLiteral("ab_test"));
            spec.insert(QStringLiteral("storyShowPrice"), !m_chkStoryShowPrice || m_chkStoryShowPrice->isChecked());
            spec.insert(QStringLiteral("storyTeaserMode"), !m_chkStoryTeaserMode || m_chkStoryTeaserMode->isChecked());
            spec.insert(QStringLiteral("autoArchiveStrategies"),
                        m_chkAutoArchiveStrategies
                            ? m_chkAutoArchiveStrategies->isChecked()
                            : SocialStatistics::isAutoArchiveStrategiesEnabled());
            spec.insert(QStringLiteral("newStrategiesOnly"),
                        m_chkNewStrategiesOnly && m_chkNewStrategiesOnly->isChecked());
            spec.insert(QStringLiteral("productSelectionSource"), prodSource);
            spec.insert(QStringLiteral("mcpProductCount"), m_spinMcpProductCount ? m_spinMcpProductCount->value() : 3);
            if (m_store)
            {
                spec.insert(QStringLiteral("mcpEndpoint"), m_store->workspaceMcpEndpoint());
                spec.insert(QStringLiteral("mcpToken"), m_store->workspaceMcpToken());
                spec.insert(QStringLiteral("workspaceMajorProductType"), m_store->workspaceMajorProductType());
                spec.insert(QStringLiteral("workspaceBrand"), m_store->workspaceBrand());
            }
            spec.insert(QStringLiteral("suppressModalProgressDialog"), true);
        }
    }
    if (spec.isEmpty())
    {
        return;
    }

    if (m_comboPolicyFallbackCli)
    {
        spec.insert(QStringLiteral("policyFallbackCli"),
                    m_comboPolicyFallbackCli->currentData().toString().trimmed());
    }
    if (m_spinPolicyFallbackAfter)
    {
        spec.insert(QStringLiteral("policyFallbackAfter"),
                    qBound(1, m_spinPolicyFallbackAfter->value(), 10));
    }

    if (m_genDaemonActive)
    {
        if (m_store)
        {
            // Rebuild approvedReferences (including ai_approved when AI Picker is enabled) from live ResearchStore
            // so newly scouted AI picks are included and auto-discarded inspirations are excluded!
            const QString curAccount = _selectedAccountId();
            const auto aiCfg = AiInspirationScout::Config::fromProfile(m_store->profile(curAccount));
            QList<QJsonObject> freshApproved;
            for (const QJsonValue &v : m_store->references())
            {
                const QJsonObject r = v.toObject();
                if (jsonText(r, "accountId") != curAccount)
                {
                    continue;
                }
                const QString st = jsonText(r, "status");
                if (st == QLatin1String("approved") || (aiCfg.enabled && st == QLatin1String("ai_approved")))
                {
                    freshApproved.append(QJsonObject{
                        {QStringLiteral("reference"), r},
                        {QStringLiteral("mediaPath"), m_store->mediaPath(r)}
                    });
                }
            }
            QJsonArray approvedArr;
            for (const auto &obj : freshApproved)
            {
                approvedArr.append(obj);
            }
            spec.insert(QStringLiteral("approvedReferences"), approvedArr);
            spec.insert(QStringLiteral("aiPickerEnabled"), aiCfg.enabled);
            spec.insert(QStringLiteral("aiShareMode"), aiCfg.splitMode);
            spec.insert(QStringLiteral("manualAiSharePct"), aiCfg.manualAiSharePct);
        }

        int fmtCount = 0;
        if (spec.value(QStringLiteral("includeImage")).toBool()) ++fmtCount;
        if (spec.value(QStringLiteral("includeCarousel")).toBool()) ++fmtCount;
        if (spec.value(QStringLiteral("includeVideo")).toBool()) ++fmtCount;
        if (spec.value(QStringLiteral("includeStoryVideo")).toBool()) ++fmtCount;
        const int prodCount = spec.value(QStringLiteral("products")).toArray().size();
        const int slotsPerEntry = qMax(1, spec.value(QStringLiteral("generationsPerProduct")).toInt(1))
            * qMax(1, fmtCount);
        m_genDaemonPassTotal = prodCount * slotsPerEntry;
        if (m_genDaemonNextProdIdx < 0 || m_genDaemonNextProdIdx >= prodCount)
        {
            m_genDaemonNextProdIdx = 0;
            m_genDaemonNextSlotIdx = 0;
        }
        if (m_genDaemonNextSlotIdx < 0 || m_genDaemonNextSlotIdx >= slotsPerEntry)
        {
            m_genDaemonNextSlotIdx = 0;
        }
        spec.insert(QStringLiteral("startProductIndex"), m_genDaemonNextProdIdx);
        spec.insert(QStringLiteral("startSlotIndex"), m_genDaemonNextSlotIdx);
        spec.insert(QStringLiteral("priorCampaignCompleted"), 0);
        const int cursorDone = m_genDaemonNextProdIdx * slotsPerEntry + m_genDaemonNextSlotIdx;
        const int effectiveDone = qBound(0, qMax(m_genDaemonPassGenerated, cursorDone), m_genDaemonPassTotal);
        const int remainingInPass = qMax(1, m_genDaemonPassTotal - effectiveDone);
        spec.insert(QStringLiteral("maxCreativesThisRun"), qMin(qMax(1, m_genDaemonMaxPerWindow), remainingInPass));
        spec.insert(QStringLiteral("enforceWindowTarget"), true);

        m_genDaemonBatchSpec = spec;
        _saveGenerationDaemonState();
    }
    _armContinuousStatsTimer();

    m_triggeredBatchFromWorkflow = !m_step2Initialized && m_genDaemonCyclesCompleted == 0;
    if (!m_paneGeneration->startAutoBatch(spec))
    {
        m_triggeredBatchFromWorkflow = false;
    }
    _updateHeaderAndStepBadges();
}

QString PaneWorkflow::generationDaemonStatePath() const
{
    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    return wd.filePath(QStringLiteral("workflow_generation_daemon.json"));
}

void PaneWorkflow::_saveGenerationDaemonState() const
{
    const QString path = generationDaemonStatePath();
    if (path.isEmpty())
    {
        return;
    }
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly))
    {
        return;
    }
    QJsonObject root{
        {QStringLiteral("schemaVersion"), 2},
        {QStringLiteral("active"), m_genDaemonActive},
        {QStringLiteral("continuousLoop"), m_genDaemonContinuousLoop},
        {QStringLiteral("needsPassRefresh"), m_genDaemonNeedsPassRefresh},
        {QStringLiteral("intervalHours"), qMax(1, m_genDaemonIntervalHours)},
        {QStringLiteral("maxPerWindow"), qMax(1, m_genDaemonMaxPerWindow)},
        {QStringLiteral("cyclesCompleted"), m_genDaemonCyclesCompleted},
        {QStringLiteral("passesCompleted"), m_genDaemonPassesCompleted},
        {QStringLiteral("passTotal"), m_genDaemonPassTotal},
        {QStringLiteral("passGenerated"), m_genDaemonPassGenerated},
        {QStringLiteral("productOffset"), m_genDaemonProductOffset},
        {QStringLiteral("nextProductIndex"), m_genDaemonNextProdIdx},
        {QStringLiteral("nextSlotIndex"), m_genDaemonNextSlotIdx},
        {QStringLiteral("nextCycleUtc"), m_genDaemonNextCycleUtc.isValid()
            ? m_genDaemonNextCycleUtc.toUTC().toString(Qt::ISODate)
            : QString{}},
        {QStringLiteral("checkedProductIds"), QJsonArray::fromStringList(_checkedStep1ProductIds())},
        {QStringLiteral("batchSpec"), m_genDaemonBatchSpec},
        {QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}
    };
    sf.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    sf.commit();
}

void PaneWorkflow::_armGenerationDaemonTimer()
{
    if (!m_genDaemonActive)
    {
        if (m_genDaemonTimer)
        {
            m_genDaemonTimer->stop();
        }
        return;
    }
    if (!m_genDaemonTimer)
    {
        m_genDaemonTimer = new QTimer(this);
        m_genDaemonTimer->setSingleShot(true);
        connect(m_genDaemonTimer, &QTimer::timeout, this, &PaneWorkflow::_onGenerationDaemonTimerTick);
    }
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    const qint64 msUntil = m_genDaemonNextCycleUtc.isValid()
        ? nowUtc.msecsTo(m_genDaemonNextCycleUtc)
        : 0;
    const int waitMs = int(qBound(qint64(50), msUntil, qint64(30'000)));
    m_genDaemonTimer->start(waitMs);
}

void PaneWorkflow::_armContinuousStatsTimer()
{
    const bool continuousActive = m_genDaemonActive
        || (m_panePublishing && (m_panePublishing->isPublicationArmed() || m_panePublishing->isJobRunning()));
    if (!continuousActive)
    {
        if (m_continuousStatsTimer)
        {
            m_continuousStatsTimer->stop();
        }
        return;
    }
    if (!m_continuousStatsTimer)
    {
        m_continuousStatsTimer = new QTimer(this);
        m_continuousStatsTimer->setInterval(60'000);
        connect(m_continuousStatsTimer, &QTimer::timeout, this, &PaneWorkflow::_onContinuousStatsTimerTick);
    }
    if (!m_continuousStatsTimer->isActive())
    {
        m_continuousStatsTimer->start();
    }
}

void PaneWorkflow::_onContinuousStatsTimerTick()
{
    const bool continuousActive = m_genDaemonActive
        || (m_panePublishing && (m_panePublishing->isPublicationArmed() || m_panePublishing->isJobRunning()));
    if (!continuousActive)
    {
        if (m_continuousStatsTimer)
        {
            m_continuousStatsTimer->stop();
        }
        return;
    }
    runPeriodicOrStartupStatsCheckIfDue(SocialStatistics::kAutoStatsSyncIntervalSeconds);
}

void PaneWorkflow::scheduleStartupStatisticsCheck(int delayMs)
{
    QTimer::singleShot(qMax(1, delayMs), this, [this]() {
        runPeriodicOrStartupStatsCheckIfDue(SocialStatistics::kAutoStatsSyncIntervalSeconds);
    });
}

bool PaneWorkflow::runPeriodicOrStartupStatsCheckIfDue(qint64 maxAgeSeconds)
{
    if (m_syncingStats || (m_paneGeneration && m_paneGeneration->isAutoBatchRunning()))
    {
        return false;
    }
    if (!SocialStatistics::isStatisticsRetrievalDue(m_accounts, maxAgeSeconds, m_videos))
    {
        return false;
    }
    m_genLogConsole->appendPlainText(
        QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
        + tr("↻ Automatic 12h statistics check due — retrieving latest account statistics && updating source quality…"));
    m_statsSyncTask = std::make_unique<QCoro::Task<void>>(_syncStatsCoroutine(false, false));
    return true;
}

void PaneWorkflow::_onGenerationDaemonTimerTick()
{
    if (!m_genDaemonActive || !m_paneGeneration)
    {
        return;
    }
    if (m_paneGeneration->isAutoBatchRunning() || m_paneGeneration->isVideoRegenerationRunning()
        || m_syncingStats || m_scoutingAi)
    {
        _armGenerationDaemonTimer();
        return;
    }
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    if (m_genDaemonNextCycleUtc.isValid() && nowUtc < m_genDaemonNextCycleUtc)
    {
        // While waiting for the next scheduled generation cycle, still perform the 12h
        // statistics sync whenever it becomes due so failed sources are discarded promptly!
        runPeriodicOrStartupStatsCheckIfDue(SocialStatistics::kAutoStatsSyncIntervalSeconds);
        _updateHeaderAndStepBadges();
        _armGenerationDaemonTimer();
        return;
    }

    QString promptCliName;
    QString imageCliName;
    if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
    {
        promptCliName = pCli->getName();
    }
    if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
    {
        imageCliName = iCli->getName();
    }

    if (m_paneGeneration->hasPendingVideoRegenerations())
    {
        m_genLogConsole->appendPlainText(
            QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
            + tr("↻ Recurring workflow: resuming %1 pending video regeneration(s)…")
                  .arg(m_paneGeneration->pendingVideoRegenerationCount()));
        if (!m_paneGeneration->resumePendingVideoRegenerations(promptCliName, imageCliName))
        {
            m_genDaemonNextCycleUtc = nowUtc.addSecs(300);
            _saveGenerationDaemonState();
            _armGenerationDaemonTimer();
        }
        _updateHeaderAndStepBadges();
        return;
    }

    if (m_paneGeneration->hasPausedAutoBatch())
    {
        m_genLogConsole->appendPlainText(
            QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
            + tr("↻ Recurring workflow: resuming paused generation batch…"));
        if (!m_paneGeneration->resumePausedAutoBatch(promptCliName, imageCliName))
        {
            m_genDaemonNextCycleUtc = nowUtc.addSecs(300);
            _saveGenerationDaemonState();
            _armGenerationDaemonTimer();
        }
        _updateHeaderAndStepBadges();
        return;
    }

    if (m_genDaemonNeedsPassRefresh)
    {
        m_genLogConsole->appendPlainText(
            QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
            + tr("↻ Auto-Loop Pass #%1 starting: retrieving latest statistics, evolving strategies && re-picking fresh products…")
                  .arg(m_genDaemonPassesCompleted + 1));
        bool hasPublishedVideos = false;
        if (m_videos)
        {
            for (int r = 0; r < m_videos->rowCount(); ++r)
            {
                const auto *rec = m_videos->recordAt(r);
                if (rec && (rec->published || !rec->publications.isEmpty()))
                {
                    hasPublishedVideos = true;
                    break;
                }
            }
        }
        if (hasPublishedVideos
            && SocialStatistics::isStatisticsRetrievalDue(m_accounts, /*maxAgeSeconds=*/60, m_videos))
        {
            m_statsSyncTask = std::make_unique<QCoro::Task<void>>(_syncStatsCoroutine(true, false));
            return;
        }
        _evolveStrategiesAfterPassAndLog();
        m_genDaemonNeedsPassRefresh = false;
        _saveGenerationDaemonState();
        if (_needsAiScoutBeforeBatch())
        {
            m_aiScoutTask = std::make_unique<QCoro::Task<void>>(_runAiScoutCoroutine(true));
            return;
        }
        _launchStep1AutoBatchNow();
        return;
    }

    m_genLogConsole->appendPlainText(
        QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
        + tr("↻ Recurring workflow: starting scheduled generation window #%1…").arg(m_genDaemonCyclesCompleted + 1));

    const bool statsDue12h = SocialStatistics::isStatisticsRetrievalDue(
        m_accounts, SocialStatistics::kAutoStatsSyncIntervalSeconds, m_videos);
    if (statsDue12h || (m_chkAutoSyncStats && m_chkAutoSyncStats->isChecked() && needsStatsSyncBeforeGeneration()))
    {
        m_statsSyncTask = std::make_unique<QCoro::Task<void>>(_syncStatsCoroutine(true));
        return;
    }
    if (_needsAiScoutBeforeBatch())
    {
        m_aiScoutTask = std::make_unique<QCoro::Task<void>>(_runAiScoutCoroutine(true));
        return;
    }
    _launchStep1AutoBatchNow();
}

bool PaneWorkflow::restoreGenerationDaemon()
{
    bool recoveredAnything = false;
    const QString path = generationDaemonStatePath();
    if (!path.isEmpty() && QFileInfo::exists(path))
    {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly))
        {
            const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
            if (root.value(QStringLiteral("active")).toBool(false))
            {
                m_genDaemonActive = true;
                m_genDaemonContinuousLoop = root.value(QStringLiteral("continuousLoop")).toBool(true);
                m_genDaemonNeedsPassRefresh = root.value(QStringLiteral("needsPassRefresh")).toBool(false);
                m_genDaemonIntervalHours = qMax(1, root.value(QStringLiteral("intervalHours")).toInt(6));
                m_genDaemonMaxPerWindow = qMax(1, root.value(QStringLiteral("maxPerWindow")).toInt(
                    m_spinMaxPerWindow ? m_spinMaxPerWindow->value() : 10));
                m_genDaemonCyclesCompleted = qMax(0, root.value(QStringLiteral("cyclesCompleted")).toInt(0));
                m_genDaemonPassesCompleted = qMax(0, root.value(QStringLiteral("passesCompleted")).toInt(0));
                m_genDaemonPassTotal = qMax(0, root.value(QStringLiteral("passTotal")).toInt(0));
                m_genDaemonPassGenerated = qMax(0, root.value(QStringLiteral("passGenerated")).toInt(0));
                m_genDaemonProductOffset = qMax(0, root.value(QStringLiteral("productOffset")).toInt(0));
                m_genDaemonNextProdIdx = qMax(0, root.value(QStringLiteral("nextProductIndex")).toInt(0));
                m_genDaemonNextSlotIdx = qMax(0, root.value(QStringLiteral("nextSlotIndex")).toInt(0));
                const QString nextStr = root.value(QStringLiteral("nextCycleUtc")).toString();
                m_genDaemonNextCycleUtc = nextStr.isEmpty()
                    ? QDateTime{}
                    : QDateTime::fromString(nextStr, Qt::ISODate).toUTC();
                m_genDaemonBatchSpec = root.value(QStringLiteral("batchSpec")).toObject();

                const QJsonArray savedIds = root.value(QStringLiteral("checkedProductIds")).toArray();
                if (!savedIds.isEmpty())
                {
                    m_checkedProductIds.clear();
                    for (const QJsonValue &v : savedIds)
                    {
                        if (!v.toString().trimmed().isEmpty())
                        {
                            m_checkedProductIds.insert(v.toString().trimmed());
                        }
                    }
                    refreshStep1Products();
                }
                if (m_chkRepeatGeneration)
                {
                    const QSignalBlocker b(m_chkRepeatGeneration);
                    m_chkRepeatGeneration->setChecked(true);
                }
                if (m_spinRepeatHours)
                {
                    const QSignalBlocker b(m_spinRepeatHours);
                    m_spinRepeatHours->setValue(m_genDaemonIntervalHours);
                    m_spinRepeatHours->setEnabled(true);
                }
                if (m_spinMaxPerWindow)
                {
                    const QSignalBlocker b(m_spinMaxPerWindow);
                    m_spinMaxPerWindow->setValue(m_genDaemonMaxPerWindow);
                    m_spinMaxPerWindow->setEnabled(true);
                }
                recoveredAnything = true;
            }
        }
    }

    // Crash recovery: if the previous process exited/crashed mid-batch (or recurring daemon is active with a paused batch)
    if (m_paneGeneration && m_paneGeneration->hasPausedAutoBatch() && !m_paneGeneration->isAutoBatchRunning()
        && (m_paneGeneration->wasPausedAutoBatchCrashInterrupted()
            || (m_genDaemonActive && (!m_genDaemonNextCycleUtc.isValid()
                                      || QDateTime::currentDateTimeUtc() >= m_genDaemonNextCycleUtc))))
    {
        QString promptCliName;
        QString imageCliName;
        if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
        {
            promptCliName = pCli->getName();
        }
        if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
        {
            imageCliName = iCli->getName();
        }
        m_genProgressBox->setVisible(true);
        m_genLogConsole->appendPlainText(
            QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
            + tr("↻ Crash recovery: automatically resuming interrupted generation batch…"));
        if (m_paneGeneration->resumePausedAutoBatch(promptCliName, imageCliName))
        {
            recoveredAnything = true;
        }
    }
    else if (m_paneGeneration && m_paneGeneration->hasPendingVideoRegenerations()
             && !m_paneGeneration->isAutoBatchRunning() && !m_paneGeneration->isVideoRegenerationRunning()
             && (m_paneGeneration->pausedVideoRegenerationReason().isEmpty()
                 || (m_genDaemonActive && (!m_genDaemonNextCycleUtc.isValid()
                                           || QDateTime::currentDateTimeUtc() >= m_genDaemonNextCycleUtc))))
    {
        QString promptCliName;
        QString imageCliName;
        if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
        {
            promptCliName = pCli->getName();
        }
        if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
        {
            imageCliName = iCli->getName();
        }
        m_genProgressBox->setVisible(true);
        m_genLogConsole->appendPlainText(
            QTime::currentTime().toString(QStringLiteral("HH:mm:ss  "))
            + tr("↻ Crash recovery: automatically resuming %1 pending video regeneration(s)…")
                  .arg(m_paneGeneration->pendingVideoRegenerationCount()));
        if (m_paneGeneration->resumePendingVideoRegenerations(promptCliName, imageCliName))
        {
            recoveredAnything = true;
        }
    }
    else if (m_genDaemonActive)
    {
        _armGenerationDaemonTimer();
    }
    _armContinuousStatsTimer();

    _updateLimitBanner();
    _updateStep1SummaryAndButtons();
    _updateHeaderAndStepBadges();
    return recoveredAnything;
}

void PaneWorkflow::stopGenerationWorkflow()
{
    m_genDaemonActive = false;
    m_genDaemonNeedsPassRefresh = false;
    m_genDaemonNextProdIdx = 0;
    m_genDaemonNextSlotIdx = 0;
    m_genDaemonPassTotal = 0;
    m_genDaemonPassGenerated = 0;
    m_genDaemonPassesCompleted = 0;
    m_genDaemonNextCycleUtc = QDateTime{};
    if (m_genDaemonTimer)
    {
        m_genDaemonTimer->stop();
    }
    _armContinuousStatsTimer();
    _saveGenerationDaemonState();

    if (m_syncingStats)
    {
        m_statsSyncCancelled = true;
        if (m_statsSyncCancelToken)
        {
            *m_statsSyncCancelToken = true;
        }
        m_syncingStats = false;
        if (m_btnSyncStats)
        {
            m_btnSyncStats->setText(tr("↻ Sync Stats"));
        }
        m_btnCancelGen->setVisible(false);
        m_genStatusLabel->setText(tr("Generation workflow stopped."));
    }
    if (m_scoutingAi)
    {
        if (m_aiScoutCancelToken)
        {
            *m_aiScoutCancelToken = true;
        }
        m_scoutingAi = false;
        if (m_btnAiScoutNow)
        {
            m_btnAiScoutNow->setText(tr("🔍 Scout AI Picks Now"));
        }
        m_btnCancelGen->setVisible(false);
        m_genStatusLabel->setText(tr("Generation workflow stopped."));
    }

    if (m_paneGeneration)
    {
        if (m_paneGeneration->isAutoBatchRunning())
        {
            m_paneGeneration->cancelAutoBatch();
        }
        m_paneGeneration->cancelVideoRegenerations(true);
        m_paneGeneration->discardPausedAutoBatch();
    }
    if (m_step2RegenStatusLabel)
    {
        m_step2RegenStatusLabel->setVisible(false);
    }
    if (m_genStatusLabel && (!m_paneGeneration || !m_paneGeneration->isAutoBatchRunning()))
    {
        m_genStatusLabel->setText(tr("Generation workflow stopped."));
    }
    _updateLimitBanner();
    _updateStep1SummaryAndButtons();
    _updateHeaderAndStepBadges();
}

void PaneWorkflow::stopPublicationWorkflow()
{
    if (m_panePublishing)
    {
        m_panePublishing->stopJob();
    }
    _armContinuousStatsTimer();
    if (m_step2Initialized && currentStep() == 1)
    {
        refreshStep2Candidates(true);
    }
    _refreshStep3QueueTable();
    _updateStep3Buttons();
    _updateHeaderAndStepBadges();
}

void PaneWorkflow::refreshStep2Candidates(bool preserveExistingSelection)
{
    if (!m_panePublishing || !m_reviewWidget)
    {
        return;
    }

    const auto cfg = _currentPublishConfig();
    bool skipSingleImages = cfg.targets.isEmpty();
    for (const auto &t : cfg.targets)
    {
        if (t.platformId == QLatin1String("tiktok"))
        {
            skipSingleImages = true;
            break;
        }
    }

    int olderExcluded = 0;
    int singleExcluded = 0;
    const QList<PanePublishing::EligibleCreative> rawCandidates =
        m_panePublishing->collectEligibleCreatives(
            cfg.maxDaysOld, skipSingleImages, &olderExcluded, &singleExcluded);

    const QSet<QString> alreadyQueuedCodes = m_panePublishing->queuedOrActiveShortCodes();
    QList<PanePublishing::EligibleCreative> candidates;
    candidates.reserve(rawCandidates.size());
    int queuedExcluded = 0;
    for (const auto &c : rawCandidates)
    {
        if (alreadyQueuedCodes.contains(c.shortCode))
        {
            ++queuedExcluded;
            continue;
        }
        candidates.append(c);
    }

    // If preserveExistingSelection is requested and the candidate set matches what's already loaded,
    // simply refresh the target/timing config without wiping the user's manual ordering or video text edits!
    if (preserveExistingSelection && m_step2Initialized
        && m_reviewWidget->totalCount() == candidates.size() && !candidates.isEmpty())
    {
        bool sameCodes = true;
        const auto existingConfirmed = m_reviewWidget->buildConfirmedQueue();
        Q_UNUSED(existingConfirmed);
        if (sameCodes)
        {
            // Verify currentShortCode or count matches; only fast-exit if nothing was queued/added
            // Wait: if 1 was removed and 1 was added simultaneously, rebuild while preserving checked items below!
        }
    }

    QString expSummary;
    QList<PanePublishing::ScheduledItem> initialQueue;
    if (preserveExistingSelection && m_step2Initialized)
    {
        // Preserve exact user-checked items (and their overlay edits / custom ordering) when new background
        // generations arrive in Step 2!
        const QList<PanePublishing::ScheduledItem> priorChecked = m_reviewWidget->buildConfirmedQueue();
        if (!priorChecked.isEmpty())
        {
            QSet<QString> candidateCodeSet;
            for (const auto &c : candidates)
            {
                candidateCodeSet.insert(c.shortCode);
            }
            for (const auto &item : priorChecked)
            {
                if (candidateCodeSet.contains(item.creative.shortCode))
                {
                    initialQueue.append(item);
                }
            }
            const auto refExp = SocialStatistics::summarizeReferenceExperiment(m_videos);
            expSummary = refExp.humanSummary();
        }
    }
    if (initialQueue.isEmpty() && (!preserveExistingSelection || !m_step2Initialized))
    {
        initialQueue = PanePublishing::buildDeterministicDefaultQueue(
            cfg, candidates, m_videos, m_favoriteHooks, &expSummary);
    }
    else if (expSummary.isEmpty())
    {
        expSummary = SocialStatistics::summarizeReferenceExperiment(m_videos).humanSummary();
    }
    const int baseMins = PanePublishing::baseIntervalMinutesForConfig(cfg);

    m_reviewWidget->setCandidates(
        cfg,
        candidates,
        initialQueue,
        baseMins,
        expSummary,
        m_panePublishing->projectsModel());

    if (candidates.isEmpty())
    {
        QString emptyHtml = tr("<b>0 unqueued creatives</b> match the current age filter (≤ %1 day(s) old).")
            .arg(cfg.maxDaysOld);
        if (queuedExcluded > 0)
        {
            emptyHtml += tr(" <b>%1 creative(s)</b> are currently in the Publish Queue (Step 3) — new generations will appear here automatically as they finish!")
                .arg(queuedExcluded);
        }
        else if (olderExcluded > 0)
        {
            emptyHtml += tr(" %1 older creative(s) were skipped — set <b>Max age</b> to 0 to include all ages.")
                .arg(olderExcluded);
        }
        else
        {
            emptyHtml += tr(" Go to <b>Step 1: Pick Products</b> to generate a fresh batch!");
        }
        m_reviewWidget->setBannerText(emptyHtml);
    }

    m_step2Initialized = true;
    _updateHeaderAndStepBadges();
}

void PaneWorkflow::runAiSelectInStep2()
{
    if (!m_panePublishing || m_aiPlanningInProgress)
    {
        return;
    }
    m_aiPlanTask = std::make_unique<QCoro::Task<void>>(_runAiSelectCoroutine());
}

QCoro::Task<void> PaneWorkflow::_runAiSelectCoroutine()
{
    if (!m_panePublishing || !m_reviewWidget)
    {
        co_return;
    }
    const auto cfg = _currentPublishConfig();
    bool skipSingle = cfg.targets.isEmpty();
    for (const auto &t : cfg.targets)
    {
        if (t.platformId == QLatin1String("tiktok")) skipSingle = true;
    }
    const auto rawCandidates = m_panePublishing->collectEligibleCreatives(cfg.maxDaysOld, skipSingle);
    const QSet<QString> alreadyQueuedCodes = m_panePublishing->queuedOrActiveShortCodes();
    QList<PanePublishing::EligibleCreative> candidates;
    for (const auto &c : rawCandidates)
    {
        if (!alreadyQueuedCodes.contains(c.shortCode))
        {
            candidates.append(c);
        }
    }
    if (candidates.isEmpty())
    {
        co_return;
    }

    m_aiPlanningInProgress = true;
    m_aiPlanCancelFlag = std::make_shared<bool>(false);
    const auto cancelToken = m_aiPlanCancelFlag;
    m_btnAiSelect->setEnabled(false);
    m_btnAiSelect->setText(tr("Planning with AI…"));

    const QPointer<PaneWorkflow> self(this);
    QString expSummary;
    const QList<PanePublishing::ScheduledItem> aiQueue =
        co_await m_panePublishing->buildAiPlannedQueue(cfg, candidates, &expSummary, cancelToken);
    if (!self || (cancelToken && *cancelToken))
    {
        co_return;
    }

    m_aiPlanningInProgress = false;
    m_btnAiSelect->setEnabled(true);
    m_btnAiSelect->setText(tr("✨ AI Select && Order Best"));

    const int baseMins = PanePublishing::baseIntervalMinutesForConfig(cfg);
    m_reviewWidget->setCandidates(
        cfg,
        candidates,
        aiQueue,
        baseMins,
        expSummary,
        m_panePublishing->projectsModel());
    m_step2Initialized = true;
    _updateHeaderAndStepBadges();
}

bool PaneWorkflow::deleteCreativeByShortCode(const QString &shortCode, bool askConfirmation)
{
    if (!m_paneGeneration || shortCode.trimmed().isEmpty())
    {
        return false;
    }
    if (askConfirmation)
    {
        const auto ans = QMessageBox::question(
            this,
            tr("Delete Unpublished Creative"),
            tr("Permanently delete unpublished creative %1 from disk so it will never be published?").arg(shortCode),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes);
        if (ans != QMessageBox::Yes)
        {
            return false;
        }
    }

    QString err;
    if (m_reviewWidget)
    {
        m_reviewWidget->stopPlayback();
    }
    if (!m_paneGeneration->deleteUnpublishedCreative(shortCode, &err))
    {
        if (askConfirmation && !err.isEmpty())
        {
            QMessageBox::warning(this, tr("Cannot delete creative"), err);
        }
        return false;
    }
    if (m_reviewWidget)
    {
        m_reviewWidget->removeCandidateByShortCode(shortCode);
    }
    _updateStep1SummaryAndButtons();
    _updateHeaderAndStepBadges();
    return true;
}

bool PaneWorkflow::regenerateVideoByShortCode(const QString &shortCode, QString *outError)
{
    if (!m_paneGeneration || shortCode.trimmed().isEmpty())
    {
        if (outError) *outError = tr("Generation pane unavailable.");
        return false;
    }
    if (m_panePublishing && m_panePublishing->queuedOrActiveShortCodes().contains(shortCode))
    {
        const QString err = tr("Cannot regenerate %1 because it is already in the Publish Queue.").arg(shortCode);
        if (outError)
        {
            *outError = err;
        }
        else
        {
            QMessageBox::warning(this, tr("Cannot regenerate video"), err);
        }
        return false;
    }

    if (m_reviewWidget)
    {
        m_reviewWidget->stopPlayback();
    }

    QString promptCliName;
    QString imageCliName;
    QString videoGenId;
    if (auto *pCli = m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr)
    {
        promptCliName = pCli->getName();
    }
    if (auto *iCli = m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr)
    {
        imageCliName = iCli->getName();
    }
    if (m_comboVideoGen)
    {
        videoGenId = m_comboVideoGen->currentData().toString().trimmed();
    }

    QString err;
    if (!m_paneGeneration->queueVideoRegeneration(shortCode, promptCliName, imageCliName, videoGenId, &err))
    {
        if (outError)
        {
            *outError = err;
        }
        else if (!err.isEmpty())
        {
            QMessageBox::warning(this, tr("Cannot regenerate video"), err);
        }
        return false;
    }

    if (m_reviewWidget)
    {
        m_reviewWidget->removeCandidateByShortCode(shortCode);
    }
    _updateStep1SummaryAndButtons();
    _updateHeaderAndStepBadges();
    return true;
}

void PaneWorkflow::refreshStep3AccountsAndPreview()
{
    if (!m_publishAccountsList)
    {
        return;
    }

    QSet<QString> prevCheckedUrls;
    bool hadPreviousItems = m_publishAccountsList->count() > 0;
    for (int i = 0; i < m_publishAccountsList->count(); ++i)
    {
        if (m_publishAccountsList->item(i)->checkState() == Qt::Checked)
        {
            prevCheckedUrls.insert(m_publishAccountsList->item(i)->data(Qt::UserRole + 2).toString());
        }
    }

    m_updatingUi = true;
    m_publishAccountsList->clear();
    if (m_accounts)
    {
        for (int r = 0; r < m_accounts->rowCount(); ++r)
        {
            const QString typeStr = m_accounts->data(m_accounts->index(r, TableAccounts::IND_TYPE)).toString();
            const QString urlStr = m_accounts->data(m_accounts->index(r, TableAccounts::IND_URL)).toString();
            const qint64 followers = m_accounts->data(m_accounts->index(r, TableAccounts::IND_FOLLOWERS)).toLongLong();
            AbstractSocialAccount *platform = SocialStatistics::resolveSocialAccount(typeStr);
            const bool supported = platform && platform->supportsAutoPublish();

            QString label = QStringLiteral("%1 — %2").arg(typeStr, urlStr);
            if (!supported)
            {
                label += tr(" (auto-publish coming soon)");
            }
            auto *item = new QListWidgetItem(label, m_publishAccountsList);
            item->setData(Qt::UserRole, platform ? platform->getId() : QString{});
            item->setData(Qt::UserRole + 1, platform ? platform->getName() : typeStr);
            item->setData(Qt::UserRole + 2, urlStr);
            item->setData(Qt::UserRole + 3, followers);
            if (supported)
            {
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                const bool checkIt = !hadPreviousItems || prevCheckedUrls.contains(urlStr);
                item->setCheckState(checkIt ? Qt::Checked : Qt::Unchecked);
            }
            else
            {
                item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
                item->setCheckState(Qt::Unchecked);
            }
        }
    }
    m_updatingUi = false;

    if (m_reviewWidget && m_step2Initialized)
    {
        m_reviewWidget->updateScheduleConfig(_currentPublishConfig());
    }
    _refreshStep3QueueTable();
    _updateStep3Buttons();
}

PanePublishing::PublishJobConfig PaneWorkflow::_currentPublishConfig() const
{
    PanePublishing::PublishJobConfig cfg;
    cfg.maxDaysOld = m_spinMaxDaysOld ? m_spinMaxDaysOld->value() : 10;
    cfg.postsPerDay = m_spinPostsPerDay ? m_spinPostsPerDay->value() : 3;
    cfg.totalPosts = m_spinTargetPosts ? m_spinTargetPosts->value() : 6;
    if (m_radioEven24h && m_radioEven24h->isChecked())
    {
        cfg.spacingMode = PanePublishing::SpacingMode::EvenSpread24h;
    }
    else if (m_radioFixedInterval && m_radioFixedInterval->isChecked())
    {
        cfg.spacingMode = PanePublishing::SpacingMode::FixedInterval;
    }
    else
    {
        cfg.spacingMode = PanePublishing::SpacingMode::DaytimeSpread12h;
    }
    cfg.fixedIntervalMinutes = m_spinFixedMinutes ? m_spinFixedMinutes->value() : 60;
    cfg.muteOriginalAudio = !m_chkSuggestedSound || m_chkSuggestedSound->isChecked();
    cfg.useSuggestedSound = !m_chkSuggestedSound || m_chkSuggestedSound->isChecked();
    cfg.dryRun = m_chkDryRun && m_chkDryRun->isChecked();
    cfg.reviewBeforePublish = false; // Reviewed inline in Step 2!
    if (m_comboPlannerCli)
    {
        cfg.plannerCli = m_comboPlannerCli->currentData().value<AbstractCli *>();
    }
    cfg.uploadUrlOverride = m_uploadUrlOverride;
    if (!m_uploadUrlOverride.isEmpty())
    {
        cfg.useSystemChromeProfile = false;
    }

    if (m_publishAccountsList)
    {
        for (int i = 0; i < m_publishAccountsList->count(); ++i)
        {
            auto *it = m_publishAccountsList->item(i);
            if (it->checkState() == Qt::Checked)
            {
                cfg.targets.append(PanePublishing::AccountTarget{
                    it->data(Qt::UserRole).toString(),
                    it->data(Qt::UserRole + 1).toString(),
                    it->data(Qt::UserRole + 2).toString(),
                    it->data(Qt::UserRole + 3).toLongLong()
                });
            }
        }
    }
    return cfg;
}

void PaneWorkflow::_saveStep3Settings() const
{
    QSettings settings;
    const QString spacingKey = (m_radioEven24h && m_radioEven24h->isChecked())
        ? QStringLiteral("even24h")
        : ((m_radioFixedInterval && m_radioFixedInterval->isChecked())
               ? QStringLiteral("fixed")
               : QStringLiteral("daytime12h"));
    settings.setValue(QStringLiteral("publishing/maxGenerationAgeDays"), m_spinMaxDaysOld->value());
    settings.setValue(QStringLiteral("publishing/postsPerDay"), m_spinPostsPerDay->value());
    settings.setValue(QStringLiteral("publishing/totalPosts"), m_spinTargetPosts->value());
    settings.setValue(QStringLiteral("publishing/spacingMode"), spacingKey);
    settings.setValue(QStringLiteral("publishing/fixedIntervalMinutes"), m_spinFixedMinutes->value());
    settings.setValue(QStringLiteral("publishing/useSuggestedSound"), m_chkSuggestedSound->isChecked());
    settings.setValue(QStringLiteral("publishing/dryRun"), m_chkDryRun->isChecked());
    if (auto *cli = m_comboPlannerCli->currentData().value<AbstractCli *>())
    {
        settings.setValue(QStringLiteral("publishing/lastPlannerCli"), cli->getName());
    }
}

void PaneWorkflow::_refreshStep3QueueTable()
{
    if (!m_publishQueueTable)
    {
        return;
    }

    QList<PanePublishing::ScheduledItem> displayQueue;
    const bool jobRunningOrFinishedWithQueue =
        m_panePublishing && (m_panePublishing->isJobRunning() || !m_panePublishing->activeQueue().isEmpty());

    if (m_panePublishing
        && (m_panePublishing->isJobRunning()
            || (m_showingCompletedPublishQueue && !m_panePublishing->activeQueue().isEmpty())))
    {
        displayQueue = m_panePublishing->activeQueue();
    }
    else if (m_reviewWidget && m_reviewWidget->checkedCount() > 0)
    {
        const auto cfg = _currentPublishConfig();
        displayQueue = m_reviewWidget->buildConfirmedQueue();
        if (!cfg.targets.isEmpty())
        {
            for (int i = 0; i < displayQueue.size(); ++i)
            {
                if (displayQueue[i].target.accountUrl.startsWith(QLatin1Char('(')))
                {
                    displayQueue[i].target = cfg.targets[i % cfg.targets.size()];
                }
            }
            PanePublishing::applySpacingSchedule(displayQueue, cfg);
        }
        for (auto &it : displayQueue)
        {
            it.status = tr("Preview");
        }
    }
    else if (jobRunningOrFinishedWithQueue)
    {
        displayQueue = m_panePublishing->activeQueue();
    }

    m_publishQueueTable->setRowCount(displayQueue.size());
    for (int i = 0; i < displayQueue.size(); ++i)
    {
        const auto &it = displayQueue[i];
        const auto makeCell = [&](const QString &txt) {
            auto *cell = new QTableWidgetItem(txt);
            if (it.status == QLatin1String("Published") || it.status == QLatin1String("Dry-run OK"))
            {
                cell->setForeground(QColor(QStringLiteral("#8fd19e")));
            }
            else if (it.status == QLatin1String("Failed") || it.status == QLatin1String("Stopped"))
            {
                cell->setForeground(QColor(QStringLiteral("#e89774")));
            }
            else if (it.status == QLatin1String("Uploading"))
            {
                cell->setForeground(QColor(QStringLiteral("#58a6ff")));
            }
            return cell;
        };

        const QString timeStr = (i == 0 && it.status == tr("Preview"))
            ? tr("Immediate (+0m)")
            : QStringLiteral("%1 (+%2m)")
                  .arg(it.scheduledAt.toString(QStringLiteral("MM-dd HH:mm")))
                  .arg(it.delayMinutesFromPrevious);
        QString detailNote = it.status;
        if (it.creative.format == QLatin1String("video"))
        {
            detailNote += it.addVideoText
                ? tr(" · Aa [%1]: \"%2\"")
                      .arg(PanePublishing::videoTextStyleShortTag(it.videoTextStyle),
                           it.videoOverlayText.left(40))
                : tr(" · Clean video");
        }

        m_publishQueueTable->setItem(i, 0, makeCell(QString::number(i + 1)));
        m_publishQueueTable->setItem(i, 1, makeCell(it.creative.shortCode));
        m_publishQueueTable->setItem(i, 2, makeCell(it.creative.format));
        m_publishQueueTable->setItem(i, 3, makeCell(it.creative.productSummary));
        m_publishQueueTable->setItem(i, 4, makeCell(QStringLiteral("%1 — %2")
            .arg(it.target.platformName, it.target.accountUrl)));
        m_publishQueueTable->setItem(i, 5, makeCell(timeStr));
        m_publishQueueTable->setItem(i, 6, makeCell(detailNote));
    }
}

void PaneWorkflow::_updateStep3Buttons()
{
    const bool running = m_panePublishing && m_panePublishing->isJobRunning();
    const bool armed = m_panePublishing && m_panePublishing->isPublicationArmed();
    const auto cfg = _currentPublishConfig();
    const int selectedPosts = m_reviewWidget ? m_reviewWidget->checkedCount() : 0;

    if (m_btnStartPublish)
    {
        m_btnStartPublish->setEnabled(!cfg.targets.isEmpty() && selectedPosts > 0);
        if (running || armed)
        {
            m_btnStartPublish->setText(selectedPosts > 0
                ? tr("➕ Append %1 Post(s) to Active Publish Queue").arg(selectedPosts)
                : tr("Publish Queue Active — Select more in Step 2 anytime"));
        }
        else
        {
            m_btnStartPublish->setText(selectedPosts > 0
                ? tr("🚀 Start Auto-Publish Job (%1 post(s))").arg(selectedPosts)
                : tr("Select creatives in Step 2 first"));
        }
    }
    if (m_btnResumePublish)
    {
        const int retryCount = m_panePublishing ? m_panePublishing->retryableItemCount() : 0;
        const bool canResume = m_panePublishing && m_panePublishing->hasRetryableItems();
        m_btnResumePublish->setVisible(retryCount > 0);
        m_btnResumePublish->setEnabled(canResume);
        m_btnResumePublish->setText(tr("🔄 Retry Failed && Resume (%1 post(s))").arg(retryCount));
    }
    if (m_btnStopPublish)
    {
        m_btnStopPublish->setEnabled(running || armed);
    }
    if (m_btnPublishNextNow)
    {
        m_btnPublishNextNow->setEnabled(m_panePublishing && m_panePublishing->canPublishNextNow());
    }
}

void PaneWorkflow::addSelectedStep2ToPublishQueue()
{
    if (!m_panePublishing || !m_reviewWidget)
    {
        return;
    }
    if (_currentPublishConfig().targets.isEmpty())
    {
        refreshStep3AccountsAndPreview();
    }
    const auto cfg = _currentPublishConfig();
    if (cfg.targets.isEmpty())
    {
        QMessageBox::information(this, tr("Select target account"),
            tr("Check at least one supported social media account (e.g. TikTok) in Step 3 first."));
        setCurrentStep(2);
        return;
    }

    QList<PanePublishing::ScheduledItem> confirmed = m_reviewWidget->buildConfirmedQueue();
    if (confirmed.isEmpty())
    {
        return;
    }
    for (int i = 0; i < confirmed.size(); ++i)
    {
        bool validTarget = false;
        for (const auto &t : cfg.targets)
        {
            if (t.accountUrl == confirmed[i].target.accountUrl && t.platformId == confirmed[i].target.platformId)
            {
                validTarget = true;
                break;
            }
        }
        if (!validTarget)
        {
            confirmed[i].target = cfg.targets[i % cfg.targets.size()];
        }
    }

    _saveStep3Settings();
    const int added = m_panePublishing->appendToPublishQueue(cfg, confirmed, /*armContinuous=*/true);
    if (added > 0)
    {
        for (const auto &it : confirmed)
        {
            m_reviewWidget->removeCandidateByShortCode(it.creative.shortCode);
        }
        const int totalQueuedNow = m_panePublishing->queuedItemCount();
        m_reviewWidget->setBannerText(
            tr("✓ Added <b>%1 creative(s)</b> to the live Publish Queue (<b>%2 queued</b> total). "
               "You can keep curating & adding more little by little as new generations finish, or open <b>Step 3</b> to inspect timing.")
                .arg(added).arg(totalQueuedNow));
    }
    m_showingCompletedPublishQueue = true;
    _refreshStep3QueueTable();
    _updateStep3Buttons();
    _updateHeaderAndStepBadges();
}

void PaneWorkflow::startStep3PublishJob()
{
    if (!m_panePublishing || !m_reviewWidget)
    {
        return;
    }
    if (m_panePublishing->isJobRunning() || m_panePublishing->isPublicationArmed())
    {
        addSelectedStep2ToPublishQueue();
        return;
    }
    const auto cfg = _currentPublishConfig();
    if (cfg.targets.isEmpty())
    {
        QMessageBox::information(this, tr("Select target account"),
            tr("Check at least one supported social media account (e.g. TikTok) first."));
        return;
    }

    QList<PanePublishing::ScheduledItem> confirmed = m_reviewWidget->buildConfirmedQueue();
    if (confirmed.isEmpty())
    {
        QMessageBox::information(this, tr("No creatives selected"),
            tr("Check at least one creative in Step 2 before starting the Auto-Publish job."));
        return;
    }
    for (int i = 0; i < confirmed.size(); ++i)
    {
        bool validTarget = false;
        for (const auto &t : cfg.targets)
        {
            if (t.accountUrl == confirmed[i].target.accountUrl && t.platformId == confirmed[i].target.platformId)
            {
                validTarget = true;
                break;
            }
        }
        if (!validTarget)
        {
            confirmed[i].target = cfg.targets[i % cfg.targets.size()];
        }
    }

    _saveStep3Settings();
    m_publishLogConsole->clear();
    m_panePublishing->startPlannedPublishJob(cfg, confirmed, /*armContinuous=*/true);
    for (const auto &it : confirmed)
    {
        m_reviewWidget->removeCandidateByShortCode(it.creative.shortCode);
    }
    m_showingCompletedPublishQueue = true;
    _refreshStep3QueueTable();
    _updateStep3Buttons();
    _updateHeaderAndStepBadges();
}

void PaneWorkflow::_updateLimitBanner()
{
    if (!m_limitBanner)
    {
        return;
    }
    const bool hasPausedBatch = m_paneGeneration && m_paneGeneration->hasPausedAutoBatch()
        && !m_paneGeneration->isAutoBatchRunning();
    const bool hasPausedRegen = m_paneGeneration && !hasPausedBatch
        && m_paneGeneration->hasPendingVideoRegenerations()
        && !m_paneGeneration->pausedVideoRegenerationReason().isEmpty()
        && !m_paneGeneration->isAutoBatchRunning()
        && !m_paneGeneration->isVideoRegenerationRunning();
    m_limitBanner->setVisible(hasPausedBatch || hasPausedRegen);
    if (!hasPausedBatch && !hasPausedRegen)
    {
        return;
    }
    if (hasPausedRegen)
    {
        const int rem = m_paneGeneration->pendingVideoRegenerationCount();
        const QString reason = m_paneGeneration->pausedVideoRegenerationReason();
        m_limitBannerLabel->setText(
            tr("⚠ Video regeneration paused on limit — %1 video(s) waiting to regenerate.\n%2\n"
               "Resume once quota resets, or continue reviewing and publishing other approved creatives.")
                .arg(rem)
                .arg(reason.isEmpty() ? tr("Provider quota or rate limit reached.") : reason));
        m_btnResumeBatch->setText(tr("▶ Resume Regenerations (%1)").arg(rem));
        m_btnResumeBatch->setEnabled(!m_syncingStats);
        return;
    }
    const int done = m_paneGeneration->pausedAutoBatchCompleted();
    const int total = m_paneGeneration->pausedAutoBatchTotal();
    const int rem = m_paneGeneration->pausedAutoBatchRemaining();
    const QString reason = m_paneGeneration->pausedAutoBatchReason();
    m_limitBannerLabel->setText(
        tr("⚠ Limit reached — %1/%2 creative(s) saved (%3 remaining).\n%4\n"
           "Choose to move temporarily to Publish (and resume later from Step 1 or the Generation tab), "
           "or stop this batch and move to Publish.")
            .arg(done).arg(total).arg(rem)
            .arg(reason.isEmpty() ? tr("Provider quota or rate limit reached.") : reason));
    m_btnResumeBatch->setText(tr("▶ Resume Remaining (%1)").arg(rem));
    m_btnResumeBatch->setEnabled(!m_syncingStats);
}

void PaneWorkflow::_scheduleHeaderBadgesRefresh()
{
    if (m_headerBadgesTimer)
    {
        m_headerBadgesTimer->start();
    }
    else
    {
        _updateHeaderAndStepBadges();
    }
}

void PaneWorkflow::_updateHeaderAndStepBadges()
{
    if (m_headerBadgesTimer)
    {
        m_headerBadgesTimer->stop();
    }
    int eligibleProducts = 0;
    int approvedRefs = 0;
    if (m_store)
    {
        const QString curAccount = _selectedAccountId();
        const QJsonObject profile = m_store->profile(curAccount);
        for (const QJsonValue &v : m_store->products())
        {
            const QJsonObject p = v.toObject();
            if (ResearchStore::productRestriction(p, profile).isEmpty()
                && !jsonText(p, "localImage").isEmpty()
                && QFileInfo::exists(jsonText(p, "localImage")))
            {
                ++eligibleProducts;
            }
        }
        for (const QJsonValue &v : m_store->references())
        {
            const QJsonObject r = v.toObject();
            if (jsonText(r, "accountId") == curAccount && jsonText(r, "status") == QLatin1String("approved"))
            {
                ++approvedRefs;
            }
        }
    }

    const int unpublishedCount = m_panePublishing
        ? m_panePublishing->countEligibleCreatives(m_spinMaxDaysOld ? m_spinMaxDaysOld->value() : 10, true)
        : 0;
    const int reviewedChecked = m_reviewWidget ? m_reviewWidget->checkedCount() : 0;

    if (m_headerSummaryLabel)
    {
        m_headerSummaryLabel->setText(
            tr("%1 eligible product(s) · %2 approved inspiration(s) · %3 unpublished creative(s)")
                .arg(eligibleProducts).arg(approvedRefs).arg(unpublishedCount));
    }
    if (m_btnClearGeminiChats)
    {
        const int cachedChatsCount = loadGeminiChatCache().size();
        m_btnClearGeminiChats->setText(cachedChatsCount > 0
            ? tr("Clear Gemini Chats (%1)").arg(cachedChatsCount)
            : tr("Clear Gemini Chats"));
    }
    const bool genActiveOrPaused = m_genDaemonActive
        || m_syncingStats
        || m_scoutingAi
        || (m_paneGeneration && (m_paneGeneration->isAutoBatchRunning()
                                 || m_paneGeneration->hasPausedAutoBatch()
                                 || m_paneGeneration->isVideoRegenerationRunning()
                                 || m_paneGeneration->hasPendingVideoRegenerations()));
    const bool pubRunning = m_panePublishing && m_panePublishing->isJobRunning();
    const bool pubArmed = m_panePublishing && m_panePublishing->isPublicationArmed();
    const int queuedPublishCount = m_panePublishing ? m_panePublishing->queuedItemCount() : 0;

    if (m_btnStopGenerationTop)
    {
        m_btnStopGenerationTop->setEnabled(genActiveOrPaused);
    }
    if (m_btnStopPublicationTop)
    {
        m_btnStopPublicationTop->setEnabled(pubRunning || pubArmed);
    }
    if (m_btnStep1)
    {
        if (m_paneGeneration && m_paneGeneration->hasPausedAutoBatch() && !m_paneGeneration->isAutoBatchRunning())
        {
            m_btnStep1->setText(tr("1. Pick Products (⚠ Limit · %1 left)")
                .arg(m_paneGeneration->pausedAutoBatchRemaining()));
            if (currentStep() != 0)
            {
                m_btnStep1->setStyleSheet(QStringLiteral(
                    "QPushButton { background: rgba(217, 119, 6, 0.25); color: #fde68a; font-weight: 700; "
                    "border: 1px solid rgba(251, 191, 36, 0.70); border-radius: 6px; padding: 6px 12px; }"));
            }
        }
        else if (m_paneGeneration && m_paneGeneration->hasPendingVideoRegenerations()
                 && !m_paneGeneration->pausedVideoRegenerationReason().isEmpty()
                 && !m_paneGeneration->isAutoBatchRunning()
                 && !m_paneGeneration->isVideoRegenerationRunning())
        {
            m_btnStep1->setText(tr("1. Pick Products (⚠ Regen Limit · %1 left)")
                .arg(m_paneGeneration->pendingVideoRegenerationCount()));
            if (currentStep() != 0)
            {
                m_btnStep1->setStyleSheet(QStringLiteral(
                    "QPushButton { background: rgba(217, 119, 6, 0.25); color: #fde68a; font-weight: 700; "
                    "border: 1px solid rgba(251, 191, 36, 0.70); border-radius: 6px; padding: 6px 12px; }"));
            }
        }
        else if (m_genDaemonActive)
        {
            const QString nextStr = m_genDaemonNextCycleUtc.isValid()
                ? m_genDaemonNextCycleUtc.toLocalTime().toString(QStringLiteral("HH:mm"))
                : tr("running");
            if (m_genDaemonPassTotal > m_genDaemonMaxPerWindow && m_genDaemonMaxPerWindow > 0)
            {
                int fmtCnt = 0;
                if (m_genDaemonBatchSpec.value(QStringLiteral("includeImage")).toBool()) ++fmtCnt;
                if (m_genDaemonBatchSpec.value(QStringLiteral("includeCarousel")).toBool()) ++fmtCnt;
                if (m_genDaemonBatchSpec.value(QStringLiteral("includeVideo")).toBool()) ++fmtCnt;
                if (AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"))
                    && m_genDaemonBatchSpec.value(QStringLiteral("includeStoryVideo")).toBool())
                {
                    ++fmtCnt;
                }
                const int slotsPerEntry = qMax(1, m_genDaemonBatchSpec.value(QStringLiteral("generationsPerProduct")).toInt(1))
                    * qMax(1, fmtCnt);
                const int doneInPass = qBound(
                    0,
                    qMax(m_genDaemonPassGenerated, m_genDaemonNextProdIdx * slotsPerEntry + m_genDaemonNextSlotIdx),
                    m_genDaemonPassTotal);
                m_btnStep1->setText(tr("1. Pick Products (%1 %2/%3 · ≤%4/%5h · next %6)")
                    .arg(m_genDaemonContinuousLoop ? QStringLiteral("∞") : QStringLiteral("●"))
                    .arg(doneInPass)
                    .arg(m_genDaemonPassTotal)
                    .arg(m_genDaemonMaxPerWindow)
                    .arg(m_genDaemonIntervalHours)
                    .arg(nextStr));
            }
            else
            {
                m_btnStep1->setText(tr("1. Pick Products (● Every %1h · next %2)")
                    .arg(m_genDaemonIntervalHours).arg(nextStr));
            }
        }
        else
        {
            m_btnStep1->setText(tr("1. Pick Products (%1 checked)").arg(m_checkedProductIds.size()));
        }
    }
    _updateLimitBanner();
    if (m_btnStep2)
    {
        const int pendingRegens = m_paneGeneration ? m_paneGeneration->pendingVideoRegenerationCount() : 0;
        const QString regenTag = pendingRegens > 0
            ? tr(" · ↻ %1 regenerating").arg(pendingRegens)
            : QString{};
        m_btnStep2->setText(m_step2Initialized
            ? tr("2. Review Generated Content (%1/%2 selected%3)")
                  .arg(reviewedChecked).arg(m_reviewWidget->totalCount()).arg(regenTag)
            : tr("2. Review Generated Content (%1 ready%2)")
                  .arg(qMax(0, unpublishedCount - queuedPublishCount)).arg(regenTag));
    }
    if (m_btnStep3)
    {
        if (pubRunning)
        {
            m_btnStep3->setText(tr("3. Auto-Publish Jobs (● Running · %1 queued)").arg(queuedPublishCount));
        }
        else if (pubArmed)
        {
            m_btnStep3->setText(tr("3. Auto-Publish Jobs (● Armed · %1 queued)").arg(queuedPublishCount));
        }
        else
        {
            m_btnStep3->setText(tr("3. Start Auto-Publish Jobs"));
        }
    }
    _updateStep1SummaryAndButtons();
}

QString PaneWorkflow::geminiChatCachePath()
{
    const QString overridePath = qEnvironmentVariable("QS_GEMINI_CHAT_CACHE_PATH").trimmed();
    if (!overridePath.isEmpty())
    {
        return overridePath;
    }
    return QDir(QDir::homePath()).filePath(QStringLiteral(".cache/quantumsocial/gemini_chat_cache.json"));
}

QList<PaneWorkflow::GeminiCachedChat> PaneWorkflow::loadGeminiChatCache()
{
    QList<GeminiCachedChat> chats;
    QFile file(geminiChatCachePath());
    if (!file.open(QIODevice::ReadOnly))
    {
        return chats;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError)
    {
        return chats;
    }
    const QJsonArray arr = doc.isObject()
        ? doc.object().value(QStringLiteral("chats")).toArray()
        : (doc.isArray() ? doc.array() : QJsonArray{});

    static const QRegularExpression chatIdRe(QStringLiteral("/app/([a-zA-Z0-9_-]{6,})"));
    QSet<QString> seenIds;
    for (const QJsonValue &val : arr)
    {
        if (!val.isObject())
        {
            continue;
        }
        const QJsonObject obj = val.toObject();
        const QString url = obj.value(QStringLiteral("url")).toString().trimmed();
        QString chatId = obj.value(QStringLiteral("chatId")).toString().trimmed();
        if (chatId.isEmpty() && !url.isEmpty())
        {
            const auto match = chatIdRe.match(url);
            if (match.hasMatch())
            {
                chatId = match.captured(1);
            }
        }
        if (url.isEmpty() || chatId.isEmpty() || seenIds.contains(chatId))
        {
            continue;
        }
        seenIds.insert(chatId);
        GeminiCachedChat item;
        item.chatId = chatId;
        item.url = url;
        item.createdAt = obj.value(QStringLiteral("createdAt")).toString().trimmed();
        item.status = obj.value(QStringLiteral("status")).toString().trimmed();
        if (item.status.isEmpty())
        {
            item.status = QStringLiteral("active");
        }
        chats.append(item);
    }

    std::sort(chats.begin(), chats.end(), [](const GeminiCachedChat &a, const GeminiCachedChat &b) {
        const QDateTime dtA = QDateTime::fromString(a.createdAt, Qt::ISODate);
        const QDateTime dtB = QDateTime::fromString(b.createdAt, Qt::ISODate);
        if (dtA.isValid() && dtB.isValid() && dtA != dtB)
        {
            return dtA > dtB;
        }
        return a.createdAt > b.createdAt;
    });
    return chats;
}

bool PaneWorkflow::saveGeminiChatCache(const QList<GeminiCachedChat> &chats)
{
    const QString path = geminiChatCachePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonArray arr;
    for (const auto &c : chats)
    {
        if (c.url.trimmed().isEmpty() || c.chatId.trimmed().isEmpty())
        {
            continue;
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("chatId"), c.chatId.trimmed());
        obj.insert(QStringLiteral("url"), c.url.trimmed());
        obj.insert(QStringLiteral("createdAt"), c.createdAt.trimmed());
        obj.insert(QStringLiteral("status"), c.status.trimmed().isEmpty()
            ? QStringLiteral("active") : c.status.trimmed());
        arr.append(obj);
    }
    QJsonObject root;
    root.insert(QStringLiteral("chats"), arr);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
    {
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return file.commit();
}

void PaneWorkflow::openClearGeminiChatsDialog()
{
    class ClearGeminiChatsDialog final : public QDialog
    {
    public:
        explicit ClearGeminiChatsDialog(bool *busyFlag, QWidget *parent)
            : QDialog(parent)
            , m_busyFlag(busyFlag)
        {
        }
        void reject() override
        {
            if (m_busyFlag && *m_busyFlag)
            {
                return;
            }
            QDialog::reject();
        }
    protected:
        void closeEvent(QCloseEvent *event) override
        {
            if (m_busyFlag && *m_busyFlag)
            {
                event->ignore();
                return;
            }
            QDialog::closeEvent(event);
        }
    private:
        bool *m_busyFlag = nullptr;
    };

    bool deleting = false;
    ClearGeminiChatsDialog dialog(&deleting, this);
    dialog.setObjectName(QStringLiteral("dialogClearGeminiChats"));
    dialog.setWindowTitle(tr("Clear Gemini Chats"));
    dialog.setMinimumSize(780, 440);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto *infoLabel = new QLabel(
        tr("Gemini chats are deleted automatically once a video finishes downloading or fails.\n"
           "Any leftover chats from crashes, forced exits, or failed cleanups appear below with their creation date."),
        &dialog);
    infoLabel->setWordWrap(true);
    layout->addWidget(infoLabel);

    auto *table = new QTableWidget(&dialog);
    table->setObjectName(QStringLiteral("tableGeminiCachedChats"));
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({tr("Creation Date"), tr("Gemini Chat URL"), tr("Status")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(table, 1);

    auto *statusLabel = new QLabel(&dialog);
    statusLabel->setObjectName(QStringLiteral("labelClearGeminiChatsStatus"));
    statusLabel->setWordWrap(true);
    layout->addWidget(statusLabel);

    auto *btnRow = new QHBoxLayout;
    auto *btnDelete = new QPushButton(tr("Delete"), &dialog);
    btnDelete->setObjectName(QStringLiteral("buttonDeleteSelectedGeminiChats"));
    btnDelete->setToolTip(tr("Delete the selected Gemini chat(s) from Gemini and remove them from the cache."));
    auto *btnDeleteAll = new QPushButton(tr("Delete all"), &dialog);
    btnDeleteAll->setObjectName(QStringLiteral("buttonDeleteAllGeminiChats"));
    btnDeleteAll->setToolTip(tr("Delete every cached Gemini chat listed above."));
    auto *btnRefresh = new QPushButton(tr("Refresh"), &dialog);
    btnRefresh->setObjectName(QStringLiteral("buttonRefreshGeminiChats"));
    auto *btnClose = new QPushButton(tr("Close"), &dialog);
    btnClose->setObjectName(QStringLiteral("buttonCloseGeminiChats"));

    btnRow->addWidget(btnDelete);
    btnRow->addWidget(btnDeleteAll);
    btnRow->addWidget(btnRefresh);
    btnRow->addStretch(1);
    btnRow->addWidget(btnClose);
    layout->addLayout(btnRow);

    std::unique_ptr<QCoro::Task<void>> deleteTask;

    const auto updateButtons = [&]() {
        const bool hasRows = table->rowCount() > 0;
        const bool hasSelection = !table->selectionModel()->selectedRows().isEmpty();
        btnDelete->setEnabled(!deleting && hasSelection);
        btnDeleteAll->setEnabled(!deleting && hasRows);
        btnRefresh->setEnabled(!deleting);
        btnClose->setEnabled(!deleting);
    };

    const auto populateTable = [&](const QString &overrideStatus = QString{}) {
        const QList<GeminiCachedChat> chats = loadGeminiChatCache();
        table->setRowCount(chats.size());
        for (int i = 0; i < chats.size(); ++i)
        {
            const auto &chat = chats[i];
            const QDateTime dt = QDateTime::fromString(chat.createdAt, Qt::ISODate);
            const QString dateDisplay = dt.isValid()
                ? dt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                : (chat.createdAt.isEmpty() ? tr("Unknown date") : chat.createdAt);

            auto *dateItem = new QTableWidgetItem(dateDisplay);
            dateItem->setData(Qt::UserRole, chat.url);
            dateItem->setData(Qt::UserRole + 1, chat.chatId);
            auto *urlItem = new QTableWidgetItem(chat.url);
            urlItem->setToolTip(chat.url);
            auto *statusItem = new QTableWidgetItem(chat.status);

            table->setItem(i, 0, dateItem);
            table->setItem(i, 1, urlItem);
            table->setItem(i, 2, statusItem);
        }
        if (!overrideStatus.isEmpty())
        {
            statusLabel->setText(overrideStatus);
        }
        else if (chats.isEmpty())
        {
            statusLabel->setText(tr("No leftover Gemini chats in cache."));
        }
        else
        {
            statusLabel->setText(tr("%1 cached Gemini chat(s). Select row(s) and click Delete, or click Delete all.")
                .arg(chats.size()));
        }
        updateButtons();
        _updateHeaderAndStepBadges();
    };

    const auto runDeletion = [&](const QStringList &urlsToDelete) {
        if (deleting || urlsToDelete.isEmpty())
        {
            return;
        }
        if (m_paneGeneration && m_paneGeneration->isAutoBatchRunning())
        {
            QMessageBox::warning(&dialog, tr("Generation Running"),
                tr("A generation batch is currently running. Wait for it to finish or cancel it before clearing Gemini chats."));
            return;
        }
        AbstractVideoGenerator *generator = m_geminiGeneratorOverride
            ? m_geminiGeneratorOverride
            : AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(QStringLiteral("gemini-browser"));
        if (!generator)
        {
            statusLabel->setText(tr("Gemini video generator backend is not available."));
            return;
        }

        QVariantMap settings;
        if (m_paneGeneration && m_paneGeneration->generationSettings())
        {
            settings = m_paneGeneration->generationSettings()->settingsFor(QStringLiteral("gemini-browser"));
        }
        deleting = true;
        updateButtons();
        statusLabel->setText(tr("Deleting %1 Gemini chat(s) in browser…").arg(urlsToDelete.size()));

        // IMPORTANT: C++20 coroutine lambdas with captures are destroyed at the
        // semicolon after the first co_await, leaving captured values dangling.
        // Use a stateless coroutine lambda taking every needed value by parameter
        // so everything lives inside the heap-allocated coroutine frame.
        static const auto runDeleteCoroutine =
            [](AbstractVideoGenerator *gen,
               QStringList urls,
               QVariantMap cfg,
               QPointer<QDialog> dlg,
               std::function<void(const AbstractVideoGenerator::DeleteConversationsResult &)> onFinished)
            -> QCoro::Task<void> {
                const auto res = co_await gen->deleteConversations(urls, cfg);
                if (!res.deletedUrls.isEmpty())
                {
                    QSet<QString> deletedSet(res.deletedUrls.begin(), res.deletedUrls.end());
                    static const QRegularExpression chatIdRe(QStringLiteral("/app/([a-zA-Z0-9_-]{6,})"));
                    QSet<QString> deletedIds;
                    for (const QString &u : res.deletedUrls)
                    {
                        const auto m = chatIdRe.match(u);
                        if (m.hasMatch())
                        {
                            deletedIds.insert(m.captured(1));
                        }
                    }
                    QList<GeminiCachedChat> remaining;
                    for (const auto &entry : loadGeminiChatCache())
                    {
                        if (!deletedSet.contains(entry.url) && !deletedIds.contains(entry.chatId))
                        {
                            remaining.append(entry);
                        }
                    }
                    saveGeminiChatCache(remaining);
                }
                if (dlg && onFinished)
                {
                    onFinished(res);
                }
            };

        QPointer<QDialog> dlgGuard(&dialog);
        std::function<void(const AbstractVideoGenerator::DeleteConversationsResult &)> onFinished =
            [&deleting, &populateTable](const AbstractVideoGenerator::DeleteConversationsResult &res) {
                deleting = false;
                QString summary;
                if (res.failedUrls.isEmpty() && res.errorMessage.isEmpty())
                {
                    summary = tr("Deleted %1 Gemini chat(s).").arg(res.deletedUrls.size());
                }
                else if (!res.deletedUrls.isEmpty())
                {
                    summary = tr("Deleted %1 chat(s); %2 could not be deleted%3")
                        .arg(res.deletedUrls.size())
                        .arg(res.failedUrls.size())
                        .arg(res.errorMessage.isEmpty() ? QStringLiteral(".")
                                                        : QStringLiteral(": ") + res.errorMessage);
                }
                else
                {
                    summary = res.errorMessage.isEmpty()
                        ? tr("Could not delete the selected Gemini chat(s). Check your Chrome login/profile and try again.")
                        : tr("Could not delete Gemini chat(s): %1").arg(res.errorMessage);
                }
                populateTable(summary);
            };
        deleteTask = std::make_unique<QCoro::Task<void>>(
            runDeleteCoroutine(generator, urlsToDelete, settings, dlgGuard, std::move(onFinished)));
    };

    connect(table, &QTableWidget::itemSelectionChanged, &dialog, updateButtons);
    connect(btnRefresh, &QPushButton::clicked, &dialog, [&]() { populateTable(); });
    connect(btnDelete, &QPushButton::clicked, &dialog, [&]() {
        QStringList selectedUrls;
        const auto selectedRows = table->selectionModel()->selectedRows();
        for (const QModelIndex &idx : selectedRows)
        {
            if (auto *item = table->item(idx.row(), 0))
            {
                const QString url = item->data(Qt::UserRole).toString().trimmed();
                if (!url.isEmpty() && !selectedUrls.contains(url))
                {
                    selectedUrls.append(url);
                }
            }
        }
        runDeletion(selectedUrls);
    });
    connect(btnDeleteAll, &QPushButton::clicked, &dialog, [&]() {
        QStringList allUrls;
        for (int r = 0; r < table->rowCount(); ++r)
        {
            if (auto *item = table->item(r, 0))
            {
                const QString url = item->data(Qt::UserRole).toString().trimmed();
                if (!url.isEmpty() && !allUrls.contains(url))
                {
                    allUrls.append(url);
                }
            }
        }
        runDeletion(allUrls);
    });
    connect(btnClose, &QPushButton::clicked, &dialog, [&]() {
        if (!deleting)
        {
            dialog.accept();
        }
    });

    populateTable();
    dialog.exec();
    _updateHeaderAndStepBadges();
}
