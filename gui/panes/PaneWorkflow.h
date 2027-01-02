#ifndef PANEWORKFLOW_H
#define PANEWORKFLOW_H

#include "PanePublishing.h"

#include <QCoro/QCoroTask>
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QWidget>

#include <memory>

class AbstractCli;
class AbstractVideoGenerator;
class FavoriteHooks;
class PaneGeneration;
class PaneResearch;
class PreferredHashtags;
class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class ResearchStore;
class TableAccounts;
class TableVideos;
class WidgetCreativeReview;

class PaneWorkflow : public QWidget
{
    Q_OBJECT

public:
    explicit PaneWorkflow(TableAccounts *accounts,
                          ResearchStore *researchStore,
                          PaneResearch *paneResearch,
                          PaneGeneration *paneGeneration,
                          PanePublishing *panePublishing,
                          TableVideos *videos,
                          const QList<AbstractCli *> &availableClis,
                          FavoriteHooks *favoriteHooks = nullptr,
                          QWidget *parent = nullptr,
                          PreferredHashtags *hashtags = nullptr);
    ~PaneWorkflow() override;

    void setAvailableClis(const QList<AbstractCli *> &clis);

    struct GeminiCachedChat
    {
        QString chatId;
        QString url;
        QString createdAt;
        QString status;
    };

    static QString geminiChatCachePath();
    static QList<GeminiCachedChat> loadGeminiChatCache();
    static bool saveGeminiChatCache(const QList<GeminiCachedChat> &chats);

    int currentStep() const;
    void setCurrentStep(int stepIndex);

    void setUploadUrlOverride(const QString &url) { m_uploadUrlOverride = url; }
    void setScoutSpyUrlOverride(const QString &url) { m_scoutSpyUrlOverride = url; }
    void setGeminiVideoGeneratorOverride(AbstractVideoGenerator *generator)
    {
        m_geminiGeneratorOverride = generator;
    }
    bool deleteCreativeByShortCode(const QString &shortCode, bool askConfirmation = true);
    bool regenerateVideoByShortCode(const QString &shortCode, QString *outError = nullptr);
    bool needsStatsSyncBeforeGeneration() const;
    bool isGenerationDaemonActive() const { return m_genDaemonActive; }
    bool isGenerationDaemonContinuousLoop() const { return m_genDaemonContinuousLoop; }
    QDateTime nextGenerationCycleUtc() const { return m_genDaemonNextCycleUtc; }
    QString generationDaemonStatePath() const;
    bool restoreGenerationDaemon();
    void scheduleStartupStatisticsCheck(int delayMs = 1200);
    bool runPeriodicOrStartupStatsCheckIfDue(qint64 maxAgeSeconds = 12 * 3600);

signals:
    void openResearchTabRequested();
    void openAccountsTabRequested();

public slots:
    void refreshAll();
    void refreshStep1Products();
    void refreshStep2Candidates(bool preserveExistingSelection = false);
    void refreshStep3AccountsAndPreview();
    void runAiSelectInStep2();
    void syncAccountStatisticsNow();
    void openClearGeminiChatsDialog();
    void openAiScoutSettingsDialog();
    void openStrategyArchiveDialog();
    void scoutAiInspirationsNow();
    void startStep1Generation();
    void startStep1ContinuousLoopGeneration();
    void addSelectedStep2ToPublishQueue();
    void startStep3PublishJob();
    void stopGenerationWorkflow();
    void stopPublicationWorkflow();

private:
    QWidget *_buildStep1Page();
    QWidget *_buildStep2Page();
    QWidget *_buildStep3Page();

    QString _selectedAccountId() const;
    void _syncResearchAccountSelection();
    void _populatePolicyFallbackCliCombo(const QString &previousSelection = {});
    QStringList _checkedStep1ProductIds() const;
    void _updateStep1SummaryAndButtons();
    void _updateStep1ProductPreview();
    void _editSelectedStep1Product();
    void _openSelectedStep2Story();
    void _updateLimitBanner();
    void _saveStep1Settings() const;
    void _startStep1GenerationInternal(bool continuousLoop);
    void _evolveStrategiesAfterPassAndLog();
    void _launchStep1AutoBatchNow();
    void _saveGenerationDaemonState() const;
    void _armGenerationDaemonTimer();
    void _onGenerationDaemonTimerTick();
    void _armContinuousStatsTimer();
    void _onContinuousStatsTimerTick();
    QCoro::Task<void> _syncStatsCoroutine(bool startGenerationAfter, bool allowInteractiveLogin = true);
    void _syncAiPickerControlsFromProfile();
    void _persistAiPickerControlsToProfile();
    bool _needsAiScoutBeforeBatch() const;
    QCoro::Task<void> _runAiScoutCoroutine(bool startGenerationAfter);

    PanePublishing::PublishJobConfig _currentPublishConfig() const;
    void _saveStep3Settings() const;
    void _refreshStep3QueueTable();
    void _updateStep3Buttons();
    void _scheduleHeaderBadgesRefresh();
    void _updateHeaderAndStepBadges();
    QCoro::Task<void> _runAiSelectCoroutine();

    TableAccounts *m_accounts = nullptr;
    ResearchStore *m_store = nullptr;
    PaneResearch *m_paneResearch = nullptr;
    PaneGeneration *m_paneGeneration = nullptr;
    PanePublishing *m_panePublishing = nullptr;
    TableVideos *m_videos = nullptr;
    FavoriteHooks *m_favoriteHooks = nullptr;
    PreferredHashtags *m_hashtags = nullptr;
    QList<AbstractCli *> m_clis;

    // Top persistent header & stepper
    QComboBox *m_accountCombo = nullptr;
    QLabel *m_headerSummaryLabel = nullptr;
    QPushButton *m_btnStopGenerationTop = nullptr;
    QPushButton *m_btnStopPublicationTop = nullptr;
    QPushButton *m_btnSyncStats = nullptr;
    QPushButton *m_btnClearGeminiChats = nullptr;
    QPushButton *m_btnStep1 = nullptr;
    QPushButton *m_btnStep2 = nullptr;
    QPushButton *m_btnStep3 = nullptr;
    QStackedWidget *m_stepStack = nullptr;

    // Step 1: Pick Products & Generate
    QLineEdit *m_prodSearchEdit = nullptr;
    QCheckBox *m_chkOnlySelectedProducts = nullptr;
    QPushButton *m_btnCheckAllProducts = nullptr;
    QPushButton *m_btnClearProducts = nullptr;
    QLabel *m_selectedProductsLabel = nullptr;
    QListWidget *m_productList = nullptr;
    QLabel *m_prodPreviewImg = nullptr;
    QLabel *m_prodPreviewCaption = nullptr;
    QPushButton *m_btnEditStep1Product = nullptr;
    QLabel *m_inspirationsInfoLabel = nullptr;
    QSpinBox *m_spinGenPerProduct = nullptr;
    QComboBox *m_comboProductSource = nullptr;
    QSpinBox *m_spinMcpProductCount = nullptr;
    QCheckBox *m_chkRepeatGeneration = nullptr;
    QSpinBox *m_spinRepeatHours = nullptr;
    QSpinBox *m_spinMaxPerWindow = nullptr;
    QComboBox *m_comboPromptCli = nullptr;
    QComboBox *m_comboImageCli = nullptr;
    QCheckBox *m_chkFormatVideo = nullptr;
    QComboBox *m_comboVideoGen = nullptr;
    QComboBox *m_comboPolicyFallbackCli = nullptr;
    QSpinBox *m_spinPolicyFallbackAfter = nullptr;
    QCheckBox *m_chkFormatCarousel = nullptr;
    QCheckBox *m_chkCarouselOverlay = nullptr;
    QCheckBox *m_chkFormatImage = nullptr;
    QCheckBox *m_chkFormatStoryVideo = nullptr;
    QWidget *m_storyOptionsRow = nullptr;
    QComboBox *m_comboStoryTemplate = nullptr;
    QComboBox *m_comboStoryUpgradePolicy = nullptr;
    QCheckBox *m_chkStoryShowPrice = nullptr;
    QCheckBox *m_chkStoryTeaserMode = nullptr;
    QCheckBox *m_chkAutoSyncStats = nullptr;
    QCheckBox *m_chkAutoArchiveStrategies = nullptr;
    QCheckBox *m_chkNewStrategiesOnly = nullptr;
    QPushButton *m_btnManageStrategies = nullptr;
    QCheckBox *m_chkAiPicker = nullptr;
    QComboBox *m_comboAiShareMode = nullptr;
    QSlider *m_sliderAiShare = nullptr;
    QSpinBox *m_spinAiSharePct = nullptr;
    QPushButton *m_btnAiScoutSettings = nullptr;
    QPushButton *m_btnAiScoutNow = nullptr;
    QComboBox *m_comboAspectFormat = nullptr;
    QFrame *m_limitBanner = nullptr;
    QLabel *m_limitBannerLabel = nullptr;
    QPushButton *m_btnPauseAndPublish = nullptr;
    QPushButton *m_btnStopAndPublish = nullptr;
    QPushButton *m_btnResumeBatch = nullptr;
    QWidget *m_genProgressBox = nullptr;
    QLabel *m_genStatusLabel = nullptr;
    QProgressBar *m_genProgressBar = nullptr;
    QPushButton *m_btnCancelGen = nullptr;
    QPlainTextEdit *m_genLogConsole = nullptr;
    QPushButton *m_btnSkipToStep2 = nullptr;
    QPushButton *m_btnGenerateAndNext = nullptr;
    QPushButton *m_btnGenerateLoop = nullptr;
    QSet<QString> m_checkedProductIds;
    bool m_triggeredBatchFromWorkflow = false;
    bool m_genDaemonActive = false;
    bool m_genDaemonContinuousLoop = true;
    bool m_genDaemonNeedsPassRefresh = false;
    int m_genDaemonIntervalHours = 6;
    int m_genDaemonMaxPerWindow = 6;
    int m_genDaemonCyclesCompleted = 0;
    int m_genDaemonProductOffset = 0;
    int m_genDaemonNextProdIdx = 0;
    int m_genDaemonNextSlotIdx = 0;
    int m_genDaemonPassTotal = 0;
    int m_genDaemonPassGenerated = 0;
    int m_genDaemonPassesCompleted = 0;
    QDateTime m_genDaemonNextCycleUtc;
    QJsonObject m_genDaemonBatchSpec;
    QJsonObject _buildUnrolledDaemonSpec(const QStringList &chosenIds) const;
    QTimer *m_genDaemonTimer = nullptr;
    QTimer *m_continuousStatsTimer = nullptr;
    QTimer *m_headerBadgesTimer = nullptr;
    QTimer *m_prodSearchDebounceTimer = nullptr;
    QHash<QString, QPixmap> m_productThumbCache;
    bool m_syncingStats = false;
    bool m_statsSyncCancelled = false;
    std::shared_ptr<bool> m_statsSyncCancelToken;
    std::unique_ptr<QCoro::Task<void>> m_statsSyncTask;
    bool m_scoutingAi = false;
    std::shared_ptr<bool> m_aiScoutCancelToken;
    std::unique_ptr<QCoro::Task<void>> m_aiScoutTask;
    QString m_scoutSpyUrlOverride;

    // Step 2: Review Generated Content
    QSpinBox *m_spinMaxDaysOld = nullptr;
    QSpinBox *m_spinTargetPosts = nullptr;
    QComboBox *m_comboPlannerCli = nullptr;
    QPushButton *m_btnAiSelect = nullptr;
    QPushButton *m_btnRefreshCandidates = nullptr;
    QLabel *m_step2RegenStatusLabel = nullptr;
    WidgetCreativeReview *m_reviewWidget = nullptr;
    QPushButton *m_btnBackToStep1 = nullptr;
    QPushButton *m_btnOpenStoryContinuation = nullptr;
    QPushButton *m_btnAddSelectedToQueue = nullptr;
    QPushButton *m_btnContinueToStep3 = nullptr;
    bool m_step2Initialized = false;
    bool m_aiPlanningInProgress = false;
    std::shared_ptr<bool> m_aiPlanCancelFlag;
    std::unique_ptr<QCoro::Task<void>> m_aiPlanTask;

    // Step 3: Start Auto-Publish Jobs
    QListWidget *m_publishAccountsList = nullptr;
    QPushButton *m_btnReconnectBrowser = nullptr;
    QSpinBox *m_spinPostsPerDay = nullptr;
    QRadioButton *m_radioDaytime12h = nullptr;
    QRadioButton *m_radioEven24h = nullptr;
    QRadioButton *m_radioFixedInterval = nullptr;
    QSpinBox *m_spinFixedMinutes = nullptr;
    QCheckBox *m_chkSuggestedSound = nullptr;
    QCheckBox *m_chkDryRun = nullptr;
    QPushButton *m_btnStartPublish = nullptr;
    QPushButton *m_btnResumePublish = nullptr;
    QPushButton *m_btnPublishNextNow = nullptr;
    QPushButton *m_btnStopPublish = nullptr;
    QLabel *m_publishStatusLabel = nullptr;
    QTableWidget *m_publishQueueTable = nullptr;
    QPlainTextEdit *m_publishLogConsole = nullptr;
    QPushButton *m_btnBackToStep2 = nullptr;

    QString m_uploadUrlOverride;
    AbstractVideoGenerator *m_geminiGeneratorOverride = nullptr;
    bool m_showingCompletedPublishQueue = false;
    bool m_updatingUi = false;
};

#endif // PANEWORKFLOW_H
