#ifndef PANEVIDEOSTORYTEMPLATE_H
#define PANEVIDEOSTORYTEMPLATE_H

#include "model/storytemplates/VideoStoryExtractor.h"
#include "model/storytemplates/VideoStoryTemplate.h"
#include "model/storytemplates/VideoStoryTemplateStore.h"

#include <QCoro/QCoroTask>
#include <QHash>
#include <QIcon>
#include <QList>
#include <QPixmap>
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
class QMediaPlayer;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QTabWidget;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class QVideoSink;

namespace StoryTemplates
{
class TemplateVideoSurface;
}

// "Video story template" tab:
// Opens a reference video (plus optional .srt subtitles), extracts camera-change
// Scene / Subscene structure, transcript, emotional goal, speech/scene/view kinds,
// keyframes, and small clips using FFmpeg + the selected AI CLI.
//
// Designed for zero-lag playback (persistent QMediaPlayer + QVideoSink software
// surface with instant segment seeking) and zero-friction inline/structural editing
// backed by Undo/Redo and debounced auto-save.
class PaneVideoStoryTemplate : public QWidget
{
    Q_OBJECT

public:
    explicit PaneVideoStoryTemplate(StoryTemplates::VideoStoryTemplateStore *store,
                                    const QList<AbstractCli *> &availableClis,
                                    QWidget *parent = nullptr);
    ~PaneVideoStoryTemplate() override;

    void setAvailableClis(const QList<AbstractCli *> &clis);
    void setSelectedCli(const QString &cliName);
    AbstractCli *selectedCli() const;

    // Programmatic accessors (also used by offline checks & future PaneGeneration integration).
    const StoryTemplates::VideoStoryTemplate &currentTemplate() const { return m_template; }
    bool loadTemplateById(const QString &templateId);
    void setTemplateForTesting(const StoryTemplates::VideoStoryTemplate &tpl);
    void setInputMode(const QString &mode);
    QString inputMode() const;
    void stopPlayback();

signals:
    void templateSelected(const QString &templateId);
    void templateModified(const QString &templateId);
    void createWorld3dFromTemplateRequested(const QString &templateId);

protected:
    void hideEvent(QHideEvent *event) override;

private:
    void _buildUi();
    void _setupShortcuts();
    void _refreshTemplateCombo(const QString &selectId = {});
    void _rebuildTree(int selectSceneIdx = -1, int selectSubIdx = -1);
    void _populateSceneItem(QTreeWidgetItem *item, int sceneIdx);
    void _populateSubsceneItem(QTreeWidgetItem *item, int sceneIdx, int subIdx);
    void _updateSingleTreeNode(int sceneIdx, int subIdx);
    void _syncInspectorFromSelection();
    void _syncOverviewTab();
    void _updateEditActionStates();
    void _updateKeyframesStrip(int sceneIdx, int subIdx);

    // Zero-lag media playback helpers
    void _loadMediaSourceIfNeeded(const QString &mediaPath, const QString &posterPath = {});
    void _playSelectedSegment(bool autoPlay);
    void _scheduleSeekPlayback(qint64 startMs, qint64 endMs, bool autoPlay, const QString &posterPath);
    void _applyScheduledSeek();
    void _onMediaPositionChanged(qint64 posMs);
    void _onMediaDurationChanged(qint64 durMs);
    void _togglePlayPause();
    void _updatePlayerTimeLabel(qint64 posMs);
    qint64 _currentPlayheadMs() const;
    QIcon _cachedThumbnailIcon(const QString &relPath);
    QPixmap _cachedThumbnailPixmap(const QString &relPath, const QSize &targetSize);

    // User actions
    void _onInputModeChanged();
    void _applyMediaVisibilityForCurrentTemplate();
    void _updateSubtitleBeatCard();
    void _onOpenVideo();
    void _onImportSrt();
    void _onPasteSrt();
    void _onImportTiktokUrl();
    void _onExportSrt();
    void _onExtractClicked();
    void _onReanalyzeClicked();
    void _onCancelClicked();
    void _onDeleteTemplateClicked();
    void _onOpenTemplateFolder();
    void _onOpenSelectedClipExternally();
    void _onTreeSelectionChanged();
    void _onTreeContextMenu(const QPoint &pos);

    // Inspector live-edit handlers (auto-save, no extra clicks)
    void _onInspectorFieldChanged();
    void _onOverviewFieldChanged();
    void _onTimingSpinChanged();
    void _scheduleAutoSave();
    void _flushAutoSave();

    // One-click structural editing with Undo / Redo
    void _pushUndoSnapshot();
    void _onUndo();
    void _onRedo();
    void _onMergeWithPrevious();
    void _onSplitAtPlayhead();
    void _onPromoteToNewScene();
    void _onJoinPreviousScene();
    void _onSnapStartToPlayhead();
    void _onSnapEndToPlayhead();
    void _onDeleteSelectedSubscene();

    // Background async tasks
    QCoro::Task<void> _taskExtract(StoryTemplates::ExtractionOptions opts, AbstractCli *cli);
    QCoro::Task<void> _taskReanalyze(StoryTemplates::VideoStoryTemplate tpl, AbstractCli *cli);
    void _startBackgroundClipSlicing(const StoryTemplates::VideoStoryTemplate &tpl);
    QCoro::Task<void> _taskSliceClips(StoryTemplates::VideoStoryTemplate tpl);
    void _onSubsceneClipReady(const QString &templateId, int sceneIdx, int subIdx,
                              const QString &clipRelPath,
                              const QString &startFrameRelPath,
                              const QString &midFrameRelPath,
                              const QString &endFrameRelPath);

    void _setBusy(bool busy, const QString &statusText = {});
    void _showWarningBanner(const QString &message);
    void _clearWarningBanner();
    void _selectedIndices(int *outSceneIdx, int *outSubIdx) const;
    void _selectTreeIndices(int sceneIdx, int subIdx);

    StoryTemplates::VideoStoryTemplateStore *m_store = nullptr;
    StoryTemplates::VideoStoryExtractor *m_extractor = nullptr;
    StoryTemplates::VideoStoryExtractor *m_clipSlicer = nullptr;
    QList<AbstractCli *> m_availableClis;

    StoryTemplates::VideoStoryTemplate m_template;
    QString m_pendingVideoPath;
    QString m_pendingSrtPath;
    QString m_pendingRawSrt;
    QString m_pendingCustomName;
    QString m_pendingSourceUrl;
    QString m_pendingSourceContextHint;
    int m_pendingSuggestedPartCountHint = 0;
    bool m_updatingUi = false;
    bool m_busy = false;
    bool m_hasDirtyChanges = false;

    // Undo / Redo snapshot stacks (capped at 40 entries)
    QList<StoryTemplates::VideoStoryTemplate> m_undoStack;
    QList<StoryTemplates::VideoStoryTemplate> m_redoStack;

    // Active coroutine tasks (must stay alive until completion)
    std::unique_ptr<QCoro::Task<void>> m_activeExtractTask;
    std::unique_ptr<QCoro::Task<void>> m_activeSliceTask;
    bool m_slicingRunning = false;
    bool m_hasPendingSliceTpl = false;
    StoryTemplates::VideoStoryTemplate m_pendingSliceTpl;

    // Caches & timers
    QHash<QString, QPixmap> m_pixmapCache;
    QHash<QString, QIcon> m_iconCache;
    QTimer *m_saveTimer = nullptr;
    QTimer *m_seekDebounceTimer = nullptr;

    // Segment seek state
    QString m_loadedMediaPath;
    qint64 m_mediaDurationMs = 0;
    qint64 m_segmentStartMs = 0;
    qint64 m_segmentEndMs = 0;
    bool m_hasActiveSegment = false;
    bool m_scrubbing = false;
    qint64 m_pendingSeekStartMs = 0;
    qint64 m_pendingSeekEndMs = 0;
    bool m_pendingSeekAutoPlay = false;
    QString m_pendingSeekPoster;

    // Top bar widgets
    QComboBox *m_comboCli = nullptr;
    QComboBox *m_comboInputMode = nullptr;
    QPushButton *m_btnOpenVideo = nullptr;
    QPushButton *m_btnImportSrt = nullptr;
    QPushButton *m_btnPasteSrt = nullptr;
    QPushButton *m_btnImportTiktok = nullptr;
    QLabel *m_labelSensitivity = nullptr;
    QDoubleSpinBox *m_spinSensitivity = nullptr;
    QPushButton *m_btnExtract = nullptr;
    QPushButton *m_btnReanalyze = nullptr;
    QPushButton *m_btnCancel = nullptr;

    // Template library bar & status
    QComboBox *m_comboTemplates = nullptr;
    QLineEdit *m_editTemplateName = nullptr;
    QLabel *m_labelSourceInfo = nullptr;
    QPushButton *m_btnCreateWorld3d = nullptr;
    QPushButton *m_btnOpenFolder = nullptr;
    QPushButton *m_btnDeleteTemplate = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QLabel *m_labelStatus = nullptr;
    QWidget *m_warningBanner = nullptr;
    QLabel *m_labelWarning = nullptr;

    // Tree & 1-click structural toolbar
    QPushButton *m_btnMergePrev = nullptr;
    QPushButton *m_btnSplitPlayhead = nullptr;
    QPushButton *m_btnPromoteScene = nullptr;
    QPushButton *m_btnJoinPrevScene = nullptr;
    QPushButton *m_btnSnapStart = nullptr;
    QPushButton *m_btnSnapEnd = nullptr;
    QPushButton *m_btnDeleteSub = nullptr;
    QPushButton *m_btnUndo = nullptr;
    QPushButton *m_btnRedo = nullptr;
    QTreeWidget *m_tree = nullptr;

    // Right side: Video Player
    StoryTemplates::TemplateVideoSurface *m_videoSurface = nullptr;
    QWidget *m_videoControlsWidget = nullptr;
    QWidget *m_keyframesWidget = nullptr;
    QVideoSink *m_videoSink = nullptr;
    QAudioOutput *m_audioOutput = nullptr;
    QMediaPlayer *m_mediaPlayer = nullptr;
    QPushButton *m_btnPlayPause = nullptr;
    QCheckBox *m_chkLoop = nullptr;
    QCheckBox *m_chkFullVideo = nullptr;
    QPushButton *m_btnMute = nullptr;
    QSlider *m_sliderSeek = nullptr;
    QLabel *m_labelPlayerTime = nullptr;
    QPushButton *m_btnOpenClip = nullptr;
    QLabel *m_labelThumbStart = nullptr;
    QLabel *m_labelThumbMid = nullptr;
    QLabel *m_labelThumbEnd = nullptr;

    // Right side: Inspector tabs
    QTabWidget *m_inspectorTabs = nullptr;
    QLabel *m_labelInspectorHeader = nullptr;
    QDoubleSpinBox *m_spinStartSec = nullptr;
    QDoubleSpinBox *m_spinEndSec = nullptr;
    QLabel *m_labelDurationVal = nullptr;
    QPlainTextEdit *m_editTranscript = nullptr;
    QComboBox *m_comboEmotionalGoal = nullptr;
    QLineEdit *m_editEmotionalNote = nullptr;
    QComboBox *m_comboSpeechKind = nullptr;
    QLineEdit *m_editSpeaker = nullptr;
    QLineEdit *m_editSpeechTone = nullptr;
    QComboBox *m_comboSceneKind = nullptr;
    QLineEdit *m_editActionSummary = nullptr;
    QComboBox *m_comboViewKind = nullptr;
    QComboBox *m_comboCameraMotion = nullptr;
    QLineEdit *m_editSubjects = nullptr;
    QLineEdit *m_editBackground = nullptr;
    QWidget *m_subsceneOnlySection = nullptr;

    // Overview & Full Transcript tab
    QLineEdit *m_editLanguage = nullptr;
    QLineEdit *m_editEmotionalArc = nullptr;
    QLabel *m_labelStoryDnaMeta = nullptr;
    QLineEdit *m_editHookMechanic = nullptr;
    QPlainTextEdit *m_editOverallSummary = nullptr;
    QPlainTextEdit *m_textFullSrt = nullptr;
    QPushButton *m_btnExportSrt = nullptr;
};

#endif // PANEVIDEOSTORYTEMPLATE_H
