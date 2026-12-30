#ifndef WIDGETWORLD3DSTUDIO_H
#define WIDGETWORLD3DSTUDIO_H

#include "model/world3d/World3dProductionWorkflow.h"
#include "model/world3d/World3dSchemas.h"

#include <QCoro/QCoroTask>
#include <QList>
#include <QMap>
#include <QString>
#include <QWidget>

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
class QSpinBox;
class QStackedWidget;
class QTabWidget;
class QTableWidget;
class QTimer;
class QVideoWidget;
class ResearchStore;
class TableGenerationSettings;
namespace StoryTemplates { class VideoStoryTemplateStore; }

// Embeddable 5-tab studio workspace for Generation Method 4 ("world_3d"):
//   Tab 1: Setup & Inputs (Idea, 6 Social Needs + tooltips, 8 Narrative Mechanisms + tooltips,
//          Target Duration >=5m, clip proportions, Style, 3D-only, Fashion Upgrade + Pradize
//          product picker, all CLIs with Astra High / Gemini Neon XHigh defaults, Video Generator
//          multi-checkboxes, Image/Video/Total-tweak retry limits)
//   Tab 2: Script & Scene Breakdown (Steps 1-5 output, locked Kokoro character voices, proportions
//          meter, editable scene table + AI Scene Insertion)
//   Tab 3: 3D World & Snapshots (3D Start/End vs Styled Start/End frame comparison)
//   Tab 4: Filmstrip, QA, Learning Journal & Final Save (orange queued-fix highlights, video player,
//          human clip fix / trim / insert / re-assemble / save a version for manual publishing)
//   Tab 5: Publishing (per-opening videos, captions and publishing preferences)
class WidgetWorld3dStudio : public QWidget
{
    Q_OBJECT

public:
    explicit WidgetWorld3dStudio(const QList<AbstractCli *> &availableClis,
                                 TableGenerationSettings *generationSettings,
                                 ResearchStore *researchStore,
                                 const QString &workingDirPath,
                                 QWidget *parent = nullptr,
                                 StoryTemplates::VideoStoryTemplateStore *storyTemplateStore = nullptr);
    ~WidgetWorld3dStudio() override;

    void setProjectDir(const QString &projectDir);
    QString projectDir() const { return m_projectDir; }
    void setStoryTemplateStore(StoryTemplates::VideoStoryTemplateStore *store);
    bool applyStoryTemplateById(const QString &templateId);
    void setAvailableClis(const QList<AbstractCli *> &clis);
    void setSelectedPromptCli(const QString &cliName);
    void refreshCatalogProducts();
    void stopPlayback();
    void openFilmstripTab();
    void showPublishingContent(QWidget *page);

    World3d::World3dProductionState currentState() const;
    void saveManifestNow();

    // Helper for choosing smart CLI defaults (e.g. Astra High for Script, Gemini Neon XHigh for Scenes)
    static QString pickDefaultCliName(const QList<AbstractCli *> &clis,
                                      const QString &roleKey,
                                      const QString &savedName = {});

signals:
    void reviewControlsChanged();
    void publishingTabOpened();
    void assembledVideoReady(const QString &videoPath,
                             const World3d::World3dProductionState &state,
                             const QString &deliveryPart); // "part1" | "part2" | ... | "full"
    void metadataChanged(const QString &title, const QString &hookText);

protected:
    void hideEvent(QHideEvent *event) override;

private:
    QWidget *_buildSetupTab();
    QWidget *_buildScriptScenesTab();
    QWidget *_buildSnapshotsTab();
    QWidget *_buildFilmstripTab();

    void _populateCliCombos();
    void _populateStoryTemplates();
    void _onStoryTemplateSelected(int comboIdx);
    void _updateTargetDurationWidgetBounds();
    void _populateVideoGeneratorCheckboxes();
    void _populatePradizeProducts();
    void _syncUiFromState();
    void _syncConfigFromUi();
    void _updatePsychologyTooltips();
    void _updateProportionBadge();
    void _updateThreeDOnlyState();
    void _updateBeginAndPartControls();
    void _updateSaveFinalLabel();
    int _pending3dReviewPart() const;
    void _update3dReviewMode();
    void _setSetupTabReadOnly(bool readOnly, int pendingPart = 0);
    void _open3dReview();
    void _openStoryLab();
    void _openFinishedPreview();
    void _updateFinishedPreview();
    int _nextUnfinishedPart() const;
    int _selectedTargetPartNumber() const;
    int _selectedGenerationPart();
    void _refreshCharactersAndScenesTables();
    void _refreshSnapshotsInspector(int sceneIndex);
    void _refreshFilmstrip();
    void _refreshLearningJournalView();
    void _loadVideoIntoPlayer(const QString &videoPath, const QString &labelText);
    void _setBusy(bool busy);
    void _appendLog(const QString &line);

    AbstractCli *_cliFromCombo(QComboBox *combo) const;
    AbstractCli *_optionalCliFromCombo(QComboBox *combo) const;
    World3d::World3dProductionWorkflow::RunContext _buildRunContext();

    void _onRunFullPipeline();
    void _onRunStep1To2();
    void _onRunStep3To5();
    void _onRunStep6();
    void _onRunStep7To9();
    void _onStopClicked();
    void _onInsertSceneWithAi(bool afterSelected);
    void _onRegenerateSelectedScene();
    void _onQueueFixSelectedScene();
    void _onApproveSelectedScene();
    void _onTrimSelectedScene();
    void _onDeleteSelectedScene();
    void _onAssemblePreview();
    void _onPreviewApprovedSoFar();
    void _onSaveFinalCreative();

    QCoro::Task<void> _taskRunFullPipeline(int targetPartNumber);
    QCoro::Task<void> _taskRunStep1To2();
    QCoro::Task<void> _taskRunStep3To5();
    QCoro::Task<void> _taskRunStep6(int onlySceneIdx, int targetPartNumber);
    QCoro::Task<void> _taskRunStep7To9(int onlySceneIdx, int targetPartNumber);
    QCoro::Task<void> _taskGenerateExtraBegins(int count);
    QCoro::Task<void> _taskExportApprovedOpenings(QString directory);
    void _updateOpeningReviewControls();
    QCoro::Task<void> _taskInsertScene(int insertAt, QString requestText);
    QCoro::Task<void> _taskRegenerateScene(int sceneIdx, QString feedback, int tier);
    QCoro::Task<void> _taskTrimScene(int sceneIdx, double targetSec);
    QCoro::Task<void> _taskAssemble(bool force3dOnly, int targetPartNumber);
    QCoro::Task<void> _taskPreviewApprovedSoFar(int targetPartNumber);

    QString m_projectDir;
    QString m_workingDirPath;
    QList<AbstractCli *> m_clis;
    TableGenerationSettings *m_generationSettings = nullptr;
    ResearchStore *m_researchStore = nullptr;
    StoryTemplates::VideoStoryTemplateStore *m_storyTemplateStore = nullptr;
    World3d::World3dProductionWorkflow *m_workflow = nullptr;
    std::unique_ptr<QCoro::Task<void>> m_activeTask;
    std::unique_ptr<QCoro::Task<void>> m_previewTask;
    bool m_updatingUi = false;
    bool m_busy = false;
    bool m_realisticThreeDOnlyPref = false;
    bool m_in3dReviewMode = false;

    // Header & status
    QLabel *m_labelStage = nullptr;
    QLabel *m_labelRendererStatus = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QPushButton *m_btnWriteStoryOnly = nullptr;
    QPushButton *m_btnStoryLab = nullptr;
    QPushButton *m_btnPreviewFinished = nullptr;
    QTimer *m_finishedPulse = nullptr;
    int m_finishedPart = 0;
    QPushButton *m_btnRunAll = nullptr;
    QPushButton *m_btnStop = nullptr;
    QTabWidget *m_tabs = nullptr;
    QStackedWidget *m_publishingTab = nullptr;
    QPlainTextEdit *m_logConsole = nullptr;

    // Tab 1: Setup & Inputs
    QLabel *m_labelSetupReadOnlyBanner = nullptr;
    QComboBox *m_comboStoryTemplate = nullptr;
    QLabel *m_labelStoryTemplateSummary = nullptr;
    QPlainTextEdit *m_editIdea = nullptr;
    QPlainTextEdit *m_editOpeningIdea = nullptr;
    QComboBox *m_comboSocialNeed = nullptr;
    QLabel *m_labelSocialNeedHint = nullptr;
    QComboBox *m_comboMechanism = nullptr;
    QLabel *m_labelMechanismHint = nullptr;
    QDoubleSpinBox *m_spinTargetMinutes = nullptr;
    QSpinBox *m_spinTotalParts = nullptr;
    QSpinBox *m_spinNumberOfBegins = nullptr;
    QSpinBox *m_spinMinSecBegin = nullptr;
    QCheckBox *m_chkFlashForwardBegins = nullptr;
    QSpinBox *m_spinIntenseVersions = nullptr;
    QSpinBox *m_spinDialoguePct = nullptr;
    QSpinBox *m_spinSilentEmotionPct = nullptr;
    QSpinBox *m_spinEnvProductPct = nullptr;
    QSpinBox *m_spinOtherActionPct = nullptr;
    QLabel *m_labelProportionSum = nullptr;

    QComboBox *m_comboStyle = nullptr;
    QLabel *m_labelStyleHint = nullptr;
    QCheckBox *m_chkReviewStage = nullptr;
    QCheckBox *m_chkHumanValidate = nullptr;
    QStackedWidget *m_filmstripPages = nullptr;
    QLabel *m_labelReviewPart = nullptr;
    QPushButton *m_btnOpen3dReview = nullptr;
    QCheckBox *m_chkThreeDOnly = nullptr;
    QCheckBox *m_chkUseNativeFlowAudio = nullptr;
    QCheckBox *m_chkAddSubtitles = nullptr;
    QCheckBox *m_chkFashionUpgrade = nullptr;
    QCheckBox *m_chkShowPradizePrice = nullptr;
    QListWidget *m_listPradizeProducts = nullptr;

    QComboBox *m_comboScriptCli = nullptr;
    QComboBox *m_comboSceneCli = nullptr;
    QComboBox *m_comboReviewCli = nullptr;
    QComboBox *m_comboThreeDCli = nullptr;
    QComboBox *m_comboImageCli = nullptr;
    QComboBox *m_comboQaCli = nullptr;
    QComboBox *m_comboPolicyFallbackCli = nullptr;

    QWidget *m_videoGeneratorsContainer = nullptr;
    QMap<QString, QCheckBox *> m_videoGenChecks;
    QComboBox *m_comboFaceExprGenerator = nullptr;

    QSpinBox *m_spinImageRetries = nullptr;
    QSpinBox *m_spinVideoRetries = nullptr;
    QSpinBox *m_spinPolicyFallbackAfter = nullptr;
    QSpinBox *m_spinExtraWarningTakes = nullptr;
    QSpinBox *m_spinTotalTweaks = nullptr;

    // Tab 2: Script & Scenes
    QPlainTextEdit *m_editScript = nullptr;
    QLabel *m_labelScriptReviews = nullptr;
    QTableWidget *m_tableCharacters = nullptr;
    QLabel *m_labelActualProportions = nullptr;
    QTableWidget *m_tableScenes = nullptr;
    QPushButton *m_btnRunStep1To2 = nullptr;
    QPushButton *m_btnRunStep3To5 = nullptr;
    QPushButton *m_btnRunStep6 = nullptr;
    QPushButton *m_btnInsertSceneTab2 = nullptr;

    // Tab 3: 3D World & Snapshots
    QListWidget *m_listSnapshotScenes = nullptr;
    QLabel *m_lblImg3dStart = nullptr;
    QLabel *m_lblImg3dEnd = nullptr;
    QLabel *m_lblImgStyledStart = nullptr;
    QLabel *m_lblImgStyledEnd = nullptr;
    QLabel *m_lblSnapshotMeta = nullptr;
    QPushButton *m_btnRerender3dScene = nullptr;
    QPushButton *m_btnRunStep7To9 = nullptr;

    // Tab 4: Filmstrip, QA, Journal & Final Save
    QListWidget *m_listFilmstrip = nullptr;
    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_audioOutput = nullptr;
    QVideoWidget *m_videoWidget = nullptr;
    QLabel *m_labelPlayerCaption = nullptr;
    QLineEdit *m_editHumanFeedback = nullptr;
    QComboBox *m_comboFixTier = nullptr;
    QDoubleSpinBox *m_spinTrimSec = nullptr;
    QLabel *m_labelTweaksCounter = nullptr;
    QLabel *m_labelApprovedDuration = nullptr;
    QComboBox *m_comboActivePart = nullptr;
    QComboBox *m_comboSelectedBegin = nullptr;
    QPushButton *m_btnPreviewBegin = nullptr;
    QPushButton *m_btnGenerateExtraBegins = nullptr;
    QPushButton *m_btnApproveOpening = nullptr;
    QPushButton *m_btnRejectOpening = nullptr;
    QPushButton *m_btnExportOpenings = nullptr;
    QPushButton *m_btnPreviewApprovedSoFar = nullptr;
    QPlainTextEdit *m_editJournalView = nullptr;
    QPushButton *m_btnSaveFinal = nullptr;
};

#endif // WIDGETWORLD3DSTUDIO_H
