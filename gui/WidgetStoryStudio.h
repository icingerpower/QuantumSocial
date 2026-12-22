#ifndef WIDGETSTORYSTUDIO_H
#define WIDGETSTORYSTUDIO_H

#include "model/storytelling/StoryProductionWorkflow.h"
#include "model/storytelling/StorySchemas.h"

#include <QCoro/QCoroTask>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class AbstractCli;
class QAudioOutput;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QHideEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QMediaPlayer;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QTimer;
class QVideoSink;
class StoryFramePreview;
class StoryVideoSurface;
class ResearchStore;
class TableGenerationSettings;

// Embeddable, Human-in-the-Loop Pradize AI Story Video Studio widget:
// Hosted natively inside PaneGeneration (and also wrapped by DialogStoryGeneration for modal continuation).
//   Tab 1: Visual Catalog Product Selection (search, thumbnails, custom name & price editor),
//          Story Template, Optional Upgrade Overlay & SFX, Google Flow controls, HITL toggle
//   Tab 2 (Gate 1): Script, Blind Story Jury Score, Production Bible & Editable Shot Contracts
//   Tab 3 (Gate 2): Production Bible & Keyframe Visual Previews + Live Upgrade Card Preview
//   Tab 4 (Gates 3 & 4): Compare the previous ending, current start frame and video,
//          One-Click Upgrade-Effect + Sound Live Clip Test,
//          Confirm & Continue / Trim / Reject-with-Style-Note, Assemble Preview, and Final Human Confirmation Gate
class WidgetStoryStudio : public QWidget
{
    Q_OBJECT

public:
    explicit WidgetStoryStudio(const QList<AbstractCli *> &availableClis,
                               TableGenerationSettings *generationSettings,
                               ResearchStore *researchStore,
                               QWidget *parent = nullptr);
    ~WidgetStoryStudio() override;

    void setProjectDir(const QString &projectDir);
    QString projectDir() const { return m_projectDir; }
    void setAvailableClis(const QList<AbstractCli *> &clis);
    void setSelectedPromptCli(const QString &cliName);

    struct ReviewClis
    {
        AbstractCli *storyJury;
        AbstractCli *visualQa;
    };
    static ReviewClis savedReviewClis(const QList<AbstractCli *> &clis, AbstractCli *writer);

    void loadState(const Storytelling::StoryProductionState &state);
    Storytelling::StoryProductionState currentState() const;
    void saveManifestNow();
    void refreshCatalogProducts();
    void stopPlayback();
    void openProductionPatchTab(const QString &existingVideoPath = {});

signals:
    void assembledVideoReady(const QString &videoPath,
                             const Storytelling::StoryProductionState &state,
                             const QString &deliveryPart); // "part1" | "part2" | "full"
    void storyMetadataChanged(const QString &title, const QString &hookText, const QString &primaryImagePath);

protected:
    void hideEvent(QHideEvent *event) override;

private:
    QWidget *_buildBriefTab();
    QWidget *_buildScriptTab();
    bool _showStory(const QString &title, const QString &story, const QString &approveAction = {});
    QWidget *_buildAssetsTab();
    QWidget *_buildProductionTab();

    void _populateProductList(const QString &selectProductId = {});
    void _onProductItemCheckChanged(class QListWidgetItem *item);
    void _previewProductById(const QString &productId);
    void _refreshShotProductCombo();
    void _syncUiFromState();
    void _syncStateFromBriefTab();
    void _syncSelectedShotEditorsToState();
    void _loadSelectedShotIntoEditors(int shotIndex);
    void _refreshShotTables();
    void _refreshShotFilmstrip();
    void _refreshAssetPreviews();
    void _refreshOverlayPreview();
    void _refreshProductionTelemetry();
    void _refreshContinuityInspector(int shotIndex, bool autoPlay = false);
    void _refreshReviewFrames(int shotIndex);
    void _loadClipFeedbackEditor(int shotIndex);
    void _updateBatchFeedbackButton();
    void _setReviewMode(const QString &mode);
    void _loadVideoIntoPlayer(const QString &videoPath,
                              const QString &captionLabel,
                              bool autoPlay = false,
                              const QString &posterImagePath = {});
    void _setBusy(bool busy);
    void _setProgressState(int current, int total, const QString &stageLabel, bool isPausedOrWarning = false);
    void _updateElapsedLabel();
    void _promptImageCliQuotaRecoveryIfPending(std::function<void()> retryAction);
    void _appendLog(const QString &line);

    AbstractCli *_selectedStoryJuryCli() const;
    AbstractCli *_selectedVisualQaCli() const;
    bool _installPlan(const Storytelling::StoryProductionState &state);
    AbstractCli *_selectedPromptCli() const;
    AbstractCli *_selectedImageCli() const;
    QList<Storytelling::FeaturedProduct> _curatedCatalogCandidates() const;

    void _onEditSelectedProduct();
    void _onBrowseLocalProductImage();
    void _updateRunScope();
    void _onRunContinuousPipeline(int targetPartNumber = 0);
    void _onPlanWithAi();
    void _onLoadQuickTemplate();
    void _onGenerateAssets(bool forceRegenerate, int onlyShotIdx = -1);
    void _onRunSingleShot();
    void _onRunProduction(bool part1Only);
    void _onRunPartProduction(int partNumber);
    void _onRunPart2Production();
    void _updateQuickNextPartButton();
    void _onPatchFailedShot();
    void _onHumanConfirmAndContinue();
    void _onHumanRejectWithNote();
    void _onClipFeedbackKeep();
    void _onClipFeedbackQueueTrim();
    void _onClipFeedbackQueueFix();
    void _onClipFeedbackClear();
    void _onApproveAllUnreviewed();
    void _onApplyAllClipFeedback();
    void _onSelectAdjacentClip(int delta);
    void _onTrimSelectedShot();
    void _onResetSelectedShot();
    void _onPreviewUpgradeEffectOnShot();
    void _onAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope scope);
    void _onConfirmAndSaveFinalVideo();
    void _onColdAudienceReview();

    QCoro::Task<void> _taskRunContinuousPipeline(int targetPartNumber, bool replan = false);
    QCoro::Task<void> _taskPlanWithAi(QJsonObject approvedDraft = {});
    QCoro::Task<void> _taskGenerateAssets(bool forceRegenerate, int onlyShotIdx);
    QCoro::Task<void> _taskRunSingleShot(int shotIdx, bool resetExisting);
    QCoro::Task<void> _taskRunProduction(bool part1Only);
    QCoro::Task<void> _taskRunPartProduction(int partNumber);
    QCoro::Task<void> _taskRunPart2Production();
    QCoro::Task<void> _taskPatchFailedShot(int shotIdx, QString fixInstruction,
                                           bool rebuildStartFrame, bool autoReassemble);
    QCoro::Task<void> _taskApplyAllClipFeedback();
    QCoro::Task<void> _taskTrimShot(int shotIdx, double targetSec);
    QCoro::Task<void> _taskPreviewUpgradeEffect(int shotIdx);
    QCoro::Task<void> _taskAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope scope);
    QCoro::Task<void> _taskColdAudienceReview(int part);

    QString m_projectDir;
    QString m_manifestPath;
    QList<AbstractCli *> m_clis;
    TableGenerationSettings *m_generationSettings = nullptr;
    ResearchStore *m_researchStore = nullptr;
    Storytelling::StoryProductionWorkflow *m_workflow = nullptr;
    std::unique_ptr<QCoro::Task<void>> m_activeTask;
    bool m_updatingUi = false;
    bool m_busy = false;
    int m_editingShotRow = -1;
    int m_reviewShotRow = -1;
    Storytelling::StoryProductionWorkflow::AssemblyScope m_activeRunScope
        = Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined;
    QString m_pendingAssembledPath;
    QString m_pendingDeliveryPart = QStringLiteral("full"); // "part1" | "part2" | "full"
    QString m_highlightedProductId;
    QHash<QString, QPixmap> m_productThumbCache;

    QTabWidget *m_tabs = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QLabel *m_labelProgressElapsed = nullptr;
    QTimer *m_progressTimer = nullptr;
    QElapsedTimer m_taskElapsed;
    bool m_progressPausedOrWarn = false;
    QString m_pendingQuotaCliName;
    QString m_pendingQuotaErrorDetail;
    QPlainTextEdit *m_logConsole = nullptr;
    QPushButton *m_btnStop = nullptr;

    // Tab 1: Curated Product Selection (approved Amazon + manual products), Brief, Upgrade Effect & Review Mode
    QLineEdit *m_editProductSearch = nullptr;
    QCheckBox *m_chkAutoPickProducts = nullptr;
    QLabel *m_labelCuratedHint = nullptr;
    QListWidget *m_listProducts = nullptr;
    QPushButton *m_btnEditProduct = nullptr;
    QPushButton *m_btnBrowseImage = nullptr;
    QPushButton *m_btnRefreshCatalog = nullptr;
    QLabel *m_labelProductThumb = nullptr;
    QLabel *m_labelProductInfo = nullptr;
    QComboBox *m_comboTemplate = nullptr;
    QLabel *m_labelTemplateDesc = nullptr;
    QPlainTextEdit *m_editBrief = nullptr;
    QComboBox *m_comboReviewMode = nullptr;
    QCheckBox *m_chkCompetingWriters = nullptr;
    QCheckBox *m_chkAllowInventedProps = nullptr;
    QComboBox *m_comboProtagonistLook = nullptr;
    QPushButton *m_btnPickSeriesStar = nullptr;
    QComboBox *m_comboDeliveryParts = nullptr;
    QCheckBox *m_chkTeaserMode = nullptr;
    QSpinBox *m_spinPart1SplitShot = nullptr;
    QCheckBox *m_chkSubtitles = nullptr;
    QCheckBox *m_chkSpokenDialogue = nullptr;
    QCheckBox *m_chkVoiceOver = nullptr;
    QComboBox *m_comboMusicPreset = nullptr;
    QPushButton *m_btnBrowseMusic = nullptr;
    QComboBox *m_comboUpgradeStyle = nullptr;
    QCheckBox *m_chkShowPrice = nullptr;
    QComboBox *m_comboSfx = nullptr;
    QComboBox *m_comboGenerator = nullptr;
    QComboBox *m_comboFlowModel = nullptr;
    QComboBox *m_comboFlowRes = nullptr;
    QComboBox *m_comboStoryJuryCli = nullptr;
    QComboBox *m_comboVisualQaCli = nullptr;
    QCheckBox *m_chkAllParts = nullptr;
    QPushButton *m_btnReplan = nullptr;
    bool m_stopRequested = false;
    QComboBox *m_comboPromptCli = nullptr;
    QComboBox *m_comboImageCli = nullptr;
    QPushButton *m_btnQuickTemplate = nullptr;
    QPushButton *m_btnPlanAi = nullptr;
    QPushButton *m_btnReadStory = nullptr;
    QPushButton *m_btnReviewDraft = nullptr;
    QPushButton *m_btnRunContinuous = nullptr;

    // Tab 2 (Gate 1): Script & Shot Contracts
    QLabel *m_labelJuryScore = nullptr;
    QLineEdit *m_editHook = nullptr;
    QPlainTextEdit *m_editDescription = nullptr;
    QLineEdit *m_editBibleChar = nullptr;
    QLineEdit *m_editBibleLoc = nullptr;
    QLineEdit *m_editBibleBefore = nullptr;
    QLineEdit *m_editBibleAfter = nullptr;
    QLineEdit *m_editBibleInventedProps = nullptr;
    QLineEdit *m_editBibleCast = nullptr;
    QTableWidget *m_tableShots = nullptr;
    QComboBox *m_comboShotProduct = nullptr;
    QComboBox *m_comboShotMode = nullptr;
    QSpinBox *m_spinShotGenDur = nullptr;
    QDoubleSpinBox *m_spinShotEditDur = nullptr;
    QCheckBox *m_chkShotUpgradeTrigger = nullptr;
    QPlainTextEdit *m_editShotStartPrompt = nullptr;
    QPlainTextEdit *m_editShotEndPrompt = nullptr;
    QPlainTextEdit *m_editShotVideoPrompt = nullptr;
    QLineEdit *m_editShotDialogue = nullptr;
    QLineEdit *m_editShotSubtitle = nullptr;
    QPushButton *m_btnAddShot = nullptr;
    QPushButton *m_btnRemoveShot = nullptr;
    QPushButton *m_btnGoToAssets = nullptr;

    // Tab 3 (Gate 2): Production Bible, Keyframes & Upgrade Card Preview
    QComboBox *m_comboAssetShot = nullptr;
    QLabel *m_labelCharPreview = nullptr;
    QLabel *m_labelStartFramePreview = nullptr;
    QLabel *m_labelEndFramePreview = nullptr;
    QLabel *m_labelOverlayPreview = nullptr;
    QJsonObject m_overlayPreviewInputs;
    QPushButton *m_btnGenAllAssets = nullptr;
    QPushButton *m_btnRegenSelectedAsset = nullptr;
    QPushButton *m_btnRefreshOverlay = nullptr;
    QPushButton *m_btnConfirmAssets = nullptr;

    // Tab 4: Simple Review, Single-Pass Feedback & Save (Advanced / Dev controls tucked inside collapsible drawer)
    QLabel *m_labelProdTelemetry = nullptr;
    QComboBox *m_comboFilmstripPartFilter = nullptr;
    QPushButton *m_btnWatchAssembledPreview = nullptr;
    QPushButton *m_btnToggleAdvanced = nullptr;
    QWidget *m_advancedProdDrawer = nullptr;
    QComboBox *m_comboProdReviewMode = nullptr;
    QListWidget *m_listShotFilmstrip = nullptr;
    QTableWidget *m_tableProdShots = nullptr;
    StoryFramePreview *m_prevClipFrame = nullptr;
    QLabel *m_labelPrevClipCaption = nullptr;
    StoryFramePreview *m_currentStartFrame = nullptr;
    QLabel *m_labelCurrentStartCaption = nullptr;
    QLabel *m_labelRefBibleMini = nullptr;
    QLabel *m_labelRefProdMini = nullptr;
    QLabel *m_labelPlayerCaption = nullptr;
    StoryVideoSurface *m_videoSurface = nullptr;
    QVideoSink *m_videoSink = nullptr;
    QAudioOutput *m_audioOutput = nullptr;
    QMediaPlayer *m_mediaPlayer = nullptr;
    QPushButton *m_btnPlayPause = nullptr;
    QCheckBox *m_chkLoopPlayer = nullptr;
    QPushButton *m_btnMutePlayer = nullptr;
    QSlider *m_sliderPlayer = nullptr;
    QLabel *m_labelPlayerTime = nullptr;
    QPushButton *m_btnOpenExternal = nullptr;
    QString m_loadedVideoPath;
    bool m_scrubbingSlider = false;
    bool m_pendingAutoPlay = false;
    qint64 m_lastFilmstripRowChangedMs = 0;
    int m_lastFilmstripRowChangedIdx = -1;

    // Inline Upgrade-Effect live tester inside Tab 4
    QComboBox *m_comboLiveUpgradeStyle = nullptr;
    QCheckBox *m_chkLiveShowPrice = nullptr;
    QDoubleSpinBox *m_spinLiveTriggerSec = nullptr;
    QDoubleSpinBox *m_spinLiveDurationSec = nullptr;
    QComboBox *m_comboLiveSfx = nullptr;
    QPushButton *m_btnTestUpgradeOnClip = nullptr;

    // Batch Per-Clip Feedback Queue inside Tab 4 (review all clips in one pass, then apply together)
    QLabel *m_labelFeedbackClipTitle = nullptr;
    QLabel *m_labelFeedbackClipIssue = nullptr;
    QPushButton *m_btnPrevClip = nullptr;
    QPushButton *m_btnNextClip = nullptr;
    QPushButton *m_btnClipKeep = nullptr;
    QDoubleSpinBox *m_spinClipTrimSec = nullptr;
    QPushButton *m_btnClipQueueTrim = nullptr;
    QPushButton *m_btnClipQueueFix = nullptr;
    QPushButton *m_btnClipClearFeedback = nullptr;
    QLineEdit *m_editClipFeedback = nullptr;
    QComboBox *m_comboClipReplacement = nullptr;
    QSpinBox *m_spinClipGenDur = nullptr;
    QCheckBox *m_chkClipRebuildKf = nullptr;
    QCheckBox *m_chkClipRechainNext = nullptr;
    QPushButton *m_btnApproveAllUnreviewed = nullptr;
    QPushButton *m_btnApplyAllFeedback = nullptr;
    QPushButton *m_btnQuickPart2 = nullptr;

    // Human-in-the-loop Gate 3, Surgical Patch & 2-Step Part 1/Part 2 buttons
    QPushButton *m_btnRunSelectedShot = nullptr;
    QPushButton *m_btnRunPart1 = nullptr;
    QPushButton *m_btnRunPart2 = nullptr;
    QPushButton *m_btnRunPart3 = nullptr;
    QPushButton *m_btnRunAllShots = nullptr;
    QPushButton *m_btnPatchShot = nullptr;
    QPushButton *m_btnHumanConfirmContinue = nullptr;
    QPushButton *m_btnHumanRejectNote = nullptr;
    QPushButton *m_btnTrimShot = nullptr;
    QPushButton *m_btnResetShot = nullptr;
    QPushButton *m_btnAssemblePart1 = nullptr;
    QPushButton *m_btnAssemblePart2 = nullptr;
    QPushButton *m_btnAssemblePart3 = nullptr;
    QPushButton *m_btnAssembleFull = nullptr;
    QPushButton *m_btnConfirmFinalSave = nullptr;
    QPushButton *m_btnColdReview = nullptr;
    QPlainTextEdit *m_textColdReview = nullptr;
};

#endif // WIDGETSTORYSTUDIO_H
