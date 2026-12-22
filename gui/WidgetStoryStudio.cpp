// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "WidgetStoryStudio.h"

#include "AbstractCli.h"
#include "DialogEditProductDetails.h"
#include "model/research/ResearchStore.h"
#include "model/storytelling/StoryPlanner.h"
#include "model/storytelling/StoryDevelopment.h"
#include "model/storytelling/DramaDirection.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/UpgradeOverlayComposer.h"

#include <QAudioDevice>
#include <QAudioOutput>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QIcon>
#include <QImageReader>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmapCache>
#include <QMediaDevices>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoFrame>
#include <QVideoSink>

// Pure Qt software video surface driven by QVideoSink::videoFrameChanged.
// Avoids Qt 6.8 QVideoWidget / QVideoWindow native X11 child-window black-screen
// compositing bugs inside nested QSplitter / QTabWidget / QStackedWidget layouts.
class StoryVideoSurface : public QWidget
{
public:
    explicit StoryVideoSurface(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("storyVideoSurface"));
        setMinimumSize(180, 110);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setCursor(Qt::PointingHandCursor);
        setToolTip(QObject::tr("Click video to Play / Pause"));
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

    void setPosterImage(const QString &imagePath)
    {
        if (imagePath.isEmpty() || !QFileInfo::exists(imagePath))
        {
            m_poster = QImage();
            update();
            return;
        }
        QImageReader reader(imagePath);
        reader.setAutoTransform(true);
        const QSize orig = reader.size();
        if (orig.isValid() && (orig.width() > 720 || orig.height() > 720))
        {
            reader.setScaledSize(orig.scaled(720, 720, Qt::KeepAspectRatio));
        }
        m_poster = reader.read();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(0x0b, 0x0e, 0x14));
        const QImage &src = !m_frame.isNull() ? m_frame : m_poster;
        if (src.isNull())
        {
            p.setPen(QColor(0x9c, 0xa3, 0xaf));
            p.drawText(rect(), Qt::AlignCenter, QObject::tr("Select a clip above or click ▶ Play"));
            return;
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QSize targetSize = src.size().scaled(rect().size(), Qt::KeepAspectRatio);
        const QRect dst(
            rect().x() + (rect().width() - targetSize.width()) / 2,
            rect().y() + (rect().height() - targetSize.height()) / 2,
            targetSize.width(),
            targetSize.height());
        p.drawImage(dst, src);
    }

    void mousePressEvent(QMouseEvent *ev) override
    {
        if (ev && ev->button() == Qt::LeftButton && m_onClicked)
        {
            m_onClicked();
        }
        QWidget::mousePressEvent(ev);
    }

private:
    QImage m_frame;
    QImage m_poster;
    std::function<void()> m_onClicked;
};

namespace {

QPixmap loadScaledThumb(const QString &path, int w, int h)
{
    const QFileInfo file(path);
    if (path.isEmpty() || !file.isFile())
    {
        return {};
    }
    // Shot updates refresh the whole filmstrip. Reuse the scaled result until a
    // new take or keyframe replaces the file, including at the same path.
    const QString key = QStringLiteral("StoryStudio:%1x%2:%3:%4:%5")
        .arg(w).arg(h).arg(file.lastModified().toMSecsSinceEpoch()).arg(file.size()).arg(file.absoluteFilePath());
    QPixmap thumb;
    if (QPixmapCache::find(key, &thumb))
    {
        return thumb;
    }
    QImageReader r(path);
    r.setAutoTransform(true);
    const QSize orig = r.size();
    if (orig.isValid() && (orig.width() > w * 2 || orig.height() > h * 2))
    {
        r.setScaledSize(orig.scaled(w, h, Qt::KeepAspectRatio));
    }
    const QImage img = r.read();
    if (img.isNull())
    {
        return {};
    }
    thumb = QPixmap::fromImage(img.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    QPixmapCache::insert(key, thumb);
    return thumb;
}

void setPreviewPixmap(QLabel *lbl, const QString &path, const QString &emptyText, int w, int h)
{
    if (!lbl) return;
    const QPixmap pm = loadScaledThumb(path, w, h);
    if (!pm.isNull())
    {
        lbl->setText(QString{});
        lbl->setPixmap(pm);
    }
    else
    {
        lbl->setPixmap(QPixmap{});
        lbl->setText(emptyText);
    }
}

QString formatMs(qint64 ms)
{
    if (ms < 0) ms = 0;
    const int sec = int(ms / 1000);
    const int tenths = int((ms % 1000) / 100);
    return QStringLiteral("%1:%2.%3")
        .arg(sec / 60, 2, 10, QLatin1Char('0'))
        .arg(sec % 60, 2, 10, QLatin1Char('0'))
        .arg(tenths);
}

void makeCompactCombo(QComboBox *combo, int minChars = 12)
{
    if (!combo) return;
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(minChars);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QScrollArea *wrapInScrollArea(QWidget *page, QWidget *parent)
{
    auto *scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidget(page);
    return scroll;
}

} // namespace

class StoryFramePreview final : public QPushButton
{
public:
    explicit StoryFramePreview(QWidget *parent) : QPushButton(parent)
    {
        setMinimumSize(104, 110);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        setStyleSheet(QStringLiteral(
            "QPushButton { background: #141821; border: 1px solid #2b3245; border-radius: 6px; color: #9ca3af; padding: 0; }"
            "QPushButton:enabled:hover, QPushButton:focus { border-color: #93c5fd; }"));
        connect(this, &QPushButton::clicked, this, [this]() {
            const QSize bounds = screen()->availableGeometry().size() * 0.85;
            const auto image = loadScaledThumb(m_path, bounds.width(), bounds.height());
            if (image.isNull()) return;
            auto *dialog = new QDialog(this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setWindowTitle(accessibleName());
            auto *layout = new QVBoxLayout(dialog);
            layout->setSizeConstraint(QLayout::SetFixedSize);
            auto *label = new QLabel(dialog);
            label->setPixmap(image);
            layout->addWidget(label);
            dialog->open();
        });
    }

    void setFrame(const QString &path, const QString &caption, const QString &placeholder)
    {
        const auto image = loadScaledThumb(path, 480, 640);
        m_path = path;
        setAccessibleName(caption);
        setEnabled(!image.isNull());
        setCursor(image.isNull() ? Qt::ArrowCursor : Qt::PointingHandCursor);
        setToolTip(image.isNull() ? QString{} : tr("Click to enlarge"));
        setText(image.isNull() ? placeholder : QString{});
        setIcon(image.isNull() ? QIcon{} : QIcon(image));
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QPushButton::resizeEvent(event);
        setIconSize(size() - QSize(8, 8));
    }

private:
    QString m_path;
};

WidgetStoryStudio::WidgetStoryStudio(const QList<AbstractCli *> &availableClis,
                                     TableGenerationSettings *generationSettings,
                                     ResearchStore *researchStore,
                                     QWidget *parent)
    : QWidget(parent)
    , m_clis(availableClis)
    , m_generationSettings(generationSettings)
    , m_researchStore(researchStore)
    , m_workflow(new Storytelling::StoryProductionWorkflow(this))
{
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::progress,
            this, &WidgetStoryStudio::_appendLog);
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::progressChanged,
            this, [this](int current, int total, const QString &stageLabel) {
        const bool isPaused = stageLabel.contains(QLatin1String("Flow paused for"))
            || stageLabel.contains(QLatin1String("quota"), Qt::CaseInsensitive)
            || stageLabel.contains(QLatin1String("⏳"));
        _setProgressState(current, total, stageLabel, isPaused);
    });
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::stateUpdated,
            this, [this]() {
        _refreshShotTables();
        _refreshAssetPreviews();
        _refreshProductionTelemetry();
    });
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::shotUpdated,
            this, [this](int shotIndex) {
        _refreshShotTables();
        _refreshAssetPreviews();
        _refreshProductionTelemetry();
        if (shotIndex == m_reviewShotRow)
        {
            _refreshContinuityInspector(shotIndex);
        }
    });
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::shotReadyForHumanReview,
            this, [this](int shotIndex) {
        m_tabs->setCurrentIndex(3);
        _refreshShotTables();
        if (shotIndex >= 0 && shotIndex < m_tableProdShots->rowCount())
        {
            m_tableProdShots->selectRow(shotIndex);
            m_reviewShotRow = shotIndex;
            _refreshContinuityInspector(shotIndex);
            const auto &shot = m_workflow->state().shots[shotIndex];
            if (!shot.effectiveClipPath().isEmpty() && QFileInfo::exists(shot.effectiveClipPath()))
            {
                _loadVideoIntoPlayer(
                    shot.effectiveClipPath(),
                    tr("⏳ HUMAN CHECK — %1 (%2) — click ▶ Play to inspect visual style & continuity")
                        .arg(shot.shotId, shot.narrativeFunction),
                    /*autoPlay=*/false,
                    shot.startFramePath);
            }
        }
        _refreshProductionTelemetry();
    });
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::batchReviewReady,
            this, [this](int generatedCount) {
        m_tabs->setCurrentIndex(3);
        _refreshShotTables();
        const auto &st = m_workflow->state();
        int firstUnreviewed = -1;
        for (int i = 0; i < st.shots.size(); ++i)
        {
            const bool hasClip = !st.shots[i].effectiveClipPath().isEmpty()
                && QFileInfo::exists(st.shots[i].effectiveClipPath());
            if (hasClip && !st.shots[i].humanApproved)
            {
                firstUnreviewed = i;
                break;
            }
        }
        if (firstUnreviewed >= 0 && firstUnreviewed < m_tableProdShots->rowCount())
        {
            m_tableProdShots->selectRow(firstUnreviewed);
            m_reviewShotRow = firstUnreviewed;
            _refreshContinuityInspector(firstUnreviewed);
            _loadClipFeedbackEditor(firstUnreviewed);
        }
        _refreshProductionTelemetry();
        _appendLog(tr("✓ Batch generated %1 clip(s)! Flip through each clip (← / →), enter per-clip feedback (Keep / Trim / Fix), then click '⚡ Apply All Clip Feedback & Re-assemble'.")
                       .arg(generatedCount));
    });
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::imageCliQuotaReached,
            this, [this](const QString &cliName, const QString &errorDetail) {
        m_pendingQuotaCliName = cliName;
        m_pendingQuotaErrorDetail = errorDetail;
    });
    connect(m_workflow, &Storytelling::StoryProductionWorkflow::paused,
            this, [this](const QString &reason) {
        _appendLog(tr("⏸ PAUSED FOR REVIEW: %1").arg(reason));
        const int cur = m_progressBar ? m_progressBar->value() : 0;
        const int tot = (m_progressBar && m_progressBar->maximum() > 0) ? m_progressBar->maximum() : 100;
        _setProgressState(cur, tot, tr("Paused — %1").arg(reason), true);
    });

    setMinimumSize(420, 320);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(2, 2, 2, 2);
    root->setSpacing(4);

    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("tabsStoryStudio"));
    m_tabs->setElideMode(Qt::ElideRight);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->addTab(wrapInScrollArea(_buildBriefTab(), m_tabs), tr("1. Setup && Generate"));
    m_tabs->addTab(wrapInScrollArea(_buildScriptTab(), m_tabs), tr("2. Script (Advanced)"));
    m_tabs->addTab(wrapInScrollArea(_buildAssetsTab(), m_tabs), tr("3. Keyframes (Advanced)"));
    m_tabs->addTab(wrapInScrollArea(_buildProductionTab(), m_tabs), tr("4. Review, Feedback && Save"));
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int newIdx) {
        if (m_updatingUi) return;
        _syncSelectedShotEditorsToState();
        if (!m_manifestPath.isEmpty())
        {
            m_workflow->state().saveToFile(m_manifestPath);
        }
        if (newIdx == 3)
        {
            _loadClipFeedbackEditor(m_reviewShotRow);
        }
    });
    root->addWidget(m_tabs, 1);

    auto *logBox = new QGroupBox(tr("Studio Log"), this);
    auto *logVBox = new QVBoxLayout(logBox);
    logVBox->setContentsMargins(4, 2, 4, 2);
    logVBox->setSpacing(3);

    auto *progRow = new QHBoxLayout;
    progRow->setContentsMargins(0, 0, 0, 0);
    progRow->setSpacing(6);
    m_progressBar = new QProgressBar(logBox);
    m_progressBar->setObjectName(QStringLiteral("progressStoryStudio"));
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setTextVisible(true);
    m_progressBar->setFormat(tr("Ready"));
    m_progressBar->setFixedHeight(18);
    m_progressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background: #141821; border: 1px solid #2b3245; border-radius: 4px; "
        "text-align: center; color: #e5e7eb; font-size: 11px; font-weight: 600; } "
        "QProgressBar::chunk { background: #2563eb; border-radius: 3px; }"));
    m_labelProgressElapsed = new QLabel(QStringLiteral("00:00"), logBox);
    m_labelProgressElapsed->setObjectName(QStringLiteral("labelStoryProgressElapsed"));
    m_labelProgressElapsed->setStyleSheet(QStringLiteral(
        "color: #9ca3af; font-family: monospace; font-size: 11px; min-width: 38px;"));
    m_labelProgressElapsed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    progRow->addWidget(m_progressBar, 1);
    progRow->addWidget(m_labelProgressElapsed);
    logVBox->addLayout(progRow);

    m_progressTimer = new QTimer(this);
    m_progressTimer->setInterval(1000);
    connect(m_progressTimer, &QTimer::timeout, this, &WidgetStoryStudio::_updateElapsedLabel);

    auto *logLay = new QHBoxLayout;
    logLay->setContentsMargins(0, 0, 0, 0);
    logLay->setSpacing(4);
    m_logConsole = new QPlainTextEdit(logBox);
    m_logConsole->setObjectName(QStringLiteral("textStoryStudioLog"));
    m_logConsole->setReadOnly(true);
    m_logConsole->setMaximumHeight(54);
    m_logConsole->setStyleSheet(QStringLiteral("QPlainTextEdit { font-family: monospace; font-size: 11px; }"));
    m_btnStop = new QPushButton(tr("■ Stop"), logBox);
    m_btnStop->setEnabled(false);
    connect(m_btnStop, &QPushButton::clicked, this, [this]() {
        m_stopRequested = true;
        m_workflow->cancel();
        _setProgressState(m_progressBar ? m_progressBar->value() : 0,
                          (m_progressBar && m_progressBar->maximum() > 0) ? m_progressBar->maximum() : 100,
                          tr("Stopping after current step..."), true);
    });
    logLay->addWidget(m_logConsole, 1);
    logLay->addWidget(m_btnStop);
    logVBox->addLayout(logLay);
    root->addWidget(logBox);

    if (m_researchStore)
    {
        connect(m_researchStore, &ResearchStore::changed,
                this, &WidgetStoryStudio::refreshCatalogProducts);
    }
    _populateProductList();
}

WidgetStoryStudio::~WidgetStoryStudio()
{
    stopPlayback();
    if (m_mediaPlayer)
    {
        m_mediaPlayer->setVideoSink(nullptr);
    }
    if (m_workflow)
    {
        m_workflow->cancel();
    }
}

void WidgetStoryStudio::hideEvent(QHideEvent *event)
{
    stopPlayback();
    QWidget::hideEvent(event);
}

void WidgetStoryStudio::stopPlayback()
{
    m_pendingAutoPlay = false;
    if (m_mediaPlayer)
    {
        m_mediaPlayer->stop();
        m_mediaPlayer->setSource(QUrl{});
    }
    if (m_videoSurface)
    {
        m_videoSurface->clearFrame();
    }
    m_loadedVideoPath.clear();
}

void WidgetStoryStudio::saveManifestNow()
{
    if (m_manifestPath.isEmpty())
    {
        return;
    }
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    m_workflow->state().saveToFile(m_manifestPath);
}

void WidgetStoryStudio::setProjectDir(const QString &projectDir)
{
    if (projectDir.isEmpty())
    {
        return;
    }
    if (!m_manifestPath.isEmpty() && QDir::cleanPath(projectDir) != QDir::cleanPath(m_projectDir))
    {
        saveManifestNow();
    }
    stopPlayback();
    if (m_projectDir != projectDir) m_chkAllParts->setChecked(false);
    m_projectDir = projectDir;
    m_manifestPath = QDir(projectDir).absoluteFilePath(QStringLiteral("story_production.json"));
    m_workflow->setManifestPath(m_manifestPath);
    m_pendingAssembledPath.clear();
    m_pendingDeliveryPart = QStringLiteral("full");
    m_editingShotRow = -1;
    m_reviewShotRow = -1;

    Storytelling::StoryProductionState loaded;
    if (Storytelling::StoryProductionState::loadFromFile(m_manifestPath, &loaded))
    {
        if (m_researchStore && !m_researchStore->workspaceLanguage().trimmed().isEmpty())
        {
            loaded.dialogueLanguage = m_researchStore->workspaceLanguage().trimmed();
        }
        loadState(loaded);
    }
    else
    {
        Storytelling::StoryProductionState fresh;
        fresh.templateId = QStringLiteral("gamer_outfit_upgrade");
        fresh.generatorId = QStringLiteral("google-flow-browser");
        fresh.humanReviewMode = QStringLiteral("batch");
        fresh.humanInTheLoop = false;
        fresh.upgradeOverlay.enabled = true;
        fresh.upgradeOverlay.visualStyle = QStringLiteral("luxury_gaming");
        if (m_researchStore)
        {
            fresh.dialogueLanguage = m_researchStore->workspaceLanguage();
        }
        if (m_researchStore && !m_researchStore->workspaceSettingsPath().isEmpty())
        {
            QSettings ws(m_researchStore->workspaceSettingsPath(), QSettings::IniFormat);
            const QString savedLook = ws.value(QStringLiteral("Workspace/ProtagonistLook")).toString().trimmed();
            if (!savedLook.isEmpty())
            {
                fresh.bible.protagonistCasting = savedLook;
            }
        }
        loadState(fresh);
    }
}

void WidgetStoryStudio::loadState(const Storytelling::StoryProductionState &state)
{
    m_workflow->setState(state);
    _populateProductList(state.bible.productId);
    _syncUiFromState();
}

Storytelling::StoryProductionState WidgetStoryStudio::currentState() const
{
    return m_workflow->state();
}

WidgetStoryStudio::ReviewClis WidgetStoryStudio::savedReviewClis(const QList<AbstractCli *> &clis,
                                                                  AbstractCli *writer)
{
    const QSettings settings;
    const auto legacy = settings.value("storyStudio/reviewer");
    const auto resolve = [&](const QString &key) {
        const auto name = settings.value(key, legacy).toString().trimmed();
        for (auto *cli : clis)
        {
            if (cli && cli->getName() == name) return cli;
        }
        return writer;
    };
    return {resolve("storyStudio/storyJuryCli"), resolve("storyStudio/visualQaCli")};
}

void WidgetStoryStudio::setAvailableClis(const QList<AbstractCli *> &clis)
{
    m_clis = clis;
    if (!m_comboPromptCli || !m_comboImageCli || !m_comboStoryJuryCli || !m_comboVisualQaCli)
    {
        return;
    }

    const QString prevPromptName = m_comboPromptCli->currentText().trimmed();
    const QString prevImageName = m_comboImageCli->currentText().trimmed();

    QSettings settings;
    const QString savedPrompt = settings.value(QStringLiteral("storyStudio/promptCli"),
                                               settings.value(QStringLiteral("generation/promptCli"))).toString().trimmed();
    const QString savedImage = settings.value(QStringLiteral("storyStudio/imageCli"),
                                              settings.value(QStringLiteral("imageCli"))).toString().trimmed();

    const auto reviewers = savedReviewClis(m_clis, nullptr);
    const auto populateReviewer = [this](QComboBox *combo, AbstractCli *selected) {
        const QSignalBlocker blocker(combo);
        combo->clear();
        combo->addItem(tr("Same as writer"));
        for (auto *cli : m_clis)
        {
            if (!cli) continue;
            combo->addItem(cli->getName(), QVariant::fromValue(cli));
            if (cli == selected) combo->setCurrentIndex(combo->count() - 1);
        }
    };
    populateReviewer(m_comboStoryJuryCli, reviewers.storyJury);
    populateReviewer(m_comboVisualQaCli, reviewers.visualQa);
    const QSignalBlocker b1(m_comboPromptCli);
    const QSignalBlocker b2(m_comboImageCli);
    m_comboPromptCli->clear();
    m_comboImageCli->clear();

    for (AbstractCli *cli : m_clis)
    {
        if (!cli) continue;
        m_comboPromptCli->addItem(cli->getName(), QVariant::fromValue(cli));
        if (cli->canGenImages())
        {
            m_comboImageCli->addItem(cli->getName(), QVariant::fromValue(cli));
        }
    }

    // Select Writer / Director: preserve current -> restore saved -> prefer fast text CLI -> first available
    int promptIdx = prevPromptName.isEmpty() ? -1 : m_comboPromptCli->findText(prevPromptName);
    if (promptIdx < 0 && !savedPrompt.isEmpty())
    {
        promptIdx = m_comboPromptCli->findText(savedPrompt);
    }
    if (promptIdx < 0 && m_comboPromptCli->count() > 0)
    {
        promptIdx = 0;
        for (int i = 0; i < m_comboPromptCli->count(); ++i)
        {
            auto *c = m_comboPromptCli->itemData(i).value<AbstractCli *>();
            if (c && !c->canGenImages())
            {
                promptIdx = i;
                break;
            }
        }
    }
    if (promptIdx >= 0)
    {
        m_comboPromptCli->setCurrentIndex(promptIdx);
    }

    // Select Keyframe CLI: preserve current -> restore saved -> first image-capable CLI
    int imgIdx = prevImageName.isEmpty() ? -1 : m_comboImageCli->findText(prevImageName);
    if (imgIdx < 0 && !savedImage.isEmpty())
    {
        imgIdx = m_comboImageCli->findText(savedImage);
    }
    if (imgIdx < 0 && m_comboImageCli->count() > 0)
    {
        imgIdx = 0;
    }
    if (imgIdx >= 0)
    {
        m_comboImageCli->setCurrentIndex(imgIdx);
    }
}

void WidgetStoryStudio::setSelectedPromptCli(const QString &cliName)
{
    if (!m_comboPromptCli || cliName.trimmed().isEmpty())
    {
        return;
    }
    const int idx = m_comboPromptCli->findText(cliName.trimmed());
    if (idx >= 0)
    {
        const QSignalBlocker b(m_comboPromptCli);
        m_comboPromptCli->setCurrentIndex(idx);
    }
}

void WidgetStoryStudio::refreshCatalogProducts()
{
    m_productThumbCache.clear();
    if (m_researchStore && m_workflow && !m_researchStore->workspaceLanguage().trimmed().isEmpty())
    {
        const QString wsLang = m_researchStore->workspaceLanguage().trimmed();
        m_workflow->state().dialogueLanguage = wsLang;
        if (m_chkSpokenDialogue)
        {
            m_chkSpokenDialogue->setText(tr("Voices (%1)").arg(wsLang));
            m_chkSpokenDialogue->setToolTip(
                tr("Generate native Google Flow spoken actor dialogue & lip-sync in this workspace's language (%1 — configure in Settings).").arg(wsLang));
        }
    }
    _populateProductList(m_workflow ? m_workflow->state().bible.productId : QString{});
}

void WidgetStoryStudio::openProductionPatchTab(const QString &existingVideoPath)
{
    if (m_tabs)
    {
        m_tabs->setCurrentIndex(3);
    }
    _refreshShotTables();
    _refreshProductionTelemetry();
    const QString target = (!existingVideoPath.isEmpty() && QFileInfo::exists(existingVideoPath))
        ? existingVideoPath
        : m_workflow->state().assembledVideoPath;
    if (!target.isEmpty() && QFileInfo::exists(target))
    {
        m_pendingAssembledPath = target;
        const auto &state = m_workflow->state();
        for (int p = 1; p <= 3; ++p)
        {
            if (target == state.partVideoPath(p) || QFileInfo(target).fileName() == QStringLiteral("story_part%1.mp4").arg(p))
                m_pendingDeliveryPart = Storytelling::Development::deliveryKey(p);
        }
        if (QFileInfo(target).fileName() == "story_video.mp4") m_pendingDeliveryPart = "full";
        _loadVideoIntoPlayer(
            target,
            tr("🎬 FINISHED VIDEO LOADED — spot any failed second, click that shot in the Filmstrip above, and click 🔧 Fix / Patch Shot!"),
            /*autoPlay=*/false);
    }
}

QWidget *WidgetStoryStudio::_buildBriefTab()
{
    auto *page = new QWidget(this);
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(6);

    // Featured Product Selection (strictly ONLY products selected in the Products tab: approved Amazon + manual; check 1 or more!)
    auto *prodBox = new QGroupBox(tr("Featured Products (Check 1 or More from Products Tab: Approved Amazon && Manual)"), page);
    auto *prodMain = new QHBoxLayout(prodBox);
    prodMain->setContentsMargins(6, 4, 6, 4);
    prodMain->setSpacing(8);

    auto *prodLeft = new QVBoxLayout;
    prodLeft->setSpacing(4);
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(4);
    m_editProductSearch = new QLineEdit(prodBox);
    m_editProductSearch->setObjectName(QStringLiteral("editStoryProductSearch"));
    m_editProductSearch->setPlaceholderText(tr("Filter curated products by name, category, price, or source…"));
    m_btnRefreshCatalog = new QPushButton(tr("↻"), prodBox);
    m_btnRefreshCatalog->setToolTip(tr("Refresh curated products"));
    m_btnRefreshCatalog->setMaximumWidth(34);
    m_btnEditProduct = new QPushButton(tr("Edit name/price…"), prodBox);
    m_btnEditProduct->setObjectName(QStringLiteral("buttonStoryEditProduct"));
    m_btnBrowseImage = new QPushButton(tr("Local image…"), prodBox);
    m_btnBrowseImage->setToolTip(tr("Browse local product image"));
    searchRow->addWidget(m_editProductSearch, 1);
    searchRow->addWidget(m_btnRefreshCatalog);
    searchRow->addWidget(m_btnEditProduct);
    searchRow->addWidget(m_btnBrowseImage);
    prodLeft->addLayout(searchRow);

    m_labelCuratedHint = new QLabel(prodBox);
    m_labelCuratedHint->setObjectName(QStringLiteral("labelStoryCuratedHint"));
    m_labelCuratedHint->setStyleSheet(QStringLiteral("color: #93c5fd; font-size: 11px;"));
    auto *hintAutoRow = new QHBoxLayout;
    hintAutoRow->setSpacing(8);
    m_chkAutoPickProducts = new QCheckBox(
        tr("★ Auto-pick products from my list (e.g. 1 Zara + 2–4 Pradize)"), prodBox);
    m_chkAutoPickProducts->setObjectName(QStringLiteral("checkStoryAutoPickProducts"));
    m_chkAutoPickProducts->setStyleSheet(QStringLiteral("font-weight: 600; color: #fde68a;"));
    m_chkAutoPickProducts->setToolTip(
        tr("When checked, you don't need to hand-pick every product: the AI Showrunner sees your full curated Products list "
           "(keeping any items you checked as must-include) and automatically chooses the best Zara/anchor + Pradize products "
           "to match your story's scenes and daily outfits!"));
    connect(m_chkAutoPickProducts, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_updatingUi || !m_workflow) return;
        m_workflow->state().autoSelectProductsFromCatalog = checked;
        saveManifestNow();
    });
    hintAutoRow->addWidget(m_labelCuratedHint, 1);
    hintAutoRow->addWidget(m_chkAutoPickProducts);
    prodLeft->addLayout(hintAutoRow);

    m_listProducts = new QListWidget(prodBox);
    m_listProducts->setObjectName(QStringLiteral("listStoryProducts"));
    m_listProducts->setIconSize(QSize(38, 38));
    m_listProducts->setMinimumHeight(96);
    m_listProducts->setMaximumHeight(130);
    m_listProducts->setAlternatingRowColors(true);
    prodLeft->addWidget(m_listProducts, 1);
    prodMain->addLayout(prodLeft, 4);

    auto *prodPreviewCol = new QVBoxLayout;
    prodPreviewCol->setSpacing(4);
    m_labelProductThumb = new QLabel(prodBox);
    m_labelProductThumb->setFixedSize(112, 112);
    m_labelProductThumb->setAlignment(Qt::AlignCenter);
    m_labelProductThumb->setStyleSheet(QStringLiteral(
        "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 6px; color: #9ca3af; }"));
    m_labelProductInfo = new QLabel(prodBox);
    m_labelProductInfo->setWordWrap(true);
    m_labelProductInfo->setMaximumWidth(168);
    m_labelProductInfo->setStyleSheet(QStringLiteral("color: #d1d5db; font-size: 11px;"));
    prodPreviewCol->addWidget(m_labelProductThumb, 0, Qt::AlignHCenter);
    prodPreviewCol->addWidget(m_labelProductInfo);
    prodPreviewCol->addStretch();
    prodMain->addLayout(prodPreviewCol, 0);
    lay->addWidget(prodBox);

    connect(m_editProductSearch, &QLineEdit::textChanged, this, [this](const QString &) {
        _populateProductList(m_highlightedProductId.isEmpty()
                                 ? (m_workflow ? m_workflow->state().bible.productId : QString{})
                                 : m_highlightedProductId);
    });
    connect(m_btnRefreshCatalog, &QPushButton::clicked, this, &WidgetStoryStudio::refreshCatalogProducts);
    connect(m_listProducts, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (m_updatingUi || !item) return;
        _onProductItemCheckChanged(item);
    });
    connect(m_listProducts, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *cur, QListWidgetItem *) {
        if (m_updatingUi || !cur) return;
        _previewProductById(cur->data(Qt::UserRole).toString());
    });
    connect(m_listProducts, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        _onEditSelectedProduct();
    });
    connect(m_btnEditProduct, &QPushButton::clicked, this, &WidgetStoryStudio::_onEditSelectedProduct);
    connect(m_btnBrowseImage, &QPushButton::clicked, this, &WidgetStoryStudio::_onBrowseLocalProductImage);

    // Split: Left = Story Concept & Optional Upgrade Effect, Right = Human Review Mode & Google Flow Engine
    auto *midRow = new QHBoxLayout;
    midRow->setSpacing(6);

    auto *storyBox = new QGroupBox(tr("Story Template, Emotional Arc && Optional Upgrade Card Effect"), page);
    auto *storyForm = new QFormLayout(storyBox);
    storyForm->setContentsMargins(6, 4, 6, 4);
    storyForm->setVerticalSpacing(4);
    storyForm->setHorizontalSpacing(6);
    storyForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    m_comboTemplate = new QComboBox(storyBox);
    m_comboTemplate->setObjectName(QStringLiteral("comboStoryTemplate"));
    makeCompactCombo(m_comboTemplate, 14);
    for (const auto &tpl : Storytelling::availableTemplates())
    {
        m_comboTemplate->addItem(tpl.name, tpl.id);
    }
    storyForm->addRow(tr("Template:"), m_comboTemplate);

    m_labelTemplateDesc = new QLabel(storyBox);
    m_labelTemplateDesc->setWordWrap(true);
    m_labelTemplateDesc->setMaximumHeight(34);
    m_labelTemplateDesc->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    m_labelTemplateDesc->setStyleSheet(QStringLiteral("color: #93c5fd; font-size: 11px;"));
    storyForm->addRow(QString{}, m_labelTemplateDesc);

    connect(m_comboTemplate, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const auto tpl = Storytelling::templateById(m_comboTemplate->currentData().toString());
        m_labelTemplateDesc->setText(tpl.description);
        if (m_updatingUi) return;
        {
            const QSignalBlocker bSpoken(m_chkSpokenDialogue);
            const QSignalBlocker bSub(m_chkSubtitles);
            const QSignalBlocker bMusic(m_comboMusicPreset);
            const QSignalBlocker bDel(m_comboDeliveryParts);
            if (m_chkSpokenDialogue) m_chkSpokenDialogue->setChecked(tpl.suggestSpokenDialogue);
            if (tpl.suggestSpokenDialogue && m_chkSubtitles)
            {
                m_chkSubtitles->setChecked(true);
            }
            if (m_comboMusicPreset)
            {
                const int mIdx = m_comboMusicPreset->findData(tpl.defaultMusicPreset);
                if (mIdx >= 0) m_comboMusicPreset->setCurrentIndex(mIdx);
            }
            if (tpl.id == QLatin1String("dramabox_long_microdrama") && m_comboDeliveryParts)
            {
                const int dIdx = m_comboDeliveryParts->findData(3);
                if (dIdx >= 0) m_comboDeliveryParts->setCurrentIndex(dIdx);
            }
        }
        _updateRunScope();
        saveManifestNow();
        _updateQuickNextPartButton();
    });

    m_editBrief = new QPlainTextEdit(storyBox);
    m_editBrief->setObjectName(QStringLiteral("editStoryBrief"));
    m_editBrief->setMinimumHeight(56);
    m_editBrief->setMaximumHeight(82);
    m_editBrief->setPlaceholderText(
        tr("Paste your story idea, half-story (AI expands missing scenes & polishes dialogue), or a viral Part 1 hook to continue…"));
    connect(m_editBrief, &QPlainTextEdit::textChanged, this, [this]() {
        if (!m_updatingUi) saveManifestNow();
    });
    storyForm->addRow(tr("Story / Seed:"), m_editBrief);

    m_comboUpgradeStyle = new QComboBox(storyBox);
    m_comboUpgradeStyle->setObjectName(QStringLiteral("comboStoryUpgradeStyle"));
    makeCompactCombo(m_comboUpgradeStyle, 14);
    m_comboUpgradeStyle->addItem(tr("Off (No gaming upgrade card)"), QStringLiteral("none"));
    m_comboUpgradeStyle->addItem(tr("Luxury Gaming Hybrid (Recommended)"), QStringLiteral("luxury_gaming"));
    m_comboUpgradeStyle->addItem(tr("Luxury Editorial Upgrade"), QStringLiteral("luxury_upgrade"));
    m_comboUpgradeStyle->addItem(tr("Gaming RPG HUD"), QStringLiteral("gaming_rpg"));
    storyForm->addRow(tr("Upgrade overlay:"), m_comboUpgradeStyle);

    auto *ovOptsRow = new QHBoxLayout;
    ovOptsRow->setSpacing(6);
    m_chkShowPrice = new QCheckBox(tr("Show price on card (A/B)"), storyBox);
    m_chkShowPrice->setObjectName(QStringLiteral("checkStoryShowPrice"));
    m_comboSfx = new QComboBox(storyBox);
    makeCompactCombo(m_comboSfx, 10);
    m_comboSfx->addItem(tr("SFX: Pradize Unlock"), QStringLiteral("pradize_unlock_01"));
    m_comboSfx->addItem(tr("SFX: Luxury Chime"), QStringLiteral("luxury_chime_01"));
    m_comboSfx->addItem(tr("SFX: RPG Level-Up"), QStringLiteral("rpg_levelup_01"));
    m_comboSfx->addItem(tr("SFX: Silent"), QStringLiteral("none"));
    ovOptsRow->addWidget(m_chkShowPrice);
    ovOptsRow->addWidget(m_comboSfx, 1);
    storyForm->addRow(QString{}, ovOptsRow);

    auto *twoStepRow = new QHBoxLayout;
    twoStepRow->setSpacing(6);
    m_comboDeliveryParts = new QComboBox(storyBox);
    m_comboDeliveryParts->setObjectName(QStringLiteral("comboStoryDeliveryParts"));
    makeCompactCombo(m_comboDeliveryParts, 14);
    m_comboDeliveryParts->addItem(tr("Single Video (1 Part)"), 1);
    m_comboDeliveryParts->addItem(tr("2 Parts (Part 1 → Part 2)"), 2);
    m_comboDeliveryParts->addItem(tr("3 Parts (5 min minimum combined)"), 3);
    m_comboDeliveryParts->setToolTip(
        tr("Choose whether to generate one full video, 2 parts (Part 1 cliffhanger -> Part 2 payoff), "
           "or 3 standalone parts of flexible length with a combined runtime of at least five minutes."));
    // Kept hidden/synced for backward compatibility with existing checks & code paths
    m_chkTeaserMode = new QCheckBox(tr("Multi-part"), storyBox);
    m_chkTeaserMode->setObjectName(QStringLiteral("checkStoryTeaserMode"));
    m_chkTeaserMode->setVisible(false);
    m_spinPart1SplitShot = new QSpinBox(storyBox);
    m_spinPart1SplitShot->setRange(0, 999);
    m_spinPart1SplitShot->setSpecialValueText(tr("Split: Auto"));
    m_spinPart1SplitShot->setPrefix(tr("P1 end #"));
    twoStepRow->addWidget(m_comboDeliveryParts, 1);
    twoStepRow->addWidget(m_spinPart1SplitShot);
    m_chkAllParts = new QCheckBox(tr("Run all parts"), storyBox);
    m_chkAllParts->setObjectName("checkStoryRunAllParts");
    m_chkAllParts->setToolTip(tr("Generate every part and assemble one combined preview. "
                                "Uses generation credits for all unfinished shots. Publishing stays manual."));
    twoStepRow->addWidget(m_chkAllParts);
    connect(m_chkAllParts, &QCheckBox::toggled, this, &WidgetStoryStudio::_updateRunScope);
    storyForm->addRow(tr("Delivery:"), twoStepRow);

    auto *audioFlagsRow = new QHBoxLayout;
    audioFlagsRow->setSpacing(6);
    m_chkSpokenDialogue = new QCheckBox(tr("Actor voices (EN)"), storyBox);
    m_chkSpokenDialogue->setObjectName(QStringLiteral("checkStorySpokenDialogue"));
    m_chkSpokenDialogue->setToolTip(
        tr("Generate native Google Flow spoken English (US) actor dialogue & lip-sync with locked character voices across shots."));
    m_chkSubtitles = new QCheckBox(tr("Subtitles"), storyBox);
    m_chkSubtitles->setObjectName(QStringLiteral("checkStorySubtitles"));
    m_chkCompetingWriters = new QCheckBox(tr("Competing"), storyBox);
    m_chkCompetingWriters->setToolTip(tr("Compare three independently written full stories instead of two for three-part dramas. Short stories compare three ideas in one call."));
    m_chkVoiceOver = new QCheckBox(tr("VO"), storyBox);
    m_chkVoiceOver->setToolTip(tr("Optional off-screen narrator voice-over track"));
    audioFlagsRow->addWidget(m_chkSpokenDialogue);
    audioFlagsRow->addWidget(m_chkSubtitles);
    audioFlagsRow->addWidget(m_chkCompetingWriters);
    audioFlagsRow->addWidget(m_chkVoiceOver);
    audioFlagsRow->addStretch(1);
    storyForm->addRow(tr("Audio/Mode:"), audioFlagsRow);

    m_chkAllowInventedProps = new QCheckBox(
        tr("Allow team to invent non-Pradize props (bag, jewelry…)"), storyBox);
    m_chkAllowInventedProps->setObjectName(QStringLiteral("checkStoryAllowInventedProps"));
    m_chkAllowInventedProps->setChecked(true);
    m_chkAllowInventedProps->setToolTip(
        tr("When enabled, the creative team may invent missing supporting items from their imagination "
           "(e.g. handbag, jewelry, sunglasses, scarf) whenever needed for the story. "
           "Invented items stay consistent across clips and are NEVER branded as Pradize or given Pradize upgrade cards."));
    connect(m_chkAllowInventedProps, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_updatingUi || !m_workflow) return;
        m_workflow->state().bible.allowInventedSupportingItems = checked;
        if (!checked)
        {
            m_workflow->state().bible.inventedSupportingItems.clear();
            _refreshShotProductCombo();
            if (m_editBibleInventedProps) m_editBibleInventedProps->clear();
        }
        saveManifestNow();
    });
    storyForm->addRow(tr("Creative props:"), m_chkAllowInventedProps);

    m_comboProtagonistLook = new QComboBox(storyBox);
    m_comboProtagonistLook->setObjectName(QStringLiteral("comboStoryProtagonistLook"));
    m_comboProtagonistLook->setEditable(true);
    makeCompactCombo(m_comboProtagonistLook, 14);
    m_comboProtagonistLook->addItems({
        Storytelling::ProductionBible::defaultProtagonistCasting(),
        QStringLiteral("Western European woman (French / Italian chic — fair-to-warm skin, expressive dark eyes, chestnut hair)"),
        QStringLiteral("American woman (sun-kissed fair skin, honey-blonde / light-brown waves, modern luxury appeal)"),
        QStringLiteral("Spanish / Mediterranean woman (warm light-olive complexion, dark brunette waves, refined features)"),
        QStringLiteral("Northern European woman (fair skin, light eyes, sleek blonde or ash-brown hair)")
    });
    m_comboProtagonistLook->setToolTip(
        tr("Target audience & protagonist casting enforced for AI script writing and image generation "
           "(prevents supplier/wholesale product photos from imposing an unrelated model face or ethnicity). "
           "Saved as the workspace default for new stories."));
    connect(m_comboProtagonistLook, &QComboBox::currentTextChanged, this, [this](const QString &txt) {
        if (m_updatingUi || !m_workflow) return;
        const QString clean = txt.trimmed();
        if (clean.isEmpty()) return;
        m_workflow->state().bible.protagonistCasting = clean;
        if (m_researchStore && !m_researchStore->workspaceSettingsPath().isEmpty())
        {
            QSettings ws(m_researchStore->workspaceSettingsPath(), QSettings::IniFormat);
            ws.setValue(QStringLiteral("Workspace/ProtagonistLook"), clean);
            ws.sync();
        }
    });
    auto *lookRow = new QHBoxLayout;
    lookRow->setSpacing(4);
    lookRow->addWidget(m_comboProtagonistLook, 1);
    m_btnPickSeriesStar = new QPushButton(tr("Reuse Star…"), storyBox);
    m_btnPickSeriesStar->setObjectName(QStringLiteral("buttonStoryPickSeriesStar"));
    m_btnPickSeriesStar->setToolTip(
        tr("Optional: pick an existing heroine portrait (e.g. bible_character.png from an earlier video) to keep the exact same recurring actress wearing a new Pradize outfit each day/episode."));
    connect(m_btnPickSeriesStar, &QPushButton::clicked, this, [this]() {
        const QString startDir = !m_workflow->state().seriesStarImagePath.isEmpty()
            ? QFileInfo(m_workflow->state().seriesStarImagePath).absolutePath()
            : m_projectDir;
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Choose Recurring Heroine Portrait (Cancel to Clear)"), startDir,
            tr("Images (*.png *.jpg *.jpeg *.webp)"));
        auto &st = m_workflow->state();
        if (path.isEmpty())
        {
            if (!st.seriesStarImagePath.isEmpty()
                && QMessageBox::question(this, tr("Clear Recurring Star?"),
                       tr("Clear the saved recurring star portrait and generate a fresh actress for this story?")) == QMessageBox::Yes)
            {
                st.seriesStarImagePath.clear();
                m_btnPickSeriesStar->setText(tr("Reuse Star…"));
                saveManifestNow();
            }
            return;
        }
        st.seriesStarImagePath = path;
        m_btnPickSeriesStar->setText(tr("★ %1").arg(QFileInfo(path).baseName().left(14)));
        saveManifestNow();
    });
    lookRow->addWidget(m_btnPickSeriesStar);
    storyForm->addRow(tr("Model look:"), lookRow);
    midRow->addWidget(storyBox, 3);

    auto *engBox = new QGroupBox(tr("Human Review Mode && Google Flow Engine"), page);
    auto *engForm = new QFormLayout(engBox);
    engForm->setContentsMargins(6, 4, 6, 4);
    engForm->setVerticalSpacing(4);
    engForm->setHorizontalSpacing(6);
    engForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    m_comboReviewMode = new QComboBox(engBox);
    m_comboReviewMode->setObjectName(QStringLiteral("comboStoryReviewMode"));
    makeCompactCombo(m_comboReviewMode, 14);
    m_comboReviewMode->addItem(
        tr("Batch Clip Review (all clips, then feedback)"),
        QStringLiteral("batch"));
    m_comboReviewMode->addItem(
        tr("Pause After Each Clip (Dev / Practice)"),
        QStringLiteral("per_clip"));
    m_comboReviewMode->addItem(
        tr("Fully Automatic (No pause)"),
        QStringLiteral("auto"));
    m_comboReviewMode->setToolTip(
        tr("Batch Clip Review (Recommended): generates all clips unattended first, then lets you inspect every clip and submit all your feedback (Keep / Trim / Fix) in one efficient batch pass."));
    engForm->addRow(tr("Human review:"), m_comboReviewMode);
    connect(m_comboReviewMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updatingUi) return;
        _setReviewMode(m_comboReviewMode->currentData().toString());
    });

    m_comboGenerator = new QComboBox(engBox);
    m_comboGenerator->setObjectName(QStringLiteral("comboStoryGenerator"));
    makeCompactCombo(m_comboGenerator, 12);
    const auto allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    for (auto it = allGens.begin(); it != allGens.end(); ++it)
    {
        m_comboGenerator->addItem(it.value()->getName(), it.key());
    }
    engForm->addRow(tr("Video engine:"), m_comboGenerator);

    m_comboFlowModel = new QComboBox(engBox);
    m_comboFlowModel->setObjectName(QStringLiteral("comboStoryFlowModel"));
    makeCompactCombo(m_comboFlowModel, 12);
    m_comboFlowModel->addItem(tr("Veo 3.1 - Lite [Lower Priority] (0 cr / Free)"), QStringLiteral("Veo 3.1 - Lite [Lower Priority]"));
    m_comboFlowModel->addItem(tr("Veo 3.1 - Lite (5 cr · 4s/6s/8s)"), QStringLiteral("Veo 3.1 - Lite"));
    m_comboFlowModel->addItem(tr("Omni 1.2 Flash (3s–15s)"), QStringLiteral("Omni 1.2 Flash"));
    m_comboFlowModel->addItem(tr("(Settings Default)"), QString{});
    engForm->addRow(tr("Flow model:"), m_comboFlowModel);

    m_comboFlowRes = new QComboBox(engBox);
    makeCompactCombo(m_comboFlowRes, 10);
    m_comboFlowRes->addItem(tr("720p (Production)"), QStringLiteral("720p"));
    m_comboFlowRes->addItem(tr("360p (Fast Draft)"), QStringLiteral("360p"));
    engForm->addRow(tr("Resolution:"), m_comboFlowRes);

    const auto makeReviewer = [this, engBox](const QString &name, const QString &key, const QString &hint) {
        auto *combo = new QComboBox(engBox);
        combo->setObjectName(name);
        combo->setToolTip(hint);
        makeCompactCombo(combo, 10);
        connect(combo, &QComboBox::currentIndexChanged, this, [combo, key](int i) {
            if (i >= 0) QSettings().setValue(key, i > 0 ? combo->currentText() : QString{});
        });
        return combo;
    };
    m_comboStoryJuryCli = makeReviewer("comboStoryJuryCli", "storyStudio/storyJuryCli",
        tr("Compares stories, checks reader reactions and the adaptation, and scores the script."));
    m_comboVisualQaCli = makeReviewer("comboStoryVisualQaCli", "storyStudio/visualQaCli",
        tr("Choose a model that can inspect images. Reviews keyframes, storyboards, clips, repairs and the finished video."));
    m_comboPromptCli = new QComboBox(engBox);
    m_comboPromptCli->setObjectName(QStringLiteral("comboStoryPromptCli"));
    m_comboImageCli = new QComboBox(engBox);
    m_comboImageCli->setObjectName(QStringLiteral("comboStoryImageCli"));
    makeCompactCombo(m_comboPromptCli, 10);
    makeCompactCombo(m_comboImageCli, 10);
    setAvailableClis(m_clis);
    connect(m_comboPromptCli, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updatingUi || !m_comboPromptCli) return;
        const QString name = m_comboPromptCli->currentText().trimmed();
        if (!name.isEmpty())
        {
            QSettings().setValue(QStringLiteral("storyStudio/promptCli"), name);
        }
    });
    connect(m_comboImageCli, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updatingUi || !m_comboImageCli) return;
        const QString name = m_comboImageCli->currentText().trimmed();
        if (!name.isEmpty())
        {
            QSettings().setValue(QStringLiteral("storyStudio/imageCli"), name);
        }
    });
    engForm->addRow(tr("Writer / Director"), m_comboPromptCli);
    engForm->addRow(tr("Story Jury"), m_comboStoryJuryCli);
    engForm->addRow(tr("Visual QA"), m_comboVisualQaCli);
    engForm->addRow(tr("Keyframe CLI:"), m_comboImageCli);

    auto *musicRow = new QHBoxLayout;
    musicRow->setSpacing(4);
    m_comboMusicPreset = new QComboBox(engBox);
    m_comboMusicPreset->setObjectName(QStringLiteral("comboStoryMusicPreset"));
    makeCompactCombo(m_comboMusicPreset, 12);
    m_comboMusicPreset->addItem(tr("None (Flow audio only)"), QStringLiteral("none"));
    m_comboMusicPreset->addItem(tr("DramaBox Score (Auto-ducked)"), QStringLiteral("dramabox_cinematic"));
    m_comboMusicPreset->addItem(tr("Luxury Suspense (Auto-ducked)"), QStringLiteral("luxury_tension"));
    m_comboMusicPreset->addItem(tr("Custom MP3/WAV file…"), QStringLiteral("custom"));
    m_btnBrowseMusic = new QPushButton(tr("…"), engBox);
    m_btnBrowseMusic->setMaximumWidth(28);
    m_btnBrowseMusic->setToolTip(tr("Choose a custom background music MP3/WAV file (automatically ducked under actor voices)"));
    connect(m_btnBrowseMusic, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Choose Background Music Track"), QString{},
            tr("Audio Files (*.mp3 *.wav *.m4a *.ogg *.flac)"));
        if (path.isEmpty()) return;
        auto &st = m_workflow->state();
        st.musicAudioPath = path;
        st.musicPreset = QStringLiteral("custom");
        if (m_comboMusicPreset)
        {
            const QSignalBlocker b(m_comboMusicPreset);
            const int cIdx = m_comboMusicPreset->findData(QStringLiteral("custom"));
            if (cIdx >= 0)
            {
                m_comboMusicPreset->setItemText(cIdx, tr("Custom: %1").arg(QFileInfo(path).fileName()));
                m_comboMusicPreset->setCurrentIndex(cIdx);
            }
        }
        saveManifestNow();
    });
    musicRow->addWidget(m_comboMusicPreset, 1);
    musicRow->addWidget(m_btnBrowseMusic);
    engForm->addRow(tr("Drama music:"), musicRow);
    midRow->addWidget(engBox, 2);

    lay->addLayout(midRow);

    auto *actRow = new QHBoxLayout;
    actRow->setSpacing(6);
    m_btnQuickTemplate = new QPushButton(tr("⚡ Template"), page);
    m_btnQuickTemplate->setObjectName(QStringLiteral("buttonStoryQuickTemplate"));
    m_btnQuickTemplate->setToolTip(tr("Load an offline editable template into Tab 2 without calling AI"));
    m_btnPlanAi = new QPushButton(tr("Step-by-step: Plan Script Only"), page);
    m_btnPlanAi->setObjectName(QStringLiteral("buttonStoryPlanAi"));
    m_btnPlanAi->setToolTip(tr("Review the complete three-part drama before adapting it into shots. Planning stops in the Script tab before image or video generation."));
    m_btnReviewDraft = new QPushButton(tr("Review saved draft"), page);
    m_btnReviewDraft->setObjectName("buttonReviewSavedDraft");
    m_btnReviewDraft->setToolTip(tr("Read the latest draft in this project and use it to plan shots."));
    m_btnReviewDraft->hide();
    connect(m_btnReviewDraft, &QPushButton::clicked, this, [this]() {
        if (m_busy) return;
        _syncStateFromBriefTab();
        const auto draft = Storytelling::StoryPlanner::savedDramaDraft(m_workflow->state(), m_projectDir);
        if (draft.isEmpty())
        {
            QMessageBox::information(this, tr("No matching draft"),
                                     tr("The current brief and language must match the saved draft."));
            return;
        }
        if (!_showStory(draft.value("title").toString(), draft.value("story").toString(),
                        tr("Use this story"))) return;
        if (!_selectedPromptCli())
        {
            QMessageBox::information(this, tr("No AI CLI"), tr("Select a Writer / Director first."));
            return;
        }
        saveManifestNow();
        m_activeTask = std::make_unique<QCoro::Task<void>>(_taskPlanWithAi(draft));
    });
    m_btnRunContinuous = new QPushButton(tr("▶ Generate Story Video (All Steps → Review)"), page);
    m_btnRunContinuous->setObjectName(QStringLiteral("buttonStoryRunContinuous"));
    m_btnRunContinuous->setMinimumHeight(34);
    m_btnRunContinuous->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 6px 16px; border-radius: 6px; font-size: 13px; }"));
    actRow->addWidget(m_btnQuickTemplate);
    actRow->addWidget(m_btnPlanAi);
    actRow->addWidget(m_btnReviewDraft);
    m_btnReplan = new QPushButton(tr("Replan && Generate"), page);
    m_btnReplan->setObjectName("buttonStoryReplan");
    _updateRunScope();
    actRow->addWidget(m_btnReplan);
    connect(m_btnReplan, &QPushButton::clicked, this, [this]() {
        if (m_busy) return;
        _syncStateFromBriefTab();
        m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunContinuousPipeline(0, true));
    });
    actRow->addStretch();
    actRow->addWidget(m_btnRunContinuous);
    lay->addLayout(actRow);

    connect(m_comboDeliveryParts, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const int parts = m_comboDeliveryParts ? qBound(1, m_comboDeliveryParts->currentData().toInt(), 3) : 1;
        if (m_chkTeaserMode)
        {
            const QSignalBlocker b(m_chkTeaserMode);
            m_chkTeaserMode->setChecked(parts >= 2);
        }
        if (m_workflow && !m_updatingUi)
        {
            m_workflow->state().deliveryParts = parts;
            m_workflow->state().teaserMode = (parts >= 2);
            saveManifestNow();
        }
        _updateRunScope();
        _updateQuickNextPartButton();
    });
    auto autoSaveBriefControl = [this]() {
        if (!m_updatingUi) saveManifestNow();
    };
    connect(m_comboUpgradeStyle, QOverload<int>::of(&QComboBox::currentIndexChanged), this, autoSaveBriefControl);
    connect(m_chkShowPrice, &QCheckBox::toggled, this, autoSaveBriefControl);
    connect(m_comboSfx, QOverload<int>::of(&QComboBox::currentIndexChanged), this, autoSaveBriefControl);
    connect(m_spinPart1SplitShot, QOverload<int>::of(&QSpinBox::valueChanged), this, autoSaveBriefControl);
    connect(m_chkSpokenDialogue, &QCheckBox::toggled, this, autoSaveBriefControl);
    connect(m_chkSubtitles, &QCheckBox::toggled, this, autoSaveBriefControl);
    connect(m_chkCompetingWriters, &QCheckBox::toggled, this, autoSaveBriefControl);
    connect(m_chkVoiceOver, &QCheckBox::toggled, this, autoSaveBriefControl);
    connect(m_comboMusicPreset, QOverload<int>::of(&QComboBox::currentIndexChanged), this, autoSaveBriefControl);
    connect(m_comboFlowModel, QOverload<int>::of(&QComboBox::currentIndexChanged), this, autoSaveBriefControl);
    connect(m_comboFlowRes, QOverload<int>::of(&QComboBox::currentIndexChanged), this, autoSaveBriefControl);
    connect(m_chkTeaserMode, &QCheckBox::toggled, this, [this](bool multiPart) {
        if (m_comboDeliveryParts)
        {
            const int curParts = m_comboDeliveryParts->currentData().toInt();
            if (multiPart && curParts < 2)
            {
                const int idx = m_comboDeliveryParts->findData(2);
                if (idx >= 0) m_comboDeliveryParts->setCurrentIndex(idx);
            }
            else if (!multiPart && curParts >= 2)
            {
                const int idx = m_comboDeliveryParts->findData(1);
                if (idx >= 0) m_comboDeliveryParts->setCurrentIndex(idx);
            }
        }
        _updateRunScope();
        _updateQuickNextPartButton();
    });
    connect(m_btnQuickTemplate, &QPushButton::clicked, this, &WidgetStoryStudio::_onLoadQuickTemplate);
    connect(m_btnPlanAi, &QPushButton::clicked, this, &WidgetStoryStudio::_onPlanWithAi);
    connect(m_btnRunContinuous, &QPushButton::clicked, this, [this]() { _onRunContinuousPipeline(0); });

    return page;
}

bool WidgetStoryStudio::_showStory(const QString &title, const QString &story, const QString &approveAction)
{
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.resize(720, 780);
    auto *layout = new QVBoxLayout(&dialog);
    auto *text = new QPlainTextEdit(&dialog);
    text->setReadOnly(true);
    text->setPlainText(story);
    layout->addWidget(text);
    const bool approve = !approveAction.isEmpty();
    auto *buttons = new QDialogButtonBox(approve ? QDialogButtonBox::Cancel : QDialogButtonBox::Close, &dialog);
    if (approve)
    {
        buttons->addButton(approveAction, QDialogButtonBox::AcceptRole);
    }
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    return dialog.exec() == QDialog::Accepted;
}

QWidget *WidgetStoryStudio::_buildScriptTab()
{
    auto *page = new QWidget(this);
    auto *lay = new QVBoxLayout(page);
    lay->setSpacing(8);

    m_labelJuryScore = new QLabel(tr("Gate 1 (Script Approval): Plan with AI or load a template, review each shot contract, then confirm to generate Style Bible & Keyframes."), page);
    m_labelJuryScore->setWordWrap(true);
    m_labelJuryScore->setStyleSheet(QStringLiteral(
        "background: rgba(59, 130, 246, 0.14); border: 1px solid rgba(59, 130, 246, 0.35); "
        "border-radius: 6px; padding: 6px 8px; font-weight: 600;"));
    auto *header = new QHBoxLayout;
    header->addWidget(m_labelJuryScore, 1);
    m_btnReadStory = new QPushButton(tr("Read full story"), page);
    m_btnReadStory->setToolTip(tr("Read the original prose before shot planning and clip feedback."));
    m_btnReadStory->setObjectName("buttonReadFullStory");
    connect(m_btnReadStory, &QPushButton::clicked, this, [this]() {
        const auto arc = m_workflow->state().storyArc;
        _showStory(arc.value("title").toString(), arc.value("prose").toString());
    });
    header->addWidget(m_btnReadStory);
    auto *readScript = new QPushButton(tr("Read current script"), page);
    readScript->setObjectName("buttonReadCurrentScript");
    readScript->setToolTip(tr("Show the current shots and dialogue, including approved clip changes."));
    connect(readScript, &QPushButton::clicked, this, [this]() {
        const auto &state = m_workflow->state();
        QStringList script;
        int previousPart = 0;
        for (int i = 0; i < state.shots.size(); ++i)
        {
            const auto &shot = state.shots.at(i);
            const int part = state.shotPartNumber(i);
            if (part != previousPart) script << tr("Part %1").arg(part);
            previousPart = part;
            QString entry = shot.shotId + "  " + shot.sceneSummary;
            if (!shot.spokenDialogue.isEmpty())
            {
                const auto actor = state.bible.findCharacterById(shot.speakerId);
                entry += "\n" + (actor.name.isEmpty() ? shot.speakerId : actor.name)
                    + " — “" + shot.spokenDialogue + "”";
            }
            if (!shot.subtitleText.isEmpty() && shot.subtitleText != shot.spokenDialogue)
                entry += tr("\nSubtitle — %1").arg(shot.subtitleText);
            script << entry;
        }
        _showStory(tr("Current script"), script.isEmpty() ? tr("No shots planned yet.") : script.join("\n\n"));
    });
    header->addWidget(readScript);
    lay->addLayout(header);

    auto *metaGrid = new QGridLayout;
    m_editHook = new QLineEdit(page);
    m_editDescription = new QPlainTextEdit(page);
    m_editDescription->setMaximumHeight(46);
    m_editBibleChar = new QLineEdit(page);
    m_editBibleLoc = new QLineEdit(page);
    m_editBibleBefore = new QLineEdit(page);
    m_editBibleAfter = new QLineEdit(page);
    m_editBibleInventedProps = new QLineEdit(page);
    m_editBibleInventedProps->setObjectName(QStringLiteral("editStoryBibleInventedProps"));
    m_editBibleInventedProps->setPlaceholderText(
        tr("Auto-proposed by creative team if enabled (e.g. Sculpted Black Mini Bag (Handbag): matte black; Gold Hoops (Jewelry))"));
    m_editBibleCast = new QLineEdit(page);
    m_editBibleCast->setObjectName(QStringLiteral("editStoryBibleCast"));
    m_editBibleCast->setReadOnly(true);
    m_editBibleCast->setPlaceholderText(tr("Multi-actor Cast & Voice Profiles appear here for DramaBox voiced episodes"));
    metaGrid->addWidget(new QLabel(tr("Hook:"), page), 0, 0);
    metaGrid->addWidget(m_editHook, 0, 1);
    metaGrid->addWidget(new QLabel(tr("Character Bible:"), page), 0, 2);
    metaGrid->addWidget(m_editBibleChar, 0, 3);
    metaGrid->addWidget(new QLabel(tr("Caption / #tags:"), page), 1, 0);
    metaGrid->addWidget(m_editDescription, 1, 1);
    metaGrid->addWidget(new QLabel(tr("Location Bible:"), page), 1, 2);
    metaGrid->addWidget(m_editBibleLoc, 1, 3);
    metaGrid->addWidget(new QLabel(tr("Before Outfit:"), page), 2, 0);
    metaGrid->addWidget(m_editBibleBefore, 2, 1);
    metaGrid->addWidget(new QLabel(tr("After Outfit:"), page), 2, 2);
    metaGrid->addWidget(m_editBibleAfter, 2, 3);
    metaGrid->addWidget(new QLabel(tr("Invented Props:"), page), 3, 0);
    metaGrid->addWidget(m_editBibleInventedProps, 3, 1);
    metaGrid->addWidget(new QLabel(tr("Cast & Voices:"), page), 3, 2);
    metaGrid->addWidget(m_editBibleCast, 3, 3);
    lay->addLayout(metaGrid);

    auto *split = new QSplitter(Qt::Horizontal, page);

    auto *leftBox = new QWidget(split);
    auto *leftLay = new QVBoxLayout(leftBox);
    leftLay->setContentsMargins(0, 0, 0, 0);
    m_tableShots = new QTableWidget(0, 7, leftBox);
    m_tableShots->setObjectName(QStringLiteral("tableStoryShots"));
    m_tableShots->setHorizontalHeaderLabels({tr("Shot"), tr("Function"), tr("Product"), tr("Mode"), tr("Gen s"), tr("Edit s"), tr("Card?")});
    m_tableShots->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableShots->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tableShots->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableShots->horizontalHeader()->setStretchLastSection(true);
    leftLay->addWidget(m_tableShots, 1);

    auto *shotBtnRow = new QHBoxLayout;
    m_btnAddShot = new QPushButton(tr("+ Add Shot"), leftBox);
    m_btnRemoveShot = new QPushButton(tr("- Remove Shot"), leftBox);
    shotBtnRow->addWidget(m_btnAddShot);
    shotBtnRow->addWidget(m_btnRemoveShot);
    shotBtnRow->addStretch();
    leftLay->addLayout(shotBtnRow);
    split->addWidget(leftBox);

    auto *rightBox = new QGroupBox(tr("Selected Shot Contract Editor"), split);
    auto *shotForm = new QFormLayout(rightBox);

    m_comboShotProduct = new QComboBox(rightBox);
    m_comboShotProduct->setObjectName(QStringLiteral("comboStoryShotProduct"));
    makeCompactCombo(m_comboShotProduct, 14);
    m_comboShotProduct->addItem(tr("(All / Ensemble — primary card)"), QString{});
    shotForm->addRow(tr("Spotlight Product:"), m_comboShotProduct);

    auto *modeRow = new QHBoxLayout;
    m_comboShotMode = new QComboBox(rightBox);
    makeCompactCombo(m_comboShotMode, 12);
    m_comboShotMode->addItems({
        QStringLiteral("frames_to_video"),
        QStringLiteral("start_end_frames"),
        QStringLiteral("ingredients_to_video"),
        QStringLiteral("extend_previous"),
        QStringLiteral("still_beat"),
        QStringLiteral("website_capture")
    });
    m_spinShotGenDur = new QSpinBox(rightBox);
    m_spinShotGenDur->setRange(2, 15);
    m_spinShotGenDur->setSuffix(QStringLiteral(" s"));
    m_spinShotEditDur = new QDoubleSpinBox(rightBox);
    m_spinShotEditDur->setRange(1.0, 15.0);
    m_spinShotEditDur->setSingleStep(0.5);
    m_spinShotEditDur->setSuffix(QStringLiteral(" s"));
    m_chkShotUpgradeTrigger = new QCheckBox(tr("Card"), rightBox);
    m_chkShotUpgradeTrigger->setToolTip(tr("Trigger Upgrade Card on this shot"));
    modeRow->addWidget(m_comboShotMode, 1);
    modeRow->addWidget(new QLabel(tr("Gen:"), rightBox));
    modeRow->addWidget(m_spinShotGenDur);
    modeRow->addWidget(new QLabel(tr("Edit:"), rightBox));
    modeRow->addWidget(m_spinShotEditDur);
    modeRow->addWidget(m_chkShotUpgradeTrigger);
    shotForm->addRow(tr("Mode & Timing:"), modeRow);

    m_editShotStartPrompt = new QPlainTextEdit(rightBox);
    m_editShotStartPrompt->setMaximumHeight(64);
    shotForm->addRow(tr("Start Frame Prompt:"), m_editShotStartPrompt);

    m_editShotEndPrompt = new QPlainTextEdit(rightBox);
    m_editShotEndPrompt->setMaximumHeight(54);
    shotForm->addRow(tr("End Frame Prompt:"), m_editShotEndPrompt);

    m_editShotVideoPrompt = new QPlainTextEdit(rightBox);
    m_editShotVideoPrompt->setMaximumHeight(74);
    shotForm->addRow(tr("Video Motion Prompt:"), m_editShotVideoPrompt);

    m_editShotDialogue = new QLineEdit(rightBox);
    m_editShotDialogue->setObjectName(QStringLiteral("editStoryShotDialogue"));
    m_editShotDialogue->setPlaceholderText(tr("Spoken English (US) actor line for Veo lip-sync (6–16 words), or empty for silent beat"));
    shotForm->addRow(tr("Spoken Dialogue:"), m_editShotDialogue);

    m_editShotSubtitle = new QLineEdit(rightBox);
    shotForm->addRow(tr("Optional Subtitle:"), m_editShotSubtitle);

    split->addWidget(rightBox);
    split->setSizes({420, 620});
    lay->addWidget(split, 1);

    auto *nextRow = new QHBoxLayout;
    m_btnGoToAssets = new QPushButton(tr("✓ Confirm Script && Generate Style Bible + Keyframes →"), page);
    m_btnGoToAssets->setObjectName(QStringLiteral("buttonStoryGenAssets"));
    m_btnGoToAssets->setMinimumHeight(36);
    m_btnGoToAssets->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 700; padding: 6px 14px; border-radius: 6px; }"));
    nextRow->addStretch();
    nextRow->addWidget(m_btnGoToAssets);
    lay->addLayout(nextRow);

    connect(m_tableShots, &QTableWidget::currentCellChanged, this, [this](int curRow, int, int, int) {
        if (m_updatingUi) return;
        _syncSelectedShotEditorsToState();
        _loadSelectedShotIntoEditors(curRow);
    });
    auto syncShotTimingLive = [this]() {
        if (m_updatingUi) return;
        _syncSelectedShotEditorsToState();
        if (!m_manifestPath.isEmpty())
        {
            m_workflow->state().saveToFile(m_manifestPath);
        }
        if (m_editingShotRow == m_reviewShotRow && m_spinClipGenDur && m_editingShotRow >= 0
            && m_editingShotRow < m_workflow->state().shots.size())
        {
            const QSignalBlocker b(m_spinClipGenDur);
            m_spinClipGenDur->setValue(qBound(3, m_workflow->state().shots[m_editingShotRow].generationDurationSec, 15));
        }
    };
    auto *shotTextSaveTimer = new QTimer(page);
    shotTextSaveTimer->setSingleShot(true);
    shotTextSaveTimer->setInterval(300);
    connect(shotTextSaveTimer, &QTimer::timeout, this, [this]() {
        if (m_updatingUi) return;
        _syncSelectedShotEditorsToState();
        if (!m_manifestPath.isEmpty())
        {
            m_workflow->state().saveToFile(m_manifestPath);
        }
    });
    auto scheduleShotTextSave = [this, shotTextSaveTimer]() {
        if (m_updatingUi) return;
        _syncSelectedShotEditorsToState();
        shotTextSaveTimer->start();
    };
    connect(m_spinShotGenDur, &QSpinBox::valueChanged, this, [syncShotTimingLive](int) { syncShotTimingLive(); });
    connect(m_spinShotEditDur, &QDoubleSpinBox::valueChanged, this, [syncShotTimingLive](double) { syncShotTimingLive(); });
    connect(m_comboShotMode, &QComboBox::currentIndexChanged, this, [syncShotTimingLive](int) { syncShotTimingLive(); });
    if (m_comboShotProduct)
    {
        connect(m_comboShotProduct, &QComboBox::currentIndexChanged, this, [syncShotTimingLive](int) { syncShotTimingLive(); });
    }
    connect(m_chkShotUpgradeTrigger, &QCheckBox::toggled, this, [syncShotTimingLive](bool) { syncShotTimingLive(); });
    connect(m_editShotStartPrompt, &QPlainTextEdit::textChanged, this, scheduleShotTextSave);
    connect(m_editShotEndPrompt, &QPlainTextEdit::textChanged, this, scheduleShotTextSave);
    connect(m_editShotVideoPrompt, &QPlainTextEdit::textChanged, this, scheduleShotTextSave);
    connect(m_editShotDialogue, &QLineEdit::textEdited, this, [scheduleShotTextSave](const QString &) { scheduleShotTextSave(); });
    connect(m_editShotSubtitle, &QLineEdit::textEdited, this, [scheduleShotTextSave](const QString &) { scheduleShotTextSave(); });
    connect(m_btnAddShot, &QPushButton::clicked, this, [this]() {
        _syncSelectedShotEditorsToState();
        auto &st = m_workflow->state();
        Storytelling::ShotContract s;
        s.shotId = QStringLiteral("S%1").arg(st.shots.size() + 1, 2, 10, QLatin1Char('0'));
        s.narrativeFunction = QStringLiteral("payoff");
        s.sceneSummary = tr("New shot");
        s.generationMode = QStringLiteral("frames_to_video");
        s.generationDurationSec = 4;
        s.targetEditDurationSec = 4.0;
        st.shots.append(s);
        st.saveToFile(m_manifestPath);
        _refreshShotTables();
        m_tableShots->selectRow(st.shots.size() - 1);
    });
    connect(m_btnRemoveShot, &QPushButton::clicked, this, [this]() {
        const int r = m_tableShots->currentRow();
        auto &st = m_workflow->state();
        if (r >= 0 && r < st.shots.size())
        {
            st.shots.removeAt(r);
            m_editingShotRow = -1;
            st.saveToFile(m_manifestPath);
            _refreshShotTables();
        }
    });
    connect(m_btnGoToAssets, &QPushButton::clicked, this, [this]() {
        _syncStateFromBriefTab();
        _syncSelectedShotEditorsToState();
        m_tabs->setCurrentIndex(2);
        _onGenerateAssets(false, -1);
    });

    return page;
}

QWidget *WidgetStoryStudio::_buildAssetsTab()
{
    auto *page = new QWidget(this);
    auto *lay = new QVBoxLayout(page);

    auto *topBar = new QHBoxLayout;
    topBar->setSpacing(6);
    topBar->addWidget(new QLabel(tr("Gate 2 — Keyframes & Card:"), page));
    m_comboAssetShot = new QComboBox(page);
    makeCompactCombo(m_comboAssetShot, 12);
    m_btnGenAllAssets = new QPushButton(tr("Generate Missing"), page);
    m_btnRegenSelectedAsset = new QPushButton(tr("Regenerate Shot"), page);
    m_btnRefreshOverlay = new QPushButton(tr("Refresh Card Preview"), page);
    topBar->addWidget(m_comboAssetShot, 1);
    topBar->addWidget(m_btnGenAllAssets);
    topBar->addWidget(m_btnRegenSelectedAsset);
    topBar->addWidget(m_btnRefreshOverlay);
    lay->addLayout(topBar);

    auto *grid = new QHBoxLayout;
    grid->setSpacing(6);
    auto makePreviewCard = [page](const QString &title, QLabel *&outLbl) {
        auto *box = new QGroupBox(title, page);
        auto *bl = new QVBoxLayout(box);
        bl->setContentsMargins(4, 4, 4, 4);
        outLbl = new QLabel(box);
        outLbl->setAlignment(Qt::AlignCenter);
        outLbl->setMinimumSize(110, 170);
        outLbl->setStyleSheet(QStringLiteral(
            "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 6px; color: #9ca3af; }"));
        bl->addWidget(outLbl, 1);
        return box;
    };
    grid->addWidget(makePreviewCard(tr("Character Bible"), m_labelCharPreview));
    grid->addWidget(makePreviewCard(tr("Shot Start Frame"), m_labelStartFramePreview));
    grid->addWidget(makePreviewCard(tr("Shot End Frame"), m_labelEndFramePreview));
    grid->addWidget(makePreviewCard(tr("Upgrade Card Preview"), m_labelOverlayPreview));
    lay->addLayout(grid, 1);

    auto *nextRow = new QHBoxLayout;
    m_btnConfirmAssets = new QPushButton(tr("✓ Confirm Bible, Keyframes && Card → Open Batch Production"), page);
    m_btnConfirmAssets->setObjectName(QStringLiteral("buttonStoryConfirmAssets"));
    m_btnConfirmAssets->setMinimumHeight(36);
    m_btnConfirmAssets->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 6px 14px; border-radius: 6px; }"));
    connect(m_btnConfirmAssets, &QPushButton::clicked, this, [this]() {
        m_workflow->state().humanConfirmedAssets = true;
        saveManifestNow();
        _appendLog(tr("✓ Gate 2 confirmed by human: Style Bible, Keyframes & Upgrade Card approved."));
        m_tabs->setCurrentIndex(3);
    });
    nextRow->addStretch();
    nextRow->addWidget(m_btnConfirmAssets);
    lay->addLayout(nextRow);

    connect(m_comboAssetShot, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        _refreshAssetPreviews();
    });
    connect(m_btnGenAllAssets, &QPushButton::clicked, this, [this]() { _onGenerateAssets(false, -1); });
    connect(m_btnRegenSelectedAsset, &QPushButton::clicked, this, [this]() {
        _onGenerateAssets(true, m_comboAssetShot->currentIndex());
    });
    connect(m_btnRefreshOverlay, &QPushButton::clicked, this, [this]() {
        _syncStateFromBriefTab();
        _refreshOverlayPreview();
    });

    return page;
}

QWidget *WidgetStoryStudio::_buildProductionTab()
{
    auto *page = new QWidget(this);
    auto *lay = new QVBoxLayout(page);
    lay->setSpacing(6);

    auto *topTelemetryRow = new QHBoxLayout;
    topTelemetryRow->setSpacing(6);
    m_labelProdTelemetry = new QLabel(page);
    m_labelProdTelemetry->setWordWrap(true);
    m_labelProdTelemetry->setStyleSheet(QStringLiteral(
        "background: rgba(16, 185, 129, 0.12); border: 1px solid rgba(16, 185, 129, 0.35); "
        "border-radius: 6px; padding: 5px 8px; font-weight: 600;"));
    m_comboFilmstripPartFilter = new QComboBox(page);
    m_comboFilmstripPartFilter->setObjectName(QStringLiteral("comboStoryFilmstripPartFilter"));
    makeCompactCombo(m_comboFilmstripPartFilter, 7);
    m_comboFilmstripPartFilter->addItem(tr("All Parts"), 0);
    m_comboFilmstripPartFilter->addItem(tr("Part 1"), 1);
    m_comboFilmstripPartFilter->addItem(tr("Part 2"), 2);
    m_comboFilmstripPartFilter->addItem(tr("Part 3"), 3);
    m_comboFilmstripPartFilter->setToolTip(tr("Filter the clip filmstrip by part (Part 1 / Part 2 / Part 3) for easy review of longer stories."));
    connect(m_comboFilmstripPartFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!m_updatingUi) _refreshShotFilmstrip();
    });
    m_btnWatchAssembledPreview = new QPushButton(tr("🎬 Watch Full Preview"), page);
    m_btnWatchAssembledPreview->setObjectName(QStringLiteral("buttonStoryWatchPreview"));
    m_btnWatchAssembledPreview->setToolTip(tr("Load and play the assembled draft video (or assemble it now if not built yet)"));
    m_btnWatchAssembledPreview->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 600; padding: 4px 10px; border-radius: 5px; }"));
    m_btnToggleAdvanced = new QPushButton(tr("⚙ Advanced ▾"), page);
    m_btnToggleAdvanced->setObjectName(QStringLiteral("buttonStoryToggleAdvanced"));
    m_btnToggleAdvanced->setCheckable(true);
    m_btnToggleAdvanced->setChecked(false);
    m_btnToggleAdvanced->setToolTip(tr("Show or hide per-clip developer controls, shot table, individual render buttons, and Cold-Audience check"));
    topTelemetryRow->addWidget(m_labelProdTelemetry, 1);
    topTelemetryRow->addWidget(m_comboFilmstripPartFilter);
    topTelemetryRow->addWidget(m_btnWatchAssembledPreview);
    topTelemetryRow->addWidget(m_btnToggleAdvanced);
    lay->addLayout(topTelemetryRow);

    // Visual Shot Filmstrip Timeline (click any clip to watch & leave feedback!)
    m_listShotFilmstrip = new QListWidget(page);
    m_listShotFilmstrip->setObjectName(QStringLiteral("listStoryShotFilmstrip"));
    m_listShotFilmstrip->setViewMode(QListView::IconMode);
    m_listShotFilmstrip->setFlow(QListView::LeftToRight);
    m_listShotFilmstrip->setWrapping(false);
    m_listShotFilmstrip->setResizeMode(QListView::Adjust);
    m_listShotFilmstrip->setMovement(QListView::Static);
    m_listShotFilmstrip->setIconSize(QSize(38, 52));
    m_listShotFilmstrip->setGridSize(QSize(112, 82));
    m_listShotFilmstrip->setFixedHeight(88);
    m_listShotFilmstrip->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_listShotFilmstrip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_listShotFilmstrip->setToolTip(
        tr("Click any clip to watch it and leave feedback (✓ OK / ✂ Trim / 🔧 Queue Fix). "
           "Icons: ✓ Approved · ⚠ Flagged by QA · 🔧 Fix Queued · ✂ Trim Queued."));
    lay->addWidget(m_listShotFilmstrip);

    // Middle: Side-by-Side Visual Continuity Deck + Embedded Live Video Player & Upgrade-Effect Tester
    auto *reviewDeck = new QSplitter(Qt::Horizontal, page);

    auto *contBox = new QGroupBox(tr("Continuity references"), reviewDeck);
    auto *contLay = new QVBoxLayout(contBox);
    contLay->setContentsMargins(4, 4, 4, 4);
    contLay->setSpacing(4);
    auto *frames = new QGridLayout;
    m_labelPrevClipCaption = new QLabel(contBox);
    m_labelPrevClipCaption->setStyleSheet(QStringLiteral("font-weight: 600; color: #93c5fd; font-size: 11px;"));
    m_prevClipFrame = new StoryFramePreview(contBox);
    m_prevClipFrame->setObjectName("storyPreviousEndFrame");
    m_labelCurrentStartCaption = new QLabel(contBox);
    m_labelCurrentStartCaption->setStyleSheet(QStringLiteral("font-weight: 600; color: #fde68a; font-size: 11px;"));
    m_currentStartFrame = new StoryFramePreview(contBox);
    m_currentStartFrame->setObjectName("storyCurrentStartFrame");
    frames->addWidget(m_labelPrevClipCaption, 0, 0);
    frames->addWidget(m_prevClipFrame, 1, 0);
    frames->addWidget(m_labelCurrentStartCaption, 0, 1);
    frames->addWidget(m_currentStartFrame, 1, 1);
    frames->setRowStretch(1, 1);
    contLay->addLayout(frames, 1);

    auto *miniRow = new QHBoxLayout;
    m_labelRefBibleMini = new QLabel(tr("Character"), contBox);
    m_labelRefBibleMini->setFixedSize(50, 50);
    m_labelRefBibleMini->setAlignment(Qt::AlignCenter);
    m_labelRefBibleMini->setStyleSheet(QStringLiteral(
        "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 4px; color: #9ca3af; font-size: 10px; }"));
    m_labelRefProdMini = new QLabel(tr("Product"), contBox);
    m_labelRefProdMini->setFixedSize(50, 50);
    m_labelRefProdMini->setAlignment(Qt::AlignCenter);
    m_labelRefProdMini->setStyleSheet(QStringLiteral(
        "QLabel { background: #141821; border: 1px solid #2b3245; border-radius: 4px; color: #9ca3af; font-size: 10px; }"));
    miniRow->addWidget(m_labelRefBibleMini);
    miniRow->addWidget(m_labelRefProdMini);
    contLay->addLayout(miniRow);
    reviewDeck->addWidget(contBox);

    // Right: Embedded Live Clip / Upgrade-Effect / Final Video Player
    auto *playerBox = new QGroupBox(tr("Live Clip && Upgrade-Effect Player"), reviewDeck);
    auto *playerLay = new QVBoxLayout(playerBox);
    playerLay->setContentsMargins(4, 4, 4, 4);
    playerLay->setSpacing(4);

    m_labelPlayerCaption = new QLabel(tr("Select any generated shot or assemble a preview to inspect here."), playerBox);
    m_labelPlayerCaption->setStyleSheet(QStringLiteral("font-weight: 600; color: #fde68a; font-size: 11px;"));
    playerLay->addWidget(m_labelPlayerCaption);

    m_videoSurface = new StoryVideoSurface(playerBox);
    m_videoSink = new QVideoSink(this);
    m_mediaPlayer = new QMediaPlayer(this);
    m_audioOutput = new QAudioOutput(QMediaDevices::defaultAudioOutput(), this);
    m_audioOutput->setVolume(0.9f);
    m_mediaPlayer->setAudioOutput(m_audioOutput);
    m_mediaPlayer->setVideoSink(m_videoSink);
    m_mediaPlayer->setLoops(1);
    auto *mediaDevices = new QMediaDevices(this);
    connect(mediaDevices, &QMediaDevices::audioOutputsChanged, this, [this]() {
        if (m_audioOutput)
        {
            m_audioOutput->setDevice(QMediaDevices::defaultAudioOutput());
        }
    });
    connect(m_videoSink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
        if (m_videoSurface)
        {
            m_videoSurface->setVideoFrame(frame);
        }
    });
    m_videoSurface->setClickHandler([this]() {
        if (m_btnPlayPause)
        {
            m_btnPlayPause->click();
        }
    });
    playerLay->addWidget(m_videoSurface, 1);

    auto *transportRow = new QHBoxLayout;
    transportRow->setSpacing(4);
    m_btnPlayPause = new QPushButton(tr("▶ Play"), playerBox);
    m_chkLoopPlayer = new QCheckBox(tr("Loop"), playerBox);
    m_chkLoopPlayer->setChecked(false);
    m_btnMutePlayer = new QPushButton(tr("🔊"), playerBox);
    m_btnMutePlayer->setFixedWidth(30);
    m_sliderPlayer = new QSlider(Qt::Horizontal, playerBox);
    m_sliderPlayer->setRange(0, 0);
    m_labelPlayerTime = new QLabel(QStringLiteral("00:00.0 / 00:00.0"), playerBox);
    m_btnOpenExternal = new QPushButton(tr("↗ Ext"), playerBox);
    m_btnOpenExternal->setToolTip(tr("Open video in external player"));
    transportRow->addWidget(m_btnPlayPause);
    transportRow->addWidget(m_chkLoopPlayer);
    transportRow->addWidget(m_btnMutePlayer);
    transportRow->addWidget(m_sliderPlayer, 1);
    transportRow->addWidget(m_labelPlayerTime);
    transportRow->addWidget(m_btnOpenExternal);
    playerLay->addLayout(transportRow);

    // Inline Upgrade-Effect Live Tester Bar (test video-game upgrade card + SFX on the clip without regenerating!)
    auto *fxRow = new QHBoxLayout;
    fxRow->setSpacing(4);
    fxRow->addWidget(new QLabel(tr("Card:"), playerBox));
    m_comboLiveUpgradeStyle = new QComboBox(playerBox);
    makeCompactCombo(m_comboLiveUpgradeStyle, 7);
    m_comboLiveUpgradeStyle->addItem(tr("Off"), QStringLiteral("none"));
    m_comboLiveUpgradeStyle->addItem(tr("Hybrid"), QStringLiteral("luxury_gaming"));
    m_comboLiveUpgradeStyle->addItem(tr("Luxury"), QStringLiteral("luxury_upgrade"));
    m_comboLiveUpgradeStyle->addItem(tr("RPG"), QStringLiteral("gaming_rpg"));
    m_chkLiveShowPrice = new QCheckBox(tr("Price"), playerBox);
    m_spinLiveTriggerSec = new QDoubleSpinBox(playerBox);
    m_spinLiveTriggerSec->setRange(0.0, 12.0);
    m_spinLiveTriggerSec->setSingleStep(0.2);
    m_spinLiveTriggerSec->setDecimals(1);
    m_spinLiveTriggerSec->setPrefix(tr("@"));
    m_spinLiveTriggerSec->setSuffix(QStringLiteral("s"));
    m_spinLiveTriggerSec->setValue(0.6);
    m_spinLiveTriggerSec->setToolTip(tr("Start offset inside the clip when testing FX + SFX"));
    m_spinLiveDurationSec = new QDoubleSpinBox(playerBox);
    m_spinLiveDurationSec->setObjectName(QStringLiteral("spinStoryCardDurationSec"));
    m_spinLiveDurationSec->setRange(0.8, 8.0);
    m_spinLiveDurationSec->setSingleStep(0.2);
    m_spinLiveDurationSec->setDecimals(1);
    m_spinLiveDurationSec->setPrefix(tr("⏱ "));
    m_spinLiveDurationSec->setSuffix(QStringLiteral("s"));
    m_spinLiveDurationSec->setValue(3.6);
    m_spinLiveDurationSec->setToolTip(tr("How long the Upgrade Card stays readable on screen (default 3.6s)"));
    m_comboLiveSfx = new QComboBox(playerBox);
    makeCompactCombo(m_comboLiveSfx, 7);
    m_comboLiveSfx->addItem(tr("Unlock"), QStringLiteral("pradize_unlock_01"));
    m_comboLiveSfx->addItem(tr("Chime"), QStringLiteral("luxury_chime_01"));
    m_comboLiveSfx->addItem(tr("RPG"), QStringLiteral("rpg_levelup_01"));
    m_comboLiveSfx->addItem(tr("Silent"), QStringLiteral("none"));
    m_btnTestUpgradeOnClip = new QPushButton(tr("🎮 Test FX + SFX"), playerBox);
    m_btnTestUpgradeOnClip->setObjectName(QStringLiteral("buttonStoryTestUpgradeEffect"));
    m_btnTestUpgradeOnClip->setToolTip(tr("Test Upgrade Effect + Sound on this clip"));
    m_btnTestUpgradeOnClip->setStyleSheet(QStringLiteral(
        "QPushButton { background: #7c3aed; color: white; font-weight: 600; padding: 3px 8px; border-radius: 4px; }"));
    fxRow->addWidget(m_comboLiveUpgradeStyle);
    fxRow->addWidget(m_chkLiveShowPrice);
    fxRow->addWidget(m_spinLiveTriggerSec);
    fxRow->addWidget(m_spinLiveDurationSec);
    fxRow->addWidget(m_comboLiveSfx);
    fxRow->addWidget(m_btnTestUpgradeOnClip);
    playerLay->addLayout(fxRow);

    reviewDeck->addWidget(playerBox);
    reviewDeck->setSizes({300, 640});
    lay->addWidget(reviewDeck, 1);

    // Unified Single-Pass Feedback Box (review every clip in one pass, queue fixes for anything wrong, then apply once!)
    auto *fbBox = new QGroupBox(tr("Clip Feedback — Click a Clip Above, Type What to Fix, Then Apply Once"), page);
    fbBox->setObjectName(QStringLiteral("groupStoryClipFeedback"));
    fbBox->setStyleSheet(QStringLiteral(
        "QGroupBox#groupStoryClipFeedback { border: 1px solid #3b82f6; border-radius: 6px; margin-top: 8px; padding-top: 6px; } "
        "QGroupBox#groupStoryClipFeedback::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #93c5fd; font-weight: 700; }"));
    auto *fbLay = new QVBoxLayout(fbBox);
    fbLay->setContentsMargins(6, 4, 6, 4);
    fbLay->setSpacing(4);

    auto *fbTopRow = new QHBoxLayout;
    fbTopRow->setSpacing(4);
    m_labelFeedbackClipTitle = new QLabel(tr("Select a clip above"), fbBox);
    m_labelFeedbackClipTitle->setStyleSheet(QStringLiteral("font-weight: 700; color: #fde68a;"));
    m_btnPrevClip = new QPushButton(tr("← Prev"), fbBox);
    m_btnNextClip = new QPushButton(tr("Next →"), fbBox);
    m_btnClipKeep = new QPushButton(tr("✓ OK / Keep"), fbBox);
    m_btnClipKeep->setObjectName(QStringLiteral("buttonStoryClipKeep"));
    m_btnClipKeep->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 600; padding: 3px 8px; border-radius: 4px; }"));
    m_spinClipTrimSec = new QDoubleSpinBox(fbBox);
    m_spinClipTrimSec->setObjectName(QStringLiteral("spinStoryClipTrimSec"));
    m_spinClipTrimSec->setRange(0.8, 15.0);
    m_spinClipTrimSec->setSingleStep(0.2);
    m_spinClipTrimSec->setDecimals(1);
    m_spinClipTrimSec->setSuffix(QStringLiteral("s"));
    m_spinClipTrimSec->setValue(3.0);
    m_btnClipQueueTrim = new QPushButton(tr("✂ Trim"), fbBox);
    m_btnClipQueueTrim->setObjectName(QStringLiteral("buttonStoryClipQueueTrim"));
    m_btnClipQueueFix = new QPushButton(tr("🔧 Queue Fix"), fbBox);
    m_btnClipQueueFix->setObjectName(QStringLiteral("buttonStoryClipQueueFix"));
    m_btnClipQueueFix->setStyleSheet(QStringLiteral(
        "QPushButton { background: #d97706; color: white; font-weight: 600; padding: 3px 8px; border-radius: 4px; }"));
    m_btnClipClearFeedback = new QPushButton(tr("Cancel fix"), fbBox);
    m_btnClipClearFeedback->setObjectName(QStringLiteral("buttonStoryClipClearFeedback"));
    m_btnClipClearFeedback->setToolTip(tr(
        "Clear the queued action and note for this clip only. "
        "Your current video and queued fixes for other clips stay unchanged."));
    fbTopRow->addWidget(m_labelFeedbackClipTitle);
    fbTopRow->addWidget(m_btnPrevClip);
    fbTopRow->addWidget(m_btnNextClip);
    fbTopRow->addStretch(1);
    fbTopRow->addWidget(m_btnClipKeep);
    fbTopRow->addWidget(m_spinClipTrimSec);
    fbTopRow->addWidget(m_btnClipQueueTrim);
    fbTopRow->addWidget(m_btnClipQueueFix);
    fbTopRow->addWidget(m_btnClipClearFeedback);
    fbLay->addLayout(fbTopRow);

    m_labelFeedbackClipIssue = new QLabel(fbBox);
    m_labelFeedbackClipIssue->setWordWrap(true);
    m_labelFeedbackClipIssue->setStyleSheet(QStringLiteral("color: #fca5a5; font-size: 11px;"));
    m_labelFeedbackClipIssue->hide();
    fbLay->addWidget(m_labelFeedbackClipIssue);

    auto *fbNoteRow = new QHBoxLayout;
    fbNoteRow->setSpacing(6);
    auto *lblWhatToFix = new QLabel(tr("What to fix:"), fbBox);
    lblWhatToFix->setStyleSheet(QStringLiteral("font-weight: 700; color: #f8fafc;"));
    fbNoteRow->addWidget(lblWhatToFix);
    m_editClipFeedback = new QLineEdit(fbBox);
    m_editClipFeedback->setObjectName(QStringLiteral("editStoryClipFeedback"));
    m_editClipFeedback->setMinimumHeight(28);
    m_editClipFeedback->setStyleSheet(QStringLiteral(
        "QLineEdit { background: #0f172a; color: #f8fafc; border: 1px solid #60a5fa; border-radius: 5px; padding: 3px 8px; } "
        "QLineEdit:focus { border: 2px solid #f59e0b; background: #111827; }"));
    m_editClipFeedback->setPlaceholderText(
        tr("Describe a fix, an extra scene or a dialogue rewrite. Typing queues the fix."));
    m_editClipFeedback->setToolTip(tr("Visual fixes keep the original words. For an expansion, describe the new moment "
        "and the director can write extra dialogue. To replace a line, ask for a rewrite explicitly."));
    m_comboClipReplacement = new QComboBox(fbBox);
    m_comboClipReplacement->setObjectName("comboStoryClipReplacement");
    m_comboClipReplacement->addItem(tr("1 clip"), 1);
    m_comboClipReplacement->addItem(tr("2 clips"), 2);
    m_comboClipReplacement->addItem(tr("3 clips"), 3);
    m_comboClipReplacement->addItem(tr("AI decides (1–3)"), 0);
    m_comboClipReplacement->setToolTip(tr("Choose how many new clips to generate. Each uses credits. "
        "For an entrance before approved dialogue, one new clip can show the arrival and keep the existing dialogue."));
    m_spinClipGenDur = new QSpinBox(fbBox);
    m_spinClipGenDur->setObjectName(QStringLiteral("spinStoryClipGenDur"));
    m_spinClipGenDur->setRange(3, 15);
    m_spinClipGenDur->setPrefix(tr("Len: "));
    m_spinClipGenDur->setSuffix(QStringLiteral(" s"));
    m_spinClipGenDur->setValue(6);
    m_spinClipGenDur->setToolTip(
        tr("Clip generation duration sent to Google Flow (saves & auto-queues Fix immediately when changed, e.g. 6 s → 7 s or 8 s)."));
    connect(m_spinClipGenDur, &QSpinBox::valueChanged, this, [this](int sec) {
        if (m_updatingUi || m_busy) return;
        const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
            ? m_reviewShotRow
            : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
        if (row < 0 || row >= m_workflow->state().shots.size()) return;
        auto &shot = m_workflow->state().shots[row];
        const int clamped = qBound(3, sec, 15);
        const bool changed = (shot.generationDurationSec != clamped);
        shot.generationDurationSec = clamped;
        if (Storytelling::Direction::enabled(m_workflow->state()))
            shot.targetEditDurationSec = qMin(shot.targetEditDurationSec, double(shot.generationDurationSec));
        else if (shot.targetEditDurationSec < double(shot.generationDurationSec))
        {
            shot.targetEditDurationSec = double(shot.generationDurationSec);
        }
        if (m_editingShotRow == row && m_spinShotGenDur && m_spinShotEditDur)
        {
            const QSignalBlocker b1(m_spinShotGenDur);
            const QSignalBlocker b2(m_spinShotEditDur);
            m_spinShotGenDur->setValue(shot.generationDurationSec);
            m_spinShotEditDur->setValue(shot.targetEditDurationSec);
        }
        const bool hasClip = !shot.effectiveClipPath().isEmpty() && QFileInfo::exists(shot.effectiveClipPath());
        if (changed && hasClip && shot.humanFeedbackAction != QLatin1String("regenerate"))
        {
            const QString note = m_editClipFeedback ? m_editClipFeedback->text().trimmed() : shot.humanNote;
            const bool rebuildKf = m_chkClipRebuildKf && m_chkClipRebuildKf->isChecked();
            const bool rechain = m_chkClipRechainNext && m_chkClipRechainNext->isChecked();
            m_workflow->setClipHumanFeedback(row, QStringLiteral("regenerate"), note, 0.0, rebuildKf, rechain,
                                             m_comboClipReplacement->currentData().toInt());
            _refreshShotTables();
            _refreshProductionTelemetry();
            _loadClipFeedbackEditor(row);
        }
        else if (!m_manifestPath.isEmpty())
        {
            m_workflow->state().saveToFile(m_manifestPath);
        }
    });
    m_chkClipRebuildKf = new QCheckBox(tr("Rebuild start frame"), fbBox);
    m_chkClipRebuildKf->setToolTip(tr("Check this if the defect is already visible in the selected clip’s start frame."));
    m_chkClipRebuildKf->setObjectName(QStringLiteral("checkStoryClipRebuildKf"));
    m_chkClipRechainNext = new QCheckBox(tr("Re-chain next"), fbBox);
    m_chkClipRechainNext->setObjectName(QStringLiteral("checkStoryClipRechainNext"));
    m_chkClipRechainNext->setToolTip(
        tr("Use this clip’s new last frame to regenerate the following clip for visual continuity. "
           "This can cost extra credits. Dialogue and subtitles update independently."));
    fbNoteRow->addWidget(m_editClipFeedback, 1);
    fbLay->addLayout(fbNoteRow);
    auto *replacementRow = new QHBoxLayout;
    replacementRow->addWidget(new QLabel(tr("Replace with"), fbBox));
    replacementRow->addWidget(m_comboClipReplacement);
    replacementRow->addWidget(m_spinClipGenDur);
    replacementRow->addWidget(m_chkClipRebuildKf);
    replacementRow->addWidget(m_chkClipRechainNext);
    replacementRow->addStretch();
    fbLay->addLayout(replacementRow);
    lay->addWidget(fbBox);

    // Clean 3-Button Main Action Bar (the ONLY buttons needed for normal single-pass review!)
    auto *primaryBar = new QHBoxLayout;
    primaryBar->setSpacing(8);
    m_btnApplyAllFeedback = new QPushButton(tr("⚡ Apply All Feedback && Rebuild Video"), page);
    m_btnApplyAllFeedback->setObjectName(QStringLiteral("buttonStoryApplyAllFeedback"));
    m_btnApplyAllFeedback->setMinimumHeight(32);
    m_btnApplyAllFeedback->setStyleSheet(QStringLiteral(
        "QPushButton { background: #ea580c; color: white; font-weight: 700; padding: 5px 12px; border-radius: 5px; }"
        "QPushButton:disabled { background: #374151; color: #9ca3af; }"));
    m_btnQuickPart2 = new QPushButton(tr("▶ Generate Part 2 (Continuation)"), page);
    m_btnQuickPart2->setObjectName(QStringLiteral("buttonStoryQuickPart2"));
    m_btnQuickPart2->setMinimumHeight(32);
    m_btnQuickPart2->setStyleSheet(QStringLiteral(
        "QPushButton { background: #0284c7; color: white; font-weight: 700; padding: 5px 12px; border-radius: 5px; }"));
    m_btnQuickPart2->setToolTip(tr("Generate all remaining Part 2 clips continuously (anchored to Part 1's ending frame) and auto-assemble the preview."));
    m_btnQuickPart2->hide(); // Shown automatically when 2-Step mode is checked!
    m_btnConfirmFinalSave = new QPushButton(tr("✓ Confirm && Save Video"), page);
    m_btnConfirmFinalSave->setObjectName(QStringLiteral("buttonStoryConfirmFinalSave"));
    m_btnConfirmFinalSave->setMinimumHeight(32);
    m_btnConfirmFinalSave->setEnabled(false);
    m_btnConfirmFinalSave->setStyleSheet(QStringLiteral(
        "QPushButton { background: #059669; color: white; font-weight: 700; padding: 5px 14px; border-radius: 5px; }"
        "QPushButton:disabled { background: #374151; color: #9ca3af; }"));
    primaryBar->addWidget(m_btnApplyAllFeedback);
    primaryBar->addWidget(m_btnQuickPart2);
    primaryBar->addStretch(1);
    primaryBar->addWidget(m_btnConfirmFinalSave);
    lay->addLayout(primaryBar);

    // Collapsible Advanced / Dev Controls Drawer (hidden by default so normal workflow stays dead-simple!)
    m_advancedProdDrawer = new QGroupBox(tr("Advanced / Developer Controls"), page);
    m_advancedProdDrawer->setObjectName(QStringLiteral("widgetStoryAdvancedDrawer"));
    auto *advLay = new QVBoxLayout(m_advancedProdDrawer);
    advLay->setContentsMargins(6, 4, 6, 4);
    advLay->setSpacing(4);

    auto *advTopRow = new QHBoxLayout;
    advTopRow->setSpacing(6);
    advTopRow->addWidget(new QLabel(tr("Review mode:"), m_advancedProdDrawer));
    m_comboProdReviewMode = new QComboBox(m_advancedProdDrawer);
    m_comboProdReviewMode->setObjectName(QStringLiteral("comboStoryProdReviewMode"));
    makeCompactCombo(m_comboProdReviewMode, 14);
    m_comboProdReviewMode->setMaximumWidth(210);
    m_comboProdReviewMode->addItem(tr("Batch clip feedback"), QStringLiteral("batch"));
    m_comboProdReviewMode->addItem(tr("Pause per clip (Dev)"), QStringLiteral("per_clip"));
    m_comboProdReviewMode->addItem(tr("Automatic (No pause)"), QStringLiteral("auto"));
    m_btnApproveAllUnreviewed = new QPushButton(tr("✓ Keep All Unreviewed"), m_advancedProdDrawer);
    m_btnApproveAllUnreviewed->setObjectName(QStringLiteral("buttonStoryApproveAllUnreviewed"));
    advTopRow->addWidget(m_comboProdReviewMode);
    advTopRow->addWidget(m_btnApproveAllUnreviewed);
    advTopRow->addStretch(1);
    advLay->addLayout(advTopRow);

    m_tableProdShots = new QTableWidget(0, 8, m_advancedProdDrawer);
    m_tableProdShots->setObjectName(QStringLiteral("tableStoryProduction"));
    m_tableProdShots->setHorizontalHeaderLabels({
        tr("Shot"), tr("Function"), tr("Mode"), tr("AI QA State"),
        tr("Human Gate"), tr("Attempts"), tr("Credits"), tr("Review / Human Style Note")
    });
    m_tableProdShots->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableProdShots->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tableProdShots->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableProdShots->horizontalHeader()->setStretchLastSection(true);
    m_tableProdShots->setMinimumHeight(88);
    m_tableProdShots->setMaximumHeight(130);
    advLay->addWidget(m_tableProdShots);

    auto *runRow = new QHBoxLayout;
    runRow->setSpacing(4);
    m_btnRunSelectedShot = new QPushButton(tr("▶ Selected Clip"), m_advancedProdDrawer);
    m_btnRunSelectedShot->setObjectName(QStringLiteral("buttonStoryRunSelectedShot"));
    m_btnRunPart1 = new QPushButton(tr("▶ Part 1 Only"), m_advancedProdDrawer);
    m_btnRunPart1->setObjectName(QStringLiteral("buttonStoryRunPart1"));
    m_btnRunPart2 = new QPushButton(tr("▶ Part 2 Only"), m_advancedProdDrawer);
    m_btnRunPart2->setObjectName(QStringLiteral("buttonStoryRunPart2"));
    m_btnRunPart3 = new QPushButton(tr("▶ Part 3 Only"), m_advancedProdDrawer);
    m_btnRunPart3->setObjectName(QStringLiteral("buttonStoryRunPart3"));
    m_btnRunAllShots = new QPushButton(tr("▶ Produce All Pending"), m_advancedProdDrawer);
    m_btnRunAllShots->setObjectName(QStringLiteral("buttonStoryRunAllShots"));
    runRow->addWidget(m_btnRunSelectedShot);
    runRow->addWidget(m_btnRunPart1);
    runRow->addWidget(m_btnRunPart2);
    runRow->addWidget(m_btnRunPart3);
    runRow->addWidget(m_btnRunAllShots);
    runRow->addStretch(1);
    advLay->addLayout(runRow);

    auto *shotToolsRow = new QHBoxLayout;
    shotToolsRow->setSpacing(4);
    m_btnPatchShot = new QPushButton(tr("🔧 Patch Shot…"), m_advancedProdDrawer);
    m_btnPatchShot->setObjectName(QStringLiteral("buttonStoryPatchFailedShot"));
    m_btnHumanConfirmContinue = new QPushButton(tr("✓ Confirm && Continue →"), m_advancedProdDrawer);
    m_btnHumanConfirmContinue->setObjectName(QStringLiteral("buttonStoryHumanConfirmContinue"));
    m_btnHumanRejectNote = new QPushButton(tr("↻ Retry w/ Note…"), m_advancedProdDrawer);
    m_btnHumanRejectNote->setObjectName(QStringLiteral("buttonStoryHumanRejectNote"));
    m_btnTrimShot = new QPushButton(tr("✂ Trim…"), m_advancedProdDrawer);
    m_btnResetShot = new QPushButton(tr("↺ Reset"), m_advancedProdDrawer);
    shotToolsRow->addWidget(m_btnPatchShot);
    shotToolsRow->addWidget(m_btnHumanConfirmContinue);
    shotToolsRow->addWidget(m_btnHumanRejectNote);
    shotToolsRow->addWidget(m_btnTrimShot);
    shotToolsRow->addWidget(m_btnResetShot);
    shotToolsRow->addStretch(1);
    advLay->addLayout(shotToolsRow);

    auto *asmRow = new QHBoxLayout;
    asmRow->setSpacing(4);
    m_btnAssemblePart1 = new QPushButton(tr("🎬 Preview Part 1"), m_advancedProdDrawer);
    m_btnAssemblePart1->setObjectName(QStringLiteral("buttonStoryAssemblePart1"));
    m_btnAssemblePart2 = new QPushButton(tr("🎬 Preview Part 2"), m_advancedProdDrawer);
    m_btnAssemblePart2->setObjectName(QStringLiteral("buttonStoryAssemblePart2"));
    m_btnAssemblePart3 = new QPushButton(tr("🎬 Preview Part 3"), m_advancedProdDrawer);
    m_btnAssemblePart3->setObjectName(QStringLiteral("buttonStoryAssemblePart3"));
    m_btnAssembleFull = new QPushButton(tr("🎬 Preview Full"), m_advancedProdDrawer);
    m_btnAssembleFull->setObjectName(QStringLiteral("buttonStoryAssembleFull"));
    m_btnColdReview = new QPushButton(tr("👁 Cold Check"), m_advancedProdDrawer);
    asmRow->addWidget(m_btnAssemblePart1);
    asmRow->addWidget(m_btnAssemblePart2);
    asmRow->addWidget(m_btnAssemblePart3);
    asmRow->addWidget(m_btnAssembleFull);
    asmRow->addWidget(m_btnColdReview);
    asmRow->addStretch(1);
    advLay->addLayout(asmRow);

    m_textColdReview = new QPlainTextEdit(m_advancedProdDrawer);
    m_textColdReview->setReadOnly(true);
    m_textColdReview->setMaximumHeight(52);
    m_textColdReview->setPlaceholderText(
        tr("Cold-Audience Final Review (blind reconstruction without script) results appear here…"));
    advLay->addWidget(m_textColdReview);

    m_advancedProdDrawer->hide();
    lay->addWidget(m_advancedProdDrawer);

    connect(m_btnToggleAdvanced, &QPushButton::toggled, this, [this](bool show) {
        if (m_advancedProdDrawer) m_advancedProdDrawer->setVisible(show);
        if (m_btnToggleAdvanced) m_btnToggleAdvanced->setText(show ? tr("⚙ Advanced ▴") : tr("⚙ Advanced ▾"));
    });
    connect(m_btnWatchAssembledPreview, &QPushButton::clicked, this, [this]() {
        if (!m_pendingAssembledPath.isEmpty() && QFileInfo::exists(m_pendingAssembledPath))
        {
            _loadVideoIntoPlayer(m_pendingAssembledPath, tr("🎬 Assembled Draft Video — watch & give feedback on any clip below"), true);
            return;
        }
        const auto &st = m_workflow->state();
        const QString existing = (!st.assembledVideoPath.isEmpty() && QFileInfo::exists(st.assembledVideoPath))
            ? st.assembledVideoPath
            : ((!st.part1VideoPath.isEmpty() && QFileInfo::exists(st.part1VideoPath)) ? st.part1VideoPath : QString{});
        if (!existing.isEmpty())
        {
            m_pendingAssembledPath = existing;
            _loadVideoIntoPlayer(existing, tr("🎬 Assembled Draft Video — watch & give feedback on any clip below"), true);
            _refreshProductionTelemetry();
            return;
        }
        _onAssemblePreview(st.teaserMode
                               ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only
                               : Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined);
    });
    connect(m_btnQuickPart2, &QPushButton::clicked, this, [this]() {
        const int targetPart = m_btnQuickPart2->property("nextPartNumber").toInt();
        if (targetPart == 2 || targetPart == 3)
        {
            _onRunContinuousPipeline(targetPart);
        }
        else if (targetPart == 99)
        {
            _onAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined);
        }
        else
        {
            _onRunContinuousPipeline(2);
        }
    });
    // (m_textColdReview is already inside m_advancedProdDrawer)

    // Wire video player signals
    connect(m_btnPlayPause, &QPushButton::clicked, this, [this]() {
        if (m_mediaPlayer->playbackState() == QMediaPlayer::PlayingState)
        {
            m_pendingAutoPlay = false;
            m_mediaPlayer->pause();
            return;
        }
        if (m_loadedVideoPath.isEmpty() || !QFileInfo::exists(m_loadedVideoPath))
        {
            // Fall back to loading the currently selected clip if nothing is loaded yet
            const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
                ? m_reviewShotRow
                : 0;
            if (row >= 0 && row < m_workflow->state().shots.size())
            {
                _refreshContinuityInspector(row, /*autoPlay=*/true);
            }
            return;
        }
        if (m_mediaPlayer->source().isEmpty())
        {
            if (m_audioOutput && m_audioOutput->device().isNull())
            {
                m_audioOutput->setDevice(QMediaDevices::defaultAudioOutput());
            }
            if (m_chkLoopPlayer)
            {
                m_mediaPlayer->setLoops(m_chkLoopPlayer->isChecked() ? QMediaPlayer::Infinite : 1);
            }
            m_pendingAutoPlay = true;
            m_mediaPlayer->setSource(QUrl::fromLocalFile(m_loadedVideoPath));
        }
        else
        {
            if (m_mediaPlayer->mediaStatus() == QMediaPlayer::EndOfMedia)
            {
                m_mediaPlayer->setPosition(0);
            }
            m_mediaPlayer->play();
        }
    });
    connect(m_chkLoopPlayer, &QCheckBox::toggled, this, [this](bool loop) {
        if (m_mediaPlayer)
        {
            m_mediaPlayer->setLoops(loop ? QMediaPlayer::Infinite : 1);
        }
    });
    connect(m_mediaPlayer, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState st) {
        m_btnPlayPause->setText(st == QMediaPlayer::PlayingState ? tr("⏸ Pause") : tr("▶ Play"));
    });
    connect(m_mediaPlayer, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus st) {
        if ((st == QMediaPlayer::LoadedMedia || st == QMediaPlayer::BufferedMedia) && m_pendingAutoPlay)
        {
            m_pendingAutoPlay = false;
            if (!m_mediaPlayer->audioTracks().isEmpty() && m_mediaPlayer->activeAudioTrack() < 0)
            {
                m_mediaPlayer->setActiveAudioTrack(0);
            }
            m_mediaPlayer->play();
        }
        else if (st == QMediaPlayer::EndOfMedia && (!m_chkLoopPlayer || !m_chkLoopPlayer->isChecked()))
        {
            // Release FFmpeg decoder & PipeWire audio buffers once a non-looped clip finishes
            m_pendingAutoPlay = false;
            m_mediaPlayer->stop();
            m_mediaPlayer->setSource(QUrl{});
        }
    });
    connect(m_mediaPlayer, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &errStr) {
        if (!errStr.trimmed().isEmpty() && m_labelPlayerCaption)
        {
            m_labelPlayerCaption->setText(tr("⚠ Video player error: %1 (click ↗ Ext to play in external player)").arg(errStr));
        }
    });
    connect(m_mediaPlayer, &QMediaPlayer::durationChanged, this, [this](qint64 dur) {
        m_sliderPlayer->setRange(0, int(dur));
        m_labelPlayerTime->setText(QStringLiteral("%1 / %2").arg(formatMs(m_mediaPlayer->position()), formatMs(dur)));
    });
    connect(m_mediaPlayer, &QMediaPlayer::positionChanged, this, [this](qint64 pos) {
        if (!m_scrubbingSlider)
        {
            m_sliderPlayer->setValue(int(pos));
        }
        m_labelPlayerTime->setText(QStringLiteral("%1 / %2").arg(formatMs(pos), formatMs(m_mediaPlayer->duration())));
    });
    connect(m_sliderPlayer, &QSlider::sliderPressed, this, [this]() { m_scrubbingSlider = true; });
    connect(m_sliderPlayer, &QSlider::sliderReleased, this, [this]() {
        m_scrubbingSlider = false;
        m_mediaPlayer->setPosition(m_sliderPlayer->value());
    });
    connect(m_btnMutePlayer, &QPushButton::clicked, this, [this]() {
        const bool nextMute = !m_audioOutput->isMuted();
        m_audioOutput->setMuted(nextMute);
        m_btnMutePlayer->setText(nextMute ? tr("🔇") : tr("🔊"));
    });
    connect(m_btnOpenExternal, &QPushButton::clicked, this, [this]() {
        if (!m_loadedVideoPath.isEmpty() && QFileInfo::exists(m_loadedVideoPath))
        {
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_loadedVideoPath));
        }
    });

    // Wire live upgrade-effect tuner sync back to Tab 1 + state
    auto syncLiveOverlay = [this]() {
        if (m_updatingUi) return;
        const QString stVal = m_comboLiveUpgradeStyle->currentData().toString();
        auto &ov = m_workflow->state().upgradeOverlay;
        ov.enabled = (stVal != QLatin1String("none"));
        ov.visualStyle = stVal;
        ov.showPrice = m_chkLiveShowPrice->isChecked();
        ov.triggerTimeSec = m_spinLiveTriggerSec->value();
        if (m_spinLiveDurationSec) ov.durationSec = m_spinLiveDurationSec->value();
        ov.soundEffectId = m_comboLiveSfx->currentData().toString();
        {
            const QSignalBlocker b1(m_comboUpgradeStyle);
            const QSignalBlocker b2(m_chkShowPrice);
            const QSignalBlocker b3(m_comboSfx);
            const int idx1 = m_comboUpgradeStyle->findData(stVal);
            if (idx1 >= 0) m_comboUpgradeStyle->setCurrentIndex(idx1);
            m_chkShowPrice->setChecked(ov.showPrice);
            const int idx3 = m_comboSfx->findData(ov.soundEffectId);
            if (idx3 >= 0) m_comboSfx->setCurrentIndex(idx3);
        }
        m_workflow->state().saveToFile(m_manifestPath);
    };
    connect(m_comboLiveUpgradeStyle, QOverload<int>::of(&QComboBox::currentIndexChanged), this, syncLiveOverlay);
    connect(m_chkLiveShowPrice, &QCheckBox::toggled, this, syncLiveOverlay);
    connect(m_spinLiveTriggerSec, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, syncLiveOverlay);
    connect(m_spinLiveDurationSec, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, syncLiveOverlay);
    connect(m_comboLiveSfx, QOverload<int>::of(&QComboBox::currentIndexChanged), this, syncLiveOverlay);

    connect(m_comboProdReviewMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updatingUi) return;
        _setReviewMode(m_comboProdReviewMode->currentData().toString());
    });
    connect(m_btnPrevClip, &QPushButton::clicked, this, [this]() { _onSelectAdjacentClip(-1); });
    connect(m_btnNextClip, &QPushButton::clicked, this, [this]() { _onSelectAdjacentClip(1); });
    connect(m_btnClipKeep, &QPushButton::clicked, this, &WidgetStoryStudio::_onClipFeedbackKeep);
    connect(m_btnClipQueueTrim, &QPushButton::clicked, this, &WidgetStoryStudio::_onClipFeedbackQueueTrim);
    connect(m_btnClipQueueFix, &QPushButton::clicked, this, &WidgetStoryStudio::_onClipFeedbackQueueFix);
    connect(m_btnClipClearFeedback, &QPushButton::clicked, this, &WidgetStoryStudio::_onClipFeedbackClear);
    connect(m_editClipFeedback, &QLineEdit::returnPressed, this, &WidgetStoryStudio::_onClipFeedbackQueueFix);
    // Live auto-save & auto-queue as the user types or toggles checkboxes (no extra 'Queue Fix' click needed!)
    auto autoSyncClipFeedback = [this](bool fromTyping) {
        if (m_updatingUi || m_busy) return;
        const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
            ? m_reviewShotRow
            : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
        if (row < 0 || row >= m_workflow->state().shots.size()) return;
        const auto &cur = m_workflow->state().shots[row];
        const QString note = m_editClipFeedback ? m_editClipFeedback->text().trimmed() : QString{};
        const bool rebuildKf = m_chkClipRebuildKf && m_chkClipRebuildKf->isChecked();
        const bool rechain = m_chkClipRechainNext && m_chkClipRechainNext->isChecked();

        QString nextAction = cur.humanFeedbackAction;
        const int count = m_comboClipReplacement->currentData().toInt();
        if (!note.isEmpty() || rebuildKf || count != 1)
        {
            if (nextAction.isEmpty() || nextAction == QLatin1String("approve"))
            {
                nextAction = QStringLiteral("regenerate");
            }
        }
        else if (fromTyping && nextAction == QLatin1String("regenerate") && !rebuildKf)
        {
            nextAction.clear();
        }
        const QString prevAction = cur.humanFeedbackAction;
        const bool actionChanged = (nextAction != prevAction);
        const double trimSec = (nextAction == QLatin1String("trim") && m_spinClipTrimSec)
            ? m_spinClipTrimSec->value()
            : cur.humanTrimToSec;
        m_workflow->setClipHumanFeedback(row, nextAction, note, trimSec, rebuildKf, rechain, count);
        if (actionChanged)
        {
            _refreshShotFilmstrip();
        }
        _refreshProductionTelemetry();
        if (m_labelFeedbackClipTitle)
        {
            const auto &updated = m_workflow->state().shots[row];
            QString statusBadge = tr("Unreviewed");
            if (updated.humanFeedbackAction == QLatin1String("regenerate")) statusBadge = tr("🔧 Fix Queued");
            else if (updated.humanFeedbackAction == QLatin1String("trim")) statusBadge = tr("✂ Trim %1s Queued").arg(QString::number(updated.humanTrimToSec, 'f', 1));
            else if (updated.humanApproved) statusBadge = tr("✓ OK");
            else if (updated.state == QLatin1String("ESCALATED")) statusBadge = tr("⚠ AI Flagged — Needs Review");
            m_labelFeedbackClipTitle->setText(
                tr("Clip %1/%2 — %3 (%4) [%5]")
                    .arg(row + 1).arg(m_workflow->state().shots.size())
                    .arg(updated.shotId, updated.narrativeFunction, statusBadge));
        }
    };
    connect(m_comboClipReplacement, &QComboBox::currentIndexChanged, this, [this](int) {
        if (!m_busy && !m_updatingUi) _onClipFeedbackQueueFix();
    });
    connect(m_editClipFeedback, &QLineEdit::textEdited, this, [autoSyncClipFeedback](const QString &) {
        autoSyncClipFeedback(true);
    });
    connect(m_chkClipRebuildKf, &QCheckBox::toggled, this, [autoSyncClipFeedback](bool) {
        autoSyncClipFeedback(false);
    });
    connect(m_chkClipRechainNext, &QCheckBox::toggled, this, [autoSyncClipFeedback](bool) {
        autoSyncClipFeedback(false);
    });
    connect(m_btnApproveAllUnreviewed, &QPushButton::clicked, this, &WidgetStoryStudio::_onApproveAllUnreviewed);
    connect(m_btnApplyAllFeedback, &QPushButton::clicked, this, &WidgetStoryStudio::_onApplyAllClipFeedback);
    auto selectAndPlayFilmstripRow = [this](int row) {
        if (m_updatingUi || row < 0 || row >= m_workflow->state().shots.size()) return;
        if (m_tableProdShots && row < m_tableProdShots->rowCount())
        {
            const QSignalBlocker b(m_tableProdShots);
            m_tableProdShots->selectRow(row);
        }
        m_reviewShotRow = row;
        _refreshContinuityInspector(row, /*autoPlay=*/true);
        _loadClipFeedbackEditor(row);
    };
    connect(m_listShotFilmstrip, &QListWidget::currentRowChanged, this, [this, selectAndPlayFilmstripRow](int listRow) {
        if (m_updatingUi || listRow < 0) return;
        QListWidgetItem *it = m_listShotFilmstrip->item(listRow);
        const int shotRow = (it && it->data(Qt::UserRole).isValid()) ? it->data(Qt::UserRole).toInt() : listRow;
        m_lastFilmstripRowChangedMs = QDateTime::currentMSecsSinceEpoch();
        m_lastFilmstripRowChangedIdx = shotRow;
        selectAndPlayFilmstripRow(shotRow);
    });
    connect(m_listShotFilmstrip, &QListWidget::itemClicked, this, [this, selectAndPlayFilmstripRow](QListWidgetItem *item) {
        if (!item || m_updatingUi) return;
        const int shotRow = item->data(Qt::UserRole).isValid()
            ? item->data(Qt::UserRole).toInt()
            : m_listShotFilmstrip->row(item);
        if (shotRow == m_lastFilmstripRowChangedIdx
            && (QDateTime::currentMSecsSinceEpoch() - m_lastFilmstripRowChangedMs) < 150)
        {
            return;
        }
        selectAndPlayFilmstripRow(shotRow);
    });
    connect(m_tableProdShots, &QTableWidget::currentCellChanged, this, [this](int curRow, int, int, int) {
        if (m_updatingUi) return;
        m_reviewShotRow = curRow;
        if (m_listShotFilmstrip)
        {
            const QSignalBlocker b(m_listShotFilmstrip);
            for (int r = 0; r < m_listShotFilmstrip->count(); ++r)
            {
                QListWidgetItem *it = m_listShotFilmstrip->item(r);
                if (it && it->data(Qt::UserRole).toInt() == curRow)
                {
                    m_listShotFilmstrip->setCurrentRow(r);
                    break;
                }
            }
        }
        _refreshContinuityInspector(curRow, /*autoPlay=*/true);
        _loadClipFeedbackEditor(curRow);
    });
    connect(m_btnTestUpgradeOnClip, &QPushButton::clicked, this, &WidgetStoryStudio::_onPreviewUpgradeEffectOnShot);
    connect(m_btnRunSelectedShot, &QPushButton::clicked, this, &WidgetStoryStudio::_onRunSingleShot);
    connect(m_btnRunPart1, &QPushButton::clicked, this, [this]() { _onRunPartProduction(1); });
    connect(m_btnRunPart2, &QPushButton::clicked, this, [this]() { _onRunPartProduction(2); });
    connect(m_btnRunPart3, &QPushButton::clicked, this, [this]() { _onRunPartProduction(3); });
    connect(m_btnRunAllShots, &QPushButton::clicked, this, [this]() { _onRunProduction(false); });
    connect(m_btnPatchShot, &QPushButton::clicked, this, &WidgetStoryStudio::_onPatchFailedShot);
    connect(m_btnHumanConfirmContinue, &QPushButton::clicked, this, &WidgetStoryStudio::_onHumanConfirmAndContinue);
    connect(m_btnHumanRejectNote, &QPushButton::clicked, this, &WidgetStoryStudio::_onHumanRejectWithNote);
    connect(m_btnTrimShot, &QPushButton::clicked, this, &WidgetStoryStudio::_onTrimSelectedShot);
    connect(m_btnResetShot, &QPushButton::clicked, this, &WidgetStoryStudio::_onResetSelectedShot);
    connect(m_btnAssemblePart1, &QPushButton::clicked, this, [this]() {
        _onAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only);
    });
    connect(m_btnAssemblePart2, &QPushButton::clicked, this, [this]() {
        _onAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only);
    });
    connect(m_btnAssemblePart3, &QPushButton::clicked, this, [this]() {
        _onAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope::Part3Only);
    });
    connect(m_btnAssembleFull, &QPushButton::clicked, this, [this]() {
        _onAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined);
    });
    connect(m_btnConfirmFinalSave, &QPushButton::clicked, this, &WidgetStoryStudio::_onConfirmAndSaveFinalVideo);
    connect(m_btnColdReview, &QPushButton::clicked, this, &WidgetStoryStudio::_onColdAudienceReview);

    return page;
}

void WidgetStoryStudio::_populateProductList(const QString &selectProductId)
{
    if (!m_listProducts) return;
    const QSignalBlocker block(m_listProducts);
    m_listProducts->clear();

    const QString query = m_editProductSearch ? m_editProductSearch->text().trimmed().toLower() : QString{};

    QSet<QString> checkedIds;
    if (m_workflow)
    {
        for (const auto &fp : m_workflow->state().bible.effectiveFeaturedProducts())
        {
            if (!fp.isInventedProp && !fp.productId.isEmpty())
            {
                checkedIds.insert(fp.productId);
            }
        }
    }

    auto *customItem = new QListWidgetItem(tr("📷 (Custom / local product photo)"), m_listProducts);
    customItem->setData(Qt::UserRole, QString{});

    QListWidgetItem *toSelect = selectProductId.isEmpty() ? customItem : nullptr;

    int totalProducts = 0;
    int matchedProducts = 0;
    int manualCount = 0;
    int amazonCount = 0;

    if (m_researchStore)
    {
        const QJsonArray selected = m_researchStore->selectedProducts();
        totalProducts = selected.size();

        for (const QJsonValue &v : selected)
        {
            const QJsonObject p = v.toObject();
            const QString pid = p.value(QStringLiteral("id")).toString();
            const bool isManual = p.value(QStringLiteral("isManual")).toBool(false);
            if (isManual) ++manualCount;
            else ++amazonCount;

            const QString disp = ResearchStore::productDisplayName(p);
            const QString title = p.value(QStringLiteral("title")).toString().trimmed();
            const QString brand = p.value(QStringLiteral("brand")).toString().trimmed();
            const QString price = ResearchStore::productFormattedPrice(p);
            const QString type = ResearchStore::productEffectiveType(p);
            const QString sku = p.value(QStringLiteral("sku")).toString().trimmed();
            const QString sourceTag = isManual ? tr("Manual") : tr("Amazon");

            if (!query.isEmpty())
            {
                const QString hay = (disp + QLatin1Char(' ') + title + QLatin1Char(' ') + brand
                                     + QLatin1Char(' ') + price + QLatin1Char(' ') + type
                                     + QLatin1Char(' ') + sku + QLatin1Char(' ') + sourceTag).toLower();
                if (!hay.contains(query))
                {
                    continue;
                }
            }
            ++matchedProducts;

            QString label = disp;
            if (!price.isEmpty())
            {
                label += QStringLiteral("  ·  %1").arg(price);
            }
            QStringList sub;
            sub << (isManual ? tr("★ Manual") : tr("Amazon"));
            if (!type.isEmpty()) sub << type;
            if (!sku.isEmpty()) sub << sku;
            if (!brand.isEmpty()) sub << brand.toUpper();
            if (!sub.isEmpty())
            {
                label += QStringLiteral("\n") + sub.join(QStringLiteral(" · "));
            }

            auto *item = new QListWidgetItem(label, m_listProducts);
            item->setData(Qt::UserRole, pid);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(checkedIds.contains(pid) ? Qt::Checked : Qt::Unchecked);
            const QString imgPath = p.value(QStringLiteral("localImage")).toString();
            if (!imgPath.isEmpty())
            {
                if (!m_productThumbCache.contains(imgPath))
                {
                    m_productThumbCache.insert(imgPath, loadScaledThumb(imgPath, 44, 44));
                }
                const QPixmap pm = m_productThumbCache.value(imgPath);
                if (!pm.isNull())
                {
                    item->setIcon(QIcon(pm));
                }
            }
            if (pid == selectProductId)
            {
                toSelect = item;
            }
        }
    }

    if (m_labelCuratedHint)
    {
        if (totalProducts == 0)
        {
            m_labelCuratedHint->setText(
                tr("0 selected products — open the \"Products\" tab to select Amazon products or add manual products (e.g. Coat)."));
        }
        else
        {
            m_labelCuratedHint->setText(
                tr("Check 1 or more products for this story (%1 checked · showing %2 of %3 selected: %4 Amazon + %5 Manual).")
                    .arg(checkedIds.size()).arg(matchedProducts).arg(totalProducts).arg(amazonCount).arg(manualCount));
        }
    }

    if (toSelect)
    {
        m_listProducts->setCurrentItem(toSelect);
        m_listProducts->scrollToItem(toSelect);
    }
}

void WidgetStoryStudio::_onProductItemCheckChanged(QListWidgetItem *item)
{
    if (!item || !m_workflow || !m_researchStore)
    {
        return;
    }
    const QString pid = item->data(Qt::UserRole).toString();
    if (pid.isEmpty())
    {
        return;
    }
    auto &st = m_workflow->state();
    // Ensure legacy single-product state is migrated before toggling
    if (st.bible.featuredProducts.isEmpty() && !st.bible.productId.isEmpty())
    {
        st.bible.featuredProducts = st.bible.effectiveFeaturedProducts();
    }
    const bool checked = (item->checkState() == Qt::Checked);
    if (checked)
    {
        bool exists = false;
        for (const auto &fp : st.bible.featuredProducts)
        {
            if (fp.productId == pid)
            {
                exists = true;
                break;
            }
        }
        if (!exists)
        {
            const QJsonObject prod = m_researchStore->product(pid);
            if (!prod.isEmpty())
            {
                st.bible.featuredProducts.append(Storytelling::FeaturedProduct::fromCatalogProduct(prod));
            }
        }
        m_highlightedProductId = pid;
    }
    else
    {
        for (int i = int(st.bible.featuredProducts.size()) - 1; i >= 0; --i)
        {
            if (st.bible.featuredProducts[i].productId == pid)
            {
                st.bible.featuredProducts.removeAt(i);
            }
        }
    }

    st.bible.syncLegacyPrimaryProductFields();

    // Update default upgrade overlay metadata from primary checked real product while keeping user's style/price/SFX
    const QString curStyle = m_comboUpgradeStyle ? m_comboUpgradeStyle->currentData().toString() : st.upgradeOverlay.visualStyle;
    const bool showPrice = m_chkShowPrice ? m_chkShowPrice->isChecked() : st.upgradeOverlay.showPrice;
    const QString curSfx = m_comboSfx ? m_comboSfx->currentData().toString() : st.upgradeOverlay.soundEffectId;
    if (!st.bible.productId.isEmpty())
    {
        const QJsonObject primaryProd = m_researchStore->product(st.bible.productId);
        if (!primaryProd.isEmpty())
        {
            st.upgradeOverlay = UpgradeOverlayComposer::UpgradeOverlaySpec::fromProduct(primaryProd, curStyle, showPrice);
            st.upgradeOverlay.soundEffectId = curSfx;
        }
        if (st.title.trimmed().isEmpty())
        {
            st.title = QStringLiteral("%1 Story").arg(st.bible.summaryRealProducts());
        }
    }

    st.saveToFile(m_manifestPath);
    _syncUiFromState();

    // Refresh curated hint counter without recreating list items
    if (m_labelCuratedHint && m_researchStore)
    {
        const QJsonArray selected = m_researchStore->selectedProducts();
        int manualCount = 0;
        int amazonCount = 0;
        for (const QJsonValue &v : selected)
        {
            if (v.toObject().value(QStringLiteral("isManual")).toBool(false)) ++manualCount;
            else ++amazonCount;
        }
        m_labelCuratedHint->setText(
            tr("Check 1 or more products for this story (%1 checked · showing %2 of %3 selected: %4 Amazon + %5 Manual).")
                .arg(st.bible.featuredProducts.size())
                .arg(qMax(0, m_listProducts->count() - 1))
                .arg(selected.size())
                .arg(amazonCount)
                .arg(manualCount));
    }

    const QString primaryImg = st.bible.productImagePaths.isEmpty() ? QString{} : st.bible.productImagePaths.first();
    emit storyMetadataChanged(st.title, st.hookText, primaryImg);
}

void WidgetStoryStudio::_previewProductById(const QString &productId)
{
    m_highlightedProductId = productId;
    const auto &st = m_workflow->state();
    const auto realProducts = st.bible.effectiveFeaturedProducts();

    QString thumbPath;
    QString titleText;
    QString typeText;
    QString priceText;
    bool hasUrl = false;

    if (!productId.isEmpty() && m_researchStore)
    {
        const QJsonObject prod = m_researchStore->product(productId);
        if (!prod.isEmpty())
        {
            thumbPath = prod.value(QStringLiteral("localImage")).toString();
            titleText = ResearchStore::productDisplayName(prod);
            typeText = ResearchStore::productEffectiveType(prod);
            priceText = ResearchStore::productFormattedPrice(prod);
            hasUrl = !prod.value(QStringLiteral("productUrl")).toString().trimmed().isEmpty();
        }
    }
    if (titleText.isEmpty())
    {
        thumbPath = st.bible.productImagePaths.isEmpty() ? QString{} : st.bible.productImagePaths.first();
        titleText = st.bible.productDisplayName;
        typeText = st.bible.productType;
        priceText = st.bible.productPriceText;
        hasUrl = !st.bible.productUrl.isEmpty();
    }

    setPreviewPixmap(m_labelProductThumb, thumbPath, tr("No product\nphoto"), 128, 128);
    QString checkedSummary;
    if (realProducts.size() > 1)
    {
        checkedSummary = tr("<br><span style='color:#86efac;'><b>In story (%1):</b> %2</span>")
            .arg(realProducts.size())
            .arg(st.bible.summaryRealProducts(QStringLiteral(", ")).toHtmlEscaped());
    }
    else if (realProducts.size() == 1)
    {
        checkedSummary = tr("<br><span style='color:#86efac;'><b>In story (1):</b> %1</span>")
            .arg(realProducts.first().displayName.toHtmlEscaped());
    }
    else
    {
        checkedSummary = tr("<br><span style='color:#fbbf24;'>Check 1+ products to feature</span>");
    }

    m_labelProductInfo->setText(
        tr("<b>%1</b><br>Type: %2<br>Price: %3%4%5")
            .arg(titleText.isEmpty() ? tr("(none)") : titleText.toHtmlEscaped(),
                 (typeText.isEmpty() ? QStringLiteral("Item") : typeText).toHtmlEscaped(),
                 (priceText.isEmpty() ? tr("not set") : priceText).toHtmlEscaped(),
                 hasUrl ? tr("<br>URL set ✓") : QString{},
                 checkedSummary));
    const QString editableId = !m_highlightedProductId.isEmpty() ? m_highlightedProductId : st.bible.productId;
    m_btnEditProduct->setEnabled(m_researchStore && !editableId.isEmpty());
}

void WidgetStoryStudio::_refreshShotProductCombo()
{
    if (!m_comboShotProduct || !m_workflow) return;
    const QSignalBlocker b(m_comboShotProduct);
    const QString prevData = m_comboShotProduct->currentData().toString();
    m_comboShotProduct->clear();
    m_comboShotProduct->addItem(tr("(All / Ensemble — primary card)"), QString{});
    const auto &st = m_workflow->state();
    for (const auto &fp : st.bible.effectiveFeaturedProducts())
    {
        if (fp.isInventedProp) continue;
        const QString lbl = fp.productType.isEmpty()
            ? fp.displayName
            : QStringLiteral("%1 (%2)").arg(fp.displayName, fp.productType);
        m_comboShotProduct->addItem(lbl, fp.productId.isEmpty() ? fp.displayName : fp.productId);
    }
    for (const auto &inv : st.bible.inventedSupportingItems)
    {
        const QString lbl = tr("[Imagined non-Pradize] %1%2")
            .arg(inv.displayName,
                 inv.productType.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(inv.productType));
        m_comboShotProduct->addItem(lbl, inv.productId.isEmpty() ? inv.displayName : inv.productId);
    }
    const int idx = m_comboShotProduct->findData(prevData);
    m_comboShotProduct->setCurrentIndex(idx >= 0 ? idx : 0);
}

void WidgetStoryStudio::_syncUiFromState()
{
    m_updatingUi = true;
    const auto &st = m_workflow->state();

    _previewProductById(!m_highlightedProductId.isEmpty() ? m_highlightedProductId : st.bible.productId);
    if (m_chkAllowInventedProps)
    {
        m_chkAllowInventedProps->setChecked(st.bible.allowInventedSupportingItems);
    }
    if (m_comboProtagonistLook)
    {
        const QString cast = st.bible.protagonistCasting.trimmed().isEmpty()
            ? Storytelling::ProductionBible::defaultProtagonistCasting()
            : st.bible.protagonistCasting.trimmed();
        m_comboProtagonistLook->setCurrentText(cast);
        if (auto *le = m_comboProtagonistLook->lineEdit())
        {
            le->setCursorPosition(0);
        }
    }

    const int tplIdx = m_comboTemplate->findData(st.templateId);
    if (tplIdx >= 0) m_comboTemplate->setCurrentIndex(tplIdx);
    m_labelTemplateDesc->setText(Storytelling::templateById(st.templateId).description);
    m_editBrief->setPlainText(st.userBrief);
    const QString effectiveMode = st.humanInTheLoop
        ? QStringLiteral("per_clip")
        : (st.humanReviewMode.isEmpty() ? QStringLiteral("batch") : st.humanReviewMode);
    if (m_comboReviewMode)
    {
        const int rmIdx = m_comboReviewMode->findData(effectiveMode);
        if (rmIdx >= 0) m_comboReviewMode->setCurrentIndex(rmIdx);
    }
    if (m_comboProdReviewMode)
    {
        const int pmIdx = m_comboProdReviewMode->findData(effectiveMode);
        if (pmIdx >= 0) m_comboProdReviewMode->setCurrentIndex(pmIdx);
    }
    m_chkCompetingWriters->setChecked(st.competingWriters);
    if (m_chkAutoPickProducts)
    {
        m_chkAutoPickProducts->setChecked(st.autoSelectProductsFromCatalog);
    }
    const int effParts = st.effectiveDeliveryParts();
    if (m_comboDeliveryParts)
    {
        const int dIdx = m_comboDeliveryParts->findData(effParts);
        if (dIdx >= 0) m_comboDeliveryParts->setCurrentIndex(dIdx);
    }
    if (m_chkTeaserMode) m_chkTeaserMode->setChecked(effParts >= 2);
    if (m_btnPickSeriesStar)
    {
        m_btnPickSeriesStar->setText(
            (!st.seriesStarImagePath.isEmpty() && QFileInfo::exists(st.seriesStarImagePath))
                ? tr("★ %1").arg(QFileInfo(st.seriesStarImagePath).baseName().left(14))
                : tr("Reuse Star…"));
    }
    _updateRunScope();
    _updateQuickNextPartButton();
    if (m_spinPart1SplitShot)
    {
        m_spinPart1SplitShot->setValue(st.teaserStopAfterShotIndex >= 0 ? (st.teaserStopAfterShotIndex + 1) : 0);
    }
    m_chkSubtitles->setChecked(st.enableSubtitles);
    if (m_chkSpokenDialogue)
    {
        const QString wsLang = (m_researchStore && !m_researchStore->workspaceLanguage().trimmed().isEmpty())
            ? m_researchStore->workspaceLanguage().trimmed()
            : (st.dialogueLanguage.trimmed().isEmpty() ? QStringLiteral("English (US)") : st.dialogueLanguage.trimmed());
        m_chkSpokenDialogue->setText(tr("Voices (%1)").arg(wsLang));
        m_chkSpokenDialogue->setToolTip(
            tr("Generate native Google Flow spoken actor dialogue & lip-sync in this workspace's language (%1 — configure in Settings).").arg(wsLang));
        m_chkSpokenDialogue->setChecked(st.enableSpokenDialogue);
    }
    m_chkVoiceOver->setChecked(st.enableVoiceOver);
    if (m_comboMusicPreset)
    {
        const QString preset = st.musicPreset.isEmpty() ? QStringLiteral("none") : st.musicPreset;
        const int cIdx = m_comboMusicPreset->findData(QStringLiteral("custom"));
        if (cIdx >= 0)
        {
            m_comboMusicPreset->setItemText(
                cIdx,
                (!st.musicAudioPath.isEmpty() && QFileInfo::exists(st.musicAudioPath))
                    ? tr("Custom: %1").arg(QFileInfo(st.musicAudioPath).fileName())
                    : tr("Custom MP3/WAV file…"));
        }
        const int mIdx = m_comboMusicPreset->findData(preset);
        m_comboMusicPreset->setCurrentIndex(mIdx >= 0 ? mIdx : 0);
    }

    const QString styleVal = st.upgradeOverlay.enabled ? st.upgradeOverlay.visualStyle : QStringLiteral("none");
    const int styleIdx = m_comboUpgradeStyle->findData(styleVal);
    if (styleIdx >= 0) m_comboUpgradeStyle->setCurrentIndex(styleIdx);
    m_chkShowPrice->setChecked(st.upgradeOverlay.showPrice);
    const int sfxIdx = m_comboSfx->findData(st.upgradeOverlay.soundEffectId);
    if (sfxIdx >= 0) m_comboSfx->setCurrentIndex(sfxIdx);

    // Sync Tab 4 live upgrade tuner controls
    if (m_comboLiveUpgradeStyle)
    {
        const int liveIdx = m_comboLiveUpgradeStyle->findData(styleVal);
        if (liveIdx >= 0) m_comboLiveUpgradeStyle->setCurrentIndex(liveIdx);
        m_chkLiveShowPrice->setChecked(st.upgradeOverlay.showPrice);
        m_spinLiveTriggerSec->setValue(st.upgradeOverlay.triggerTimeSec > 0.0 ? st.upgradeOverlay.triggerTimeSec : 0.6);
        if (m_spinLiveDurationSec) m_spinLiveDurationSec->setValue(qBound(0.8, st.upgradeOverlay.durationSec > 0.0 ? st.upgradeOverlay.durationSec : 3.6, 8.0));
        const int liveSfxIdx = m_comboLiveSfx->findData(st.upgradeOverlay.soundEffectId);
        if (liveSfxIdx >= 0) m_comboLiveSfx->setCurrentIndex(liveSfxIdx);
    }

    const int genIdx = m_comboGenerator->findData(st.generatorId);
    if (genIdx >= 0) m_comboGenerator->setCurrentIndex(genIdx);
    const int modelIdx = m_comboFlowModel->findData(st.flowModel);
    if (modelIdx >= 0) m_comboFlowModel->setCurrentIndex(modelIdx);
    const int resIdx = m_comboFlowRes->findData(st.flowResolution);
    if (resIdx >= 0) m_comboFlowRes->setCurrentIndex(resIdx);

    m_editHook->setText(st.hookText);
    m_editHook->setCursorPosition(0);
    m_editDescription->setPlainText(st.postDescription);
    m_editBibleChar->setText(st.bible.characterDescription);
    m_editBibleChar->setCursorPosition(0);
    m_editBibleLoc->setText(st.bible.locationDescription);
    m_editBibleLoc->setCursorPosition(0);
    m_editBibleBefore->setText(st.bible.beforeOutfitDescription);
    m_editBibleBefore->setCursorPosition(0);
    m_editBibleAfter->setText(st.bible.afterOutfitDescription);
    m_editBibleAfter->setCursorPosition(0);
    if (m_editBibleInventedProps)
    {
        m_editBibleInventedProps->setText(st.bible.formatInventedItemsSummary());
        m_editBibleInventedProps->setCursorPosition(0);
    }
    if (m_editBibleCast)
    {
        m_editBibleCast->setText(st.bible.formatCastSummary());
        m_editBibleCast->setCursorPosition(0);
    }
    _refreshShotProductCombo();

    if (st.scriptScore.totalScore > 0)
    {
        m_labelJuryScore->setText(
            tr("Blind Story Jury: %1/100 (%2) — Hook:%3 Curiosity:%4 Emotion:%5 Product:%6 Feasibility:%7 | %8")
                .arg(st.scriptScore.totalScore)
                .arg(st.scriptScore.verdict.toUpper())
                .arg(st.scriptScore.openingHook)
                .arg(st.scriptScore.curiosityRetention)
                .arg(st.scriptScore.emotionalTransformation)
                .arg(st.scriptScore.productDesirability)
                .arg(st.scriptScore.productionFeasibility)
                .arg(st.scriptScore.feedback));
    }
    else
    {
        m_labelJuryScore->setText(tr("No reviewed script for this project. Plan a script or open a saved draft."));
    }

    m_btnReviewDraft->setVisible(st.shots.isEmpty() && !Storytelling::StoryPlanner::savedDramaDraft(st, m_projectDir).isEmpty());
    m_btnReplan->setVisible(!st.shots.isEmpty() || !m_btnReviewDraft->isHidden());
    m_btnReadStory->setVisible(!st.storyArc.value("prose").toString().isEmpty());
    if (!st.storyArc.isEmpty())
    {
        QStringList questions;
        const auto list = st.storyArc.value("questions").toObject();
        for (auto it = list.begin(); it != list.end(); ++it)
            questions << it.key() + "  " + it.value().toString();
        m_labelJuryScore->setToolTip(questions.join("\n") + "\n" + st.storyArc.value("decision").toString());
    }
    else m_labelJuryScore->setToolTip({});
    m_textColdReview->clear();
    if (st.finalReview.completed)
    {
        m_textColdReview->setPlainText(
            tr("Verdict: %1 | Alignment=%2, Product=%3, Brand=%4, Emotion=%5\n"
               "Perceived story: %6 | Transformation: %7 | Product/Brand: %8 / %9\n"
               "Suggested edits: %10")
                .arg(st.finalReview.passed ? tr("PASSED") : tr("NEEDS EDITS"))
                .arg(st.finalReview.alignmentScore)
                .arg(st.finalReview.productClarityScore)
                .arg(st.finalReview.brandRecallScore)
                .arg(st.finalReview.emotionalImpactScore)
                .arg(st.finalReview.perceivedStory,
                     st.finalReview.perceivedTransformation,
                     st.finalReview.perceivedProduct,
                     st.finalReview.perceivedBrand,
                     st.finalReview.suggestedEdits.join(QStringLiteral("; "))));
    }

    m_updatingUi = false;
    _refreshShotTables();
    _refreshAssetPreviews();
    _refreshProductionTelemetry();
    if (!st.shots.isEmpty())
    {
        const int sel = (m_reviewShotRow >= 0 && m_reviewShotRow < st.shots.size()) ? m_reviewShotRow : 0;
        m_reviewShotRow = sel;
        if (m_tableProdShots && sel < m_tableProdShots->rowCount())
        {
            const QSignalBlocker b(m_tableProdShots);
            m_tableProdShots->selectRow(sel);
        }
        if (m_listShotFilmstrip && sel < m_listShotFilmstrip->count())
        {
            const QSignalBlocker b(m_listShotFilmstrip);
            m_listShotFilmstrip->setCurrentRow(sel);
        }
        _refreshContinuityInspector(sel);
        _loadClipFeedbackEditor(sel);
    }
    else
    {
        m_reviewShotRow = -1;
        _loadClipFeedbackEditor(-1);
    }
    if (m_pendingAssembledPath.isEmpty())
    {
        qint64 latest = -1;
        for (auto it = st.assemblyRecords.constBegin(); it != st.assemblyRecords.constEnd(); ++it)
        {
            const auto record = it.value().toObject();
            const auto stamp = record.value("stamp").toInteger();
            const auto path = record.value("path").toString();
            if (stamp > latest && QFileInfo(path).isFile())
            {
                latest = stamp;
                m_pendingAssembledPath = path;
                m_pendingDeliveryPart = it.key();
            }
        }
        if (latest < 0 && !st.assembledVideoPath.isEmpty() && QFileInfo::exists(st.assembledVideoPath))
        {
            m_pendingAssembledPath = st.assembledVideoPath;
            m_pendingDeliveryPart = st.assembledVideoPath == st.part1VideoPath ? "part1" : "full";
        }
        else if (latest < 0 && !st.part1VideoPath.isEmpty() && QFileInfo::exists(st.part1VideoPath))
        {
            m_pendingAssembledPath = st.part1VideoPath;
            m_pendingDeliveryPart = QStringLiteral("part1");
        }
        if (m_btnConfirmFinalSave)
        {
            const bool hasAssembled = !m_pendingAssembledPath.isEmpty() && QFileInfo::exists(m_pendingAssembledPath);
            m_btnConfirmFinalSave->setEnabled(!m_busy && hasAssembled);
        }
    }
    _updateBatchFeedbackButton();
}

void WidgetStoryStudio::_setReviewMode(const QString &mode)
{
    const QString clean = (mode == QLatin1String("per_clip") || mode == QLatin1String("auto"))
        ? mode
        : QStringLiteral("batch");
    auto &st = m_workflow->state();
    st.humanReviewMode = clean;
    st.humanInTheLoop = (clean == QLatin1String("per_clip"));
    if (m_comboReviewMode)
    {
        const QSignalBlocker b(m_comboReviewMode);
        const int idx = m_comboReviewMode->findData(clean);
        if (idx >= 0) m_comboReviewMode->setCurrentIndex(idx);
    }
    if (m_comboProdReviewMode)
    {
        const QSignalBlocker b(m_comboProdReviewMode);
        const int idx = m_comboProdReviewMode->findData(clean);
        if (idx >= 0) m_comboProdReviewMode->setCurrentIndex(idx);
    }
    if (clean == QLatin1String("per_clip") && m_btnToggleAdvanced && !m_btnToggleAdvanced->isChecked())
    {
        m_btnToggleAdvanced->setChecked(true);
    }
    st.saveToFile(m_manifestPath);
    _refreshProductionTelemetry();
}

void WidgetStoryStudio::_syncStateFromBriefTab()
{
    auto &st = m_workflow->state();
    st.templateId = m_comboTemplate->currentData().toString();
    st.userBrief = m_editBrief->toPlainText().trimmed();
    const QString rm = m_comboReviewMode ? m_comboReviewMode->currentData().toString() : QStringLiteral("batch");
    st.humanReviewMode = rm.isEmpty() ? QStringLiteral("batch") : rm;
    st.humanInTheLoop = (st.humanReviewMode == QLatin1String("per_clip"));
    if (m_comboProdReviewMode)
    {
        const QSignalBlocker b(m_comboProdReviewMode);
        const int idx = m_comboProdReviewMode->findData(st.humanReviewMode);
        if (idx >= 0) m_comboProdReviewMode->setCurrentIndex(idx);
    }
    st.competingWriters = m_chkCompetingWriters->isChecked();
    if (m_chkAutoPickProducts)
    {
        st.autoSelectProductsFromCatalog = m_chkAutoPickProducts->isChecked();
    }
    if (m_chkAllowInventedProps)
    {
        st.bible.allowInventedSupportingItems = m_chkAllowInventedProps->isChecked();
        if (!st.bible.allowInventedSupportingItems)
        {
            st.bible.inventedSupportingItems.clear();
        }
    }
    if (m_comboProtagonistLook)
    {
        const QString cast = m_comboProtagonistLook->currentText().trimmed();
        st.bible.protagonistCasting = cast.isEmpty()
            ? Storytelling::ProductionBible::defaultProtagonistCasting()
            : cast;
    }
    if (m_comboDeliveryParts)
    {
        st.deliveryParts = qBound(1, m_comboDeliveryParts->currentData().toInt(), 3);
        st.teaserMode = (st.deliveryParts >= 2);
    }
    else
    {
        st.teaserMode = m_chkTeaserMode->isChecked();
        st.deliveryParts = st.teaserMode ? qMax(2, st.deliveryParts) : 1;
    }
    if (m_spinPart1SplitShot)
    {
        const int v = m_spinPart1SplitShot->value();
        st.teaserStopAfterShotIndex = (v > 0) ? (v - 1) : -1;
    }
    st.enableSubtitles = m_chkSubtitles->isChecked();
    if (m_chkSpokenDialogue) st.enableSpokenDialogue = m_chkSpokenDialogue->isChecked();
    if (m_researchStore && !m_researchStore->workspaceLanguage().trimmed().isEmpty())
    {
        st.dialogueLanguage = m_researchStore->workspaceLanguage().trimmed();
    }
    st.enableVoiceOver = m_chkVoiceOver->isChecked();
    if (m_comboMusicPreset)
    {
        st.musicPreset = m_comboMusicPreset->currentData().toString();
    }

    const QString ovStyle = m_comboUpgradeStyle->currentData().toString();
    st.upgradeOverlay.enabled = (ovStyle != QLatin1String("none"));
    st.upgradeOverlay.visualStyle = ovStyle;
    st.upgradeOverlay.showPrice = m_chkShowPrice->isChecked();
    st.upgradeOverlay.soundEffectId = m_comboSfx->currentData().toString();
    if (st.upgradeOverlay.productName.isEmpty()) st.upgradeOverlay.productName = st.bible.productDisplayName;
    if (st.upgradeOverlay.productType.isEmpty()) st.upgradeOverlay.productType = st.bible.productType;
    if (st.upgradeOverlay.priceText.isEmpty()) st.upgradeOverlay.priceText = st.bible.productPriceText;
    if (st.upgradeOverlay.thumbnailPath.isEmpty() && !st.bible.productImagePaths.isEmpty())
    {
        st.upgradeOverlay.thumbnailPath = st.bible.productImagePaths.first();
    }

    st.generatorId = m_comboGenerator->currentData().toString();
    st.flowModel = m_comboFlowModel->currentData().toString();
    st.flowResolution = m_comboFlowRes->currentData().toString();

    st.hookText = m_editHook->text().trimmed();
    st.postDescription = m_editDescription->toPlainText().trimmed();
    st.bible.characterDescription = m_editBibleChar->text().trimmed();
    st.bible.locationDescription = m_editBibleLoc->text().trimmed();
    st.bible.beforeOutfitDescription = m_editBibleBefore->text().trimmed();
    st.bible.afterOutfitDescription = m_editBibleAfter->text().trimmed();
    if (m_editBibleInventedProps && st.bible.allowInventedSupportingItems)
    {
        const QString editedText = m_editBibleInventedProps->text().trimmed();
        if (editedText != st.bible.formatInventedItemsSummary())
        {
            st.bible.inventedSupportingItems.clear();
            const QStringList parts = editedText.split(QLatin1Char(';'), Qt::SkipEmptyParts);
            int idx = 1;
            for (const QString &rawPart : parts)
            {
                const QString part = rawPart.trimmed();
                if (part.isEmpty()) continue;
                Storytelling::FeaturedProduct inv;
                inv.productId = QStringLiteral("invented_%1").arg(idx++);
                inv.isInventedProp = true;
                const qsizetype colonIdx = part.indexOf(QLatin1Char(':'));
                const QString head = (colonIdx > 0 ? part.left(colonIdx) : part).trimmed();
                inv.visualDescription = (colonIdx > 0 ? part.mid(colonIdx + 1) : QString{}).trimmed();
                const qsizetype lp = head.lastIndexOf(QLatin1Char('('));
                const qsizetype rp = head.lastIndexOf(QLatin1Char(')'));
                if (lp > 0 && rp > lp)
                {
                    inv.displayName = head.left(lp).trimmed();
                    inv.productType = head.mid(lp + 1, rp - lp - 1).trimmed();
                }
                else
                {
                    inv.displayName = head;
                    inv.productType = QStringLiteral("Prop");
                }
                if (!inv.displayName.isEmpty())
                {
                    st.bible.inventedSupportingItems.append(inv);
                }
            }
            _refreshShotProductCombo();
        }
    }
}

void WidgetStoryStudio::_syncSelectedShotEditorsToState()
{
    auto &st = m_workflow->state();
    if (m_editingShotRow < 0 || m_editingShotRow >= st.shots.size())
    {
        return;
    }
    auto &s = st.shots[m_editingShotRow];
    if (m_comboShotProduct)
    {
        const QString pid = m_comboShotProduct->currentData().toString().trimmed();
        if (pid.isEmpty())
        {
            s.featuredProductId.clear();
            s.featuredProductName.clear();
        }
        else
        {
            const auto matched = st.bible.findProductById(pid);
            s.featuredProductId = matched.productId.isEmpty() ? pid : matched.productId;
            s.featuredProductName = matched.displayName.isEmpty() ? m_comboShotProduct->currentText() : matched.displayName;
            if (matched.isInventedProp && m_chkShotUpgradeTrigger)
            {
                m_chkShotUpgradeTrigger->setChecked(false);
            }
        }
    }
    s.generationMode = m_comboShotMode->currentText();
    s.generationDurationSec = m_spinShotGenDur->value();
    s.targetEditDurationSec = m_spinShotEditDur->value();
    s.triggerUpgradeOverlay = m_chkShotUpgradeTrigger->isChecked();
    s.startFramePrompt = m_editShotStartPrompt->toPlainText().trimmed();
    s.endFramePrompt = m_editShotEndPrompt->toPlainText().trimmed();
    s.videoPrompt = m_editShotVideoPrompt->toPlainText().trimmed();
    if (m_editShotDialogue) s.spokenDialogue = m_editShotDialogue->text().trimmed();
    s.subtitleText = m_editShotSubtitle->text().trimmed();
}

void WidgetStoryStudio::_loadSelectedShotIntoEditors(int shotIndex)
{
    const auto &st = m_workflow->state();
    m_editingShotRow = (shotIndex >= 0 && shotIndex < st.shots.size()) ? shotIndex : -1;
    m_updatingUi = true;
    if (m_editingShotRow < 0)
    {
        m_editShotStartPrompt->clear();
        m_editShotEndPrompt->clear();
        m_editShotVideoPrompt->clear();
        if (m_editShotDialogue) m_editShotDialogue->clear();
        m_editShotSubtitle->clear();
        m_comboShotProduct->setCurrentIndex(0);
        m_comboShotMode->setCurrentIndex(0);
        m_spinShotGenDur->setValue(6);
        m_spinShotEditDur->setValue(6);
        m_chkShotUpgradeTrigger->setChecked(false);
        m_updatingUi = false;
        return;
    }
    const auto &s = st.shots[m_editingShotRow];
    if (m_comboShotProduct)
    {
        const QString key = !s.featuredProductId.isEmpty() ? s.featuredProductId : s.featuredProductName;
        int pIdx = key.isEmpty() ? 0 : m_comboShotProduct->findData(key);
        if (pIdx < 0 && !s.featuredProductName.isEmpty())
        {
            for (int i = 1; i < m_comboShotProduct->count(); ++i)
            {
                if (m_comboShotProduct->itemText(i).contains(s.featuredProductName, Qt::CaseInsensitive))
                {
                    pIdx = i;
                    break;
                }
            }
        }
        m_comboShotProduct->setCurrentIndex(pIdx >= 0 ? pIdx : 0);
    }
    const int modeIdx = m_comboShotMode->findText(s.generationMode);
    if (modeIdx >= 0) m_comboShotMode->setCurrentIndex(modeIdx);
    m_spinShotGenDur->setValue(s.generationDurationSec);
    m_spinShotEditDur->setValue(s.targetEditDurationSec);
    m_chkShotUpgradeTrigger->setChecked(s.triggerUpgradeOverlay);
    m_editShotStartPrompt->setPlainText(s.startFramePrompt);
    m_editShotEndPrompt->setPlainText(s.endFramePrompt);
    m_editShotVideoPrompt->setPlainText(s.videoPrompt);
    if (m_editShotDialogue)
    {
        m_editShotDialogue->setText(s.spokenDialogue);
        m_editShotDialogue->setCursorPosition(0);
    }
    m_editShotSubtitle->setText(s.subtitleText);
    m_updatingUi = false;
}

void WidgetStoryStudio::_refreshShotTables()
{
    m_updatingUi = true;
    // Avoid rendering an overlay for the temporary empty and first selections.
    const QSignalBlocker assetSignals(m_comboAssetShot);
    const auto &st = m_workflow->state();
    const int prevScriptRow = m_tableShots->currentRow();
    const int prevProdRow = m_tableProdShots->currentRow();
    const int prevAssetIdx = m_comboAssetShot->currentIndex();

    m_tableShots->setRowCount(st.shots.size());
    m_tableProdShots->setRowCount(st.shots.size());
    m_comboAssetShot->clear();

    for (int i = 0; i < st.shots.size(); ++i)
    {
        const auto &s = st.shots[i];
        const QString prodCell = !s.featuredProductName.isEmpty()
            ? s.featuredProductName
            : (!s.featuredProductId.isEmpty() ? st.bible.findProductById(s.featuredProductId).displayName : tr("Ensemble"));
        m_tableShots->setItem(i, 0, new QTableWidgetItem(s.shotId));
        m_tableShots->setItem(i, 1, new QTableWidgetItem(s.narrativeFunction));
        m_tableShots->setItem(i, 2, new QTableWidgetItem(prodCell.isEmpty() ? tr("Ensemble") : prodCell));
        m_tableShots->setItem(i, 3, new QTableWidgetItem(s.generationMode));
        m_tableShots->setItem(i, 4, new QTableWidgetItem(QString::number(s.generationDurationSec)));
        m_tableShots->setItem(i, 5, new QTableWidgetItem(QString::number(s.targetEditDurationSec, 'f', 1)));
        m_tableShots->setItem(i, 6, new QTableWidgetItem(s.triggerUpgradeOverlay ? QStringLiteral("★ Card") : QString{}));

        m_comboAssetShot->addItem(QStringLiteral("%1 — %2 (%3)").arg(s.shotId, s.narrativeFunction, s.generationMode));

        const bool hasClip = !s.effectiveClipPath().isEmpty() && QFileInfo::exists(s.effectiveClipPath());
        QString humanGateLabel = QStringLiteral("—");
        QColor humanColor(156, 163, 175);
        if (s.humanFeedbackAction == QLatin1String("regenerate"))
        {
            humanGateLabel = tr("🔧 Fix Queued");
            humanColor = QColor(245, 158, 11);
        }
        else if (s.humanFeedbackAction == QLatin1String("trim"))
        {
            humanGateLabel = tr("✂ Trim %1s").arg(QString::number(s.humanTrimToSec > 0.0 ? s.humanTrimToSec : s.targetEditDurationSec, 'f', 1));
            humanColor = QColor(56, 189, 248);
        }
        else if (s.humanApproved)
        {
            humanGateLabel = tr("✓ Keep");
            humanColor = QColor(34, 197, 94);
        }
        else if (s.state == QLatin1String("APPROVED") && hasClip)
        {
            humanGateLabel = tr("⏳ Review");
            humanColor = QColor(251, 191, 36);
        }
        else if (s.state == QLatin1String("ESCALATED"))
        {
            humanGateLabel = tr("⚠ Needs Human");
            humanColor = QColor(248, 113, 113);
        }

        QString note = s.lastError;
        if (s.humanFeedbackAction == QLatin1String("regenerate"))
        {
            note = tr("[Fix queued%1%2] %3")
                .arg(s.humanRebuildStartFrame ? tr("+KF") : QString{},
                     s.humanRechainNextClip ? tr("+Chain") : QString{},
                     s.humanNote.isEmpty() ? tr("regenerate clean") : s.humanNote);
        }
        else if (s.humanFeedbackAction == QLatin1String("trim"))
        {
            note = tr("[Trim to %1s%2] %3")
                .arg(QString::number(s.humanTrimToSec, 'f', 1),
                     s.humanRechainNextClip ? tr("+Chain") : QString{},
                     s.humanNote);
        }
        else if (!s.humanNote.isEmpty())
        {
            note = tr("[Human] %1").arg(s.humanNote);
        }
        else if (!s.reviews.isEmpty())
        {
            const auto &rev = s.reviews.last();
            note = tr("P:%1 C:%2 M:%3 N:%4 — %5")
                .arg(rev.productAccuracy).arg(rev.characterConsistency)
                .arg(rev.motionQuality).arg(rev.narrativeExecution)
                .arg(rev.summary);
        }

        m_tableProdShots->setItem(i, 0, new QTableWidgetItem(s.shotId));
        m_tableProdShots->setItem(i, 1, new QTableWidgetItem(s.narrativeFunction));
        m_tableProdShots->setItem(i, 2, new QTableWidgetItem(s.generationMode));
        auto *stateItem = new QTableWidgetItem(s.state);
        if (s.state == QLatin1String("APPROVED")) stateItem->setForeground(QColor(34, 197, 94));
        else if (s.state == QLatin1String("ESCALATED")) stateItem->setForeground(QColor(239, 68, 68));
        else if (s.state == QLatin1String("GENERATING") || s.state == QLatin1String("REPAIRING")) stateItem->setForeground(QColor(250, 204, 21));
        m_tableProdShots->setItem(i, 3, stateItem);

        auto *gateItem = new QTableWidgetItem(humanGateLabel);
        gateItem->setForeground(humanColor);
        m_tableProdShots->setItem(i, 4, gateItem);
        m_tableProdShots->setItem(i, 5, new QTableWidgetItem(QStringLiteral("%1/%2").arg(s.attemptsUsed).arg(s.maxAttempts)));
        m_tableProdShots->setItem(i, 6, new QTableWidgetItem(QString::number(s.creditsUsed)));
        m_tableProdShots->setItem(i, 7, new QTableWidgetItem(note));
    }

    m_tableShots->resizeColumnsToContents();
    m_tableProdShots->resizeColumnsToContents();

    if (!st.shots.isEmpty())
    {
        const int r1 = qBound(0, prevScriptRow < 0 ? 0 : prevScriptRow, int(st.shots.size()) - 1);
        m_tableShots->selectRow(r1);
        const int r2 = qBound(0, prevProdRow < 0 ? 0 : prevProdRow, int(st.shots.size()) - 1);
        m_tableProdShots->selectRow(r2);
        m_reviewShotRow = r2;
        m_comboAssetShot->setCurrentIndex(qBound(0, prevAssetIdx < 0 ? 0 : prevAssetIdx, int(st.shots.size()) - 1));
    }
    m_updatingUi = false;
    _refreshShotFilmstrip();
    _refreshReviewFrames(m_reviewShotRow);
    _loadSelectedShotIntoEditors(m_tableShots->currentRow());
}

void WidgetStoryStudio::_refreshShotFilmstrip()
{
    if (!m_listShotFilmstrip) return;
    const QSignalBlocker b(m_listShotFilmstrip);
    m_listShotFilmstrip->clear();
    const auto &st = m_workflow->state();
    const int filterPart = m_comboFilmstripPartFilter ? m_comboFilmstripPartFilter->currentData().toInt() : 0;
    const int totalParts = st.effectiveDeliveryParts();
    if (m_comboFilmstripPartFilter)
    {
        m_comboFilmstripPartFilter->setVisible(totalParts >= 2);
    }
    double tCursor = 0.0;
    int selectedListRow = -1;
    for (int i = 0; i < st.shots.size(); ++i)
    {
        const auto &s = st.shots[i];
        const int partNum = st.shotPartNumber(i);
        if (filterPart > 0 && partNum != filterPart)
        {
            continue;
        }
        const double dur = qMax(0.8, s.targetEditDurationSec);
        const QString partTag = QStringLiteral("P%1").arg(partNum);
        const bool fixQueued = s.humanFeedbackAction == QLatin1String("regenerate");
        const QString badge = fixQueued
            ? (s.humanReplacementCount == 0 ? tr("🔧 AI")
               : s.humanReplacementCount > 1 ? tr("🔧×%1").arg(s.humanReplacementCount) : QStringLiteral("🔧"))
            : (s.humanFeedbackAction == QLatin1String("trim")
                   ? QStringLiteral("✂")
                   : (s.humanApproved
                          ? QStringLiteral("✓")
                          : (s.state == QLatin1String("ESCALATED")
                                 ? QStringLiteral("⚠")
                                 : (s.state == QLatin1String("APPROVED") ? QStringLiteral("⏳") : QStringLiteral("○")))));
        const QString caption = QStringLiteral("%1 %2 · %3\n%4s")
            .arg(badge, s.shotId, partTag,
                 QString::number(dur, 'f', 1));
        tCursor += dur;

        auto *item = new QListWidgetItem(caption, m_listShotFilmstrip);
        item->setData(Qt::UserRole, i);
        if (fixQueued)
        {
            item->setForeground(QColor(QStringLiteral("#ffbb75")));
        }
        QString thumbPath = s.lastFrameImagePath;
        if (thumbPath.isEmpty() || !QFileInfo::exists(thumbPath)) thumbPath = s.startFramePath;
        if (!thumbPath.isEmpty() && QFileInfo::exists(thumbPath))
        {
            const QPixmap pm = loadScaledThumb(thumbPath, 56, 78);
            if (!pm.isNull()) item->setIcon(QIcon(pm));
        }
        const QString locInfo = s.locationId.isEmpty() ? QString{} : QStringLiteral(" · %1").arg(s.locationId);
        item->setToolTip(tr("%1 (%2 · %3%4 · %5)\nClick to watch this clip and leave feedback below.")
                             .arg(s.shotId, partTag, s.narrativeFunction, locInfo, s.state));
        if (i == m_reviewShotRow)
        {
            selectedListRow = m_listShotFilmstrip->count() - 1;
        }
    }
    if (selectedListRow >= 0 && selectedListRow < m_listShotFilmstrip->count())
    {
        m_listShotFilmstrip->setCurrentRow(selectedListRow);
    }
}

void WidgetStoryStudio::_refreshAssetPreviews()
{
    const auto &st = m_workflow->state();
    setPreviewPixmap(m_labelCharPreview, st.bible.characterImagePath, tr("Not generated yet"), 220, 340);

    const int idx = m_comboAssetShot ? m_comboAssetShot->currentIndex() : -1;
    if (idx >= 0 && idx < st.shots.size())
    {
        const auto &shot = st.shots[idx];
        setPreviewPixmap(m_labelStartFramePreview, shot.startFramePath, tr("No start frame yet"), 220, 340);
        const QString endEmpty = (shot.generationMode == QLatin1String("start_end_frames"))
            ? tr("End frame not generated yet")
            : tr("N/A (not start_end_frames)");
        setPreviewPixmap(m_labelEndFramePreview, shot.endFramePath, endEmpty, 220, 340);
    }
    else
    {
        setPreviewPixmap(m_labelStartFramePreview, {}, tr("No shots planned"), 220, 340);
        setPreviewPixmap(m_labelEndFramePreview, {}, tr("No shots planned"), 220, 340);
    }
    _refreshOverlayPreview();
}

void WidgetStoryStudio::_refreshOverlayPreview()
{
    const auto &st = m_workflow->state();
    if (!st.upgradeOverlay.enabled || st.upgradeOverlay.visualStyle == QLatin1String("none"))
    {
        setPreviewPixmap(m_labelOverlayPreview, {}, tr("Upgrade card disabled\n(pure story mode)"), 220, 340);
        return;
    }

    QString baseFrame;
    const int idx = m_comboAssetShot ? m_comboAssetShot->currentIndex() : -1;
    if (idx >= 0 && idx < st.shots.size())
    {
        if (!st.shots[idx].endFramePath.isEmpty() && QFileInfo::exists(st.shots[idx].endFramePath))
        {
            baseFrame = st.shots[idx].endFramePath;
        }
        else if (!st.shots[idx].startFramePath.isEmpty() && QFileInfo::exists(st.shots[idx].startFramePath))
        {
            baseFrame = st.shots[idx].startFramePath;
        }
    }
    if (baseFrame.isEmpty() && QFileInfo::exists(st.bible.characterImagePath))
    {
        baseFrame = st.bible.characterImagePath;
    }

    if (m_projectDir.isEmpty())
    {
        return;
    }

    // Check if this shot's product has had its styled Upgrade Card thumbnail regenerated to match
    // the video protagonist & visual style yet; do NOT display an unrelated raw vendor-model photo prematurely.
    bool isInvented = false;
    UpgradeOverlayComposer::UpgradeOverlaySpec ov = (idx >= 0 && idx < st.shots.size())
        ? Storytelling::buildUpgradeOverlayForShot(st, st.shots[idx], &isInvented)
        : st.upgradeOverlay;
    if (isInvented)
    {
        setPreviewPixmap(m_labelOverlayPreview, {}, tr("Imagined non-Pradize prop\n(no Pradize card)"), 220, 340);
        return;
    }

    Storytelling::FeaturedProduct activeProd;
    if (idx >= 0 && idx < st.shots.size())
    {
        const QString key = !st.shots[idx].featuredProductId.isEmpty()
            ? st.shots[idx].featuredProductId
            : st.shots[idx].featuredProductName;
        if (!key.isEmpty()) activeProd = st.bible.findProductById(key);
    }
    if (activeProd.productId.isEmpty() && activeProd.displayName.isEmpty())
    {
        const auto realProds = st.bible.effectiveFeaturedProducts();
        if (!realProds.isEmpty()) activeProd = realProds.first();
    }
    const bool hasStyledCardThumb = !activeProd.styledCardThumbPath.isEmpty()
        && QFileInfo::exists(activeProd.styledCardThumbPath);
    if (!hasStyledCardThumb && !activeProd.imagePaths.isEmpty())
    {
        setPreviewPixmap(
            m_labelOverlayPreview,
            {},
            tr("Waiting for styled card icon\n(will regenerate %1\nto match video person & style)")
                .arg(activeProd.displayName.isEmpty() ? tr("product photo") : activeProd.displayName),
            220, 340);
        return;
    }

    const QString outPreview = QDir(m_projectDir).absoluteFilePath(QStringLiteral("story_assets/upgrade_card_preview.png"));
    QDir().mkpath(QFileInfo(outPreview).absolutePath());
    if (ov.productName.isEmpty()) ov.productName = st.bible.productDisplayName;
    if (ov.productType.isEmpty()) ov.productType = st.bible.productType;
    if (ov.priceText.isEmpty()) ov.priceText = st.bible.productPriceText;
    if (ov.thumbnailPath.isEmpty() && hasStyledCardThumb)
    {
        ov.thumbnailPath = activeProd.styledCardThumbPath;
    }
    // The full-size PNG is expensive to compose. Changes to other shots and
    // progress updates do not change the selected frame or the card.
    const auto revision = [](const QString &path) {
        const QFileInfo file(path);
        return QStringLiteral("%1:%2:%3").arg(file.lastModified().toMSecsSinceEpoch())
            .arg(file.size()).arg(path);
    };
    const QJsonObject inputs{{"frame", revision(baseFrame)}, {"icon", revision(ov.thumbnailPath)},
                             {"card", ov.toJson()}, {"output", outPreview}};
    if ((m_overlayPreviewInputs == inputs && QFileInfo::exists(outPreview))
        || UpgradeOverlayComposer::renderOverlayPreview(baseFrame, ov, outPreview))
    {
        m_overlayPreviewInputs = inputs;
        setPreviewPixmap(m_labelOverlayPreview, outPreview, tr("Preview failed"), 220, 340);
    }
}

void WidgetStoryStudio::_refreshReviewFrames(int shotIndex)
{
    const auto &st = m_workflow->state();
    setPreviewPixmap(m_labelRefBibleMini, st.bible.characterImagePath, tr("Bible"), 78, 78);
    QString prodImg = st.bible.productImagePaths.isEmpty() ? QString{} : st.bible.productImagePaths.first();
    if (shotIndex >= 0 && shotIndex < st.shots.size())
    {
        const auto &curShot = st.shots[shotIndex];
        const auto matched = !curShot.featuredProductId.isEmpty()
            ? st.bible.findProductById(curShot.featuredProductId)
            : (!curShot.featuredProductName.isEmpty() ? st.bible.findProductById(curShot.featuredProductName) : Storytelling::FeaturedProduct{});
        if (!matched.isInventedProp && !matched.imagePaths.isEmpty() && QFileInfo::exists(matched.imagePaths.first()))
        {
            prodImg = matched.imagePaths.first();
        }
    }
    setPreviewPixmap(m_labelRefProdMini, prodImg, tr("Product"), 78, 78);

    const bool selected = shotIndex >= 0 && shotIndex < st.shots.size();
    const bool hasPrevious = selected && shotIndex > 0;
    m_labelPrevClipCaption->setVisible(hasPrevious);
    m_prevClipFrame->setVisible(hasPrevious);
    if (hasPrevious)
    {
        const auto &previous = st.shots.at(shotIndex - 1);
        const bool hasEnd = QFileInfo(previous.lastFrameImagePath).isFile();
        const bool plannedEnd = !hasEnd && QFileInfo(previous.endFramePath).isFile();
        const auto caption = (plannedEnd ? tr("%1 · End keyframe") : tr("%1 · End frame")).arg(previous.shotId);
        m_labelPrevClipCaption->setText(caption);
        m_prevClipFrame->setFrame(hasEnd ? previous.lastFrameImagePath : previous.endFramePath,
                                  caption, tr("No end frame"));
    }

    // Always use the selected shot's source image, independent of the player's
    // position or the last take the reviewer accepted.
    const auto caption = selected ? tr("%1 · Start frame").arg(st.shots.at(shotIndex).shotId) : tr("Start frame");
    m_labelCurrentStartCaption->setText(caption);
    m_currentStartFrame->setFrame(selected ? st.shots.at(shotIndex).startFramePath : QString{},
                                  caption, selected ? tr("No start frame") : tr("Select a clip"));
}

void WidgetStoryStudio::_refreshContinuityInspector(int shotIndex, bool autoPlay)
{
    const auto &st = m_workflow->state();
    if (shotIndex < 0 || shotIndex >= st.shots.size()) return;

    const auto &curShot = st.shots[shotIndex];
    const QString clip = curShot.effectiveClipPath();
    if (!clip.isEmpty() && QFileInfo::exists(clip))
    {
        const bool alreadyLoaded = !m_loadedVideoPath.isEmpty()
            && (m_loadedVideoPath == clip
                || (!curShot.previewWithOverlayPath.isEmpty()
                    && m_loadedVideoPath == curShot.previewWithOverlayPath));
        if (!alreadyLoaded)
        {
            _loadVideoIntoPlayer(
                clip,
                tr("Shot %1 (%2) — %3")
                    .arg(curShot.shotId, curShot.narrativeFunction,
                         curShot.humanApproved ? tr("✓ Human Confirmed")
                                               : (curShot.state == QLatin1String("ESCALATED")
                                                      ? tr("⚠ AI Flagged — Review & Queue Fix Below")
                                                      : tr("⏳ Playing Clip — Leave Feedback Below"))),
                autoPlay,
                curShot.startFramePath);
        }
        else if (autoPlay && m_mediaPlayer && m_mediaPlayer->playbackState() != QMediaPlayer::PlayingState)
        {
            if (m_mediaPlayer->source().isEmpty())
            {
                m_pendingAutoPlay = true;
                m_mediaPlayer->setSource(QUrl::fromLocalFile(m_loadedVideoPath));
            }
            else
            {
                m_mediaPlayer->setPosition(0);
            }
            m_mediaPlayer->play();
        }
    }
    else
    {
        // A clip with only a starting image must not keep playing the previous shot.
        m_pendingAutoPlay = false;
        m_loadedVideoPath.clear();
        m_mediaPlayer->stop();
        m_mediaPlayer->setSource(QUrl{});
        if (m_videoSurface)
        {
            m_videoSurface->clearFrame();
            m_videoSurface->setPosterImage(curShot.startFramePath);
        }
        m_labelPlayerCaption->setText(tr("Shot %1 has not been generated yet.")
                                          .arg(curShot.shotId));
    }
}

void WidgetStoryStudio::_loadVideoIntoPlayer(const QString &videoPath,
                                             const QString &captionLabel,
                                             bool autoPlay,
                                             const QString &posterImagePath)
{
    if (!m_mediaPlayer || videoPath.isEmpty() || !QFileInfo::exists(videoPath))
    {
        return;
    }
    const QUrl targetUrl = QUrl::fromLocalFile(videoPath);
    const bool sameSource = (m_mediaPlayer->source() == targetUrl);
    m_loadedVideoPath = videoPath;
    m_pendingAutoPlay = autoPlay;
    if (m_videoSurface)
    {
        m_videoSurface->clearFrame();
        QString poster = posterImagePath;
        if (poster.isEmpty() && !m_workflow->state().shots.isEmpty())
        {
            poster = m_workflow->state().shots.first().startFramePath;
        }
        m_videoSurface->setPosterImage(poster);
    }
    if (m_labelPlayerCaption)
    {
        m_labelPlayerCaption->setText(captionLabel);
    }
    // Lazy-load mode: when autoPlay is false (e.g. after generation/assembly finishes),
    // release the FFmpeg decoder & PipeWire audio stream immediately so zero media memory
    // stays pinned idle; pressing ▶ Play or clicking the video opens it fresh on demand!
    if (!autoPlay)
    {
        m_pendingAutoPlay = false;
        m_mediaPlayer->stop();
        m_mediaPlayer->setSource(QUrl{});
        if (m_sliderPlayer)
        {
            m_sliderPlayer->setRange(0, 0);
            m_sliderPlayer->setValue(0);
        }
        if (m_labelPlayerTime)
        {
            m_labelPlayerTime->setText(QStringLiteral("00:00.0 / 00:00.0"));
        }
        return;
    }
    // Keep audio device fresh on Linux PipeWire/PulseAudio without an extra
    // setSource(QUrl{}) teardown/reopen race that can drop the first audio start.
    if (m_audioOutput && m_audioOutput->device().isNull())
    {
        m_audioOutput->setDevice(QMediaDevices::defaultAudioOutput());
    }
    if (m_chkLoopPlayer)
    {
        m_mediaPlayer->setLoops(m_chkLoopPlayer->isChecked() ? QMediaPlayer::Infinite : 1);
    }
    if (sameSource)
    {
        m_mediaPlayer->stop();
        m_mediaPlayer->setPosition(0);
        if (autoPlay)
        {
            m_pendingAutoPlay = false;
            if (!m_mediaPlayer->audioTracks().isEmpty() && m_mediaPlayer->activeAudioTrack() < 0)
            {
                m_mediaPlayer->setActiveAudioTrack(0);
            }
            m_mediaPlayer->play();
        }
        return;
    }
    // Let QMediaPlayer::setSource cleanly replace the current media; wait for
    // LoadedMedia/BufferedMedia before calling play() once so FFmpeg finishes
    // opening both video and audio streams before starting PipeWire audio output.
    m_mediaPlayer->setSource(targetUrl);
    const auto st = m_mediaPlayer->mediaStatus();
    if (autoPlay && (st == QMediaPlayer::LoadedMedia || st == QMediaPlayer::BufferedMedia))
    {
        m_pendingAutoPlay = false;
        if (!m_mediaPlayer->audioTracks().isEmpty() && m_mediaPlayer->activeAudioTrack() < 0)
        {
            m_mediaPlayer->setActiveAudioTrack(0);
        }
        m_mediaPlayer->play();
    }
}

void WidgetStoryStudio::_refreshProductionTelemetry()
{
    const auto &st = m_workflow->state();
    int aiApproved = 0;
    int humanConfirmed = 0;
    int awaitingHuman = 0;
    int escalated = 0;
    int queuedTrims = 0;
    int queuedFixes = 0;
    for (const auto &s : st.shots)
    {
        if (s.humanFeedbackAction == QLatin1String("trim")) ++queuedTrims;
        else if (s.humanFeedbackAction == QLatin1String("regenerate")) ++queuedFixes;
        const bool hasClip = !s.effectiveClipPath().isEmpty() && QFileInfo::exists(s.effectiveClipPath());
        if (s.state == QLatin1String("APPROVED") && hasClip)
        {
            ++aiApproved;
            if (s.humanApproved) ++humanConfirmed;
            else ++awaitingHuman;
        }
        else if (s.state == QLatin1String("ESCALATED"))
        {
            ++escalated;
        }
    }
    const QString hitlStr = st.humanInTheLoop
        ? tr("Mode: Pause per clip (Dev)")
        : (st.humanReviewMode == QLatin1String("auto")
               ? tr("Mode: Automatic")
               : tr("Mode: Batch clip review"));
    const QString queueStr = (queuedTrims > 0 || queuedFixes > 0)
        ? tr("  |  Queued: %1 trim · %2 fix").arg(queuedTrims).arg(queuedFixes)
        : QString{};
    m_labelProdTelemetry->setText(
        tr("%1  |  Shots: %2/%3 Generated · %4/%3 Kept · %5 To Review · %6 Escalated%7  |  "
           "Credits: %8  |  Approved dur: %9s")
            .arg(hitlStr)
            .arg(aiApproved).arg(st.shots.size())
            .arg(humanConfirmed).arg(awaitingHuman).arg(escalated)
            .arg(queueStr)
            .arg(st.totalCreditsUsed)
            .arg(QString::number(st.approvedDurationSeconds(false), 'f', 1)));

    _updateBatchFeedbackButton();
    _updateQuickNextPartButton();

    if (m_btnConfirmFinalSave)
    {
        const bool hasAssembled = !m_pendingAssembledPath.isEmpty() && QFileInfo::exists(m_pendingAssembledPath);
        m_btnConfirmFinalSave->setEnabled(!m_busy && hasAssembled);
    }
}

void WidgetStoryStudio::_loadClipFeedbackEditor(int shotIndex)
{
    _refreshReviewFrames(shotIndex);
    if (!m_labelFeedbackClipTitle || !m_editClipFeedback)
    {
        return;
    }
    const auto &st = m_workflow->state();
    if (shotIndex < 0 || shotIndex >= st.shots.size())
    {
        m_comboClipReplacement->setEnabled(false);
        m_labelFeedbackClipTitle->setText(tr("No clip selected"));
        if (m_labelFeedbackClipIssue) m_labelFeedbackClipIssue->hide();
        m_editClipFeedback->clear();
        m_btnClipKeep->setEnabled(false);
        m_btnClipQueueTrim->setEnabled(false);
        m_btnClipQueueFix->setEnabled(false);
        m_btnClipClearFeedback->setEnabled(false);
        m_btnPrevClip->setEnabled(false);
        m_btnNextClip->setEnabled(false);
        return;
    }
    const auto &s = st.shots[shotIndex];
    QString statusBadge = tr("Unreviewed");
    if (s.humanFeedbackAction == QLatin1String("regenerate")) statusBadge = tr("🔧 Fix Queued");
    else if (s.humanFeedbackAction == QLatin1String("trim")) statusBadge = tr("✂ Trim %1s Queued").arg(QString::number(s.humanTrimToSec, 'f', 1));
    else if (s.humanApproved) statusBadge = tr("✓ OK");
    else if (s.state == QLatin1String("ESCALATED")) statusBadge = tr("⚠ AI Flagged — Needs Review");

    m_labelFeedbackClipTitle->setText(
        tr("Clip %1/%2 — %3 (%4) [%5]")
            .arg(shotIndex + 1).arg(st.shots.size())
            .arg(s.shotId, s.narrativeFunction, statusBadge));
    if (m_labelFeedbackClipIssue)
    {
        if (s.state == QLatin1String("ESCALATED") && !s.lastError.trimmed().isEmpty())
        {
            m_labelFeedbackClipIssue->setText(tr("⚠ AI QA note: %1").arg(s.lastError.trimmed().left(240)));
            m_labelFeedbackClipIssue->show();
        }
        else
        {
            m_labelFeedbackClipIssue->hide();
        }
    }
    {
        const QSignalBlocker b1(m_editClipFeedback);
        const QSignalBlocker b2(m_spinClipTrimSec);
        const QSignalBlocker b3(m_chkClipRebuildKf);
        const QSignalBlocker b4(m_chkClipRechainNext);
        const QSignalBlocker replacementSignals(m_comboClipReplacement);
        m_comboClipReplacement->setCurrentIndex(m_comboClipReplacement->findData(s.humanReplacementCount));
        m_comboClipReplacement->setEnabled(!m_busy);
        m_spinClipGenDur->setEnabled(!m_busy && s.humanReplacementCount == 1);
        m_editClipFeedback->setText(s.humanNote);
        m_spinClipTrimSec->setValue(qBound(0.8, s.humanTrimToSec > 0.0 ? s.humanTrimToSec : s.targetEditDurationSec, 15.0));
        if (m_spinClipGenDur)
        {
            const QSignalBlocker b5(m_spinClipGenDur);
            m_spinClipGenDur->setValue(qBound(3, s.generationDurationSec > 0 ? s.generationDurationSec : 6, 15));
        }
        m_chkClipRebuildKf->setChecked(s.humanRebuildStartFrame);
        m_chkClipRechainNext->setChecked(s.humanRechainNextClip);
    }
    m_btnPrevClip->setEnabled(!m_busy && shotIndex > 0);
    m_btnNextClip->setEnabled(!m_busy && shotIndex + 1 < st.shots.size());
    m_btnClipKeep->setEnabled(!m_busy);
    m_btnClipQueueTrim->setEnabled(!m_busy);
    m_btnClipQueueFix->setEnabled(!m_busy);
    m_btnClipClearFeedback->setEnabled(!m_busy);
}

void WidgetStoryStudio::_updateBatchFeedbackButton()
{
    if (!m_btnApplyAllFeedback)
    {
        return;
    }
    const auto &st = m_workflow->state();
    int trims = 0;
    int fixes = 0;
    int minClips = 0;
    int maxClips = 0;
    for (const auto &s : st.shots)
    {
        if (s.humanFeedbackAction == QLatin1String("trim")) ++trims;
        else if (s.humanFeedbackAction == QLatin1String("regenerate"))
        {
            ++fixes;
            minClips += s.humanReplacementCount ? s.humanReplacementCount : 1;
            maxClips += s.humanReplacementCount ? s.humanReplacementCount : 3;
        }
    }
    if (trims > 0 || fixes > 0)
    {
        QStringList parts;
        if (trims > 0) parts << tr("%1 trim").arg(trims);
        if (fixes > 0) parts << tr("%1 fix").arg(fixes);
        if (maxClips > fixes)
            parts << (minClips == maxClips ? tr("%1 new clips").arg(maxClips)
                                           : tr("%1–%2 new clips").arg(minClips).arg(maxClips));
        m_btnApplyAllFeedback->setText(
            tr("⚡ Apply All Feedback (%1) && Re-assemble").arg(parts.join(QStringLiteral(", "))));
        m_btnApplyAllFeedback->setEnabled(!m_busy);
    }
    else
    {
        m_btnApplyAllFeedback->setText(tr("⚡ Apply All Feedback (0 queued)"));
        m_btnApplyAllFeedback->setEnabled(false);
    }
}

void WidgetStoryStudio::_setBusy(bool busy)
{
    m_busy = busy;
    if (busy)
    {
        // Free FFmpeg decoder & PipeWire audio buffers before running background generation
        if (m_mediaPlayer)
        {
            m_pendingAutoPlay = false;
            m_mediaPlayer->stop();
            m_mediaPlayer->setSource(QUrl{});
        }
        if (m_videoSurface)
        {
            m_videoSurface->clearFrame();
        }
        m_progressPausedOrWarn = false;
        m_pendingQuotaCliName.clear();
        m_pendingQuotaErrorDetail.clear();
        m_taskElapsed.restart();
        _updateElapsedLabel();
        if (m_progressTimer) m_progressTimer->start();
        if (m_progressBar)
        {
            m_progressBar->setRange(0, 0);
            m_progressBar->setFormat(tr("Working..."));
            m_progressBar->setStyleSheet(QStringLiteral(
                "QProgressBar { background: #141821; border: 1px solid #2b3245; border-radius: 4px; "
                "text-align: center; color: #e5e7eb; font-size: 11px; font-weight: 600; } "
                "QProgressBar::chunk { background: #2563eb; border-radius: 3px; }"));
        }
    }
    else
    {
        if (m_progressTimer) m_progressTimer->stop();
        _updateElapsedLabel();
        if (m_progressBar && m_progressBar->maximum() == 0)
        {
            m_progressBar->setRange(0, 100);
            m_progressBar->setValue(m_progressPausedOrWarn ? 50 : 100);
            if (!m_progressPausedOrWarn)
            {
                m_progressBar->setFormat(tr("Done (100%)"));
                m_progressBar->setStyleSheet(QStringLiteral(
                    "QProgressBar { background: #141821; border: 1px solid #2b3245; border-radius: 4px; "
                    "text-align: center; color: #e5e7eb; font-size: 11px; font-weight: 600; } "
                    "QProgressBar::chunk { background: #16a34a; border-radius: 3px; }"));
            }
        }
    }
    m_btnStop->setEnabled(busy);
    if (m_btnRunContinuous) m_btnRunContinuous->setEnabled(!busy);
    if (m_btnQuickPart2) m_btnQuickPart2->setEnabled(!busy);
    if (m_btnWatchAssembledPreview) m_btnWatchAssembledPreview->setEnabled(!busy);
    m_btnPlanAi->setEnabled(!busy);
    m_btnReviewDraft->setEnabled(!busy);
    if (!busy)
    {
        const auto &state = m_workflow->state();
        m_btnReviewDraft->setVisible(state.shots.isEmpty()
            && !Storytelling::StoryPlanner::savedDramaDraft(state, m_projectDir).isEmpty());
    }
    if (!busy) m_btnReplan->setVisible(!m_workflow->state().shots.isEmpty() || !m_btnReviewDraft->isHidden());
    m_btnReplan->setEnabled(!busy);
    m_chkAllParts->setEnabled(!busy);
    m_comboPromptCli->setEnabled(!busy);
    m_comboStoryJuryCli->setEnabled(!busy);
    m_comboVisualQaCli->setEnabled(!busy);
    m_comboImageCli->setEnabled(!busy);
    m_btnQuickTemplate->setEnabled(!busy);
    m_btnGoToAssets->setEnabled(!busy);
    m_btnGenAllAssets->setEnabled(!busy);
    m_btnRegenSelectedAsset->setEnabled(!busy);
    m_btnRunSelectedShot->setEnabled(!busy);
    m_btnRunPart1->setEnabled(!busy);
    m_btnRunPart2->setEnabled(!busy);
    if (m_btnRunPart3) m_btnRunPart3->setEnabled(!busy);
    m_btnRunAllShots->setEnabled(!busy);
    m_btnPatchShot->setEnabled(!busy);
    m_btnHumanConfirmContinue->setEnabled(!busy);
    m_btnHumanRejectNote->setEnabled(!busy);
    m_btnTrimShot->setEnabled(!busy);
    m_btnResetShot->setEnabled(!busy);
    m_btnTestUpgradeOnClip->setEnabled(!busy);
    if (m_btnApproveAllUnreviewed) m_btnApproveAllUnreviewed->setEnabled(!busy);
    _loadClipFeedbackEditor(m_reviewShotRow);
    _updateBatchFeedbackButton();
    _updateQuickNextPartButton();
    m_btnAssemblePart1->setEnabled(!busy);
    m_btnAssemblePart2->setEnabled(!busy);
    if (m_btnAssemblePart3) m_btnAssemblePart3->setEnabled(!busy);
    m_btnAssembleFull->setEnabled(!busy);
    m_btnColdReview->setEnabled(!busy);
    const bool hasAssembled = !m_pendingAssembledPath.isEmpty() && QFileInfo::exists(m_pendingAssembledPath);
    m_btnConfirmFinalSave->setEnabled(!busy && hasAssembled);
}

void WidgetStoryStudio::_setProgressState(int current, int total, const QString &stageLabel, bool isPausedOrWarning)
{
    if (!m_progressBar)
    {
        return;
    }
    m_progressPausedOrWarn = isPausedOrWarning;
    const QString cleanLabel = stageLabel.trimmed();

    QString chunkColor = QStringLiteral("#2563eb"); // Active blue
    if (isPausedOrWarning)
    {
        chunkColor = QStringLiteral("#d97706"); // Amber warning / paused
    }
    else if (total > 0 && current >= total)
    {
        chunkColor = QStringLiteral("#16a34a"); // Complete green
    }
    m_progressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background: #141821; border: 1px solid #2b3245; border-radius: 4px; "
        "text-align: center; color: #e5e7eb; font-size: 11px; font-weight: 600; } "
        "QProgressBar::chunk { background: %1; border-radius: 3px; }").arg(chunkColor));

    if (total <= 0)
    {
        m_progressBar->setRange(0, 0);
        m_progressBar->setFormat(cleanLabel.isEmpty() ? tr("Working...") : cleanLabel);
        return;
    }

    const int pct = qBound(0, qRound((double(current) * 100.0) / double(total)), 100);
    // Keep a small visible lead fill (6%) while a task is actively running at 0/N so the bar looks alive
    const int displayVal = (m_busy && !isPausedOrWarning && pct == 0) ? 6 : pct;
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(displayVal);
    if (cleanLabel.isEmpty())
    {
        m_progressBar->setFormat(QStringLiteral("%1%").arg(pct));
    }
    else
    {
        m_progressBar->setFormat(QStringLiteral("%1% — %2").arg(pct).arg(cleanLabel));
    }
}

void WidgetStoryStudio::_updateElapsedLabel()
{
    if (!m_labelProgressElapsed || !m_taskElapsed.isValid())
    {
        return;
    }
    const qint64 secs = m_taskElapsed.elapsed() / 1000;
    m_labelProgressElapsed->setText(
        QStringLiteral("%1:%2")
            .arg(secs / 60, 2, 10, QLatin1Char('0'))
            .arg(secs % 60, 2, 10, QLatin1Char('0')));
}

void WidgetStoryStudio::_promptImageCliQuotaRecoveryIfPending(std::function<void()> retryAction)
{
    if (m_pendingQuotaCliName.isEmpty())
    {
        return;
    }
    const QString failedCliName = m_pendingQuotaCliName;
    const QString errorDetail = m_pendingQuotaErrorDetail;
    m_pendingQuotaCliName.clear();
    m_pendingQuotaErrorDetail.clear();

    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("dialogStoryImageCliQuota"));
    dlg.setWindowTitle(tr("Image CLI Quota / Limit Reached"));
    dlg.setMinimumWidth(540);

    auto *lay = new QVBoxLayout(&dlg);
    lay->setSpacing(10);

    auto *header = new QLabel(
        tr("<b>%1</b> reached its image generation limit or quota and generation has been paused.<br>"
           "Review the error below (which may indicate when quota resets). You can wait and retry with the same CLI, "
           "or switch to another Keyframe CLI and click <b>Try again</b>.")
            .arg(failedCliName.toHtmlEscaped()),
        &dlg);
    header->setWordWrap(true);
    lay->addWidget(header);

    auto *errBox = new QPlainTextEdit(&dlg);
    errBox->setObjectName(QStringLiteral("textQuotaDialogError"));
    errBox->setReadOnly(true);
    errBox->setMaximumHeight(115);
    errBox->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: #141821; border: 1px solid #d97706; border-radius: 4px; "
        "color: #fde68a; font-family: monospace; font-size: 11px; }"));
    errBox->setPlainText(errorDetail.isEmpty() ? tr("Quota / rate limit reached.") : errorDetail);
    lay->addWidget(errBox);

    auto *form = new QFormLayout;
    auto *comboCli = new QComboBox(&dlg);
    comboCli->setObjectName(QStringLiteral("comboQuotaDialogImageCli"));
    makeCompactCombo(comboCli, 18);
    int defaultIdx = -1;
    for (AbstractCli *cli : m_clis)
    {
        if (!cli || !cli->canGenImages()) continue;
        comboCli->addItem(cli->getName(), QVariant::fromValue(cli));
        if (cli->getName() == failedCliName)
        {
            defaultIdx = comboCli->count() - 1;
        }
    }
    // By default, select the exact CLI that reached quota (so user can see it and wait/retry, or switch to another)
    if (defaultIdx >= 0)
    {
        comboCli->setCurrentIndex(defaultIdx);
    }
    else if (comboCli->count() > 0)
    {
        comboCli->setCurrentIndex(0);
    }
    form->addRow(tr("Keyframe CLI:"), comboCli);
    lay->addLayout(form);

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Cancel, &dlg);
    auto *retryBtn = bb->addButton(tr("↻ Try again"), QDialogButtonBox::AcceptRole);
    retryBtn->setObjectName(QStringLiteral("buttonQuotaDialogRetry"));
    retryBtn->setDefault(true);
    retryBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 700; padding: 5px 14px; border-radius: 5px; }"));
    if (auto *cancelBtn = bb->button(QDialogButtonBox::Cancel))
    {
        cancelBtn->setText(tr("Stay Paused"));
    }
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(bb);

    if (dlg.exec() != QDialog::Accepted)
    {
        return;
    }

    const QString chosenName = comboCli->currentText().trimmed();
    if (!chosenName.isEmpty() && m_comboImageCli)
    {
        const int idx = m_comboImageCli->findText(chosenName);
        if (idx >= 0)
        {
            m_comboImageCli->setCurrentIndex(idx);
        }
        QSettings().setValue(QStringLiteral("storyStudio/imageCli"), chosenName);
        if (chosenName != failedCliName)
        {
            _appendLog(tr("↻ Switched Keyframe CLI from %1 → %2 and retrying...").arg(failedCliName, chosenName));
        }
        else
        {
            _appendLog(tr("↻ Retrying with Keyframe CLI %1...").arg(chosenName));
        }
    }

    if (retryAction)
    {
        QTimer::singleShot(0, this, std::move(retryAction));
    }
}

void WidgetStoryStudio::_appendLog(const QString &line)
{
    if (!m_logConsole) return;
    const QString ts = QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
    m_logConsole->appendPlainText(QStringLiteral("[%1] %2").arg(ts, line));
}

AbstractCli *WidgetStoryStudio::_selectedPromptCli() const
{
    return m_comboPromptCli ? m_comboPromptCli->currentData().value<AbstractCli *>() : nullptr;
}

AbstractCli *WidgetStoryStudio::_selectedStoryJuryCli() const
{
    auto *jury = m_comboStoryJuryCli->currentData().value<AbstractCli *>();
    return jury ? jury : _selectedPromptCli();
}

AbstractCli *WidgetStoryStudio::_selectedVisualQaCli() const
{
    auto *visual = m_comboVisualQaCli->currentData().value<AbstractCli *>();
    return visual ? visual : _selectedPromptCli();
}

bool WidgetStoryStudio::_installPlan(const Storytelling::StoryProductionState &state)
{
    if (m_stopRequested) return false;
    if (!m_workflow->state().shots.isEmpty() && QFileInfo::exists(m_manifestPath))
    {
        const QDir backups(QDir(m_projectDir).filePath("previous_plans"));
        if (!backups.mkpath(".") || !QFile::copy(m_manifestPath, backups.filePath(
                QString::number(QDateTime::currentMSecsSinceEpoch()) + ".json")))
        {
            _appendLog(tr("Could not archive the previous plan. Existing production preserved."));
            return false;
        }
    }
    QString error;
    if (!state.saveToFile(m_manifestPath, &error))
    {
        _appendLog(error);
        return false;
    }
    m_pendingAssembledPath.clear();
    m_pendingDeliveryPart = "full";
    m_editingShotRow = -1;
    m_reviewShotRow = -1;
    m_workflow->setState(state);
    _populateProductList();
    _syncUiFromState();
    emit storyMetadataChanged(state.title, state.hookText,
                             state.bible.productImagePaths.isEmpty() ? QString{} : state.bible.productImagePaths.first());
    return true;
}

AbstractCli *WidgetStoryStudio::_selectedImageCli() const
{
    return m_comboImageCli ? m_comboImageCli->currentData().value<AbstractCli *>() : nullptr;
}

QList<Storytelling::FeaturedProduct> WidgetStoryStudio::_curatedCatalogCandidates() const
{
    QList<Storytelling::FeaturedProduct> out;
    if (!m_researchStore)
    {
        return out;
    }
    const QJsonArray selected = m_researchStore->selectedProducts();
    for (const QJsonValue &v : selected)
    {
        const QJsonObject p = v.toObject();
        if (p.isEmpty()) continue;
        Storytelling::FeaturedProduct fp = Storytelling::FeaturedProduct::fromCatalogProduct(p);
        if (!fp.productId.isEmpty() || !fp.displayName.isEmpty())
        {
            out.append(fp);
        }
    }
    return out;
}

void WidgetStoryStudio::_onEditSelectedProduct()
{
    if (!m_researchStore) return;
    const QString pid = !m_highlightedProductId.isEmpty()
        ? m_highlightedProductId
        : m_workflow->state().bible.productId;
    if (pid.isEmpty()) return;
    const QJsonObject prod = m_researchStore->product(pid);
    if (prod.isEmpty()) return;

    DialogEditProductDetails dlg(prod, this);
    if (dlg.exec() != QDialog::Accepted) return;
    if (!m_researchStore->updateProductCustomization(pid, dlg.customizationFields()))
    {
        QMessageBox::warning(this, tr("Could not save product details"), m_researchStore->lastError());
        return;
    }
    const QJsonObject updated = m_researchStore->product(pid);
    auto &st = m_workflow->state();
    for (auto &fp : st.bible.featuredProducts)
    {
        if (fp.productId == pid)
        {
            fp = Storytelling::FeaturedProduct::fromCatalogProduct(updated);
        }
    }
    st.bible.syncLegacyPrimaryProductFields();
    if (st.bible.productId == pid && !updated.isEmpty())
    {
        const QString curStyle = m_comboUpgradeStyle ? m_comboUpgradeStyle->currentData().toString() : st.upgradeOverlay.visualStyle;
        const bool showPrice = m_chkShowPrice ? m_chkShowPrice->isChecked() : st.upgradeOverlay.showPrice;
        const QString curSfx = m_comboSfx ? m_comboSfx->currentData().toString() : st.upgradeOverlay.soundEffectId;
        st.upgradeOverlay = UpgradeOverlayComposer::UpgradeOverlaySpec::fromProduct(updated, curStyle, showPrice);
        st.upgradeOverlay.soundEffectId = curSfx;
    }
    st.saveToFile(m_manifestPath);
    _populateProductList(pid);
    _syncUiFromState();
}

void WidgetStoryStudio::_onBrowseLocalProductImage()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Choose Product Reference Image"), QString{},
        tr("Images (*.png *.jpg *.jpeg *.webp)"));
    if (path.isEmpty()) return;
    auto &st = m_workflow->state();
    st.bible.productImagePaths.prepend(path);
    st.upgradeOverlay.thumbnailPath = path;
    st.saveToFile(m_manifestPath);
    _syncUiFromState();
}

void WidgetStoryStudio::_onLoadQuickTemplate()
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    auto &st = m_workflow->state();
    if (st.autoSelectProductsFromCatalog)
    {
        Storytelling::StoryPlanner::applyCatalogAutoSelection(st, _curatedCatalogCandidates());
    }
    Storytelling::StoryPlanner::buildFallbackPlan(st);
    st.saveToFile(m_manifestPath);
    _populateProductList();
    _syncUiFromState();
    _setProgressState(1, 1, tr("Gate 1 ready (%1 shots) — review script & click Confirm Script →")
                                .arg(m_workflow->state().shots.size()), false);
    _appendLog(tr("✓ DONE — Loaded quick editable template (%1 shots). Review Script & Shots [Gate 1], then click '✓ Confirm Script & Generate Style Bible + Keyframes →'.")
                   .arg(m_workflow->state().shots.size()));
    m_tabs->setCurrentIndex(1);
}

void WidgetStoryStudio::_updateQuickNextPartButton()
{
    if (!m_btnQuickPart2 || !m_workflow) return;
    const auto &st = m_workflow->state();
    const int parts = st.effectiveDeliveryParts();
    if (m_btnRunPart3) m_btnRunPart3->setVisible(parts >= 3);
    if (m_btnAssemblePart3) m_btnAssemblePart3->setVisible(parts >= 3);
    if (parts < 2)
    {
        m_btnQuickPart2->setVisible(false);
        return;
    }
    auto partHasPending = [&](int pNum) -> bool {
        const auto r = st.shotRangeForPart(pNum);
        if (r.second <= r.first) return false;
        for (int i = r.first; i < r.second && i < st.shots.size(); ++i)
        {
            const bool hasClip = !st.shots[i].effectiveClipPath().isEmpty()
                && QFileInfo::exists(st.shots[i].effectiveClipPath());
            if (!hasClip) return true;
        }
        return false;
    };
    m_btnQuickPart2->setVisible(true);
    if (parts >= 3)
    {
        if (!partHasPending(2) && partHasPending(3))
        {
            m_btnQuickPart2->setProperty("nextPartNumber", 3);
            m_btnQuickPart2->setText(tr("▶ Generate Part 3 (Finale)"));
            m_btnQuickPart2->setToolTip(tr("Generate all Part 3 assets & clips continuously and auto-assemble story_part3_preview.mp4."));
        }
        else if (!partHasPending(1) && !partHasPending(2) && !partHasPending(3) && !st.shots.isEmpty())
        {
            m_btnQuickPart2->setProperty("nextPartNumber", 99);
            m_btnQuickPart2->setText(tr("🎬 Assemble Full Video"));
            m_btnQuickPart2->setToolTip(tr("All 3 parts are generated — click to combine Parts 1 + 2 + 3 into one Full Video!"));
        }
        else
        {
            m_btnQuickPart2->setProperty("nextPartNumber", 2);
            m_btnQuickPart2->setText(tr("▶ Generate Part 2 (Continuation)"));
            m_btnQuickPart2->setToolTip(tr("Generate all Part 2 assets & clips continuously and auto-assemble story_part2_preview.mp4."));
        }
    }
    else
    {
        m_btnQuickPart2->setProperty("nextPartNumber", 2);
        m_btnQuickPart2->setText(tr("▶ Generate Part 2 (Continuation)"));
        m_btnQuickPart2->setToolTip(tr("Generate all remaining Part 2 clips continuously and auto-assemble story_part2_preview.mp4."));
    }
}

void WidgetStoryStudio::_updateRunScope()
{
    if (!m_btnRunContinuous || !m_btnReplan || !m_chkAllParts) return;
    const bool multiple = m_comboDeliveryParts->currentData().toInt() > 1
        || m_comboTemplate->currentData().toString() == "dramabox_long_microdrama";
    m_chkAllParts->setVisible(multiple);
    if (!multiple) m_chkAllParts->setChecked(false);
    const bool all = multiple && m_chkAllParts->isChecked();
    m_btnRunContinuous->setText(all ? tr("▶ Generate All Parts")
        : multiple ? tr("▶ Generate Part 1 (All Steps → Review)") : tr("▶ Generate Story Video (All Steps → Review)"));
    m_btnRunContinuous->setToolTip(all
        ? tr("Continue the saved plan or create one. Generate all parts and assemble the full draft. Uses credits for unfinished shots.")
        : tr("Continue the saved plan or create one. Generate the opening part or single video for review."));
    m_btnReplan->setText(all ? tr("Start Fresh (All Parts)") : tr("Replan && Generate"));
    m_btnReplan->setToolTip(all
        ? tr("Write a new story from this brief, generate every part and assemble a combined preview. Uses credits for all parts. Keep the previous manifest and footage.")
        : tr("Write a fresh story and generate the opening part. Keep the previous manifest and footage."));
}

void WidgetStoryStudio::_onRunContinuousPipeline(int targetPartNumber)
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunContinuousPipeline(targetPartNumber));
}

QCoro::Task<void> WidgetStoryStudio::_taskRunContinuousPipeline(int targetPartNumber, bool replan)
{
    m_stopRequested = false;
    saveManifestNow();
    _setBusy(true);
    auto &wfState = m_workflow->state();
    const int totalParts = wfState.templateId == "dramabox_long_microdrama" ? 3 : wfState.effectiveDeliveryParts();
    // Explicit continuation buttons always operate on just the selected part.
    const bool allParts = targetPartNumber == 0 && totalParts > 1 && m_chkAllParts->isChecked();
    if (allParts)
        _appendLog(replan ? tr("Starting a fresh story and generating all parts through the combined preview.")
                          : tr("Generating all parts through the combined preview. Reusing completed shots."));
    const int effPart = (targetPartNumber >= 1 && targetPartNumber <= 3)
        ? qMin(targetPartNumber, qMax(1, totalParts))
        : (totalParts >= 2 && !allParts ? 1 : 0);

    if (effPart == 1) m_activeRunScope = Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only;
    else if (effPart == 2) m_activeRunScope = Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only;
    else if (effPart == 3) m_activeRunScope = Storytelling::StoryProductionWorkflow::AssemblyScope::Part3Only;
    else m_activeRunScope = Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined;

    // Phase 1: Script & Shots (skipped automatically if already planned)
    if (replan || m_workflow->state().shots.isEmpty())
    {
        _appendLog(tr("▶ Continuous Pipeline [1/4] — Planning story script & shot contracts..."));
        Storytelling::StoryProductionState st = m_workflow->state();
        const QList<Storytelling::FeaturedProduct> candidates = _curatedCatalogCandidates();
        const bool planned = co_await Storytelling::StoryPlanner::planAndScoreStory(
            st, _selectedPromptCli(), m_projectDir,
            [this](const QString &msg) { _appendLog(msg); },
            [this](int cur, int tot, const QString &label) {
                _setProgressState(cur, qMax(1, tot) * 4, tr("[1/4 Script] %1").arg(label), false);
            },
            candidates, _selectedStoryJuryCli(), [this]() { return m_stopRequested; }, {}, {}, !replan);
        if (!planned || st.shots.isEmpty() || !_installPlan(st))
        {
            _setBusy(false);
            co_return;
        }
    }

    // Phase 2: On-demand Style Bible, Cast, Locations, Styled Card Icons & Keyframes (scoped to effPart!)
    if (_selectedImageCli())
    {
        _appendLog(effPart >= 1
                       ? tr("▶ Continuous Pipeline [2/4] — Generating Part %1 Cast, Locations, Card Icons & Keyframes...").arg(effPart)
                       : tr("▶ Continuous Pipeline [2/4] — Generating Style Bible, styled Upgrade Card icons & missing keyframes..."));
        const bool assetsOk = co_await m_workflow->generateAssets(
            m_projectDir, _selectedImageCli(), _selectedVisualQaCli(), false, -1, effPart, /*continueOnEscalation=*/true);
        _refreshShotTables();
        _refreshAssetPreviews();
        if (!assetsOk)
        {
            _refreshProductionTelemetry();
            _setBusy(false);
            _promptImageCliQuotaRecoveryIfPending([this, targetPartNumber]() {
                _onRunContinuousPipeline(targetPartNumber);
            });
            co_return;
        }
    }

    m_workflow->state().humanConfirmedAssets = true;
    saveManifestNow();

    // Switch straight to Tab 4 (Review, Feedback & Save) so user watches clips arrive live
    m_tabs->setCurrentIndex(3);
    if (m_comboFilmstripPartFilter && effPart >= 0 && effPart <= 3)
    {
        const int fIdx = m_comboFilmstripPartFilter->findData(effPart);
        if (fIdx >= 0) m_comboFilmstripPartFilter->setCurrentIndex(fIdx);
    }

    // Phase 3: Generate ALL video clips in scope continuously without stopping on individual QA flags
    _appendLog(effPart >= 1
                   ? tr("▶ Continuous Pipeline [3/4] — Generating Part %1 video clips continuously...").arg(effPart)
                   : tr("▶ Continuous Pipeline [3/4] — Generating all story video clips continuously..."));
    const bool clipsOk = (effPart >= 1)
        ? co_await m_workflow->runPartProduction(
              effPart, m_projectDir, m_generationSettings, _selectedVisualQaCli(), _selectedImageCli(),
              /*respectHumanGate=*/false, /*continueOnEscalation=*/true)
        : co_await m_workflow->runProduction(
              m_projectDir, m_generationSettings, _selectedVisualQaCli(), _selectedImageCli(),
              false, /*respectHumanGate=*/false, /*continueOnEscalation=*/true);
    _refreshShotTables();
    _refreshProductionTelemetry();
    if (!clipsOk)
    {
        _setBusy(false);
        _promptImageCliQuotaRecoveryIfPending([this, targetPartNumber]() {
            _onRunContinuousPipeline(targetPartNumber);
        });
        co_return;
    }

    // Phase 4: Auto-Assemble Draft Preview and load straight into the player for ONE-PASS review!
    _appendLog(tr("▶ Continuous Pipeline [4/4] — Assembling draft preview with Upgrade Cards & audio..."));
    const QString outFile = (effPart == 1)
        ? QStringLiteral("story_part1_preview.mp4")
        : (effPart == 2
               ? QStringLiteral("story_part2_preview.mp4")
               : (effPart == 3 ? QStringLiteral("story_part3_preview.mp4") : QStringLiteral("story_full_preview.mp4")));
    const auto outPath = Storytelling::Development::productionDir(m_projectDir, wfState).absoluteFilePath(outFile);
    QString assembled = co_await m_workflow->assembleVideoScope(m_projectDir, outPath, m_activeRunScope);
    if (assembled.isEmpty() && !m_stopRequested && Storytelling::Direction::enabled(wfState)
        && Storytelling::Development::deliveryIssues(wfState, effPart).isEmpty())
    {
        _appendLog(tr("Retrying local assembly from the verified clips."));
        assembled = co_await m_workflow->assembleVideoScope(m_projectDir, outPath, m_activeRunScope);
    }

    if (assembled.isEmpty())
    {
        m_pendingAssembledPath.clear();
        _setProgressState(0, 1, tr("Assembly failed. Check the Studio log before rebuilding."), false);
        _setBusy(false);
        co_return;
    }
    QString reviewWarning;
    if (!wfState.storyArc.isEmpty() && !m_stopRequested
        && Storytelling::Development::deliveryIssues(wfState, effPart).isEmpty())
    {
        const auto review = co_await m_workflow->reviewAndRepairCut(m_projectDir, _selectedVisualQaCli(), effPart, _selectedStoryJuryCli());
        assembled = wfState.assemblyRecords.value(Storytelling::Development::deliveryKey(effPart))
                        .toObject().value("path").toString(assembled);
        const auto text = review.summary + "\n" + review.suggestedEdits.join("\n");
        _appendLog(text);
        m_textColdReview->setPlainText(text);
        if (!review.completed || !review.passed)
            reviewWarning = tr("Draft needs human review. %1").arg(review.summary);
        else if (wfState.enableSpokenDialogue && !wfState.audienceReviews.value(
                     Storytelling::Development::deliveryKey(effPart)).toObject().value("blind").toObject().value("audioChecked").toBool())
            reviewWarning = tr("Sound unverified. Listen to the dialogue before saving.");
    }
    int flaggedCount = 0;
    int firstFlagged = -1;
    int missingCount = 0;
    int firstMissing = -1;
    QStringList missingIds;
    const auto &finalSt = m_workflow->state();
    const auto checkRange = (effPart >= 1) ? finalSt.shotRangeForPart(effPart) : qMakePair(0, int(finalSt.shots.size()));
    for (int i = checkRange.first; i < checkRange.second && i < finalSt.shots.size(); ++i)
    {
        const auto &sh = finalSt.shots[i];
        const QString clip = sh.effectiveClipPath();
        if (clip.isEmpty() || !QFileInfo::exists(clip))
        {
            ++missingCount;
            missingIds << sh.shotId;
            if (firstMissing < 0) firstMissing = i;
        }
        if (sh.state != QLatin1String("APPROVED") || sh.humanFeedbackAction == "regenerate" || sh.humanFeedbackAction == "trim")
        {
            ++flaggedCount;
            if (firstFlagged < 0) firstFlagged = i;
        }
    }

    if (!assembled.isEmpty() && QFileInfo::exists(assembled))
    {
        m_pendingAssembledPath = assembled;
        m_pendingDeliveryPart = (effPart >= 1) ? QStringLiteral("part%1").arg(effPart) : QStringLiteral("full");
        if (m_audioOutput) m_audioOutput->setMuted(false);
        if (m_btnMutePlayer) m_btnMutePlayer->setText(tr("🔊"));
        if (m_btnConfirmFinalSave)
        {
            m_btnConfirmFinalSave->setText(
                effPart >= 1 ? tr("✓ Confirm && Save Part %1").arg(effPart)
                             : tr("✓ Confirm && Save Video"));
        }
        QString banner;
        if (missingCount > 0)
        {
            banner = tr("⚠ INCOMPLETE DRAFT — %1 shot(s) MISSING (%2)! Fix/regenerate missing clips below before publishing.")
                         .arg(missingCount)
                         .arg(missingIds.join(QStringLiteral(", ")));
        }
        else if (flaggedCount > 0)
        {
            banner = tr("🎬 DRAFT READY (%1 clip(s) flagged ⚠) — click ▶ Play to watch, queue fixes below, then click ⚡ Apply All Feedback")
                         .arg(flaggedCount);
        }
        else if (!reviewWarning.isEmpty())
        {
            banner = reviewWarning;
        }
        else
        {
            banner = tr("🎬 VIDEO READY — click ▶ Play to watch! Queue any clip feedback below, or click ✓ Confirm & Save Video.");
        }
        _loadVideoIntoPlayer(assembled, banner, /*autoPlay=*/false);
    }

    _refreshShotTables();
    const int focusRow = (firstMissing >= 0) ? firstMissing : firstFlagged;
    if (focusRow >= 0 && focusRow < finalSt.shots.size())
    {
        m_reviewShotRow = focusRow;
        if (m_listShotFilmstrip && focusRow < m_listShotFilmstrip->count())
        {
            const QSignalBlocker b(m_listShotFilmstrip);
            m_listShotFilmstrip->setCurrentRow(focusRow);
        }
        if (m_tableProdShots && focusRow < m_tableProdShots->rowCount())
        {
            const QSignalBlocker b(m_tableProdShots);
            m_tableProdShots->selectRow(focusRow);
        }
        _loadClipFeedbackEditor(focusRow);
    }
    _refreshProductionTelemetry();
    if (missingCount > 0)
    {
        _setProgressState(1, 1, tr("⚠ Incomplete draft: %1 shot(s) MISSING (%2) — fix/regenerate below before publishing")
                                    .arg(missingCount)
                                    .arg(missingIds.join(QStringLiteral(", "))), false);
        _appendLog(tr("⚠ DONE WITH MISSING SHOTS — %1 shot(s) failed with NO clip (%2) and were omitted from the preview. Select each missing shot above, review its prompt/note, and click '⚡ Apply All Feedback & Rebuild Video'.")
                       .arg(missingCount)
                       .arg(missingIds.join(QStringLiteral(", "))));
    }
    else if (flaggedCount > 0)
    {
        _setProgressState(1, 1, tr("Draft ready (%1 clip(s) flagged ⚠) — give feedback once below, then Apply All Feedback")
                                    .arg(flaggedCount), false);
        _appendLog(tr("✓ DONE — Draft assembled (%1 clip(s) flagged ⚠ by QA). Review clips above, queue fixes in one pass, then click '⚡ Apply All Feedback & Rebuild Video' before saving.")
                       .arg(flaggedCount));
    }
    else if (!reviewWarning.isEmpty())
    {
        _setProgressState(1, 1, reviewWarning, false);
    }
    else
    {
        _setProgressState(1, 1, tr("Video ready! Watch preview, queue any feedback, or click ✓ Confirm & Save Video"), false);
        _appendLog(tr("✓ DONE — Complete draft video ready! Watch it above, queue feedback on any clip if needed, or click '✓ Confirm & Save Video'."));
    }
    _setBusy(false);
}

void WidgetStoryStudio::_onPlanWithAi()
{
    if (m_busy) return;
    saveManifestNow();
    if (!_selectedPromptCli())
    {
        QMessageBox::information(this, tr("No AI CLI"), tr("Select a Writer / Director first, or click Load Editable Template."));
        return;
    }
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskPlanWithAi());
}

QCoro::Task<void> WidgetStoryStudio::_taskPlanWithAi(QJsonObject approvedDraft)
{
    m_stopRequested = false;
    _setBusy(true);
    Storytelling::StoryProductionState st = m_workflow->state();
    const QList<Storytelling::FeaturedProduct> candidates = _curatedCatalogCandidates();
    const bool ok = co_await Storytelling::StoryPlanner::planAndScoreStory(
        st, _selectedPromptCli(), m_projectDir,
        [this](const QString &msg) { _appendLog(msg); },
        [this](int cur, int tot, const QString &label) { _setProgressState(cur, tot, label, false); },
        candidates, _selectedStoryJuryCli(), [this]() { return m_stopRequested; },
        [this](const QString &title, const QString &story) {
            return _showStory(title, story, tr("Approve and plan shots"));
        }, approvedDraft);
    if (ok && _installPlan(st))
    {
        m_tabs->setCurrentIndex(1);
        _setProgressState(1, 1, tr("Gate 1 ready (%1 shots, Jury %2/100) — review script & click Confirm Script →")
                                    .arg(st.shots.size()).arg(st.scriptScore.totalScore), false);
        _appendLog(tr("✓ DONE — Stage 1 finished! Review the script & shots in Tab 2 [Gate 1], then click '✓ Confirm Script & Generate Style Bible + Keyframes →' to continue."));
    }
    _setBusy(false);
}

void WidgetStoryStudio::_onGenerateAssets(bool forceRegenerate, int onlyShotIdx)
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    if (!_selectedImageCli())
    {
        QMessageBox::information(this, tr("No Image CLI"), tr("Select an image-capable Keyframe CLI first."));
        return;
    }
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskGenerateAssets(forceRegenerate, onlyShotIdx));
}

QCoro::Task<void> WidgetStoryStudio::_taskGenerateAssets(bool forceRegenerate, int onlyShotIdx)
{
    _setBusy(true);
    const bool ok = co_await m_workflow->generateAssets(m_projectDir, _selectedImageCli(), _selectedVisualQaCli(),
                                                        forceRegenerate, onlyShotIdx);
    _refreshShotTables();
    _refreshAssetPreviews();
    _refreshProductionTelemetry();
    if (ok)
    {
        _setProgressState(1, 1, tr("Gate 2 ready — review Bible, keyframes & card, then click Confirm →"), false);
        _appendLog(tr("✓ DONE — Style Bible & keyframes ready! Review Tab 3 [Gate 2], then click '✓ Confirm Bible, Keyframes & Card → Open Batch Production'."));
    }
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this, forceRegenerate, onlyShotIdx]() {
        _onGenerateAssets(forceRegenerate, onlyShotIdx);
    });
}

void WidgetStoryStudio::_onRunSingleShot()
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= m_workflow->state().shots.size()) return;
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunSingleShot(row, true));
}

QCoro::Task<void> WidgetStoryStudio::_taskRunSingleShot(int shotIdx, bool resetExisting)
{
    _setBusy(true);
    const bool ok = co_await m_workflow->produceSingleShot(
        shotIdx, m_projectDir, m_generationSettings, _selectedVisualQaCli(), _selectedImageCli(), resetExisting);
    _refreshShotTables();
    _refreshProductionTelemetry();
    if (ok && shotIdx >= 0 && shotIdx < m_workflow->state().shots.size())
    {
        m_tableProdShots->selectRow(shotIdx);
        m_reviewShotRow = shotIdx;
        _refreshContinuityInspector(shotIdx);
        const auto &shot = m_workflow->state().shots[shotIdx];
        if (!shot.effectiveClipPath().isEmpty() && QFileInfo::exists(shot.effectiveClipPath()))
        {
            _loadVideoIntoPlayer(
                shot.effectiveClipPath(),
                tr("⏳ HUMAN CHECK — %1 (%2) — click ▶ Play to watch clip & compare against previous frame")
                    .arg(shot.shotId, shot.narrativeFunction),
                /*autoPlay=*/false,
                shot.startFramePath);
        }
    }
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this, shotIdx, resetExisting]() {
        m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunSingleShot(shotIdx, resetExisting));
    });
}

void WidgetStoryStudio::_onRunProduction(bool part1Only)
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    m_activeRunScope = part1Only
        ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only
        : Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined;
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunProduction(part1Only));
}

QCoro::Task<void> WidgetStoryStudio::_taskRunProduction(bool part1Only)
{
    _setBusy(true);
    const bool continueOnEsc = !m_workflow->state().humanInTheLoop;
    const bool ok = co_await m_workflow->runProduction(
        m_projectDir, m_generationSettings, _selectedVisualQaCli(), _selectedImageCli(),
        part1Only, /*respectHumanGate=*/true, continueOnEsc);
    _refreshShotTables();
    _refreshProductionTelemetry();
    if (ok)
    {
        _appendLog(tr("✓ All %1 shots ready! Click Preview %2 to inspect and save.")
                       .arg(part1Only ? tr("Part 1") : tr("story"),
                            part1Only ? tr("Part 1") : tr("Complete Video")));
    }
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this, part1Only]() {
        _onRunProduction(part1Only);
    });
}

void WidgetStoryStudio::_onRunPartProduction(int partNumber)
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    const int p = qBound(1, partNumber, 3);
    m_activeRunScope = (p == 1)
        ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only
        : (p == 2
               ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only
               : Storytelling::StoryProductionWorkflow::AssemblyScope::Part3Only);
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunPartProduction(p));
}

QCoro::Task<void> WidgetStoryStudio::_taskRunPartProduction(int partNumber)
{
    _setBusy(true);
    const bool continueOnEsc = !m_workflow->state().humanInTheLoop;
    const bool ok = co_await m_workflow->runPartProduction(
        partNumber, m_projectDir, m_generationSettings, _selectedVisualQaCli(), _selectedImageCli(),
        /*respectHumanGate=*/true, continueOnEsc);
    _refreshShotTables();
    _refreshProductionTelemetry();
    if (ok)
    {
        _appendLog(tr("✓ All Part %1 shots ready! Click 'Preview Part %1' or 'Preview Full'.").arg(partNumber));
    }
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this, partNumber]() {
        _onRunPartProduction(partNumber);
    });
}

void WidgetStoryStudio::_onRunPart2Production()
{
    _onRunPartProduction(2);
}

QCoro::Task<void> WidgetStoryStudio::_taskRunPart2Production()
{
    co_await _taskRunPartProduction(2);
}

void WidgetStoryStudio::_onPatchFailedShot()
{
    if (m_busy) return;
    const auto &st = m_workflow->state();
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < st.shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= st.shots.size())
    {
        QMessageBox::information(this, tr("Select Shot to Fix"),
            tr("Click the failed shot in the Filmstrip or Shot Table first."));
        return;
    }
    const auto &shot = st.shots[row];

    QDialog dlg(this);
    dlg.setWindowTitle(tr("🔧 Fix / Patch Failed Shot %1 (Leaves Other Shots Untouched)").arg(shot.shotId));
    dlg.resize(520, 260);
    auto *lay = new QVBoxLayout(&dlg);
    auto *info = new QLabel(
        tr("<b>Target segment:</b> %1 (%2 · %3)<br>"
           "Describe what went wrong in this shot (e.g. deformed shoe at tail, lighting drift vs previous shot, wrong angle). "
           "Only <b>%1</b> will be regenerated — all other approved shots stay untouched.")
            .arg(shot.shotId, shot.narrativeFunction, shot.generationMode), &dlg);
    info->setWordWrap(true);
    lay->addWidget(info);

    auto *editFix = new QPlainTextEdit(&dlg);
    editFix->setPlaceholderText(tr("Example: Keep warm sunlit Parisian limestone matching previous clip; keep exact royal blue slingback stiletto heel without warping…"));
    editFix->setPlainText(shot.humanNote);
    lay->addWidget(editFix, 1);

    auto *chkRebuildKf = new QCheckBox(tr("Also rebuild this shot's starting keyframe before regenerating clip"), &dlg);
    auto *chkAutoReasm = new QCheckBox(tr("Automatically re-assemble & preview the patched finished video afterward"), &dlg);
    chkAutoReasm->setChecked(true);
    lay->addWidget(chkRebuildKf);
    lay->addWidget(chkAutoReasm);

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    bb->button(QDialogButtonBox::Ok)->setText(tr("🔧 Patch Only %1").arg(shot.shotId));
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(bb);

    if (dlg.exec() != QDialog::Accepted) return;
    const QString fixText = editFix->toPlainText().trimmed();
    m_activeTask = std::make_unique<QCoro::Task<void>>(
        _taskPatchFailedShot(row, fixText, chkRebuildKf->isChecked(), chkAutoReasm->isChecked()));
}

QCoro::Task<void> WidgetStoryStudio::_taskPatchFailedShot(int shotIdx, QString fixInstruction,
                                                          bool rebuildStartFrame, bool autoReassemble)
{
    _setBusy(true);
    // Use the same staged replacement and review as the queue, limited to this clip.
    m_workflow->setClipHumanFeedback(shotIdx, "regenerate", fixInstruction, 0., rebuildStartFrame);
    const auto result = co_await m_workflow->applyAllClipFeedback(
        m_projectDir, m_generationSettings, _selectedVisualQaCli(), _selectedImageCli(),
        shotIdx, shotIdx + 1, _selectedPromptCli());
    for (const auto &error : result.errors) _appendLog(error);
    if (m_spinPart1SplitShot)
    {
        const QSignalBlocker blocker(m_spinPart1SplitShot);
        m_spinPart1SplitShot->setValue(m_workflow->state().teaserStopAfterShotIndex + 1);
    }
    _refreshShotTables();
    _refreshProductionTelemetry();
    if (result.ok && result.regeneratedCount == 1)
    {
        _refreshContinuityInspector(shotIdx);
        if (autoReassemble)
        {
            const auto scope = (m_pendingDeliveryPart == QLatin1String("part1"))
                ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only
                : (m_pendingDeliveryPart == QLatin1String("part2")
                       ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only
                       : m_pendingDeliveryPart == "part3" ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part3Only
                       : Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined);
            const QString outPath = Storytelling::Development::productionDir(m_projectDir, m_workflow->state())
                .absoluteFilePath(QStringLiteral("story_%1_patched_preview.mp4").arg(m_pendingDeliveryPart));
            const QString produced = co_await m_workflow->assembleVideoScope(m_projectDir, outPath, scope);
            if (!produced.isEmpty() && QFileInfo::exists(produced))
            {
                m_pendingAssembledPath = produced;
                _loadVideoIntoPlayer(
                    produced,
                    tr("🔧 PATCHED VIDEO PREVIEW (%1 fixed!) — click ▶ Play to verify, then click ✓ Confirm & Save Video!")
                        .arg(m_workflow->state().shots[shotIdx].shotId),
                    /*autoPlay=*/false);
            }
        }
    }
    _refreshProductionTelemetry();
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this]() {
        _onApplyAllClipFeedback();
    });
}

void WidgetStoryStudio::_onSelectAdjacentClip(int delta)
{
    const auto &st = m_workflow->state();
    if (st.shots.isEmpty())
    {
        return;
    }
    const int cur = (m_reviewShotRow >= 0 && m_reviewShotRow < st.shots.size()) ? m_reviewShotRow : 0;
    const int next = qBound(0, cur + delta, int(st.shots.size()) - 1);
    if (next == cur)
    {
        return;
    }
    m_reviewShotRow = next;
    if (m_tableProdShots)
    {
        const QSignalBlocker b(m_tableProdShots);
        m_tableProdShots->selectRow(next);
    }
    if (m_listShotFilmstrip)
    {
        const QSignalBlocker b(m_listShotFilmstrip);
        m_listShotFilmstrip->setCurrentRow(next);
    }
    _refreshContinuityInspector(next, /*autoPlay=*/true);
    _loadClipFeedbackEditor(next);
}

void WidgetStoryStudio::_onClipFeedbackKeep()
{
    if (m_busy) return;
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= m_workflow->state().shots.size()) return;
    const QString note = m_editClipFeedback ? m_editClipFeedback->text().trimmed() : QString{};
    m_workflow->setClipHumanFeedback(row, QStringLiteral("approve"), note);
    _refreshShotTables();
    _refreshProductionTelemetry();
    _loadClipFeedbackEditor(row);
    // Advance automatically to the next clip for rapid one-pass review
    if (row + 1 < m_workflow->state().shots.size())
    {
        _onSelectAdjacentClip(1);
    }
}

void WidgetStoryStudio::_onClipFeedbackQueueTrim()
{
    if (m_busy) return;
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= m_workflow->state().shots.size()) return;
    const QString note = m_editClipFeedback ? m_editClipFeedback->text().trimmed() : QString{};
    const double sec = m_spinClipTrimSec ? m_spinClipTrimSec->value() : 3.0;
    const bool rechain = m_chkClipRechainNext && m_chkClipRechainNext->isChecked();
    m_workflow->setClipHumanFeedback(row, QStringLiteral("trim"), note, sec, false, rechain);
    _refreshShotTables();
    _refreshProductionTelemetry();
    _loadClipFeedbackEditor(row);
}

void WidgetStoryStudio::_onClipFeedbackQueueFix()
{
    if (m_busy) return;
    _syncSelectedShotEditorsToState();
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= m_workflow->state().shots.size()) return;
    if (m_spinClipGenDur && m_comboClipReplacement->currentData().toInt() == 1)
    {
        auto &shot = m_workflow->state().shots[row];
        shot.generationDurationSec = qBound(3, m_spinClipGenDur->value(), 15);
        if (Storytelling::Direction::enabled(m_workflow->state()))
            shot.targetEditDurationSec = qMin(shot.targetEditDurationSec, double(shot.generationDurationSec));
        else if (shot.targetEditDurationSec < double(shot.generationDurationSec))
        {
            shot.targetEditDurationSec = double(shot.generationDurationSec);
        }
    }
    const QString note = m_editClipFeedback ? m_editClipFeedback->text().trimmed() : QString{};
    const bool rebuildKf = m_chkClipRebuildKf && m_chkClipRebuildKf->isChecked();
    const bool rechain = m_chkClipRechainNext && m_chkClipRechainNext->isChecked();
    m_workflow->setClipHumanFeedback(row, QStringLiteral("regenerate"), note, 0.0, rebuildKf, rechain,
                                     m_comboClipReplacement->currentData().toInt());
    _refreshShotTables();
    _refreshProductionTelemetry();
    _loadClipFeedbackEditor(row);
}

void WidgetStoryStudio::_onClipFeedbackClear()
{
    if (m_busy) return;
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= m_workflow->state().shots.size()) return;
    m_workflow->setClipHumanFeedback(row, QString{});
    _refreshShotTables();
    _refreshProductionTelemetry();
    _loadClipFeedbackEditor(row);
}

void WidgetStoryStudio::_onApproveAllUnreviewed()
{
    if (m_busy) return;
    m_workflow->approveAllUnreviewedShots();
    _refreshShotTables();
    _refreshProductionTelemetry();
    _loadClipFeedbackEditor(m_reviewShotRow);
}

void WidgetStoryStudio::_onApplyAllClipFeedback()
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskApplyAllClipFeedback());
}

QCoro::Task<void> WidgetStoryStudio::_taskApplyAllClipFeedback()
{
    m_stopRequested = false;
    _setBusy(true);
    const auto res = co_await m_workflow->applyAllClipFeedback(
        m_projectDir, m_generationSettings, _selectedVisualQaCli(), _selectedImageCli(), 0, -1, _selectedPromptCli());
    for (const auto &error : res.errors) _appendLog(error);
    if (m_spinPart1SplitShot)
    {
        const QSignalBlocker blocker(m_spinPart1SplitShot);
        m_spinPart1SplitShot->setValue(m_workflow->state().teaserStopAfterShotIndex + 1);
    }
    _refreshShotTables();
    _refreshProductionTelemetry();
    _loadClipFeedbackEditor(m_reviewShotRow);

    if (!m_stopRequested && (res.trimmedCount > 0 || res.regeneratedCount > 0))
    {
        const auto scope = (m_pendingDeliveryPart == QLatin1String("part1"))
            ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only
            : (m_pendingDeliveryPart == QLatin1String("part2")
                   ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only
                   : (m_pendingDeliveryPart == QLatin1String("part3")
                          ? Storytelling::StoryProductionWorkflow::AssemblyScope::Part3Only
                          : Storytelling::StoryProductionWorkflow::AssemblyScope::FullCombined));
        const QString outPath = Storytelling::Development::productionDir(m_projectDir, m_workflow->state())
                .absoluteFilePath(QStringLiteral("story_%1_feedback_preview.mp4").arg(m_pendingDeliveryPart));
        const QString produced = co_await m_workflow->assembleVideoScope(m_projectDir, outPath, scope);
        if (!produced.isEmpty() && QFileInfo::exists(produced))
        {
            m_pendingAssembledPath = produced;
            _loadVideoIntoPlayer(
                produced,
                (res.ok ? tr("Feedback applied (%1 trim · %2 fixed). Play the preview to review.")
                        : tr("Partial preview (%1 trim · %2 fixed). Some fixes failed. See Studio Log."))
                    .arg(res.trimmedCount).arg(res.regeneratedCount),
                /*autoPlay=*/false);
        }
    }
    if (!res.ok) _setProgressState(0, 1, tr("Some fixes remain queued. See Studio Log."), true);
    _refreshProductionTelemetry();
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this]() {
        _onApplyAllClipFeedback();
    });
}

void WidgetStoryStudio::_onHumanConfirmAndContinue()
{
    if (m_busy) return;
    auto &st = m_workflow->state();
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < st.shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= st.shots.size())
    {
        return;
    }
    if (!m_workflow->confirmShotByHuman(row))
    {
        QMessageBox::information(this, tr("No Clip Yet"),
            tr("Generate shot %1 first before confirming it.").arg(st.shots[row].shotId));
        return;
    }
    _refreshShotTables();
    _refreshProductionTelemetry();

    // If Dev HITL is active and there is another unconfirmed shot within the active Part 1 / Part 2 / Full scope,
    // immediately advance to generate the next clip!
    if (st.humanInTheLoop)
    {
        const int part1End = st.part1LastShotIndex();
        int startI = 0;
        int endI = int(st.shots.size());
        if (m_activeRunScope == Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only)
        {
            endI = qMin<int>(part1End + 1, st.shots.size());
        }
        else if (m_activeRunScope == Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only)
        {
            startI = qMin<int>(part1End + 1, st.shots.size());
        }
        bool hasNextPending = false;
        for (int i = startI; i < endI; ++i)
        {
            if (!st.shots[i].humanApproved)
            {
                hasNextPending = true;
                break;
            }
        }
        if (hasNextPending)
        {
            if (m_activeRunScope == Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only)
            {
                m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunPart2Production());
            }
            else
            {
                m_activeTask = std::make_unique<QCoro::Task<void>>(
                    _taskRunProduction(m_activeRunScope == Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only));
            }
        }
        else
        {
            _appendLog(tr("✓ Every shot in this part is Human-Confirmed! Ready to preview & save [Gate 4]."));
        }
    }
}

void WidgetStoryStudio::_onHumanRejectWithNote()
{
    if (m_busy) return;
    auto &st = m_workflow->state();
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < st.shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= st.shots.size())
    {
        return;
    }
    bool ok = false;
    const QString note = QInputDialog::getText(
        this,
        tr("Reject & Regenerate %1").arg(st.shots[row].shotId),
        tr("Describe what style, lighting, continuity, or product detail drifted\n"
           "(e.g. 'Keep warm golden lighting matching previous clip; show exact blue slingback heel clearly'):"),
        QLineEdit::Normal,
        st.shots[row].humanNote,
        &ok);
    if (!ok)
    {
        return;
    }
    m_workflow->requestShotRegenerationWithNote(row, note);
    _syncUiFromState();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunSingleShot(row, true));
}

void WidgetStoryStudio::_onTrimSelectedShot()
{
    if (m_busy) return;
    auto &st = m_workflow->state();
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < st.shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= st.shots.size()) return;
    bool ok = false;
    const double sec = QInputDialog::getDouble(
        this, tr("Trim Shot Tail & Confirm"),
        tr("Keep clean first N seconds of %1:").arg(st.shots[row].shotId),
        qBound(1.5, st.shots[row].targetEditDurationSec, 10.0), 1.0, 15.0, 1, &ok);
    if (!ok) return;
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskTrimShot(row, sec));
}

QCoro::Task<void> WidgetStoryStudio::_taskTrimShot(int shotIdx, double targetSec)
{
    _setBusy(true);
    const bool ok = co_await m_workflow->trimAndApproveShot(shotIdx, targetSec);
    if (ok)
    {
        _appendLog(tr("✓ Trimmed & human-confirmed %1 to %2s.")
                       .arg(m_workflow->state().shots[shotIdx].shotId)
                       .arg(QString::number(targetSec, 'f', 1)));
        _refreshContinuityInspector(shotIdx);
    }
    _refreshShotTables();
    _refreshProductionTelemetry();
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this]() {
        _onApplyAllClipFeedback();
    });
}

void WidgetStoryStudio::_onResetSelectedShot()
{
    if (m_busy) return;
    auto &st = m_workflow->state();
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < st.shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= st.shots.size()) return;
    auto &s = st.shots[row];
    s.state = s.startFrameApproved ? QStringLiteral("ASSETS_APPROVED") : QStringLiteral("PLANNED");
    s.humanApproved = false;
    s.attemptsUsed = 0;
    s.videoPath.clear();
    s.trimmedVideoPath.clear();
    s.previewWithOverlayPath.clear();
    s.lastFrameImagePath.clear();
    s.lastError.clear();
    st.saveToFile(m_manifestPath);
    _refreshShotTables();
    _refreshProductionTelemetry();
    _appendLog(tr("Reset %1 for regeneration.").arg(s.shotId));
}

void WidgetStoryStudio::_onPreviewUpgradeEffectOnShot()
{
    if (m_busy) return;
    const int row = (m_reviewShotRow >= 0 && m_reviewShotRow < m_workflow->state().shots.size())
        ? m_reviewShotRow
        : (m_tableProdShots ? m_tableProdShots->currentRow() : -1);
    if (row < 0 || row >= m_workflow->state().shots.size()) return;
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskPreviewUpgradeEffect(row));
}

QCoro::Task<void> WidgetStoryStudio::_taskPreviewUpgradeEffect(int shotIdx)
{
    _setBusy(true);
    const QString outPath = co_await m_workflow->previewShotWithUpgradeEffect(shotIdx, m_projectDir);
    if (!outPath.isEmpty() && QFileInfo::exists(outPath))
    {
        const auto &shot = m_workflow->state().shots[shotIdx];
        m_audioOutput->setMuted(false);
        m_btnMutePlayer->setText(tr("🔊"));
        _loadVideoIntoPlayer(
            outPath,
            tr("🎮 UPGRADE EFFECT PREVIEW — %1 (%2 · SFX: %3) — click ▶ Play to check card look, timing & sound!")
                .arg(shot.shotId,
                     m_workflow->state().upgradeOverlay.visualStyle,
                     m_workflow->state().upgradeOverlay.soundEffectId),
            /*autoPlay=*/false,
            shot.startFramePath);
    }
    _setBusy(false);
}

void WidgetStoryStudio::_onAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope scope)
{
    if (m_busy) return;
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskAssemblePreview(scope));
}

QCoro::Task<void> WidgetStoryStudio::_taskAssemblePreview(Storytelling::StoryProductionWorkflow::AssemblyScope scope)
{
    _setBusy(true);
    QString fileName = QStringLiteral("story_full_preview.mp4");
    QString partKey = QStringLiteral("full");
    QString partLabel = tr("Complete Story (Full Video)");
    if (scope == Storytelling::StoryProductionWorkflow::AssemblyScope::Part1Only)
    {
        fileName = QStringLiteral("story_part1_preview.mp4");
        partKey = QStringLiteral("part1");
        partLabel = tr("Part 1 (Begin / Cliffhanger)");
    }
    else if (scope == Storytelling::StoryProductionWorkflow::AssemblyScope::Part2Only)
    {
        fileName = QStringLiteral("story_part2_preview.mp4");
        partKey = QStringLiteral("part2");
        partLabel = tr("Part 2 (Continuation)");
    }
    else if (scope == Storytelling::StoryProductionWorkflow::AssemblyScope::Part3Only)
    {
        fileName = QStringLiteral("story_part3_preview.mp4");
        partKey = QStringLiteral("part3");
        partLabel = tr("Part 3 (Finale)");
    }
    const auto outPath = Storytelling::Development::productionDir(m_projectDir, m_workflow->state()).absoluteFilePath(fileName);
    const QString produced = co_await m_workflow->assembleVideoScope(m_projectDir, outPath, scope);
    if (!produced.isEmpty() && QFileInfo::exists(produced))
    {
        m_pendingAssembledPath = produced;
        m_pendingDeliveryPart = partKey;
        m_audioOutput->setMuted(false);
        m_btnMutePlayer->setText(tr("🔊"));
        _loadVideoIntoPlayer(
            produced,
            tr("🎬 GATE 4 PREVIEW (%1) — click ▶ Play to watch, then click ✓ Confirm & Save Video!").arg(partLabel),
            /*autoPlay=*/false);
        m_btnConfirmFinalSave->setText(tr("✓ Confirm & Save %1").arg(partLabel));
        _appendLog(tr("Assembled %1 preview (%2). Watch in player, patch any failed shot if needed, then click Confirm & Save.")
                       .arg(partLabel, QFileInfo(produced).fileName()));
    }
    _refreshProductionTelemetry();
    _setBusy(false);
    _promptImageCliQuotaRecoveryIfPending([this]() {
        _onApplyAllClipFeedback();
    });
}

void WidgetStoryStudio::_onConfirmAndSaveFinalVideo()
{
    if (m_busy || m_pendingAssembledPath.isEmpty() || !QFileInfo::exists(m_pendingAssembledPath))
    {
        return;
    }
    _syncStateFromBriefTab();
    _syncSelectedShotEditorsToState();
    const int part = Storytelling::Development::deliveryNumber(m_pendingDeliveryPart);
    const auto issues = Storytelling::Development::saveIssues(m_workflow->state(), part, m_pendingAssembledPath);
    if (!issues.isEmpty())
    {
        QMessageBox::warning(this, tr("Draft needs repair"),
            tr("Resolve missing or unapproved shots and rebuild this cut.\n%1").arg(issues.join(", ")));
        return;
    }
    m_workflow->state().humanConfirmedFinalVideo = true;
    m_workflow->state().saveToFile(m_manifestPath);
    emit assembledVideoReady(m_pendingAssembledPath, m_workflow->state(), m_pendingDeliveryPart);
    _appendLog(tr("✓ Confirmed & saved %1 video to Project Generations!").arg(m_pendingDeliveryPart));
}

void WidgetStoryStudio::_onColdAudienceReview()
{
    if (m_busy) return;
    if (!_selectedVisualQaCli() || !_selectedStoryJuryCli())
    {
        QMessageBox::information(this, tr("No AI CLI"), tr("Select models for Visual QA and Story Jury first."));
        return;
    }
    m_activeTask = std::make_unique<QCoro::Task<void>>(
        _taskColdAudienceReview(Storytelling::Development::deliveryNumber(m_pendingDeliveryPart)));
}

QCoro::Task<void> WidgetStoryStudio::_taskColdAudienceReview(int part)
{
    _setBusy(true);
    const auto review = co_await m_workflow->runColdAudienceReview(m_projectDir, _selectedVisualQaCli(), part, _selectedStoryJuryCli());
    _appendLog(review.summary);
    _syncUiFromState();
    _setBusy(false);
}
