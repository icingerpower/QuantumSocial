#ifndef PANEGENERATION_H
#define PANEGENERATION_H

#include <QCoro/QCoroTask>

#include <memory>
#include <string>
#include <unordered_map>

#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QPair>
#include <QPushButton>
#include <QUuid>
#include <QWidget>

#include "ProgressDialog.h"

#include "model/properties/PropertySampler.h"

#include "../DialogGenerationOptions.h"
#include "../generation/GenerationPaneHost.h"
#include "model/videogen/VideoGenerationWorkflow.h"
#include "model/videos/TableVideos.h"

QT_BEGIN_NAMESPACE
namespace Ui { class PaneGeneration; }
QT_END_NAMESPACE

class AbstractGenerationMethod;
class AbstractGenerationMethodUi;
class QCheckBox;
class QComboBox;
class QDialog;
class QHBoxLayout;
class QLabel;
class QMediaPlayer;
class QPushButton;
class QStackedWidget;
class QTreeWidgetItem;
class QVideoWidget;

namespace Storytelling { class StoryProductionWorkflow; }
namespace StoryTemplates { class VideoStoryTemplateStore; }

class AbstractCli;
class QDataWidgetMapper;
class QFileSystemModel;
class QModelIndex;
class QStandardItemModel;
class TreeProperties;
class TableGenerationSettings;
class TableProjects;
class ProjectsFilterProxyModel;
class PreferredHashtags;
class PromptLessons;
class FavoriteHooks;
class FavoriteVideoPrompts;
class CreatorSearchKeywords;
class ResearchStore;
class SavedPrompts;
class VideoGenerationWorkflow;
class VideoGeneratorRouter;
class VideoPlanProxy;

// Left: the project list (add through DialogNewProject, remove deletes the
// project folder after confirmation). Right: the Source page shows the
// selected project's keyword/hook (edited in place through a
// QDataWidgetMapper) and its source image; the Generation page hosts the
// property tree, the per-project Generations tree (one row per past
// generation — expand for its A/B properties, select for its hook/
// description and an in-app preview), and the Generate flow:
// DialogGenerationOptions (image handling + image CLI), then the pane's CLI
// combo suggests prompts/hooks (DialogGenerationPlan / DialogHooks).
// m_planProxy is ready to be set on a view and bound to a video with
// setVideo().
//
// On disk, each generation gets its own folder
// (projects/generations/<003-slug>/<shortCode>/): its top level holds only the
// video/images and hook-description.txt (what matters to publish); an
// inner subfolder named with the project ID holds the rest (source-image variant, prompts,
// suggestions/hooks JSON, rejected takes, extracted frames).
class PaneGeneration : public QWidget, public GenerationPaneHost
{
    Q_OBJECT

public:
    explicit PaneGeneration(TreeProperties *properties, TreeProperties *archive,
                            TableVideos *videos,
                            TableGenerationSettings *generationSettings,
                            PreferredHashtags *hashtags,
                            PromptLessons *promptLessons,
                            FavoriteHooks *favoriteHooks,
                            FavoriteVideoPrompts *favoriteVideoPrompts,
                            SavedPrompts *savedPrompts,
                            QWidget *parent = nullptr,
                            CreatorSearchKeywords *creatorSearchKeywords = nullptr,
                            ResearchStore *researchStore = nullptr);
    ~PaneGeneration() override;

    // Rebuilds creation buttons, optional embedded studio pages, and dynamic
    // method toolbars from AbstractGenerationMethodUi::orderedMethods().
    void rebuildGenerationMethodUi();

    // Fills the prompt-suggestion CLI combo (top of the Generation page).
    // The image-step CLI is chosen separately in DialogGenerationOptions.
    void setAvailableClis(const QList<AbstractCli *> &clis);
    void setSelectedPromptCli(const QString &cliName);

    TableProjects *projectsModel() const override { return m_projects; }
    TableGenerationSettings *generationSettings() const { return m_generationSettings; }
    ResearchStore *researchStore() const { return m_researchStore; }
    void setResearchStore(ResearchStore *store) { m_researchStore = store; }
    void setStoryTemplateStore(StoryTemplates::VideoStoryTemplateStore *store);
    StoryTemplates::VideoStoryTemplateStore *storyTemplateStoreModel() const override { return m_storyTemplateStore; }
    void refreshCatalogProducts();
    bool createResearchProject(const QJsonObject &context, const QString &imagePath);
    bool createWorld3dProjectFromStoryTemplate(const QString &templateId);

    // GenerationPaneHost overrides
    QWidget *paneWidget() override { return this; }
    TableVideos *videosModel() const override { return m_videos; }
    TableGenerationSettings *generationSettingsModel() const override { return m_generationSettings; }
    TreeProperties *propertiesModel() const override { return m_properties; }
    SavedPrompts *savedPromptsModel() const override { return m_savedPrompts; }
    ResearchStore *researchStoreModel() const override { return m_researchStore; }
    PreferredHashtags *hashtagsModel() const override { return m_hashtags; }
    FavoriteHooks *favoriteHooksModel() const override { return m_favoriteHooks; }
    PromptLessons *promptLessonsModel() const override { return m_promptLessons; }
    QList<AbstractCli *> availableClis() const override { return m_availableClis; }
    AbstractCli *selectedPromptCli() const override { return _promptCli(); }
    AbstractCli *defaultImageCli() const override { return _imageCli(); }
    int currentProjectRow() const override;
    void selectProjectRow(int row) override;
    const TableVideos::VideoRecord *selectedVideoRecord() const override;
    void selectGenerationByShortCode(const QString &shortCode) override;
    void setWorkspaceViewActive(bool showWorkspace) override;
    QDialog *openProgressDialog() override { _openProgress(); return m_progressDlg; }
    QDialog *currentProgressDialog() const override { return m_progressDlg; }
    QPushButton *progressCancelButton() const override { return m_progress.cancelBtn; }
    void logProgress(const QString &message) override { _logProgress(message); }
    void finishProgress(const QString &message) override { _finishProgress(message); }
    bool isBatchCancelled() const override { return m_batchCancelled; }
    void stopVideoGeneratorsIfConfigured() override { _stopVideoGeneratorsIfConfigured(); }
    QDir finalizeCreative(int row,
                          const QUuid &projectId,
                          const QStringList &outputPaths,
                          const QDir &jobStaging,
                          const QList<QUuid> &keptValueIds,
                          QString *outShortCode = nullptr) override
    {
        return _finalizeGeneration(row, projectId, outputPaths, jobStaging, keptValueIds, outShortCode);
    }
    void recordRunGeneration(const QDir &generationDir, const QString &shortCode) override;
    void saveChosenHookDescription(int row,
                                   const QList<QPair<QDir, QString>> &generations,
                                   const QString &hook,
                                   const QString &description) override
    {
        _saveChosenHookDescription(row, generations, hook, description);
    }
    void refreshGenerationsView(int row) override { _refreshGenerationsView(row); }
    void showGenerationPreview(const QDir &generationDir) override { _showPreview(generationDir); }
    void notifyCreativeGenerated(const QString &shortCode) override;
    void refreshMethodToolbar() override;
    void runStandardSingleGeneration(int row) override;
    bool startAutoBatch(const QJsonObject &batchSpec);
    bool isAutoBatchRunning() const { return m_autoBatchRunning; }
    void cancelAutoBatch();
    bool hasPausedAutoBatch() const;
    bool wasPausedAutoBatchCrashInterrupted() const;
    int pausedAutoBatchCompleted() const;
    int pausedAutoBatchTotal() const;
    int pausedAutoBatchRemaining() const;
    QString pausedAutoBatchReason() const;
    bool lastAutoBatchReachedWindowCap() const { return m_lastBatchReachedWindowCap; }
    int lastAutoBatchNextProductIndex() const { return m_lastBatchNextProductIndex; }
    int lastAutoBatchNextSlotIndex() const { return m_lastBatchNextSlotIndex; }
    int lastAutoBatchGeneratedCount() const { return m_lastBatchGeneratedCount; }
    bool resumePausedAutoBatch(const QString &promptCliOverride = QString{},
                               const QString &imageCliOverride = QString{});
    void discardPausedAutoBatch();
    bool deleteUnpublishedCreative(const QString &shortCode, QString *outError = nullptr);
    bool openStoryContinuationForShortCode(const QString &shortCode);
    bool queueVideoRegeneration(const QString &shortCode,
                                const QString &promptCliOverride = QString{},
                                const QString &imageCliOverride = QString{},
                                const QString &videoGeneratorIdOverride = QString{},
                                QString *outError = nullptr);
    bool isVideoRegenerationRunning() const { return m_videoRegenRunning; }
    bool hasPendingVideoRegenerations() const { return !m_pendingVideoRegens.isEmpty(); }
    int pendingVideoRegenerationCount() const { return int(m_pendingVideoRegens.size()); }
    QString activeVideoRegenerationShortCode() const { return m_activeVideoRegenShortCode; }
    QString pausedVideoRegenerationReason() const { return m_videoRegenPausedReason; }
    bool resumePendingVideoRegenerations(const QString &promptCliOverride = QString{},
                                         const QString &imageCliOverride = QString{});
    void cancelVideoRegenerations(bool clearPendingQueue = true);

    struct GenerationPromptEntry
    {
        QString label;
        QString prompt;
    };

    enum GenerationItemRole
    {
        RoleRecordId = Qt::UserRole,
        RoleIsPromptItem = Qt::UserRole + 1,
        RolePromptText = Qt::UserRole + 2,
        RolePromptLabel = Qt::UserRole + 3,
    };

    QList<GenerationPromptEntry> generationPromptEntries(
        int row, const TableVideos::VideoRecord *record) const;

    static QString appendExtraPromptPhrase(const QString &basePrompt, const QString &extraPhrase);

signals:
    void autoPublishRequested();
    void autoBatchStarted(int totalCreatives);
    void autoBatchProgress(int completedCreatives, int totalCreatives, const QString &message);
    void creativeGenerated(const QString &shortCode);
    void autoBatchPausedOnLimit(int completedCreatives, int totalCreatives, const QString &limitReason);
    void autoBatchFinished(int completedCreatives, int totalCreatives, bool cancelled, const QString &errorMessage);
    void pausedAutoBatchChanged();
    void videoRegenerationQueueChanged(int pendingCount, const QString &activeShortCode);
    void videoRegenerationProgress(const QString &originalShortCode, const QString &message);
    void videoRegenerationCompleted(const QString &originalShortCode, const QString &newShortCode);
    void videoRegenerationFailed(const QString &originalShortCode, const QString &errorMessage, bool pausedOnLimit);

private slots:
    void _removeProject();
    void _archiveProject();
    void _currentProjectChanged(const QModelIndex &current);
    void _generate();
    // Reopens the hook/description picker for the generation selected in
    // treeViewGenerations (or the project's latest one) — copy-paste at any
    // time later.
    void _openHooksDialog();
    // Context menu and prompt copying for past generations in treeViewGenerations
    void _generationsContextMenu(const QPoint &position);
    void _copySelectedGenerationPrompt();
    // Manage the A/B property catalog (add property/value, archive, delete)
    // from the properties tree.
    void _propertiesContextMenu(const QPoint &position);
    // Optional cold-start step: analyzes user-picked reference images with
    // the prompt CLI and creates the A/B properties/values it finds, so the
    // very first real generation already has real diversity to sample from
    // instead of PropertySampler having only ever ONE value per property.
    void _bootstrapPropertiesFromImages();
    // Deletes the generated artifacts of the selected project (every past
    // generation's folder + staging) for a clean re-run. Keeps the original
    // source image and the VideoRecord statistics history.
    void _deleteGenerated();
    // Quick peek at the project's current source image (what the image/
    // video steps start from) — separate from the Generations tree preview,
    // which shows past OUTPUT, not the input.
    void _viewSourceImage();
    // A row of treeViewGenerations was selected: shows that generation's
    // properties (children), hook/description and content preview.
    void _onGenerationSelected(QTreeWidgetItem *current, QTreeWidgetItem *previous);
    void _togglePreviewPlayback();
    void _previewPrevImage();
    void _previewNextImage();
    // Saves m_currentPreviewHook into the favorite-hooks list — the
    // Generation page's "harvest from top-ranked videos" workflow: browse
    // past generations (cross-checking performance in the Statistics tab),
    // click this on the ones worth keeping as inspiration.
    void _favoriteCurrentHook();
    // Same, for m_currentPreviewVideoPrompt — harvests the prompt of a
    // video generation that actually rendered like a wanted viral-style
    // result, into the favorite-video-prompts list.
    void _favoriteCurrentVideoPrompt();
    void _generateAgain();
    void _togglePublishSelectedVideo();
    void resumeCurrentProjectGeneration();
    void _resumeMultiVideoGeneration() { resumeCurrentProjectGeneration(); }

protected:
    void hideEvent(QHideEvent *event) override;

private:
    void _releaseMediaPlayer();
    void _updateArchiveButtonState();
    void _applyGenerationPublishedStyle(class QTreeWidgetItem *topItem, bool published);
    AbstractGenerationMethod *_methodForRow(int row) const;
    AbstractGenerationMethodUi *_uiMethodForRow(int row) const;
    void _syncMethodUiForRow(int row, bool notifyProjectSelected = false);
    void _refreshSourceCatalogProducts();
    void _applySelectedSourceCatalogProduct();
    void _editSelectedSourceCatalogProduct();
    bool _openHooksDialogForGeneration(int row,
                                       const QString &shortCode,
                                       bool autoGenerateIfEmpty);
    QPointer<Storytelling::StoryProductionWorkflow> m_activeStoryWorkflow;
    QHBoxLayout *m_addButtonsLayout = nullptr;
    QPushButton *m_buttonProjectArchive = nullptr;
    QCheckBox *m_checkShowArchived = nullptr;
    QWidget *m_rightPanelContainer = nullptr;
    QWidget *m_workspaceModeBar = nullptr;
    QPushButton *m_btnModeWorkspace = nullptr;
    QPushButton *m_btnModeSavedGens = nullptr;
    void _showWorld3dParts(const QString &preferredCode = {});
    QCoro::Task<void> _saveWorld3dCut(QUuid projectId, int part, int opening);
    std::unique_ptr<QCoro::Task<void>> m_saveWorld3dTask;
    QPushButton *m_btnPopOutWorkspace = nullptr;
    QStackedWidget *m_rightModeStack = nullptr;
    QStackedWidget *m_methodToolbarStack = nullptr;
    QWidget *m_emptyToolbarPage = nullptr;
    QStackedWidget *m_methodCreativeActionsStack = nullptr;
    QWidget *m_emptyCreativeActionsPage = nullptr;
    QHash<QString, QWidget *> m_workspaceWidgets;
    QHash<QString, QWidget *> m_toolbarWidgets;
    QHash<QString, QWidget *> m_creativeActionsWidgets;
    QWidget *m_sourceProductBar = nullptr;
    QComboBox *m_comboSourceProduct = nullptr;
    QPushButton *m_btnApplySourceProduct = nullptr;
    QPushButton *m_btnEditSourceProduct = nullptr;
    Ui::PaneGeneration *ui;
    TreeProperties *m_properties;
    TreeProperties *m_archive;
    TableVideos *m_videos;
    VideoPlanProxy *m_planProxy;
    TableProjects *m_projects;
    ProjectsFilterProxyModel *m_projectsProxy;
    QDataWidgetMapper *m_projectMapper;
    TableGenerationSettings *m_generationSettings;
    PreferredHashtags *m_hashtags;
    PromptLessons *m_promptLessons;
    FavoriteHooks *m_favoriteHooks;
    FavoriteVideoPrompts *m_favoriteVideoPrompts;
    CreatorSearchKeywords *m_creatorSearchKeywords;
    ResearchStore *m_researchStore = nullptr;
    StoryTemplates::VideoStoryTemplateStore *m_storyTemplateStore = nullptr;
    SavedPrompts *m_savedPrompts;
    // The hook text currently shown in m_labelGenerationHook — kept so the
    // "Favorite this hook" button knows what to save without re-reading the
    // label's placeholder-vs-real-text state.
    QString m_currentPreviewHook;
    // The video prompt (generation_prompt.txt) of the currently selected
    // generation, when it is a video with one on disk — empty otherwise, in
    // which case the "Favorite this video prompt" button stays disabled.
    QString m_currentPreviewVideoPrompt;
    // Content of the selected project, shown in the Generation page: the
    // project folder's files (live, so generated videos/images appear as
    // soon as they land) and the suggested hooks/descriptions.
    QFileSystemModel *m_filesModel;
    QStandardItemModel *m_hooksModel;
    // In-app content preview (built in code into ui->widgetPreview): image
    // label or embedded video player, whichever the selected generation has.
    QStackedWidget *m_stackedPreview;
    QLabel *m_labelPreviewEmpty;
    QLabel *m_labelPreviewImage;
    QVideoWidget *m_videoPreview;
    QMediaPlayer *m_mediaPlayer;
    QString m_currentVideoPreviewPath;
    // Slideshow browsing: every image of the currently previewed generation
    // (empty/single-entry for a plain "one image" generation, in which case
    // the prev/next controls stay hidden), and which one is on screen.
    QStringList m_previewImageFiles;
    int m_previewImageIndex = 0;
    QPushButton *m_buttonPrevImage = nullptr;
    QPushButton *m_buttonNextImage = nullptr;
    QLabel *m_labelImageNav = nullptr;
    QLabel *m_labelGenerationHook;
    QLabel *m_labelGenerationDescription;
    // Lets the user harvest a hook straight from a past generation while
    // browsing it here, instead of retyping it in Settings — enabled only
    // when the selected generation actually has a chosen hook.
    QPushButton *m_buttonFavoriteHook = nullptr;
    QPushButton *m_buttonCopyHook = nullptr;
    QPushButton *m_buttonCopyDescription = nullptr;
    // Same idea for video prompts — enabled only when the selected
    // generation is a video with its generation_prompt.txt still on disk.
    QPushButton *m_buttonFavoriteVideoPrompt = nullptr;
    QList<AbstractCli *> m_availableClis;
    // One progress-with-log dialog (common's ProgressDialog, same as
    // AmazonTemplate3) spans the whole Generate flow: image step, prompt
    // suggestion, then the video workflow. Recreated per run.
    QPointer<QDialog> m_progressDlg;
    ProgressDlgHandles m_progress;
    // The image the current Generate run works from — decided by the image
    // mode (original source / previously regenerated / freshly generated),
    // so downstream steps never guess. Lives in the run's staging folder
    // until the generation succeeds and everything is moved into its
    // final per-generation folder.
    QString m_runImagePath;
    // The project's optional SECOND source image (a different angle/
    // reference of the same product) — always the raw project file, NEVER
    // itself regenerated/bootstrapped by the image step (unlike
    // m_runImagePath); rides along unchanged as extra reference material for
    // every job. Empty when the project has no second image.
    QString m_runImagePath2;
    // A/B test state of the current run: one independently stat-weighted
    // sample PER SUGGESTED PROMPT (index-aligned with the 3 prompts offered
    // in DialogGenerationPlan) — so choosing a different prompt also means
    // comparing a genuinely different background/mood/etc. recipe, instead
    // of all 3 prompts sharing one identical draw. Which values end up
    // confirmed is a per-JOB decision now (GenerationJob::keptValueIds,
    // read from whichever prompt slot that job's option selected), not a
    // single plan-wide list — two ticked options can pick different slots.
    QList<QList<PropertySampler::SampledValue>> m_runSampledVariants;
    QString m_runShortCode;
    // Every generation successfully produced by the current Generate click
    // (one ticked option = one independent generation/VideoRecord), paired
    // with its OWN short code — several can come out of one click (a video
    // AND a slideshow), each needing its own recipe tag, never a shared one.
    QList<QPair<QDir, QString>> m_runGenerations;
    QString m_runVideoFormatLabel;
    QString m_runSwapInstruction;
    QString m_runReferenceSceneFile;
    QStringList m_runReferenceMotionFrames;
    bool m_runPreferVideoAnimation = false;

    // One ticked option from the plan dialog = one independent job. Jobs
    // are grouped by the external resource they'd contend for — a specific
    // video backend, or a specific CLI executable — via _jobGroupKey():
    // jobs in DIFFERENT groups run CONCURRENTLY (a video via Gemini's
    // browser and a slideshow via an AI CLI are independent processes with
    // nothing to fight over); jobs in the SAME group (two ticked options
    // both wanting the same CLI, say) run one after another so they never
    // race for one session. A job failure aborts only its OWN group's
    // remaining jobs — independent groups already running keep going.
    struct GenerationJob
    {
        enum Kind { Image, Slideshow, Video, StoryVideo } kind;
        QString prompt;
        QString generatorId;   // Video only: AbstractVideoGenerator id
        AbstractCli *cli = nullptr;  // Image/Slideshow only
        // The A/B values confirmed for the SPECIFIC prompt slot this job's
        // option selected — read off DialogGenerationPlan::Plan at dispatch
        // time; two ticked options can point at different slots, so this
        // must travel with the job, not live on a plan-wide member.
        QList<QUuid> keptValueIds;
        bool repeatUnchanged = false;
        QVariantMap settings;
        QStringList sourceImageFiles; // repeat jobs: relative to their own staging directory
    };
    QHash<QString, QList<GenerationJob>> m_jobGroups;
    int m_jobCounter = 0;
    bool m_batchCancelled = false;
    bool m_autoBatchRunning = false;
    int m_autoBatchCompleted = 0;
    int m_autoBatchTotal = 0;
    bool m_lastBatchReachedWindowCap = false;
    int m_lastBatchNextProductIndex = 0;
    int m_lastBatchNextSlotIndex = 0;
    int m_lastBatchGeneratedCount = 0;
    QList<QMetaObject::Connection> m_autoBatchWorkflowCancelConns;
    void _queueJobs(int row, const QUuid &projectId, const QList<GenerationJob> &jobs);
    // One in-flight coroutine per group currently running an image/slideshow
    // job (kept alive by this map — a QCoro::Task must not be destroyed
    // before the coroutine it represents completes). std::unordered_map,
    // not QHash: QCoro::Task is move-only and QHash's rehash path requires
    // copyable values.
    std::unordered_map<std::string, QCoro::Task<void>> m_imageJobTasks;
    std::unique_ptr<QCoro::Task<void>> m_autoBatchTask;
    // Snapshot of the staging folder's contents taken ONCE, right before any
    // job starts — every job gets an ISOLATED copy of this (see
    // _prepareJobStaging), so concurrent jobs never see each other's
    // in-progress files.
    QList<QFileInfo> m_baseStagingEntries;

    AbstractCli *_promptCli() const;
    // The image-capable CLI last used in DialogGenerationOptions (or the
    // first available one) — reused when the workflow's decision CLI asks
    // for a new source image mid-generation.
    AbstractCli *_imageCli() const;
    // Optional policy-retry fallback CLI (default: Grok) & failure threshold
    // (default: 3), used for both video and image generation.
    QString _policyFallbackCliName(const QJsonObject &batchSpec = {}) const;
    int _policyFallbackAfter(const QJsonObject &batchSpec = {}) const;
    AbstractCli *_policyFallbackImageCli(const QString &fallbackCliName) const;
    void _configurePolicyFallback(VideoGenerationWorkflow::Request &req,
                                  const QString &fallbackCliName,
                                  int fallbackAfter,
                                  AbstractCli *fallbackImageCli) const;
    // Runs the full generate-until-validated workflow for one video backend,
    // following it with a cancellable progress dialog. jobStaging is this
    // job's own isolated working folder (see _prepareJobStaging).
    void _startVideoGeneration(int row, const QUuid &projectId, const QString &groupKey,
                               const GenerationJob &job, const QDir &jobStaging);
    // Step 1 of the Generate flow when the image mode needs a CLI
    // (regenerate/bootstrap): loops on ordinary failures (an image CLI can
    // be flaky) — only stops ("paused") for login/quota errors
    // (classifyError), or as a safety net if the same failure repeats many
    // times in a row.
    void _runImageStep(const QUuid &projectId, DialogGenerationOptions::ImageMode mode,
                       AbstractCli *imageCli, const QString &imageRef,
                       const QString &videoFormatLabel, bool whiteBackgroundProduct,
                       const QString &outputFileName = QStringLiteral("generation_source.png"),
                       const QString &nextImageRef = QString{},
                       int attempt = 1);
    void _openProgress();
    void _logProgress(const QString &message);
    // Final log line + stops the spinner, enables Close, hides Cancel.
    void _finishProgress(const QString &message);
    void _stopVideoGeneratorsIfConfigured();
    // Step 2 of the Generate flow: the pane's CLI preselects/filters the A/B
    // properties and suggests 10 hook/description pairs (strict JSON) — it
    // no longer writes any content prompt text (see DialogGenerationPlan,
    // where the user writes the prompt directly); the picks are stored on
    // the project once DialogGenerationPlan is accepted.
    // videoFormatLabel comes from DialogGenerationOptions::formatLabel().
    // Perseveres on its own: an invalid/truncated JSON reply or an ordinary
    // failure is retried (up to 3 attempts, with a corrective instruction);
    // only login/quota errors (classifyError) stop immediately, with the
    // real reason displayed.
    // Opens DialogGenerationPlan immediately (zero pre-generation hook/hashtag
    // LLM call) using the C++-sampled A/B recipes in m_runSampledVariants.
    void _openGenerationPlanDialog(const QUuid &projectId, const QString &videoFormatLabel);
    // Runs (and, on an invalid/truncated reply, retries up to 3 times) the
    // actual analysis call for _bootstrapPropertiesFromImages(); bootstrapDir
    // is a throwaway folder (holds only copies of the picked images plus the
    // CLI's reply file) removed once this finishes either way.
    void _runPropertyBootstrap(const QStringList &fileNames, const QDir &bootstrapDir,
                               int attempt = 1);
    // Saves a hook/description pick (project columns + hook-description.txt,
    // one per generation with ITS OWN recipe tag appended) — reached
    // manually via the "Hooks..." button/double-click (_openHooksDialog()),
    // never auto-popped up right after generation: picking a hook needs
    // seeing the actual generated result first.
    void _saveChosenHookDescription(int row, const QList<QPair<QDir, QString>> &generations,
                                    const QString &hook, const QString &description);
    // Reloads the top hooks table (the just-suggested 10 hooks) from disk.
    void _refreshHooksView(const QDir &hooksTempDir);
    // Rebuilds treeViewGenerations for the given project row: one top-level
    // row per VideoRecord (newest first), its A/B property values as
    // children.
    void _refreshGenerationsView(int row);
    // Finds the most-recently-generated image for this project, wherever it
    // ended up (new per-generation temp folder, or the legacy project-root
    // location from before this layout existed) — used by "reuse previous".
    QString _latestGeneratedImage(int row) const;
    QString _latestGeneratedImage2(int row) const;
    QString _researchReferenceMediaPath(int row, QJsonObject *outContext = nullptr) const;
    QString _ensureResearchReferencePreview(int row) const;
    QStringList _stageResearchReferenceFrames(int row, const QDir &staging, QString *outSceneFileName) const;
    int _reviewSwappedImageDialog(const QString &referenceScenePath,
                                  const QString &myProductPath,
                                  const QString &generatedImagePath,
                                  QString *inOutTweakInstruction);
    // On a successful generation: creates the VideoRecord, moves this job's
    // isolated staging folder into its final generations/<shortCode>/ home
    // (every path in outputPaths to the top level, everything else to its
    // project ID subfolder). Returns the new generation folder; *outShortCode (if given)
    // receives its short code — read that, not m_runShortCode, when several
    // jobs may be finishing around the same time.
    QDir _finalizeGeneration(int row, const QUuid &projectId,
                             const QStringList &outputPaths, const QDir &jobStaging,
                             const QList<QUuid> &keptValueIds,
                             QString *outShortCode = nullptr,
                             const QList<QUuid> &sourceVideoIds = {},
                             const QString &derivation = QStringLiteral("original"));
    static void _copyDirRecursively(const QString &sourcePath, const QString &targetPath);
    // Shows the given generation's video/image(s) at the top level of its
    // folder in the embedded preview, or the empty page if none exists yet.
    // A slideshow's several images are all loaded into m_previewImageFiles;
    // only the one at m_previewImageIndex is displayed at a time, browsed
    // with the prev/next controls (hidden for a single-image generation).
    void _showPreview(const QDir &generationDir);
    // Displays m_previewImageFiles[index] (clamped) and updates the "n / N"
    // label.
    void _showPreviewImage(int index);
    // "Image" / "Slideshow (N)" / "Video" / "—" (nothing produced yet),
    // inferred from the generation folder's own file listing — the kind
    // isn't stored on VideoRecord, and the files at the top level are
    // exactly what publishing uses, so they are the source of truth.
    static QString _generationTypeLabel(const QDir &generationDir);
    // Pops and runs the next job of one group, or — once every group has
    // emptied out (finished or aborted after its own failure) — wraps up
    // (staging cleanup, hooks step).
    void _runNextInGroup(int row, const QUuid &projectId, QString groupKey);
    // Copies m_baseStagingEntries into a fresh, isolated subfolder of
    // staging for one job — so concurrent jobs never share working files.
    QDir _prepareJobStaging(int row, const QString &jobTag);
    // Ensures the run's reference image (if any) exists inside jobStaging,
    // copying it in if it isn't already there; "" when there is none.
    QString _resolveJobImage(const QDir &jobStaging) const;
    // Same, for the project's optional second source image (m_runImagePath2)
    // — always the raw project file, never regenerated/bootstrapped.
    QString _resolveSecondaryImage(const QDir &jobStaging) const;
    // The external resource a job would contend for — same key = must run
    // sequentially, different key = safe to run concurrently.
    static QString _jobGroupKey(const GenerationJob &job);
    // Human-readable tag for progress-log lines ("Video — Gemini (browser)",
    // "Slideshow — Claude") so concurrent jobs' interleaved output stays
    // readable.
    static QString _jobLabel(const GenerationJob &job);
    QCoro::Task<void> _runImageGenerationJob(int row, QUuid projectId, QString groupKey,
                                             GenerationJob job, QDir jobStaging);
    int _findOrCreateAutoBatchProject(const QString &accountId,
                                      const QString &accountLabel,
                                      const QJsonObject &profile,
                                      const QJsonObject &product,
                                      const QJsonObject &primaryReference,
                                      const QString &primaryRefMediaPath);
    struct PausedAutoBatchState
    {
        bool active = false;
        bool inFlight = false;
        QJsonObject batchSpec;
        int nextProductIndex = 0;
        int nextSlotIndex = 0;
        int completedCreatives = 0;
        int totalCreatives = 0;
        QString limitReason;
        QString pausedAt;
    };
    PausedAutoBatchState m_pausedAutoBatch;
    QWidget *m_pausedBatchBanner = nullptr;
    QLabel *m_pausedBatchLabel = nullptr;
    QPushButton *m_btnResumePausedBatch = nullptr;
    QPushButton *m_btnDiscardPausedBatch = nullptr;

    QString _pausedAutoBatchFilePath() const;
    void _loadPausedAutoBatch();
    void _savePausedAutoBatch() const;
    void _writeInFlightBatchCheckpoint(const QJsonObject &spec,
                                       int prodIdx,
                                       int slotIdx,
                                       int completed,
                                       int total) const;
    void _refreshPausedAutoBatchBanner();
    QCoro::Task<void> _runAutoBatch(QJsonObject batchSpec,
                                    int startProductIdx = 0,
                                    int startSlotIdx = 0,
                                    int priorCompleted = 0);

    struct PendingVideoRegenStep
    {
        QString generatorId;
        QString prompt;
        QStringList imagePaths;
        QVariantMap settings;
        QString imageInputMode;
        int durationSec = 0;
        double trimSec = 0.0;
    };
    struct PendingVideoRegenJob
    {
        QString jobId;
        QUuid projectId;
        QString originalShortCode;
        QList<QUuid> propertyValueIds;
        QString mode = QStringLiteral("single"); // "single" | "two_step" | "walking_beats"
        QList<PendingVideoRegenStep> steps;
        QString videoFormatLabel;
        QString promptCliName;
        QString imageCliName;
        QString requestedVideoGeneratorId;
        QString contextSummary;
        QString hook;
        QString description;
        QList<QPair<QString, QString>> hooksList;
        QJsonObject dna;
        QJsonObject productJson;
        QString stagingDirPath;
        QString queuedAtUtc;
    };
    QList<PendingVideoRegenJob> m_pendingVideoRegens;
    bool m_videoRegenRunning = false;
    bool m_videoRegenCancelled = false;
    QString m_activeVideoRegenShortCode;
    QString m_videoRegenPausedReason;
    QPointer<VideoGenerationWorkflow> m_activeRegenWorkflow;
    std::unique_ptr<QCoro::Task<void>> m_videoRegenTask;

    struct VideoRegenStepResult
    {
        QString videoPath;
        QString conversationUrl;
        QString nativeMergedVideoPath;
        QString error;
        bool quotaExceeded = false;
    };
    struct VideoRegenStepArgs
    {
        PendingVideoRegenStep step;
        QString originalShortCode;
        QString contextSummary;
        QString videoFormatLabel;
        QString genId;
        QString stepOutputDir;
        QString stepLabel;
        QString overrideImagePath;
        QString chatMode;
        QString conversationUrl;
        bool multiContinuation = false;
        QString prevStepVideoPath;
        bool keepConversation = false;
        AbstractCli *decisionCli = nullptr;
    };

    QString _pendingVideoRegensFilePath() const;
    QString _pendingVideoRegensRootDirPath() const;
    void _loadPendingVideoRegenerations();
    void _savePendingVideoRegenerations() const;
    void _ensureVideoRegenerationRunner();
    QCoro::Task<void> _runVideoRegenerationQueue();
    QCoro::Task<VideoRegenStepResult> _runVideoRegenStepWorkflow(VideoRegenStepArgs args);
    QCoro::Task<bool> _drainPendingVideoRegenerations(VideoGeneratorRouter *sharedRouter,
                                                      QString *outQuotaReason);
};

#endif // PANEGENERATION_H
