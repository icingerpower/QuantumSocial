#include "PaneVideoStoryTemplate.h"

#include "AbstractCli.h"
#include "model/storytemplates/SrtParser.h"

#include <QAction>
#include <QAudioOutput>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoFrame>
#include <QVideoSink>

#include <cmath>
#include <functional>

namespace StoryTemplates
{

// Pure Qt software video surface driven by QVideoSink::videoFrameChanged.
// Avoids Qt 6 QVideoWidget native child-window black-screen / compositing lag
// inside tabs and splitters, and renders cached poster frames instantly while seeking.
class TemplateVideoSurface : public QWidget
{
public:
    explicit TemplateVideoSurface(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("templateVideoSurface"));
        setMinimumSize(180, 120);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setCursor(Qt::PointingHandCursor);
        setToolTip(QObject::tr("Click video to Play / Pause (Space)"));
    }

    void setClickHandler(std::function<void()> cb)
    {
        m_onClicked = std::move(cb);
    }

    void setVideoFrame(const QVideoFrame &frame)
    {
        if (!frame.isValid())
        {
            return;
        }
        QImage img = frame.toImage();
        if (!img.isNull())
        {
            m_frame = std::move(img);
            update();
        }
    }

    void clearFrame()
    {
        m_frame = QImage();
        update();
    }

    void setPosterPixmap(const QPixmap &pixmap)
    {
        m_poster = pixmap;
        if (m_frame.isNull())
        {
            update();
        }
    }

    void setOverlayBadge(const QString &badge)
    {
        if (m_badge != badge)
        {
            m_badge = badge;
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(18, 19, 22));

        if (!m_frame.isNull())
        {
            const QSize scaled = m_frame.size().scaled(size(), Qt::KeepAspectRatio);
            const QRect target((width() - scaled.width()) / 2,
                               (height() - scaled.height()) / 2,
                               scaled.width(), scaled.height());
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(target, m_frame);
        }
        else if (!m_poster.isNull())
        {
            const QSize scaled = m_poster.size().scaled(size(), Qt::KeepAspectRatio);
            const QRect target((width() - scaled.width()) / 2,
                               (height() - scaled.height()) / 2,
                               scaled.width(), scaled.height());
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawPixmap(target, m_poster);
        }
        else
        {
            p.setPen(QColor(150, 155, 165));
            p.drawText(rect(), Qt::AlignCenter,
                       QObject::tr("Open a video and click Extract to preview scenes & clips"));
        }

        if (!m_badge.isEmpty())
        {
            QFont f = font();
            f.setPointSize(qMax(8, f.pointSize() - 1));
            f.setBold(true);
            p.setFont(f);
            const QFontMetrics fm(f);
            const QRect textRect = fm.boundingRect(m_badge);
            const QRect pill(8, 8, textRect.width() + 14, textRect.height() + 8);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setBrush(QColor(0, 0, 0, 175));
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(pill, 4, 4);
            p.setPen(QColor(242, 244, 248));
            p.drawText(pill, Qt::AlignCenter, m_badge);
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && m_onClicked)
        {
            m_onClicked();
        }
        QWidget::mousePressEvent(event);
    }

private:
    QImage m_frame;
    QPixmap m_poster;
    QString m_badge;
    std::function<void()> m_onClicked;
};

} // namespace StoryTemplates

namespace
{

constexpr const char *SETTING_STORY_TEMPLATE_CLI = "videoStoryTemplate/extractorCli";
constexpr const char *SETTING_LAST_VIDEO_DIR = "videoStoryTemplate/lastVideoDir";
constexpr const char *SETTING_LAST_TEMPLATE_ID = "videoStoryTemplate/lastTemplateId";

constexpr int ROLE_SCENE_IDX = Qt::UserRole + 1;
constexpr int ROLE_SUBSCENE_IDX = Qt::UserRole + 2; // -1 for Scene row, >= 0 for Subscene row

enum TreeColumns
{
    COL_ID = 0,
    COL_TIME = 1,
    COL_CLIP = 2,
    COL_TRANSCRIPT = 3,
    COL_EMOTION = 4,
    COL_SPEECH = 5,
    COL_SCENE_KIND = 6,
    COL_VIEW = 7,
    COL_COUNT = 8
};

QComboBox *makeEditablePresetCombo(const QStringList &presets, QWidget *parent)
{
    auto *cb = new QComboBox(parent);
    cb->setEditable(true);
    cb->setInsertPolicy(QComboBox::NoInsert);
    cb->addItem(QString{});
    cb->addItems(presets);
    cb->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cb->setMinimumContentsLength(10);
    return cb;
}

void setEditableComboText(QComboBox *cb, const QString &text)
{
    if (!cb) return;
    const QSignalBlocker b(cb);
    const int idx = cb->findText(text, Qt::MatchFixedString);
    if (idx >= 0)
    {
        cb->setCurrentIndex(idx);
    }
    else
    {
        cb->setEditText(text);
    }
}

QColor emotionTintColor(const QString &emotion)
{
    const QString e = emotion.toLower();
    if (e.contains(QLatin1String("shock")) || e.contains(QLatin1String("tension"))
        || e.contains(QLatin1String("humiliation")) || e.contains(QLatin1String("frustration")))
    {
        return QColor(195, 65, 65);
    }
    if (e.contains(QLatin1String("curiosity")) || e.contains(QLatin1String("suspense"))
        || e.contains(QLatin1String("discovery")) || e.contains(QLatin1String("surprise")))
    {
        return QColor(55, 115, 200);
    }
    if (e.contains(QLatin1String("triumph")) || e.contains(QLatin1String("awe"))
        || e.contains(QLatin1String("satisfaction")) || e.contains(QLatin1String("relief")))
    {
        return QColor(40, 145, 85);
    }
    if (e.contains(QLatin1String("desire")) || e.contains(QLatin1String("empathy"))
        || e.contains(QLatin1String("humor")))
    {
        return QColor(150, 85, 185);
    }
    return QColor(95, 105, 118);
}

QString formatSpanText(double startSec, double endSec)
{
    const double dur = qMax(0.0, endSec - startSec);
    return QStringLiteral("%1–%2 (%3s)")
        .arg(StoryTemplates::SrtParser::formatCompactTimestamp(startSec),
             StoryTemplates::SrtParser::formatCompactTimestamp(endSec),
             QString::number(dur, 'f', 1));
}

} // namespace

PaneVideoStoryTemplate::PaneVideoStoryTemplate(StoryTemplates::VideoStoryTemplateStore *store,
                                               const QList<AbstractCli *> &availableClis,
                                               QWidget *parent)
    : QWidget(parent)
    , m_store(store)
    , m_extractor(new StoryTemplates::VideoStoryExtractor(store, this))
    , m_clipSlicer(new StoryTemplates::VideoStoryExtractor(store, this))
    , m_saveTimer(new QTimer(this))
    , m_seekDebounceTimer(new QTimer(this))
{
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(300);
    connect(m_saveTimer, &QTimer::timeout, this, &PaneVideoStoryTemplate::_flushAutoSave);

    m_seekDebounceTimer->setSingleShot(true);
    m_seekDebounceTimer->setInterval(45);
    connect(m_seekDebounceTimer, &QTimer::timeout, this, &PaneVideoStoryTemplate::_applyScheduledSeek);

    connect(m_extractor, &StoryTemplates::VideoStoryExtractor::progressChanged, this,
            [this](int pct, const QString &msg) {
                m_progressBar->setVisible(true);
                m_progressBar->setValue(qBound(0, pct, 100));
                m_labelStatus->setText(msg);
            });
    connect(m_extractor, &StoryTemplates::VideoStoryExtractor::warningRaised,
            this, &PaneVideoStoryTemplate::_showWarningBanner);
    connect(m_clipSlicer, &StoryTemplates::VideoStoryExtractor::subsceneClipReady,
            this, &PaneVideoStoryTemplate::_onSubsceneClipReady);

    _buildUi();
    _setupShortcuts();
    setAvailableClis(availableClis);

    const QString lastId = QSettings().value(SETTING_LAST_TEMPLATE_ID).toString();
    _refreshTemplateCombo(lastId);
    if (!lastId.isEmpty() && loadTemplateById(lastId))
    {
        // Restored last opened template seamlessly.
    }
    else if (m_comboTemplates->count() > 0)
    {
        const QString firstId = m_comboTemplates->itemData(0).toString();
        if (!firstId.isEmpty())
        {
            loadTemplateById(firstId);
        }
    }
    else
    {
        _updateEditActionStates();
    }
}

PaneVideoStoryTemplate::~PaneVideoStoryTemplate()
{
    _flushAutoSave();
    m_extractor->cancel();
    m_clipSlicer->cancel();
    stopPlayback();
}

void PaneVideoStoryTemplate::hideEvent(QHideEvent *event)
{
    stopPlayback();
    QWidget::hideEvent(event);
}

void PaneVideoStoryTemplate::stopPlayback()
{
    if (m_mediaPlayer)
    {
        m_mediaPlayer->pause();
    }
}

void PaneVideoStoryTemplate::setAvailableClis(const QList<AbstractCli *> &clis)
{
    m_availableClis = clis;
    if (!m_comboCli)
    {
        return;
    }

    const QString prevSelected = m_comboCli->currentText().trimmed();
    const QString saved = QSettings().value(SETTING_STORY_TEMPLATE_CLI).toString();

    QSignalBlocker blocker(m_comboCli);
    m_comboCli->clear();
    for (AbstractCli *cli : clis)
    {
        if (!cli) continue;
        m_comboCli->addItem(cli->getName(), QVariant::fromValue(cli));
        m_comboCli->setItemData(m_comboCli->count() - 1, cli->getDescription(), Qt::ToolTipRole);
    }

    int restoredPrev = -1;
    int restoredSaved = -1;
    int preferredMultimodal = -1;
    for (int i = 0; i < clis.size(); ++i)
    {
        if (!clis[i]) continue;
        const QString name = clis[i]->getName();
        if (!prevSelected.isEmpty() && name == prevSelected)
        {
            restoredPrev = i;
        }
        if (!saved.isEmpty() && name == saved)
        {
            restoredSaved = i;
        }
        if (preferredMultimodal < 0
            && (name.contains(QLatin1String("Gemini"), Qt::CaseInsensitive)
                || name.contains(QLatin1String("Antigravity"), Qt::CaseInsensitive)))
        {
            preferredMultimodal = i;
        }
    }

    const int target = restoredPrev >= 0
        ? restoredPrev
        : (restoredSaved >= 0 ? restoredSaved : (preferredMultimodal >= 0 ? preferredMultimodal : 0));
    if (target >= 0 && target < m_comboCli->count())
    {
        m_comboCli->setCurrentIndex(target);
    }
}

void PaneVideoStoryTemplate::setSelectedCli(const QString &cliName)
{
    if (!m_comboCli || cliName.trimmed().isEmpty())
    {
        return;
    }
    const int idx = m_comboCli->findText(cliName.trimmed());
    if (idx >= 0)
    {
        QSignalBlocker b(m_comboCli);
        m_comboCli->setCurrentIndex(idx);
        QSettings().setValue(SETTING_STORY_TEMPLATE_CLI, cliName.trimmed());
    }
}

AbstractCli *PaneVideoStoryTemplate::selectedCli() const
{
    if (!m_comboCli || m_comboCli->currentIndex() < 0)
    {
        return nullptr;
    }
    return m_comboCli->currentData().value<AbstractCli *>();
}

void PaneVideoStoryTemplate::_buildUi()
{
    auto *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(6);

    // -------------------------------------------------------------------------
    // Row 1: Top CLI Selector + Open Video / Import .srt / Extract bar
    // -------------------------------------------------------------------------
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    auto *lblCli = new QLabel(tr("CLI:"), this);
    m_comboCli = new QComboBox(this);
    m_comboCli->setObjectName(QStringLiteral("comboStoryTemplateCli"));
    m_comboCli->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboCli->setMinimumContentsLength(14);
    m_comboCli->setToolTip(tr("AI CLI used to group camera cuts into scenes/subscenes and analyze emotions, speech, and camera views."));
    connect(m_comboCli, &QComboBox::currentIndexChanged, this, [this](int) {
        if (AbstractCli *cli = selectedCli())
        {
            QSettings().setValue(SETTING_STORY_TEMPLATE_CLI, cli->getName());
        }
    });

    m_btnOpenVideo = new QPushButton(tr("Open Video…"), this);
    m_btnOpenVideo->setObjectName(QStringLiteral("buttonOpenTemplateVideo"));
    m_btnOpenVideo->setToolTip(tr("Select a video file to inspect and extract into a reusable story template."));
    connect(m_btnOpenVideo, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onOpenVideo);

    m_btnImportSrt = new QPushButton(tr("Import .srt…"), this);
    m_btnImportSrt->setObjectName(QStringLiteral("buttonImportTemplateSrt"));
    m_btnImportSrt->setToolTip(tr("Optional: import a SubRip (.srt) subtitle file before or after extraction."));
    connect(m_btnImportSrt, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onImportSrt);

    auto *lblSens = new QLabel(tr("Cut sensitivity:"), this);
    m_spinSensitivity = new QDoubleSpinBox(this);
    m_spinSensitivity->setObjectName(QStringLiteral("spinCutSensitivity"));
    m_spinSensitivity->setRange(0.08, 0.70);
    m_spinSensitivity->setSingleStep(0.03);
    m_spinSensitivity->setDecimals(2);
    m_spinSensitivity->setValue(0.27);
    m_spinSensitivity->setToolTip(tr("FFmpeg scene-cut threshold (lower = detects subtler camera changes, higher = only strong cuts)."));

    m_btnExtract = new QPushButton(tr("Extract Scenes"), this);
    m_btnExtract->setObjectName(QStringLiteral("buttonExtractTemplate"));
    m_btnExtract->setStyleSheet(QStringLiteral("font-weight: bold;"));
    connect(m_btnExtract, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onExtractClicked);

    m_btnReanalyze = new QPushButton(tr("Re-analyze"), this);
    m_btnReanalyze->setObjectName(QStringLiteral("buttonReanalyzeTemplate"));
    m_btnReanalyze->setToolTip(tr("Re-run the selected CLI on existing camera cuts & transcript (no re-detection)."));
    connect(m_btnReanalyze, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onReanalyzeClicked);

    m_btnCancel = new QPushButton(tr("Cancel"), this);
    m_btnCancel->setObjectName(QStringLiteral("buttonCancelExtraction"));
    m_btnCancel->setVisible(false);
    connect(m_btnCancel, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onCancelClicked);

    topRow->addWidget(lblCli);
    topRow->addWidget(m_comboCli);
    topRow->addSpacing(8);
    topRow->addWidget(m_btnOpenVideo);
    topRow->addWidget(m_btnImportSrt);
    topRow->addWidget(lblSens);
    topRow->addWidget(m_spinSensitivity);
    topRow->addWidget(m_btnExtract);
    topRow->addWidget(m_btnReanalyze);
    topRow->addWidget(m_btnCancel);
    topRow->addStretch(1);
    rootLayout->addLayout(topRow);

    // -------------------------------------------------------------------------
    // Row 2: Saved Template Library Selector + Progress / Status
    // -------------------------------------------------------------------------
    auto *tplRow = new QHBoxLayout();
    tplRow->setSpacing(6);

    tplRow->addWidget(new QLabel(tr("Template:"), this));
    m_comboTemplates = new QComboBox(this);
    m_comboTemplates->setObjectName(QStringLiteral("comboSavedStoryTemplates"));
    m_comboTemplates->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboTemplates->setMinimumContentsLength(14);
    connect(m_comboTemplates, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_updatingUi || idx < 0) return;
        const QString id = m_comboTemplates->itemData(idx).toString();
        if (!id.isEmpty() && id != m_template.id)
        {
            _flushAutoSave();
            loadTemplateById(id);
        }
    });

    m_editTemplateName = new QLineEdit(this);
    m_editTemplateName->setObjectName(QStringLiteral("lineEditTemplateName"));
    m_editTemplateName->setPlaceholderText(tr("Template name"));
    m_editTemplateName->setMinimumWidth(90);
    m_editTemplateName->setMaximumWidth(200);
    connect(m_editTemplateName, &QLineEdit::textEdited, this, [this](const QString &txt) {
        if (m_updatingUi || m_template.id.isEmpty()) return;
        m_template.name = txt.trimmed();
        _scheduleAutoSave();
    });

    m_btnOpenFolder = new QPushButton(tr("Folder"), this);
    m_btnOpenFolder->setToolTip(tr("Open template directory (clips, keyframes, template.json, transcript.srt)"));
    connect(m_btnOpenFolder, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onOpenTemplateFolder);

    m_btnDeleteTemplate = new QPushButton(tr("Delete"), this);
    m_btnDeleteTemplate->setObjectName(QStringLiteral("buttonDeleteTemplate"));
    connect(m_btnDeleteTemplate, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onDeleteTemplateClicked);

    m_labelSourceInfo = new QLabel(this);
    m_labelSourceInfo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_labelSourceInfo->setStyleSheet(QStringLiteral("color: palette(placeholder-text);"));

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 100);
    m_progressBar->setMaximumWidth(140);
    m_progressBar->setMaximumHeight(18);
    m_progressBar->setVisible(false);

    m_labelStatus = new QLabel(this);
    m_labelStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_labelStatus->setStyleSheet(QStringLiteral("color: palette(link);"));

    tplRow->addWidget(m_comboTemplates);
    tplRow->addWidget(m_editTemplateName);
    tplRow->addWidget(m_btnOpenFolder);
    tplRow->addWidget(m_btnDeleteTemplate);
    tplRow->addWidget(m_labelSourceInfo, 1);
    tplRow->addWidget(m_progressBar);
    tplRow->addWidget(m_labelStatus);
    rootLayout->addLayout(tplRow);

    // Dismissible non-blocking warning banner
    auto *warnFrame = new QFrame(this);
    warnFrame->setFrameShape(QFrame::StyledPanel);
    warnFrame->setStyleSheet(
        QStringLiteral("QFrame { background-color: #3a2d12; border: 1px solid #b58900; border-radius: 4px; }"
                       "QLabel { color: #f6e3a1; }"));
    m_warningBanner = warnFrame;
    auto *warnLay = new QHBoxLayout(m_warningBanner);
    warnLay->setContentsMargins(8, 4, 8, 4);
    m_labelWarning = new QLabel(m_warningBanner);
    m_labelWarning->setWordWrap(true);
    auto *btnDismissWarn = new QToolButton(m_warningBanner);
    btnDismissWarn->setText(QStringLiteral("✕"));
    btnDismissWarn->setAutoRaise(true);
    connect(btnDismissWarn, &QToolButton::clicked, this, &PaneVideoStoryTemplate::_clearWarningBanner);
    warnLay->addWidget(m_labelWarning, 1);
    warnLay->addWidget(btnDismissWarn);
    m_warningBanner->setVisible(false);
    rootLayout->addWidget(m_warningBanner);

    // -------------------------------------------------------------------------
    // Main Splitter: Left (Tree + 1-click actions) | Right (Player + Inspector)
    // -------------------------------------------------------------------------
    auto *mainSplitter = new QSplitter(Qt::Horizontal, this);
    mainSplitter->setChildrenCollapsible(false);

    // LEFT PANEL
    auto *leftWidget = new QWidget(mainSplitter);
    auto *leftLay = new QVBoxLayout(leftWidget);
    leftLay->setContentsMargins(0, 0, 0, 0);
    leftLay->setSpacing(4);

    // 1-click structural toolbar (compact padding so tab fits cleanly inside 1220px screens; zero modals, full Undo/Redo)
    auto *editBar = new QHBoxLayout();
    editBar->setSpacing(3);
    const QString compactBtnStyle = QStringLiteral("QPushButton { padding: 2px 6px; }");

    m_btnMergePrev = new QPushButton(tr("Merge ↑"), leftWidget);
    m_btnMergePrev->setObjectName(QStringLiteral("buttonMergeSubscene"));
    m_btnMergePrev->setStyleSheet(compactBtnStyle);
    m_btnMergePrev->setToolTip(tr("Merge selected subscene with the previous subscene (Ctrl+M)"));
    connect(m_btnMergePrev, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onMergeWithPrevious);

    m_btnSplitPlayhead = new QPushButton(tr("Split"), leftWidget);
    m_btnSplitPlayhead->setObjectName(QStringLiteral("buttonSplitSubscene"));
    m_btnSplitPlayhead->setStyleSheet(compactBtnStyle);
    m_btnSplitPlayhead->setToolTip(tr("Split selected subscene at the current video playhead timestamp (Ctrl+K)"));
    connect(m_btnSplitPlayhead, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onSplitAtPlayhead);

    m_btnPromoteScene = new QPushButton(tr("New Scene"), leftWidget);
    m_btnPromoteScene->setObjectName(QStringLiteral("buttonPromoteScene"));
    m_btnPromoteScene->setStyleSheet(compactBtnStyle);
    m_btnPromoteScene->setToolTip(tr("Start a new Scene at this subscene (new phrase)"));
    connect(m_btnPromoteScene, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onPromoteToNewScene);

    m_btnJoinPrevScene = new QPushButton(tr("Join ↑"), leftWidget);
    m_btnJoinPrevScene->setObjectName(QStringLiteral("buttonJoinPrevScene"));
    m_btnJoinPrevScene->setStyleSheet(compactBtnStyle);
    m_btnJoinPrevScene->setToolTip(tr("Move this subscene into the previous Scene (same phrase)"));
    connect(m_btnJoinPrevScene, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onJoinPreviousScene);

    m_btnSnapStart = new QPushButton(tr("[Start"), leftWidget);
    m_btnSnapStart->setStyleSheet(compactBtnStyle);
    m_btnSnapStart->setToolTip(tr("Snap selected subscene start time to current playhead"));
    connect(m_btnSnapStart, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onSnapStartToPlayhead);

    m_btnSnapEnd = new QPushButton(tr("End]"), leftWidget);
    m_btnSnapEnd->setStyleSheet(compactBtnStyle);
    m_btnSnapEnd->setToolTip(tr("Snap selected subscene end time to current playhead"));
    connect(m_btnSnapEnd, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onSnapEndToPlayhead);

    m_btnDeleteSub = new QPushButton(tr("Del"), leftWidget);
    m_btnDeleteSub->setObjectName(QStringLiteral("buttonRemoveSubscene"));
    m_btnDeleteSub->setStyleSheet(compactBtnStyle);
    m_btnDeleteSub->setToolTip(tr("Remove selected subscene (Ctrl+Z to undo)"));
    connect(m_btnDeleteSub, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onDeleteSelectedSubscene);

    m_btnUndo = new QPushButton(tr("Undo"), leftWidget);
    m_btnUndo->setObjectName(QStringLiteral("buttonUndoTemplate"));
    m_btnUndo->setStyleSheet(compactBtnStyle);
    m_btnUndo->setToolTip(tr("Undo last structural edit (Ctrl+Z)"));
    connect(m_btnUndo, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onUndo);

    m_btnRedo = new QPushButton(tr("Redo"), leftWidget);
    m_btnRedo->setObjectName(QStringLiteral("buttonRedoTemplate"));
    m_btnRedo->setStyleSheet(compactBtnStyle);
    m_btnRedo->setToolTip(tr("Redo structural edit (Ctrl+Y)"));
    connect(m_btnRedo, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onRedo);

    editBar->addWidget(m_btnMergePrev);
    editBar->addWidget(m_btnSplitPlayhead);
    editBar->addWidget(m_btnPromoteScene);
    editBar->addWidget(m_btnJoinPrevScene);
    editBar->addWidget(m_btnSnapStart);
    editBar->addWidget(m_btnSnapEnd);
    editBar->addWidget(m_btnDeleteSub);
    editBar->addStretch(1);
    editBar->addWidget(m_btnUndo);
    editBar->addWidget(m_btnRedo);
    leftLay->addLayout(editBar);

    // Scene / Subscene Tree
    m_tree = new QTreeWidget(leftWidget);
    m_tree->setObjectName(QStringLiteral("treeVideoStoryScenes"));
    m_tree->setColumnCount(COL_COUNT);
    m_tree->setHeaderLabels({
        tr("Scene / Subscene"),
        tr("Time"),
        tr("Clip"),
        tr("Transcript"),
        tr("Emotional Goal"),
        tr("Speech"),
        tr("Scene Kind"),
        tr("View")
    });
    m_tree->setIconSize(QSize(56, 32));
    m_tree->setUniformRowHeights(false);
    m_tree->setAlternatingRowColors(true);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setExpandsOnDoubleClick(false);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->header()->setStretchLastSection(true);
    m_tree->header()->resizeSection(COL_ID, 155);
    m_tree->header()->resizeSection(COL_TIME, 125);
    m_tree->header()->resizeSection(COL_CLIP, 78);
    m_tree->header()->resizeSection(COL_TRANSCRIPT, 220);
    m_tree->header()->resizeSection(COL_EMOTION, 130);
    m_tree->header()->resizeSection(COL_SPEECH, 125);
    m_tree->header()->resizeSection(COL_SCENE_KIND, 125);
    m_tree->header()->resizeSection(COL_VIEW, 125);

    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *, QTreeWidgetItem *) { _onTreeSelectionChanged(); });
    connect(m_tree, &QTreeWidget::itemClicked, this,
            [this](QTreeWidgetItem *, int) { _playSelectedSegment(true); });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem *, int col) {
                if (col == COL_CLIP)
                {
                    _onOpenSelectedClipExternally();
                }
                else
                {
                    _playSelectedSegment(true);
                }
            });
    connect(m_tree, &QTreeWidget::customContextMenuRequested,
            this, &PaneVideoStoryTemplate::_onTreeContextMenu);

    leftLay->addWidget(m_tree, 1);

    // RIGHT PANEL: Vertical Splitter (Player Top + Inspector Bottom)
    auto *rightSplitter = new QSplitter(Qt::Vertical, mainSplitter);
    rightSplitter->setChildrenCollapsible(false);

    // --- Video Player Container ---
    auto *playerPanel = new QWidget(rightSplitter);
    auto *playerLay = new QVBoxLayout(playerPanel);
    playerLay->setContentsMargins(4, 0, 0, 4);
    playerLay->setSpacing(4);

    m_videoSurface = new StoryTemplates::TemplateVideoSurface(playerPanel);
    m_videoSurface->setClickHandler([this]() { _togglePlayPause(); });
    playerLay->addWidget(m_videoSurface, 1);

    m_mediaPlayer = new QMediaPlayer(this);
    m_audioOutput = new QAudioOutput(this);
    m_audioOutput->setVolume(0.85f);
    m_videoSink = new QVideoSink(this);
    m_mediaPlayer->setAudioOutput(m_audioOutput);
    m_mediaPlayer->setVideoSink(m_videoSink);

    connect(m_videoSink, &QVideoSink::videoFrameChanged, m_videoSurface,
            &StoryTemplates::TemplateVideoSurface::setVideoFrame);
    connect(m_mediaPlayer, &QMediaPlayer::positionChanged,
            this, &PaneVideoStoryTemplate::_onMediaPositionChanged);
    connect(m_mediaPlayer, &QMediaPlayer::durationChanged,
            this, &PaneVideoStoryTemplate::_onMediaDurationChanged);
    connect(m_mediaPlayer, &QMediaPlayer::playbackStateChanged, this,
            [this](QMediaPlayer::PlaybackState st) {
                m_btnPlayPause->setText(st == QMediaPlayer::PlayingState ? tr("Pause") : tr("Play"));
            });

    // Transport controls
    auto *ctrlRow = new QHBoxLayout();
    ctrlRow->setSpacing(3);

    m_btnPlayPause = new QPushButton(tr("Play"), playerPanel);
    m_btnPlayPause->setStyleSheet(compactBtnStyle);
    m_btnPlayPause->setMaximumWidth(56);
    connect(m_btnPlayPause, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_togglePlayPause);

    m_chkLoop = new QCheckBox(tr("Loop"), playerPanel);
    m_chkLoop->setChecked(true);
    m_chkLoop->setToolTip(tr("Automatically loop the selected scene/subscene segment."));

    m_chkFullVideo = new QCheckBox(tr("Full"), playerPanel);
    m_chkFullVideo->setToolTip(tr("Play the entire video freely without clamping to the selected scene/subscene."));
    connect(m_chkFullVideo, &QCheckBox::toggled, this, [this](bool full) {
        if (full && m_mediaDurationMs > 0)
        {
            const QSignalBlocker b(m_sliderSeek);
            m_sliderSeek->setRange(0, int(m_mediaDurationMs));
            m_sliderSeek->setValue(int(m_mediaPlayer->position()));
        }
        else if (!full && m_hasActiveSegment)
        {
            const QSignalBlocker b(m_sliderSeek);
            m_sliderSeek->setRange(int(m_segmentStartMs), int(qMax(m_segmentStartMs + 50, m_segmentEndMs)));
        }
    });

    m_btnMute = new QPushButton(tr("Mute"), playerPanel);
    m_btnMute->setStyleSheet(compactBtnStyle);
    m_btnMute->setCheckable(true);
    m_btnMute->setMaximumWidth(52);
    connect(m_btnMute, &QPushButton::toggled, this, [this](bool muted) {
        m_audioOutput->setMuted(muted);
        m_btnMute->setText(muted ? tr("Muted") : tr("Mute"));
    });

    m_sliderSeek = new QSlider(Qt::Horizontal, playerPanel);
    m_sliderSeek->setMinimumWidth(40);
    m_sliderSeek->setRange(0, 0);
    connect(m_sliderSeek, &QSlider::sliderPressed, this, [this]() { m_scrubbing = true; });
    connect(m_sliderSeek, &QSlider::sliderMoved, this, [this](int val) {
        m_mediaPlayer->setPosition(qint64(val));
        _updatePlayerTimeLabel(qint64(val));
    });
    connect(m_sliderSeek, &QSlider::sliderReleased, this, [this]() {
        m_scrubbing = false;
        m_mediaPlayer->setPosition(qint64(m_sliderSeek->value()));
    });

    m_labelPlayerTime = new QLabel(QStringLiteral("00:00.0/00:00.0"), playerPanel);
    m_labelPlayerTime->setStyleSheet(QStringLiteral("font-family: monospace;"));

    m_btnOpenClip = new QPushButton(tr("Clip"), playerPanel);
    m_btnOpenClip->setStyleSheet(compactBtnStyle);
    m_btnOpenClip->setToolTip(tr("Open the sliced small .mp4 clip in the system video player."));
    connect(m_btnOpenClip, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onOpenSelectedClipExternally);

    ctrlRow->addWidget(m_btnPlayPause);
    ctrlRow->addWidget(m_chkLoop);
    ctrlRow->addWidget(m_chkFullVideo);
    ctrlRow->addWidget(m_btnMute);
    ctrlRow->addWidget(m_sliderSeek, 1);
    ctrlRow->addWidget(m_labelPlayerTime);
    ctrlRow->addWidget(m_btnOpenClip);
    playerLay->addLayout(ctrlRow);

    // Keyframe Strip (Start / Mid / End thumbnails of selected subscene)
    auto *kfRow = new QHBoxLayout();
    kfRow->setSpacing(4);
    auto makeThumbLabel = [playerPanel](const QString &tip) {
        auto *lbl = new QLabel(playerPanel);
        lbl->setFixedSize(72, 42);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet(QStringLiteral("background: #1a1b1f; border: 1px solid #353840; border-radius: 3px; color: #888;"));
        lbl->setToolTip(tip);
        return lbl;
    };
    m_labelThumbStart = makeThumbLabel(tr("Start keyframe of selected subscene"));
    m_labelThumbMid = makeThumbLabel(tr("Middle keyframe of selected subscene"));
    m_labelThumbEnd = makeThumbLabel(tr("End keyframe of selected subscene"));
    kfRow->addWidget(new QLabel(tr("Frames:"), playerPanel));
    kfRow->addWidget(m_labelThumbStart);
    kfRow->addWidget(m_labelThumbMid);
    kfRow->addWidget(m_labelThumbEnd);
    kfRow->addStretch(1);
    playerLay->addLayout(kfRow);

    // --- Inspector Tabs (Selected Scene/Subscene + Overview/Full Transcript) ---
    m_inspectorTabs = new QTabWidget(rightSplitter);

    // Tab 1: Selected Scene / Subscene details
    auto *inspScroll = new QScrollArea(m_inspectorTabs);
    inspScroll->setWidgetResizable(true);
    inspScroll->setFrameShape(QFrame::NoFrame);
    auto *inspBody = new QWidget(inspScroll);
    auto *inspLay = new QVBoxLayout(inspBody);
    inspLay->setContentsMargins(6, 6, 6, 6);
    inspLay->setSpacing(6);

    m_labelInspectorHeader = new QLabel(tr("Select a scene or subscene in the tree"), inspBody);
    m_labelInspectorHeader->setStyleSheet(QStringLiteral("font-weight: bold;"));
    inspLay->addWidget(m_labelInspectorHeader);

    // Timing row
    auto *timeRow = new QHBoxLayout();
    m_spinStartSec = new QDoubleSpinBox(inspBody);
    m_spinStartSec->setRange(0.0, 86400.0);
    m_spinStartSec->setDecimals(2);
    m_spinStartSec->setSingleStep(0.10);
    m_spinStartSec->setSuffix(QStringLiteral(" s"));
    connect(m_spinStartSec, &QDoubleSpinBox::valueChanged, this, &PaneVideoStoryTemplate::_onTimingSpinChanged);

    m_spinEndSec = new QDoubleSpinBox(inspBody);
    m_spinEndSec->setRange(0.0, 86400.0);
    m_spinEndSec->setDecimals(2);
    m_spinEndSec->setSingleStep(0.10);
    m_spinEndSec->setSuffix(QStringLiteral(" s"));
    connect(m_spinEndSec, &QDoubleSpinBox::valueChanged, this, &PaneVideoStoryTemplate::_onTimingSpinChanged);

    m_labelDurationVal = new QLabel(QStringLiteral("0.00 s"), inspBody);
    timeRow->addWidget(new QLabel(tr("Start:"), inspBody));
    timeRow->addWidget(m_spinStartSec);
    timeRow->addWidget(new QLabel(tr("End:"), inspBody));
    timeRow->addWidget(m_spinEndSec);
    timeRow->addWidget(new QLabel(tr("Dur:"), inspBody));
    timeRow->addWidget(m_labelDurationVal);
    timeRow->addStretch(1);
    inspLay->addLayout(timeRow);

    auto *form = new QFormLayout();
    form->setSpacing(5);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    m_editTranscript = new QPlainTextEdit(inspBody);
    m_editTranscript->setObjectName(QStringLiteral("editInspectorTranscript"));
    m_editTranscript->setMaximumHeight(68);
    m_editTranscript->setPlaceholderText(tr("Spoken transcript for this scene / subscene…"));
    connect(m_editTranscript, &QPlainTextEdit::textChanged,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    form->addRow(tr("Transcript:"), m_editTranscript);

    m_comboEmotionalGoal = makeEditablePresetCombo(
        StoryTemplates::VideoStoryTemplate::emotionalGoalPresets(), inspBody);
    m_comboEmotionalGoal->setObjectName(QStringLiteral("comboInspectorEmotionalGoal"));
    connect(m_comboEmotionalGoal, &QComboBox::currentTextChanged,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    form->addRow(tr("Emotional goal:"), m_comboEmotionalGoal);

    m_editEmotionalNote = new QLineEdit(inspBody);
    m_editEmotionalNote->setPlaceholderText(tr("Why/how this beat creates that emotion…"));
    connect(m_editEmotionalNote, &QLineEdit::textEdited,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    form->addRow(tr("Emotion note:"), m_editEmotionalNote);

    m_comboSceneKind = makeEditablePresetCombo(
        StoryTemplates::VideoStoryTemplate::sceneKindPresets(), inspBody);
    m_comboSceneKind->setObjectName(QStringLiteral("comboInspectorSceneKind"));
    connect(m_comboSceneKind, &QComboBox::currentTextChanged,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    form->addRow(tr("Kind of scene:"), m_comboSceneKind);

    inspLay->addLayout(form);

    // Subscene-specific details (speech, view, camera motion, visual blueprint for Phase 2)
    m_subsceneOnlySection = new QWidget(inspBody);
    auto *subForm = new QFormLayout(m_subsceneOnlySection);
    subForm->setContentsMargins(0, 0, 0, 0);
    subForm->setSpacing(5);
    subForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    m_comboSpeechKind = makeEditablePresetCombo(
        StoryTemplates::VideoStoryTemplate::speechKindPresets(), m_subsceneOnlySection);
    m_comboSpeechKind->setObjectName(QStringLiteral("comboInspectorSpeechKind"));
    connect(m_comboSpeechKind, &QComboBox::currentTextChanged,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    subForm->addRow(tr("Kind of speech:"), m_comboSpeechKind);

    auto *speakerRow = new QHBoxLayout();
    m_editSpeaker = new QLineEdit(m_subsceneOnlySection);
    m_editSpeaker->setPlaceholderText(tr("Speaker (e.g. Protagonist)"));
    connect(m_editSpeaker, &QLineEdit::textEdited,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    m_editSpeechTone = new QLineEdit(m_subsceneOnlySection);
    m_editSpeechTone->setPlaceholderText(tr("Tone (e.g. urgent, ironic)"));
    connect(m_editSpeechTone, &QLineEdit::textEdited,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    speakerRow->addWidget(m_editSpeaker);
    speakerRow->addWidget(m_editSpeechTone);
    subForm->addRow(tr("Speaker / tone:"), speakerRow);

    m_comboViewKind = makeEditablePresetCombo(
        StoryTemplates::VideoStoryTemplate::viewKindPresets(), m_subsceneOnlySection);
    m_comboViewKind->setObjectName(QStringLiteral("comboInspectorViewKind"));
    connect(m_comboViewKind, &QComboBox::currentTextChanged,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    subForm->addRow(tr("Kind of view:"), m_comboViewKind);

    m_comboCameraMotion = makeEditablePresetCombo(
        StoryTemplates::VideoStoryTemplate::cameraMotionPresets(), m_subsceneOnlySection);
    connect(m_comboCameraMotion, &QComboBox::currentTextChanged,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    subForm->addRow(tr("Camera motion:"), m_comboCameraMotion);

    m_editActionSummary = new QLineEdit(m_subsceneOnlySection);
    m_editActionSummary->setPlaceholderText(tr("What happens visually in this camera shot…"));
    connect(m_editActionSummary, &QLineEdit::textEdited,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    subForm->addRow(tr("Visual action:"), m_editActionSummary);

    m_editSubjects = new QLineEdit(m_subsceneOnlySection);
    m_editSubjects->setPlaceholderText(tr("Subjects / faces / pose / clothing (for future cast swap)"));
    connect(m_editSubjects, &QLineEdit::textEdited,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    subForm->addRow(tr("Subjects:"), m_editSubjects);

    m_editBackground = new QLineEdit(m_subsceneOnlySection);
    m_editBackground->setPlaceholderText(tr("Location / background / lighting (for future background swap)"));
    connect(m_editBackground, &QLineEdit::textEdited,
            this, &PaneVideoStoryTemplate::_onInspectorFieldChanged);
    subForm->addRow(tr("Background:"), m_editBackground);

    inspLay->addWidget(m_subsceneOnlySection);
    inspLay->addStretch(1);
    inspScroll->setWidget(inspBody);
    m_inspectorTabs->addTab(inspScroll, tr("Scene / Subscene Details"));

    // Tab 2: Story Overview & Full SRT Transcript
    auto *overviewPage = new QWidget(m_inspectorTabs);
    auto *ovLay = new QVBoxLayout(overviewPage);
    ovLay->setContentsMargins(6, 6, 6, 6);
    ovLay->setSpacing(6);

    auto *ovForm = new QFormLayout();
    m_editLanguage = new QLineEdit(overviewPage);
    connect(m_editLanguage, &QLineEdit::textEdited, this, &PaneVideoStoryTemplate::_onOverviewFieldChanged);
    ovForm->addRow(tr("Language:"), m_editLanguage);

    m_editEmotionalArc = new QLineEdit(overviewPage);
    m_editEmotionalArc->setPlaceholderText(tr("e.g. Shock -> Tension -> Discovery -> Triumph"));
    connect(m_editEmotionalArc, &QLineEdit::textEdited, this, &PaneVideoStoryTemplate::_onOverviewFieldChanged);
    ovForm->addRow(tr("Emotional arc:"), m_editEmotionalArc);

    m_editOverallSummary = new QPlainTextEdit(overviewPage);
    m_editOverallSummary->setMaximumHeight(64);
    connect(m_editOverallSummary, &QPlainTextEdit::textChanged,
            this, &PaneVideoStoryTemplate::_onOverviewFieldChanged);
    ovForm->addRow(tr("Story summary:"), m_editOverallSummary);
    ovLay->addLayout(ovForm);

    auto *srtHeader = new QHBoxLayout();
    srtHeader->addWidget(new QLabel(tr("Timed Transcript (.srt):"), overviewPage));
    srtHeader->addStretch(1);
    m_btnExportSrt = new QPushButton(tr("Export .srt…"), overviewPage);
    connect(m_btnExportSrt, &QPushButton::clicked, this, &PaneVideoStoryTemplate::_onExportSrt);
    srtHeader->addWidget(m_btnExportSrt);
    ovLay->addLayout(srtHeader);

    m_textFullSrt = new QPlainTextEdit(overviewPage);
    m_textFullSrt->setReadOnly(true);
    m_textFullSrt->setStyleSheet(QStringLiteral("font-family: monospace;"));
    ovLay->addWidget(m_textFullSrt, 1);

    m_inspectorTabs->addTab(overviewPage, tr("Full Transcript & Arc"));

    mainSplitter->addWidget(leftWidget);
    mainSplitter->addWidget(rightSplitter);
    mainSplitter->setSizes({760, 520});
    rightSplitter->setSizes({320, 380});

    rootLayout->addWidget(mainSplitter, 1);
}

void PaneVideoStoryTemplate::_setupShortcuts()
{
    auto *scUndo = new QShortcut(QKeySequence::Undo, this);
    scUndo->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scUndo, &QShortcut::activated, this, &PaneVideoStoryTemplate::_onUndo);

    auto *scRedo = new QShortcut(QKeySequence::Redo, this);
    scRedo->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scRedo, &QShortcut::activated, this, &PaneVideoStoryTemplate::_onRedo);

    auto *scMerge = new QShortcut(QKeySequence(QStringLiteral("Ctrl+M")), this);
    scMerge->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scMerge, &QShortcut::activated, this, &PaneVideoStoryTemplate::_onMergeWithPrevious);

    auto *scSplit = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    scSplit->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scSplit, &QShortcut::activated, this, &PaneVideoStoryTemplate::_onSplitAtPlayhead);

    auto *scSpace = new QShortcut(QKeySequence(Qt::Key_Space), m_tree);
    scSpace->setContext(Qt::WidgetShortcut);
    connect(scSpace, &QShortcut::activated, this, &PaneVideoStoryTemplate::_togglePlayPause);
}

void PaneVideoStoryTemplate::_refreshTemplateCombo(const QString &selectId)
{
    if (!m_store || !m_comboTemplates)
    {
        return;
    }

    const QString targetId = selectId.isEmpty() ? m_template.id : selectId;
    const auto summaries = m_store->listTemplates();

    const QSignalBlocker b(m_comboTemplates);
    m_comboTemplates->clear();
    int matchIdx = -1;
    for (int i = 0; i < summaries.size(); ++i)
    {
        const auto &s = summaries[i];
        const QString label = QStringLiteral("%1 (%2 scenes / %3 shots · %4)")
            .arg(s.name)
            .arg(s.sceneCount)
            .arg(s.subsceneCount)
            .arg(StoryTemplates::SrtParser::formatCompactTimestamp(s.durationSec));
        m_comboTemplates->addItem(label, s.id);
        if (s.id == targetId)
        {
            matchIdx = i;
        }
    }
    if (matchIdx >= 0)
    {
        m_comboTemplates->setCurrentIndex(matchIdx);
    }
}

bool PaneVideoStoryTemplate::loadTemplateById(const QString &templateId)
{
    if (!m_store || templateId.trimmed().isEmpty())
    {
        return false;
    }
    StoryTemplates::VideoStoryTemplate loaded;
    QString err;
    if (!m_store->loadTemplate(templateId, &loaded, &err))
    {
        _showWarningBanner(err);
        return false;
    }

    m_clipSlicer->cancel();
    stopPlayback();
    m_videoSurface->clearFrame();
    m_loadedMediaPath.clear();
    m_hasActiveSegment = false;
    m_undoStack.clear();
    m_redoStack.clear();
    m_pixmapCache.clear();
    m_iconCache.clear();
    m_template = loaded;
    m_pendingVideoPath = loaded.sourceVideoPath;
    m_pendingSrtPath = loaded.srtRelPath.isEmpty()
        ? QString{}
        : m_store->resolveAssetPath(loaded.id, loaded.srtRelPath);

    QSettings().setValue(SETTING_LAST_TEMPLATE_ID, loaded.id);
    _clearWarningBanner();

    m_updatingUi = true;
    m_editTemplateName->setText(m_template.name);
    const QString videoBase = QFileInfo(m_template.sourceVideoPath).fileName();
    m_labelSourceInfo->setText(
        QStringLiteral("%1 · %2x%3 · %4%5")
            .arg(videoBase.isEmpty() ? tr("(no video)") : videoBase)
            .arg(m_template.width)
            .arg(m_template.height)
            .arg(StoryTemplates::SrtParser::formatCompactTimestamp(m_template.durationSec),
                 m_template.transcriptSource.isEmpty()
                     ? QString{}
                     : QStringLiteral(" · transcript: %1").arg(m_template.transcriptSource)));
    _refreshTemplateCombo(m_template.id);
    m_updatingUi = false;

    _syncOverviewTab();
    _rebuildTree(m_template.scenes.isEmpty() ? -1 : 0,
                 (!m_template.scenes.isEmpty() && !m_template.scenes[0].subscenes.isEmpty()) ? 0 : -1);

    // Pre-load source video ONCE so clicking scenes/subscenes seeks instantaneously.
    if (QFileInfo::exists(m_template.sourceVideoPath))
    {
        QString firstPoster;
        if (!m_template.scenes.isEmpty() && !m_template.scenes[0].subscenes.isEmpty())
        {
            firstPoster = m_template.scenes[0].subscenes[0].midFrameRelPath;
        }
        _loadMediaSourceIfNeeded(m_template.sourceVideoPath, firstPoster);
    }

    // Quietly slice any missing small clips in the background without blocking UI.
    _startBackgroundClipSlicing(m_template);

    emit templateSelected(m_template.id);
    return true;
}

void PaneVideoStoryTemplate::setTemplateForTesting(const StoryTemplates::VideoStoryTemplate &tpl)
{
    m_undoStack.clear();
    m_redoStack.clear();
    m_pixmapCache.clear();
    m_iconCache.clear();
    m_template = tpl;
    m_pendingVideoPath = tpl.sourceVideoPath;
    m_updatingUi = true;
    m_editTemplateName->setText(tpl.name);
    m_updatingUi = false;
    _syncOverviewTab();
    _rebuildTree(m_template.scenes.isEmpty() ? -1 : 0,
                 (!m_template.scenes.isEmpty() && !m_template.scenes[0].subscenes.isEmpty()) ? 0 : -1);
}

QIcon PaneVideoStoryTemplate::_cachedThumbnailIcon(const QString &relPath)
{
    if (relPath.isEmpty() || !m_store || m_template.id.isEmpty())
    {
        return {};
    }
    if (m_iconCache.contains(relPath))
    {
        return m_iconCache.value(relPath);
    }
    const QPixmap pm = _cachedThumbnailPixmap(relPath, QSize(56, 32));
    if (pm.isNull())
    {
        return {};
    }
    const QIcon icon(pm);
    m_iconCache.insert(relPath, icon);
    return icon;
}

QPixmap PaneVideoStoryTemplate::_cachedThumbnailPixmap(const QString &relPath, const QSize &targetSize)
{
    if (relPath.isEmpty() || !m_store || m_template.id.isEmpty())
    {
        return {};
    }
    QPixmap base = m_pixmapCache.value(relPath);
    if (base.isNull())
    {
        const QString fullPath = m_store->resolveAssetPath(m_template.id, relPath);
        if (!QFileInfo::exists(fullPath))
        {
            return {};
        }
        QImageReader reader(fullPath);
        reader.setAutoTransform(true);
        const QImage img = reader.read();
        if (img.isNull())
        {
            return {};
        }
        base = QPixmap::fromImage(img);
        m_pixmapCache.insert(relPath, base);
    }
    if (targetSize.isValid())
    {
        return base.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return base;
}

void PaneVideoStoryTemplate::_populateSceneItem(QTreeWidgetItem *item, int sceneIdx)
{
    if (!item || sceneIdx < 0 || sceneIdx >= m_template.scenes.size())
    {
        return;
    }
    const auto &sc = m_template.scenes[sceneIdx];
    const QString sceneLabel = sc.title.isEmpty()
        ? QStringLiteral("%1 (%2 shots)").arg(sc.id).arg(sc.subscenes.size())
        : QStringLiteral("%1 — %2").arg(sc.id, sc.title);

    item->setText(COL_ID, sceneLabel);
    item->setText(COL_TIME, formatSpanText(sc.startSec, sc.endSec));
    item->setText(COL_CLIP, tr("%1 clips").arg(sc.subscenes.size()));
    item->setText(COL_TRANSCRIPT, sc.phraseTranscript);
    item->setText(COL_EMOTION, sc.emotionalGoal);
    item->setText(COL_SPEECH, QString{});
    item->setText(COL_SCENE_KIND, sc.sceneKind);
    item->setText(COL_VIEW, QString{});

    item->setToolTip(COL_TRANSCRIPT, sc.phraseTranscript);
    item->setToolTip(COL_EMOTION, sc.emotionalGoalNote.isEmpty() ? sc.emotionalGoal : sc.emotionalGoalNote);

    QFont boldFont = item->font(COL_ID);
    boldFont.setBold(true);
    for (int col = 0; col < COL_COUNT; ++col)
    {
        item->setFont(col, boldFont);
        item->setBackground(col, QColor(42, 48, 60, 45));
    }
    if (!sc.emotionalGoal.isEmpty())
    {
        item->setForeground(COL_EMOTION, emotionTintColor(sc.emotionalGoal));
    }
    item->setData(COL_ID, ROLE_SCENE_IDX, sceneIdx);
    item->setData(COL_ID, ROLE_SUBSCENE_IDX, -1);
}

void PaneVideoStoryTemplate::_populateSubsceneItem(QTreeWidgetItem *item, int sceneIdx, int subIdx)
{
    if (!item || sceneIdx < 0 || sceneIdx >= m_template.scenes.size())
    {
        return;
    }
    const auto &sc = m_template.scenes[sceneIdx];
    if (subIdx < 0 || subIdx >= sc.subscenes.size())
    {
        return;
    }
    const auto &sub = sc.subscenes[subIdx];

    item->setText(COL_ID, sub.id);
    const QString thumbRel = !sub.midFrameRelPath.isEmpty() ? sub.midFrameRelPath : sub.startFrameRelPath;
    const QIcon icon = _cachedThumbnailIcon(thumbRel);
    if (!icon.isNull())
    {
        item->setIcon(COL_ID, icon);
    }

    item->setText(COL_TIME, formatSpanText(sub.startSec, sub.endSec));

    const bool hasClip = !sub.clipRelPath.isEmpty() && m_store
        && QFileInfo::exists(m_store->resolveAssetPath(m_template.id, sub.clipRelPath));
    item->setText(COL_CLIP, hasClip ? QFileInfo(sub.clipRelPath).fileName() : tr("…"));
    item->setToolTip(COL_CLIP, hasClip
        ? tr("Double-click to open %1 externally").arg(sub.clipRelPath)
        : tr("Small clip will be sliced in background; playback seeks instantaneously."));

    item->setText(COL_TRANSCRIPT, sub.transcript);
    item->setToolTip(COL_TRANSCRIPT, sub.transcript);

    item->setText(COL_EMOTION, sub.emotionalGoal);
    item->setToolTip(COL_EMOTION, sub.emotionalGoalNote.isEmpty()
        ? sub.emotionalGoal
        : QStringLiteral("%1 — %2").arg(sub.emotionalGoal, sub.emotionalGoalNote));
    if (!sub.emotionalGoal.isEmpty())
    {
        item->setForeground(COL_EMOTION, emotionTintColor(sub.emotionalGoal));
    }

    const QString speechCol = sub.speaker.isEmpty()
        ? sub.speechKind
        : QStringLiteral("%1 (%2)").arg(sub.speechKind, sub.speaker);
    item->setText(COL_SPEECH, speechCol);
    item->setToolTip(COL_SPEECH, sub.speechTone.isEmpty() ? speechCol : speechCol + QStringLiteral(" · ") + sub.speechTone);

    item->setText(COL_SCENE_KIND, sub.sceneKind);
    item->setToolTip(COL_SCENE_KIND, sub.actionSummary.isEmpty() ? sub.sceneKind : sub.actionSummary);

    const QString viewCol = (sub.cameraMotion.isEmpty() || sub.cameraMotion == QLatin1String("Static"))
        ? sub.viewKind
        : QStringLiteral("%1 · %2").arg(sub.viewKind, sub.cameraMotion);
    item->setText(COL_VIEW, viewCol);

    item->setData(COL_ID, ROLE_SCENE_IDX, sceneIdx);
    item->setData(COL_ID, ROLE_SUBSCENE_IDX, subIdx);
}

void PaneVideoStoryTemplate::_rebuildTree(int selectSceneIdx, int selectSubIdx)
{
    m_updatingUi = true;
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();

    QTreeWidgetItem *itemToSelect = nullptr;
    for (int sIdx = 0; sIdx < m_template.scenes.size(); ++sIdx)
    {
        auto *scItem = new QTreeWidgetItem(m_tree);
        _populateSceneItem(scItem, sIdx);
        scItem->setExpanded(true);
        if (sIdx == selectSceneIdx && selectSubIdx < 0)
        {
            itemToSelect = scItem;
        }
        const auto &sc = m_template.scenes[sIdx];
        for (int subIdx = 0; subIdx < sc.subscenes.size(); ++subIdx)
        {
            auto *subItem = new QTreeWidgetItem(scItem);
            _populateSubsceneItem(subItem, sIdx, subIdx);
            if (sIdx == selectSceneIdx && subIdx == selectSubIdx)
            {
                itemToSelect = subItem;
            }
        }
    }

    if (itemToSelect)
    {
        m_tree->setCurrentItem(itemToSelect);
    }
    m_tree->setUpdatesEnabled(true);
    m_updatingUi = false;

    _syncInspectorFromSelection();
    _updateEditActionStates();
}

void PaneVideoStoryTemplate::_updateSingleTreeNode(int sceneIdx, int subIdx)
{
    if (sceneIdx < 0 || sceneIdx >= m_tree->topLevelItemCount())
    {
        return;
    }
    QTreeWidgetItem *scItem = m_tree->topLevelItem(sceneIdx);
    _populateSceneItem(scItem, sceneIdx);
    if (subIdx >= 0 && subIdx < scItem->childCount())
    {
        _populateSubsceneItem(scItem->child(subIdx), sceneIdx, subIdx);
    }
}

void PaneVideoStoryTemplate::_selectedIndices(int *outSceneIdx, int *outSubIdx) const
{
    int sIdx = -1;
    int subIdx = -1;
    if (const QTreeWidgetItem *item = m_tree ? m_tree->currentItem() : nullptr)
    {
        sIdx = item->data(COL_ID, ROLE_SCENE_IDX).toInt();
        subIdx = item->data(COL_ID, ROLE_SUBSCENE_IDX).toInt();
    }
    if (outSceneIdx) *outSceneIdx = sIdx;
    if (outSubIdx) *outSubIdx = subIdx;
}

void PaneVideoStoryTemplate::_selectTreeIndices(int sceneIdx, int subIdx)
{
    if (sceneIdx < 0 || sceneIdx >= m_tree->topLevelItemCount())
    {
        return;
    }
    QTreeWidgetItem *scItem = m_tree->topLevelItem(sceneIdx);
    if (subIdx >= 0 && subIdx < scItem->childCount())
    {
        m_tree->setCurrentItem(scItem->child(subIdx));
    }
    else
    {
        m_tree->setCurrentItem(scItem);
    }
}

void PaneVideoStoryTemplate::_syncInspectorFromSelection()
{
    int sIdx = -1;
    int subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);

    const bool validScene = (sIdx >= 0 && sIdx < m_template.scenes.size());
    const bool validSub = validScene && (subIdx >= 0 && subIdx < m_template.scenes[sIdx].subscenes.size());

    m_updatingUi = true;
    m_spinStartSec->setEnabled(validSub);
    m_spinEndSec->setEnabled(validSub);
    m_editTranscript->setEnabled(validScene);
    m_comboEmotionalGoal->setEnabled(validScene);
    m_editEmotionalNote->setEnabled(validScene);
    m_comboSceneKind->setEnabled(validScene);
    m_subsceneOnlySection->setVisible(validSub);

    if (validSub)
    {
        const auto &sub = m_template.scenes[sIdx].subscenes[subIdx];
        m_labelInspectorHeader->setText(
            tr("Subscene %1  (Scene %2)").arg(sub.id, m_template.scenes[sIdx].id));
        m_spinStartSec->setValue(sub.startSec);
        m_spinEndSec->setValue(sub.endSec);
        m_labelDurationVal->setText(QStringLiteral("%1 s").arg(QString::number(sub.durationSec(), 'f', 2)));
        m_editTranscript->setPlainText(sub.transcript);
        setEditableComboText(m_comboEmotionalGoal, sub.emotionalGoal);
        m_editEmotionalNote->setText(sub.emotionalGoalNote);
        setEditableComboText(m_comboSceneKind, sub.sceneKind);
        setEditableComboText(m_comboSpeechKind, sub.speechKind);
        m_editSpeaker->setText(sub.speaker);
        m_editSpeechTone->setText(sub.speechTone);
        setEditableComboText(m_comboViewKind, sub.viewKind);
        setEditableComboText(m_comboCameraMotion, sub.cameraMotion);
        m_editActionSummary->setText(sub.actionSummary);
        m_editSubjects->setText(sub.subjectsDescription);
        m_editBackground->setText(sub.backgroundDescription);
        _updateKeyframesStrip(sIdx, subIdx);
    }
    else if (validScene)
    {
        const auto &sc = m_template.scenes[sIdx];
        m_labelInspectorHeader->setText(
            tr("Scene %1  (%2 subscenes)").arg(sc.id).arg(sc.subscenes.size()));
        m_spinStartSec->setValue(sc.startSec);
        m_spinEndSec->setValue(sc.endSec);
        m_labelDurationVal->setText(QStringLiteral("%1 s").arg(QString::number(sc.durationSec(), 'f', 2)));
        m_editTranscript->setPlainText(sc.phraseTranscript);
        setEditableComboText(m_comboEmotionalGoal, sc.emotionalGoal);
        m_editEmotionalNote->setText(sc.emotionalGoalNote);
        setEditableComboText(m_comboSceneKind, sc.sceneKind);
        _updateKeyframesStrip(sIdx, sc.subscenes.isEmpty() ? -1 : 0);
    }
    else
    {
        m_labelInspectorHeader->setText(tr("Select a scene or subscene in the tree"));
        m_spinStartSec->setValue(0.0);
        m_spinEndSec->setValue(0.0);
        m_labelDurationVal->setText(QStringLiteral("0.00 s"));
        m_editTranscript->clear();
        setEditableComboText(m_comboEmotionalGoal, {});
        m_editEmotionalNote->clear();
        setEditableComboText(m_comboSceneKind, {});
        _updateKeyframesStrip(-1, -1);
    }
    m_updatingUi = false;
}

void PaneVideoStoryTemplate::_syncOverviewTab()
{
    m_updatingUi = true;
    m_editLanguage->setText(m_template.language);
    m_editEmotionalArc->setText(m_template.emotionalArcSummary);
    m_editOverallSummary->setPlainText(m_template.overallSummary);
    m_textFullSrt->setPlainText(
        m_template.transcriptCues.isEmpty()
            ? tr("(No timed transcript yet — import an .srt file or extract with a multimodal CLI)")
            : StoryTemplates::SrtParser::toSrt(m_template.transcriptCues));
    m_btnExportSrt->setEnabled(!m_template.transcriptCues.isEmpty());
    m_updatingUi = false;
}

void PaneVideoStoryTemplate::_updateKeyframesStrip(int sceneIdx, int subIdx)
{
    auto showThumb = [this](QLabel *lbl, const QString &relPath, const QString &fallbackLabel) {
        const QPixmap pm = _cachedThumbnailPixmap(relPath, lbl->size());
        if (!pm.isNull())
        {
            lbl->setPixmap(pm);
            lbl->setText(QString{});
        }
        else
        {
            lbl->setPixmap(QPixmap());
            lbl->setText(fallbackLabel);
        }
    };

    if (sceneIdx >= 0 && sceneIdx < m_template.scenes.size()
        && subIdx >= 0 && subIdx < m_template.scenes[sceneIdx].subscenes.size())
    {
        const auto &sub = m_template.scenes[sceneIdx].subscenes[subIdx];
        showThumb(m_labelThumbStart, sub.startFrameRelPath, tr("Start"));
        showThumb(m_labelThumbMid, sub.midFrameRelPath, tr("Mid"));
        showThumb(m_labelThumbEnd, sub.endFrameRelPath, tr("End"));
    }
    else
    {
        showThumb(m_labelThumbStart, {}, tr("Start"));
        showThumb(m_labelThumbMid, {}, tr("Mid"));
        showThumb(m_labelThumbEnd, {}, tr("End"));
    }
}

void PaneVideoStoryTemplate::_updateEditActionStates()
{
    int sIdx = -1;
    int subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);

    const bool hasTpl = !m_template.id.isEmpty();
    const bool validSub = (sIdx >= 0 && sIdx < m_template.scenes.size()
                           && subIdx >= 0 && subIdx < m_template.scenes[sIdx].subscenes.size());
    const bool canMerge = validSub && (subIdx > 0 || sIdx > 0);
    const bool canPromote = validSub && (subIdx > 0);
    const bool canJoinPrev = validSub && (sIdx > 0);

    m_btnExtract->setEnabled(!m_busy && (!m_pendingVideoPath.isEmpty() || !m_template.sourceVideoPath.isEmpty()));
    m_btnReanalyze->setEnabled(!m_busy && hasTpl && !m_template.scenes.isEmpty());
    m_btnOpenFolder->setEnabled(hasTpl);
    m_btnDeleteTemplate->setEnabled(!m_busy && hasTpl);

    m_btnMergePrev->setEnabled(!m_busy && canMerge);
    m_btnSplitPlayhead->setEnabled(!m_busy && validSub);
    m_btnPromoteScene->setEnabled(!m_busy && canPromote);
    m_btnJoinPrevScene->setEnabled(!m_busy && canJoinPrev);
    m_btnSnapStart->setEnabled(!m_busy && validSub);
    m_btnSnapEnd->setEnabled(!m_busy && validSub);
    m_btnDeleteSub->setEnabled(!m_busy && validSub);
    m_btnUndo->setEnabled(!m_busy && !m_undoStack.isEmpty());
    m_btnRedo->setEnabled(!m_busy && !m_redoStack.isEmpty());
    m_btnOpenClip->setEnabled(validSub);
}

// =============================================================================
// Zero-Lag Video Player (Single-Load + Instant Seek & Segment Loop)
// =============================================================================

void PaneVideoStoryTemplate::_loadMediaSourceIfNeeded(const QString &mediaPath, const QString &posterPath)
{
    if (!posterPath.isEmpty())
    {
        m_videoSurface->setPosterPixmap(_cachedThumbnailPixmap(posterPath, m_videoSurface->size()));
    }
    if (mediaPath.isEmpty() || !QFileInfo::exists(mediaPath))
    {
        return;
    }
    if (m_loadedMediaPath == mediaPath)
    {
        return;
    }
    m_loadedMediaPath = mediaPath;
    m_mediaDurationMs = qRound64(m_template.durationSec * 1000.0);
    m_mediaPlayer->setSource(QUrl::fromLocalFile(mediaPath));
}

void PaneVideoStoryTemplate::_playSelectedSegment(bool autoPlay)
{
    int sIdx = -1;
    int subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || sIdx >= m_template.scenes.size())
    {
        return;
    }

    const auto &sc = m_template.scenes[sIdx];
    double startSec = sc.startSec;
    double endSec = sc.endSec;
    QString badge = QStringLiteral("%1 · %2").arg(sc.id, formatSpanText(startSec, endSec));
    QString posterRel;
    QString fallbackClipPath;

    if (subIdx >= 0 && subIdx < sc.subscenes.size())
    {
        const auto &sub = sc.subscenes[subIdx];
        startSec = sub.startSec;
        endSec = sub.endSec;
        badge = QStringLiteral("%1 · %2 · %3")
            .arg(sub.id, formatSpanText(startSec, endSec), sub.emotionalGoal);
        posterRel = !sub.midFrameRelPath.isEmpty() ? sub.midFrameRelPath : sub.startFrameRelPath;
        if (!sub.clipRelPath.isEmpty() && m_store)
        {
            fallbackClipPath = m_store->resolveAssetPath(m_template.id, sub.clipRelPath);
        }
    }
    else if (!sc.subscenes.isEmpty())
    {
        posterRel = !sc.subscenes[0].midFrameRelPath.isEmpty()
            ? sc.subscenes[0].midFrameRelPath
            : sc.subscenes[0].startFrameRelPath;
    }

    m_videoSurface->setOverlayBadge(badge);

    // Prefer seeking inside the already-loaded source video (zero decoder teardown lag!).
    if (QFileInfo::exists(m_template.sourceVideoPath))
    {
        _loadMediaSourceIfNeeded(m_template.sourceVideoPath, posterRel);
        const qint64 sMs = qMax<qint64>(0, qRound64(startSec * 1000.0));
        const qint64 eMs = qMax<qint64>(sMs + 50, qRound64(endSec * 1000.0));
        _scheduleSeekPlayback(sMs, eMs, autoPlay, posterRel);
    }
    else if (!fallbackClipPath.isEmpty() && QFileInfo::exists(fallbackClipPath))
    {
        // Source moved/missing: fall back to the standalone small clip.
        _loadMediaSourceIfNeeded(fallbackClipPath, posterRel);
        _scheduleSeekPlayback(0, qMax<qint64>(50, qRound64((endSec - startSec) * 1000.0)), autoPlay, posterRel);
    }
}

void PaneVideoStoryTemplate::_scheduleSeekPlayback(qint64 startMs, qint64 endMs,
                                                   bool autoPlay, const QString &posterPath)
{
    m_pendingSeekStartMs = startMs;
    m_pendingSeekEndMs = endMs;
    m_pendingSeekAutoPlay = autoPlay;
    m_pendingSeekPoster = posterPath;

    // Paint cached poster immediately (0ms visual feedback while debouncing rapid key navigation).
    if (!posterPath.isEmpty())
    {
        m_videoSurface->setPosterPixmap(_cachedThumbnailPixmap(posterPath, m_videoSurface->size()));
    }
    m_seekDebounceTimer->start();
}

void PaneVideoStoryTemplate::_applyScheduledSeek()
{
    m_segmentStartMs = m_pendingSeekStartMs;
    m_segmentEndMs = qMax(m_segmentStartMs + 50, m_pendingSeekEndMs);
    m_hasActiveSegment = true;

    if (!m_chkFullVideo->isChecked())
    {
        const QSignalBlocker b(m_sliderSeek);
        m_sliderSeek->setRange(int(m_segmentStartMs), int(m_segmentEndMs));
        m_sliderSeek->setValue(int(m_segmentStartMs));
    }

    if (m_mediaPlayer->source().isValid())
    {
        m_mediaPlayer->setPosition(m_segmentStartMs);
        if (m_pendingSeekAutoPlay)
        {
            m_mediaPlayer->play();
        }
    }
    _updatePlayerTimeLabel(m_segmentStartMs);
}

void PaneVideoStoryTemplate::_onMediaPositionChanged(qint64 posMs)
{
    if (!m_scrubbing)
    {
        const QSignalBlocker b(m_sliderSeek);
        m_sliderSeek->setValue(int(qBound(qint64(m_sliderSeek->minimum()),
                                          posMs,
                                          qint64(m_sliderSeek->maximum()))));
    }
    _updatePlayerTimeLabel(posMs);

    if (m_hasActiveSegment && !m_chkFullVideo->isChecked()
        && m_mediaPlayer->playbackState() == QMediaPlayer::PlayingState
        && posMs >= m_segmentEndMs - 25)
    {
        if (m_chkLoop->isChecked())
        {
            m_mediaPlayer->setPosition(m_segmentStartMs);
        }
        else
        {
            m_mediaPlayer->pause();
            m_mediaPlayer->setPosition(m_segmentStartMs);
        }
    }
}

void PaneVideoStoryTemplate::_onMediaDurationChanged(qint64 durMs)
{
    if (durMs > 0)
    {
        m_mediaDurationMs = durMs;
        if (m_chkFullVideo->isChecked() || !m_hasActiveSegment)
        {
            const QSignalBlocker b(m_sliderSeek);
            m_sliderSeek->setRange(0, int(durMs));
        }
    }
}

void PaneVideoStoryTemplate::_togglePlayPause()
{
    if (!m_mediaPlayer->source().isValid())
    {
        return;
    }
    if (m_mediaPlayer->playbackState() == QMediaPlayer::PlayingState)
    {
        m_mediaPlayer->pause();
    }
    else
    {
        if (m_hasActiveSegment && !m_chkFullVideo->isChecked())
        {
            const qint64 pos = m_mediaPlayer->position();
            if (pos < m_segmentStartMs || pos >= m_segmentEndMs - 30)
            {
                m_mediaPlayer->setPosition(m_segmentStartMs);
            }
        }
        m_mediaPlayer->play();
    }
}

void PaneVideoStoryTemplate::_updatePlayerTimeLabel(qint64 posMs)
{
    const qint64 endMs = (!m_chkFullVideo->isChecked() && m_hasActiveSegment)
        ? m_segmentEndMs
        : qMax<qint64>(m_mediaDurationMs, qRound64(m_template.durationSec * 1000.0));
    m_labelPlayerTime->setText(
        QStringLiteral("%1 / %2")
            .arg(StoryTemplates::SrtParser::formatCompactTimestamp(posMs / 1000.0),
                 StoryTemplates::SrtParser::formatCompactTimestamp(endMs / 1000.0)));
}

qint64 PaneVideoStoryTemplate::_currentPlayheadMs() const
{
    if (!m_mediaPlayer)
    {
        return 0;
    }
    const qint64 pos = m_mediaPlayer->position();
    // If playing a fallback sliced clip instead of the full source video, offset by selected subscene start.
    if (!m_loadedMediaPath.isEmpty() && m_loadedMediaPath != m_template.sourceVideoPath)
    {
        int sIdx = -1, subIdx = -1;
        _selectedIndices(&sIdx, &subIdx);
        if (sIdx >= 0 && sIdx < m_template.scenes.size()
            && subIdx >= 0 && subIdx < m_template.scenes[sIdx].subscenes.size())
        {
            return qRound64(m_template.scenes[sIdx].subscenes[subIdx].startSec * 1000.0) + pos;
        }
    }
    return pos;
}

// =============================================================================
// Extraction, Open Video & Import SRT
// =============================================================================

void PaneVideoStoryTemplate::_onOpenVideo()
{
    const QString startDir = QSettings().value(SETTING_LAST_VIDEO_DIR, QDir::homePath()).toString();
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Open Reference Video"),
        startDir,
        tr("Video Files (*.mp4 *.mov *.mkv *.webm *.avi *.m4v);;All Files (*)"));
    if (path.isEmpty())
    {
        return;
    }

    const QFileInfo fi(path);
    QSettings().setValue(SETTING_LAST_VIDEO_DIR, fi.absolutePath());
    m_pendingVideoPath = fi.absoluteFilePath();

    // Zero-extra-click convenience: auto-detect sibling .srt with matching base name if present.
    const QString siblingSrt = fi.absoluteDir().absoluteFilePath(fi.completeBaseName() + QStringLiteral(".srt"));
    if (QFileInfo::exists(siblingSrt))
    {
        m_pendingSrtPath = siblingSrt;
        m_labelStatus->setText(tr("Video ready (+ auto-detected %1). Click Extract Scenes.")
                                   .arg(QFileInfo(siblingSrt).fileName()));
    }
    else
    {
        m_pendingSrtPath.clear();
        m_labelStatus->setText(tr("Video ready: %1. Click Extract Scenes (or Import .srt first).")
                                   .arg(fi.fileName()));
    }

    m_labelSourceInfo->setText(fi.fileName());
    m_hasActiveSegment = false;
    m_videoSurface->setOverlayBadge(fi.fileName());
    _loadMediaSourceIfNeeded(m_pendingVideoPath);
    m_mediaPlayer->play();
    _updateEditActionStates();
}

void PaneVideoStoryTemplate::_onImportSrt()
{
    const QString startDir = !m_pendingVideoPath.isEmpty()
        ? QFileInfo(m_pendingVideoPath).absolutePath()
        : QSettings().value(SETTING_LAST_VIDEO_DIR, QDir::homePath()).toString();
    const QString path = QFileDialog::getOpenFileName(
        this,
        tr("Import Subtitle File (.srt / .vtt)"),
        startDir,
        tr("Subtitle Files (*.srt *.vtt);;All Files (*)"));
    if (path.isEmpty())
    {
        return;
    }

    QString parseErr;
    const auto cues = StoryTemplates::SrtParser::parseFile(path, &parseErr);
    if (cues.isEmpty())
    {
        _showWarningBanner(parseErr.isEmpty() ? tr("No cues found in subtitle file.") : parseErr);
        return;
    }

    m_pendingSrtPath = path;
    _clearWarningBanner();

    // If a template is already open, align the imported .srt immediately (zero extra clicks!).
    if (!m_template.id.isEmpty() && !m_template.scenes.isEmpty() && m_store)
    {
        _pushUndoSnapshot();
        QString copyErr;
        const QString rel = m_store->importSrtFile(m_template.id, path, &copyErr);
        if (!rel.isEmpty())
        {
            m_template.srtRelPath = rel;
        }
        m_template.applyTranscriptCues(cues, QStringLiteral("srt"));
        int sIdx = -1, subIdx = -1;
        _selectedIndices(&sIdx, &subIdx);
        _rebuildTree(sIdx, subIdx);
        _syncOverviewTab();
        _scheduleAutoSave();
        m_labelStatus->setText(
            tr("Imported %1 cues from %2 — transcripts updated (click Re-analyze to re-group scenes/emotions).")
                .arg(cues.size()).arg(QFileInfo(path).fileName()));
    }
    else
    {
        m_labelStatus->setText(
            tr("Loaded %1 subtitle cues from %2 — will be used during extraction.")
                .arg(cues.size()).arg(QFileInfo(path).fileName()));
    }
}

void PaneVideoStoryTemplate::_onExportSrt()
{
    if (m_template.transcriptCues.isEmpty())
    {
        return;
    }
    const QString suggested = QDir(QFileInfo(m_template.sourceVideoPath).absolutePath())
        .absoluteFilePath((m_template.name.isEmpty() ? QStringLiteral("transcript") : m_template.name)
                          + QStringLiteral(".srt"));
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export Transcript (.srt)"), suggested, tr("SubRip Subtitles (*.srt)"));
    if (path.isEmpty())
    {
        return;
    }
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly))
    {
        f.write(StoryTemplates::SrtParser::toSrt(m_template.transcriptCues).toUtf8());
        if (f.commit())
        {
            m_labelStatus->setText(tr("Exported %1").arg(QFileInfo(path).fileName()));
        }
    }
}

void PaneVideoStoryTemplate::_onExtractClicked()
{
    if (m_busy)
    {
        return;
    }
    const QString videoPath = !m_pendingVideoPath.isEmpty() ? m_pendingVideoPath : m_template.sourceVideoPath;
    if (videoPath.isEmpty() || !QFileInfo::exists(videoPath))
    {
        _onOpenVideo();
        return;
    }

    _flushAutoSave();
    m_clipSlicer->cancel();
    _clearWarningBanner();

    StoryTemplates::ExtractionOptions opts;
    opts.sourceVideoPath = videoPath;
    opts.importedSrtPath = m_pendingSrtPath;
    opts.sceneThreshold = m_spinSensitivity->value();
    opts.minShotSec = 0.35;

    _setBusy(true, tr("Starting extraction…"));
    m_activeExtractTask = std::make_unique<QCoro::Task<void>>(_taskExtract(opts, selectedCli()));
}

void PaneVideoStoryTemplate::_onReanalyzeClicked()
{
    if (m_busy || m_template.id.isEmpty() || m_template.scenes.isEmpty())
    {
        return;
    }
    AbstractCli *cli = selectedCli();
    if (!cli)
    {
        _showWarningBanner(tr("Select an AI CLI in the top dropdown before re-analyzing."));
        return;
    }
    _flushAutoSave();
    _clearWarningBanner();
    _setBusy(true, tr("Re-analyzing with %1…").arg(cli->getName()));
    m_activeExtractTask = std::make_unique<QCoro::Task<void>>(_taskReanalyze(m_template, cli));
}

void PaneVideoStoryTemplate::_onCancelClicked()
{
    m_extractor->cancel();
    m_clipSlicer->cancel();
    m_labelStatus->setText(tr("Cancelling…"));
}

QCoro::Task<void> PaneVideoStoryTemplate::_taskExtract(StoryTemplates::ExtractionOptions opts, AbstractCli *cli)
{
    QPointer<PaneVideoStoryTemplate> self(this);
    const auto res = co_await m_extractor->extract(opts, cli);
    if (!self)
    {
        co_return;
    }
    _setBusy(false);

    if (res.cancelled)
    {
        m_labelStatus->setText(tr("Extraction cancelled."));
        co_return;
    }
    if (!res.ok)
    {
        _showWarningBanner(res.errorMessage.isEmpty() ? tr("Extraction failed.") : res.errorMessage);
        m_labelStatus->setText(tr("Extraction failed."));
        co_return;
    }

    if (!res.warningMessage.isEmpty())
    {
        _showWarningBanner(res.warningMessage);
    }

    loadTemplateById(res.storyTemplate.id);
    m_labelStatus->setText(
        tr("Ready: %1 scenes, %2 subscenes (slicing clips in background…)")
            .arg(res.storyTemplate.scenes.size())
            .arg(res.storyTemplate.totalSubsceneCount()));
}

QCoro::Task<void> PaneVideoStoryTemplate::_taskReanalyze(StoryTemplates::VideoStoryTemplate tpl, AbstractCli *cli)
{
    QPointer<PaneVideoStoryTemplate> self(this);
    const auto res = co_await m_extractor->reanalyzeAnnotations(tpl, cli);
    if (!self)
    {
        co_return;
    }
    _setBusy(false);

    if (res.cancelled)
    {
        m_labelStatus->setText(tr("Re-analysis cancelled."));
        co_return;
    }
    if (!res.ok)
    {
        _showWarningBanner(res.errorMessage.isEmpty() ? tr("Re-analysis failed.") : res.errorMessage);
        co_return;
    }
    if (!res.warningMessage.isEmpty())
    {
        _showWarningBanner(res.warningMessage);
    }

    _pushUndoSnapshot();
    loadTemplateById(res.storyTemplate.id);
    m_labelStatus->setText(
        tr("Re-analyzed: %1 scenes, %2 subscenes.")
            .arg(res.storyTemplate.scenes.size())
            .arg(res.storyTemplate.totalSubsceneCount()));
}

void PaneVideoStoryTemplate::_startBackgroundClipSlicing(const StoryTemplates::VideoStoryTemplate &tpl)
{
    if (!m_store || tpl.id.isEmpty() || tpl.scenes.isEmpty() || !QFileInfo::exists(tpl.sourceVideoPath))
    {
        return;
    }

    // Fast path: skip launching a background task if all clips & keyframes are already on disk.
    bool needsWork = false;
    for (const auto &sc : tpl.scenes)
    {
        for (const auto &sub : sc.subscenes)
        {
            if (sub.clipRelPath.isEmpty()
                || !QFileInfo::exists(m_store->resolveAssetPath(tpl.id, sub.clipRelPath))
                || sub.midFrameRelPath.isEmpty()
                || !QFileInfo::exists(m_store->resolveAssetPath(tpl.id, sub.midFrameRelPath)))
            {
                needsWork = true;
                break;
            }
        }
        if (needsWork) break;
    }
    if (!needsWork)
    {
        return;
    }

    if (m_slicingRunning)
    {
        // Never overwrite an in-flight QCoro::Task; cancel it and queue the latest template.
        m_pendingSliceTpl = tpl;
        m_hasPendingSliceTpl = true;
        m_clipSlicer->cancel();
        return;
    }

    m_slicingRunning = true;
    m_hasPendingSliceTpl = false;
    m_clipSlicer->resetCancel();
    m_activeSliceTask = std::make_unique<QCoro::Task<void>>(_taskSliceClips(tpl));
}

QCoro::Task<void> PaneVideoStoryTemplate::_taskSliceClips(StoryTemplates::VideoStoryTemplate tpl)
{
    QPointer<PaneVideoStoryTemplate> self(this);
    const bool updated = co_await m_clipSlicer->ensureClipsAndKeyframes(tpl);
    if (!self)
    {
        co_return;
    }
    m_slicingRunning = false;
    if (m_hasPendingSliceTpl)
    {
        const auto nextTpl = m_pendingSliceTpl;
        m_hasPendingSliceTpl = false;
        QTimer::singleShot(0, this, [this, nextTpl]() { _startBackgroundClipSlicing(nextTpl); });
        co_return;
    }
    if (updated && tpl.id == m_template.id && !m_busy)
    {
        _scheduleAutoSave();
        m_labelStatus->setText(tr("All small clips ready (%1 subscenes).").arg(m_template.totalSubsceneCount()));
    }
}

void PaneVideoStoryTemplate::_onSubsceneClipReady(const QString &templateId,
                                                  int sceneIdx,
                                                  int subIdx,
                                                  const QString &clipRelPath,
                                                  const QString &startFrameRelPath,
                                                  const QString &midFrameRelPath,
                                                  const QString &endFrameRelPath)
{
    if (templateId != m_template.id)
    {
        return;
    }
    if (sceneIdx < 0 || sceneIdx >= m_template.scenes.size())
    {
        return;
    }
    auto &sc = m_template.scenes[sceneIdx];
    if (subIdx < 0 || subIdx >= sc.subscenes.size())
    {
        return;
    }
    auto &sub = sc.subscenes[subIdx];
    sub.clipRelPath = clipRelPath;
    if (!startFrameRelPath.isEmpty()) sub.startFrameRelPath = startFrameRelPath;
    if (!midFrameRelPath.isEmpty()) sub.midFrameRelPath = midFrameRelPath;
    if (!endFrameRelPath.isEmpty()) sub.endFrameRelPath = endFrameRelPath;

    _updateSingleTreeNode(sceneIdx, subIdx);

    int selS = -1, selSub = -1;
    _selectedIndices(&selS, &selSub);
    if (selS == sceneIdx && selSub == subIdx)
    {
        _updateKeyframesStrip(sceneIdx, subIdx);
    }
}

void PaneVideoStoryTemplate::_onDeleteTemplateClicked()
{
    if (m_busy || !m_store || m_template.id.isEmpty())
    {
        return;
    }
    const auto ans = QMessageBox::question(
        this,
        tr("Delete Video Story Template"),
        tr("Delete saved template '%1' and its extracted clips?").arg(m_template.name));
    if (ans != QMessageBox::Yes)
    {
        return;
    }

    m_clipSlicer->cancel();
    stopPlayback();
    const QString delId = m_template.id;
    m_template = StoryTemplates::VideoStoryTemplate{};
    m_undoStack.clear();
    m_redoStack.clear();
    m_pixmapCache.clear();
    m_iconCache.clear();
    m_store->deleteTemplate(delId);

    _refreshTemplateCombo();
    if (m_comboTemplates->count() > 0)
    {
        loadTemplateById(m_comboTemplates->itemData(0).toString());
    }
    else
    {
        m_tree->clear();
        m_editTemplateName->clear();
        m_labelSourceInfo->clear();
        _syncInspectorFromSelection();
        _syncOverviewTab();
        _updateEditActionStates();
    }
}

void PaneVideoStoryTemplate::_onOpenTemplateFolder()
{
    if (!m_store || m_template.id.isEmpty())
    {
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_store->templateDir(m_template.id).absolutePath()));
}

void PaneVideoStoryTemplate::_onOpenSelectedClipExternally()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (!m_store || sIdx < 0 || sIdx >= m_template.scenes.size())
    {
        return;
    }
    QString targetPath;
    if (subIdx >= 0 && subIdx < m_template.scenes[sIdx].subscenes.size())
    {
        const QString rel = m_template.scenes[sIdx].subscenes[subIdx].clipRelPath;
        if (!rel.isEmpty())
        {
            targetPath = m_store->resolveAssetPath(m_template.id, rel);
        }
    }
    if (targetPath.isEmpty() || !QFileInfo::exists(targetPath))
    {
        targetPath = m_template.sourceVideoPath;
    }
    if (!targetPath.isEmpty() && QFileInfo::exists(targetPath))
    {
        QDesktopServices::openUrl(QUrl::fromLocalFile(targetPath));
    }
}

// =============================================================================
// Tree Selection, Inline Inspector Edits & Auto-Save
// =============================================================================

void PaneVideoStoryTemplate::_onTreeSelectionChanged()
{
    if (m_updatingUi)
    {
        return;
    }
    _syncInspectorFromSelection();
    _updateEditActionStates();
    _playSelectedSegment(true);
}

void PaneVideoStoryTemplate::_onTreeContextMenu(const QPoint &pos)
{
    QTreeWidgetItem *item = m_tree->itemAt(pos);
    if (!item)
    {
        return;
    }
    m_tree->setCurrentItem(item);

    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    const bool validSub = (sIdx >= 0 && sIdx < m_template.scenes.size()
                           && subIdx >= 0 && subIdx < m_template.scenes[sIdx].subscenes.size());

    QMenu menu(this);
    menu.addAction(tr("Play Selected"), this, [this]() { _playSelectedSegment(true); });
    if (validSub)
    {
        menu.addAction(tr("Open Small Clip Externally"), this, &PaneVideoStoryTemplate::_onOpenSelectedClipExternally);
        menu.addSeparator();
        QAction *actMerge = menu.addAction(tr("Merge with Previous Subscene (Ctrl+M)"),
                                           this, &PaneVideoStoryTemplate::_onMergeWithPrevious);
        actMerge->setEnabled(subIdx > 0 || sIdx > 0);
        menu.addAction(tr("Split at Playhead (Ctrl+K)"), this, &PaneVideoStoryTemplate::_onSplitAtPlayhead);
        QAction *actPromote = menu.addAction(tr("Promote to New Scene (New Phrase)"),
                                             this, &PaneVideoStoryTemplate::_onPromoteToNewScene);
        actPromote->setEnabled(subIdx > 0);
        QAction *actJoin = menu.addAction(tr("Join Previous Scene (Same Phrase)"),
                                          this, &PaneVideoStoryTemplate::_onJoinPreviousScene);
        actJoin->setEnabled(sIdx > 0);
        menu.addSeparator();
        menu.addAction(tr("Set Start = Playhead"), this, &PaneVideoStoryTemplate::_onSnapStartToPlayhead);
        menu.addAction(tr("Set End = Playhead"), this, &PaneVideoStoryTemplate::_onSnapEndToPlayhead);
        menu.addSeparator();
        menu.addAction(tr("Remove Subscene"), this, &PaneVideoStoryTemplate::_onDeleteSelectedSubscene);
    }
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void PaneVideoStoryTemplate::_onInspectorFieldChanged()
{
    if (m_updatingUi)
    {
        return;
    }
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || sIdx >= m_template.scenes.size())
    {
        return;
    }

    auto &sc = m_template.scenes[sIdx];
    if (subIdx >= 0 && subIdx < sc.subscenes.size())
    {
        auto &sub = sc.subscenes[subIdx];
        sub.transcript = m_editTranscript->toPlainText().trimmed();
        sub.emotionalGoal = m_comboEmotionalGoal->currentText().trimmed();
        sub.emotionalGoalNote = m_editEmotionalNote->text().trimmed();
        sub.sceneKind = m_comboSceneKind->currentText().trimmed();
        sub.speechKind = m_comboSpeechKind->currentText().trimmed();
        sub.speaker = m_editSpeaker->text().trimmed();
        sub.speechTone = m_editSpeechTone->text().trimmed();
        sub.viewKind = m_comboViewKind->currentText().trimmed();
        sub.cameraMotion = m_comboCameraMotion->currentText().trimmed();
        sub.actionSummary = m_editActionSummary->text().trimmed();
        sub.subjectsDescription = m_editSubjects->text().trimmed();
        sub.backgroundDescription = m_editBackground->text().trimmed();

        // Keep parent scene combined phrase refreshed live.
        QStringList phraseParts;
        for (const auto &s : sc.subscenes)
        {
            if (!s.transcript.trimmed().isEmpty())
            {
                phraseParts << s.transcript.trimmed();
            }
        }
        sc.phraseTranscript = phraseParts.join(QLatin1Char(' ')).simplified();
    }
    else
    {
        sc.phraseTranscript = m_editTranscript->toPlainText().trimmed();
        sc.emotionalGoal = m_comboEmotionalGoal->currentText().trimmed();
        sc.emotionalGoalNote = m_editEmotionalNote->text().trimmed();
        sc.sceneKind = m_comboSceneKind->currentText().trimmed();
    }

    _updateSingleTreeNode(sIdx, subIdx);
    _scheduleAutoSave();
}

void PaneVideoStoryTemplate::_onOverviewFieldChanged()
{
    if (m_updatingUi || m_template.id.isEmpty())
    {
        return;
    }
    m_template.language = m_editLanguage->text().trimmed();
    m_template.emotionalArcSummary = m_editEmotionalArc->text().trimmed();
    m_template.overallSummary = m_editOverallSummary->toPlainText().trimmed();
    _scheduleAutoSave();
}

void PaneVideoStoryTemplate::_onTimingSpinChanged()
{
    if (m_updatingUi)
    {
        return;
    }
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || sIdx >= m_template.scenes.size())
    {
        return;
    }
    auto &sc = m_template.scenes[sIdx];
    if (subIdx < 0 || subIdx >= sc.subscenes.size())
    {
        return;
    }

    auto &sub = sc.subscenes[subIdx];
    const double newStart = m_spinStartSec->value();
    const double newEnd = qMax(newStart + 0.10, m_spinEndSec->value());
    if (std::abs(newStart - sub.startSec) < 0.005 && std::abs(newEnd - sub.endSec) < 0.005)
    {
        return;
    }
    sub.startSec = newStart;
    sub.endSec = newEnd;
    sub.clipRelPath.clear();
    m_template.reindexAndSyncBounds(false);

    m_labelDurationVal->setText(QStringLiteral("%1 s").arg(QString::number(sub.durationSec(), 'f', 2)));
    _updateSingleTreeNode(sIdx, subIdx);
    _playSelectedSegment(false);
    _scheduleAutoSave();
}

void PaneVideoStoryTemplate::_scheduleAutoSave()
{
    if (m_template.id.isEmpty())
    {
        return;
    }
    m_hasDirtyChanges = true;
    m_saveTimer->start();
}

void PaneVideoStoryTemplate::_flushAutoSave()
{
    if (!m_hasDirtyChanges || !m_store || m_template.id.isEmpty())
    {
        return;
    }
    m_saveTimer->stop();
    m_hasDirtyChanges = false;
    QString err;
    if (m_store->saveTemplate(m_template, &err))
    {
        _refreshTemplateCombo(m_template.id);
        emit templateModified(m_template.id);
    }
}

// =============================================================================
// One-Click Structural Edits + Undo / Redo (Zero Modal Friction)
// =============================================================================

void PaneVideoStoryTemplate::_pushUndoSnapshot()
{
    m_undoStack.append(m_template);
    if (m_undoStack.size() > 40)
    {
        m_undoStack.removeFirst();
    }
    m_redoStack.clear();
    _updateEditActionStates();
}

void PaneVideoStoryTemplate::_onUndo()
{
    if (m_busy || m_undoStack.isEmpty())
    {
        return;
    }
    m_redoStack.append(m_template);
    m_template = m_undoStack.takeLast();
    _rebuildTree(m_template.scenes.isEmpty() ? -1 : 0,
                 (!m_template.scenes.isEmpty() && !m_template.scenes[0].subscenes.isEmpty()) ? 0 : -1);
    _syncOverviewTab();
    _scheduleAutoSave();
    m_labelStatus->setText(tr("Undid last change."));
}

void PaneVideoStoryTemplate::_onRedo()
{
    if (m_busy || m_redoStack.isEmpty())
    {
        return;
    }
    m_undoStack.append(m_template);
    m_template = m_redoStack.takeLast();
    _rebuildTree(m_template.scenes.isEmpty() ? -1 : 0,
                 (!m_template.scenes.isEmpty() && !m_template.scenes[0].subscenes.isEmpty()) ? 0 : -1);
    _syncOverviewTab();
    _scheduleAutoSave();
    m_labelStatus->setText(tr("Redid change."));
}

void PaneVideoStoryTemplate::_onMergeWithPrevious()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || subIdx < 0)
    {
        return;
    }
    _pushUndoSnapshot();
    int newS = sIdx, newSub = subIdx;
    if (!m_template.mergeSubsceneWithPrevious(sIdx, subIdx, &newS, &newSub))
    {
        m_undoStack.removeLast();
        return;
    }
    _rebuildTree(newS, newSub);
    _playSelectedSegment(true);
    _scheduleAutoSave();
    _startBackgroundClipSlicing(m_template);
    m_labelStatus->setText(tr("Merged subscenes (Ctrl+Z to undo)."));
}

void PaneVideoStoryTemplate::_onSplitAtPlayhead()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || sIdx >= m_template.scenes.size())
    {
        return;
    }
    const auto &sc = m_template.scenes[sIdx];
    if (subIdx < 0 || subIdx >= sc.subscenes.size())
    {
        return;
    }

    const auto &sub = sc.subscenes[subIdx];
    double splitSec = _currentPlayheadMs() / 1000.0;
    // If playhead isn't comfortably inside this subscene, split cleanly at its midpoint.
    if (splitSec <= sub.startSec + 0.15 || splitSec >= sub.endSec - 0.15)
    {
        splitSec = 0.5 * (sub.startSec + sub.endSec);
    }

    _pushUndoSnapshot();
    int newS = sIdx, newSub = subIdx;
    if (!m_template.splitSubsceneAt(sIdx, subIdx, splitSec, &newS, &newSub))
    {
        m_undoStack.removeLast();
        m_labelStatus->setText(tr("Subscene is too short to split."));
        return;
    }
    _rebuildTree(newS, newSub);
    _playSelectedSegment(true);
    _scheduleAutoSave();
    _startBackgroundClipSlicing(m_template);
    m_labelStatus->setText(
        tr("Split at %1 (Ctrl+Z to undo).")
            .arg(StoryTemplates::SrtParser::formatCompactTimestamp(splitSec)));
}

void PaneVideoStoryTemplate::_onPromoteToNewScene()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || subIdx <= 0)
    {
        return;
    }
    _pushUndoSnapshot();
    int newS = sIdx, newSub = subIdx;
    if (!m_template.promoteSubsceneToNewScene(sIdx, subIdx, &newS, &newSub))
    {
        m_undoStack.removeLast();
        return;
    }
    _rebuildTree(newS, newSub);
    _scheduleAutoSave();
    m_labelStatus->setText(tr("Promoted to new scene (Ctrl+Z to undo)."));
}

void PaneVideoStoryTemplate::_onJoinPreviousScene()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx <= 0 || subIdx < 0)
    {
        return;
    }
    _pushUndoSnapshot();
    int newS = sIdx, newSub = subIdx;
    if (!m_template.joinSubsceneWithPreviousScene(sIdx, subIdx, &newS, &newSub))
    {
        m_undoStack.removeLast();
        return;
    }
    _rebuildTree(newS, newSub);
    _scheduleAutoSave();
    m_labelStatus->setText(tr("Joined previous scene (Ctrl+Z to undo)."));
}

void PaneVideoStoryTemplate::_onSnapStartToPlayhead()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || sIdx >= m_template.scenes.size()
        || subIdx < 0 || subIdx >= m_template.scenes[sIdx].subscenes.size())
    {
        return;
    }
    const double t = _currentPlayheadMs() / 1000.0;
    auto &sub = m_template.scenes[sIdx].subscenes[subIdx];
    if (t >= sub.endSec - 0.10)
    {
        return;
    }
    _pushUndoSnapshot();
    sub.startSec = t;
    sub.clipRelPath.clear();
    m_template.reindexAndSyncBounds(false);
    _syncInspectorFromSelection();
    _updateSingleTreeNode(sIdx, subIdx);
    _playSelectedSegment(false);
    _scheduleAutoSave();
}

void PaneVideoStoryTemplate::_onSnapEndToPlayhead()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || sIdx >= m_template.scenes.size()
        || subIdx < 0 || subIdx >= m_template.scenes[sIdx].subscenes.size())
    {
        return;
    }
    const double t = _currentPlayheadMs() / 1000.0;
    auto &sub = m_template.scenes[sIdx].subscenes[subIdx];
    if (t <= sub.startSec + 0.10)
    {
        return;
    }
    _pushUndoSnapshot();
    sub.endSec = t;
    sub.clipRelPath.clear();
    m_template.reindexAndSyncBounds(false);
    _syncInspectorFromSelection();
    _updateSingleTreeNode(sIdx, subIdx);
    _playSelectedSegment(false);
    _scheduleAutoSave();
}

void PaneVideoStoryTemplate::_onDeleteSelectedSubscene()
{
    int sIdx = -1, subIdx = -1;
    _selectedIndices(&sIdx, &subIdx);
    if (sIdx < 0 || subIdx < 0)
    {
        return;
    }
    _pushUndoSnapshot();
    int newS = -1, newSub = -1;
    if (!m_template.deleteSubscene(sIdx, subIdx, &newS, &newSub))
    {
        m_undoStack.removeLast();
        return;
    }
    _rebuildTree(newS, newSub);
    _scheduleAutoSave();
    m_labelStatus->setText(tr("Removed subscene (Ctrl+Z to undo)."));
}

void PaneVideoStoryTemplate::_setBusy(bool busy, const QString &statusText)
{
    m_busy = busy;
    m_btnOpenVideo->setEnabled(!busy);
    m_btnImportSrt->setEnabled(!busy);
    m_comboCli->setEnabled(!busy);
    m_comboTemplates->setEnabled(!busy);
    m_spinSensitivity->setEnabled(!busy);
    m_btnCancel->setVisible(busy);
    m_progressBar->setVisible(busy);
    if (busy)
    {
        m_progressBar->setValue(0);
    }
    if (!statusText.isEmpty())
    {
        m_labelStatus->setText(statusText);
    }
    _updateEditActionStates();
}

void PaneVideoStoryTemplate::_showWarningBanner(const QString &message)
{
    if (message.trimmed().isEmpty())
    {
        return;
    }
    m_labelWarning->setText(message);
    m_warningBanner->setVisible(true);
}

void PaneVideoStoryTemplate::_clearWarningBanner()
{
    m_warningBanner->setVisible(false);
    m_labelWarning->clear();
}
