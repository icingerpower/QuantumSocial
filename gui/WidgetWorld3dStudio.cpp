// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "WidgetWorld3dStudio.h"
#include "DialogStoryLab.h"

#include "AbstractCli.h"
#include "model/research/ResearchStore.h"
#include "model/storytemplates/VideoStoryTemplateStore.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/VideoGeneratorGrok.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/world3d/Abstract3dRenderer.h"
#include "model/world3d/World3dLearningJournal.h"

#include <QApplication>
#include <QAudioOutput>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QEvent>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMediaPlayer>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoWidget>

#include <algorithm>
#include <cmath>

namespace
{

const QString SETTINGS_GROUP = QStringLiteral("World3dStudio");

QString previewOpenedKey(const QString &path)
{
    const auto id = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex();
    return SETTINGS_GROUP + QStringLiteral("/openedPreviews/") + QString::fromLatin1(id);
}

QString watchButtonStyle(bool bright)
{
    return QStringLiteral("QPushButton { background: %1; color: #271803; font-weight: 700; "
                          "border: 1px solid #fde68a; border-radius: 5px; padding: 4px 12px; }"
                          "QPushButton:hover { background: #fef3c7; }")
        .arg(bright ? QStringLiteral("#fde68a") : QStringLiteral("#f59e0b"));
}

// Prevents accidental mouse-wheel value changes on QComboBox / QSpinBox /
// QDoubleSpinBox widgets when scrolling Tab 1's QScrollArea.
class NoWheelUnlessFocusedFilter final : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *obj, QEvent *event) override
    {
        if (event && event->type() == QEvent::Wheel)
        {
            if (auto *w = qobject_cast<QWidget *>(obj))
            {
                if (!w->hasFocus())
                {
                    event->ignore();
                    return true;
                }
            }
        }
        return QObject::eventFilter(obj, event);
    }
};

void setPixmapFit(QLabel *label, const QString &imagePath, const QString &emptyPlaceholder)
{
    if (!label)
    {
        return;
    }
    if (!imagePath.isEmpty() && QFileInfo::exists(imagePath))
    {
        QPixmap pm(imagePath);
        if (!pm.isNull())
        {
            label->setPixmap(pm.scaled(220, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            label->setToolTip(imagePath);
            return;
        }
    }
    label->setPixmap(QPixmap{});
    label->setText(emptyPlaceholder);
    label->setToolTip({});
}

// A seek rebuilds Qt's FFmpeg audio and video renderers. Only commit the final
// slider position, and keep the user's pause separate from a temporary drag.
class PreviewSlider final : public QSlider
{
public:
    PreviewSlider(QMediaPlayer *player, QWidget *parent)
        : QSlider(Qt::Horizontal, parent), m_player(player)
    {
        setRange(0, 0);
        setEnabled(false);
        setSingleStep(1000);
        setPageStep(5000);
        connect(player, &QMediaPlayer::seekableChanged, this, &QWidget::setEnabled);
        connect(player, &QMediaPlayer::sourceChanged, this, [this]() {
            m_resumeAfterDrag = false;
            m_resyncOnPlay = false;
        });
        connect(player, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
            const QSignalBlocker blocker(this);
            setRange(0, int(duration));
        });
        connect(player, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
            if (isSliderDown()) return;
            const QSignalBlocker blocker(this);
            setValue(int(position));
        });
        connect(this, &QSlider::sliderPressed, this, [this]() {
            m_resumeAfterDrag = m_player->isPlaying();
            if (m_resumeAfterDrag) m_player->pause();
        });
        connect(this, &QSlider::sliderReleased, this, [this]() {
            seekTo(sliderPosition());
            if (m_resumeAfterDrag) m_player->play();
            m_resumeAfterDrag = false;
        });
        connect(this, &QSlider::valueChanged, this, [this](int position) {
            // Keyboard, wheel and clicks on the track don't emit sliderReleased.
            if (!isSliderDown()) seekTo(position);
        });
    }

    void pausePlayback()
    {
        m_resumeAfterDrag = false;
        if (!m_player->isPlaying()) return;
        m_player->pause();
        m_resyncOnPlay = true;
    }

    void playPlayback()
    {
        // Restart both streams at the paused frame instead of reusing stale
        // audio buffers. Moving the slider while paused already did this.
        if (m_resyncOnPlay && m_player->playbackState() == QMediaPlayer::PausedState)
            seekTo(m_player->position());
        m_player->play();
    }

private:
    void seekTo(qint64 position)
    {
        if (!m_player->isSeekable()) return;
        m_player->setPosition(position);
        m_resyncOnPlay = false;
    }

    QMediaPlayer *m_player;
    bool m_resumeAfterDrag = false;
    bool m_resyncOnPlay = false;
};

QMediaPlayer *addPreviewPlayer(QDialog *dialog, QVBoxLayout *layout)
{
    auto *video = new QVideoWidget(dialog);
    video->setStyleSheet(QStringLiteral("background: black"));
    layout->addWidget(video, 1);

    auto *player = new QMediaPlayer(dialog);
    player->setAudioOutput(new QAudioOutput(dialog));
    player->setVideoOutput(video);
    auto *playback = new QHBoxLayout();
    auto *play = new QPushButton(QCoreApplication::translate("WidgetWorld3dStudio", "Play"), dialog);
    auto *pause = new QPushButton(QCoreApplication::translate("WidgetWorld3dStudio", "Pause"), dialog);
    auto *seek = new PreviewSlider(player, dialog);
    playback->addWidget(play);
    playback->addWidget(pause);
    playback->addWidget(seek, 1);
    layout->addLayout(playback);
    QObject::connect(play, &QPushButton::clicked, seek, &PreviewSlider::playPlayback);
    QObject::connect(pause, &QPushButton::clicked, seek, &PreviewSlider::pausePlayback);
    return player;
}

QCoro::Task<void> assembleOpeningPreview(QStringList clips, QString filename,
    std::shared_ptr<QTemporaryDir> directory, QPointer<QMediaPlayer> player,
    QPointer<QComboBox> choices, QPointer<QLabel> status)
{
    const auto result = co_await VideoClipProcessing::merge(clips, directory->filePath(filename), [player]() { return !player.isNull(); });
    if (!player || !choices || !status) co_return;
    choices->setEnabled(true);
    if (!result.error.isEmpty() || result.path.isEmpty())
    {
        status->setText(QObject::tr("Couldn't assemble this preview. %1").arg(result.error));
        co_return;
    }
    status->clear();
    player->setSource(QUrl::fromLocalFile(result.path));
    player->play();
}

} // namespace

WidgetWorld3dStudio::WidgetWorld3dStudio(const QList<AbstractCli *> &availableClis,
                                         TableGenerationSettings *generationSettings,
                                         ResearchStore *researchStore,
                                         const QString &workingDirPath,
                                         QWidget *parent,
                                         StoryTemplates::VideoStoryTemplateStore *storyTemplateStore)
    : QWidget(parent)
    , m_workingDirPath(workingDirPath)
    , m_clis(availableClis)
    , m_generationSettings(generationSettings)
    , m_researchStore(researchStore)
    , m_storyTemplateStore(storyTemplateStore)
    , m_workflow(new World3d::World3dProductionWorkflow(this))
{
    auto *rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(6, 6, 6, 6);
    rootLay->setSpacing(6);

    // Header bar
    auto *hdr = new QHBoxLayout();
    m_labelStage = new QLabel(tr("3D World Studio — Ready"), this);
    m_labelStage->setStyleSheet(QStringLiteral("font-weight: 700; font-size: 13px;"));
    hdr->addWidget(m_labelStage, 1);

    m_labelRendererStatus = new QLabel(this);
    QString rendErr;
    if (World3d::Abstract3dRenderer::activeRenderer()->isAvailable(&rendErr))
    {
        m_labelRendererStatus->setText(World3d::Abstract3dRenderer::activeRenderer()->name());
        m_labelRendererStatus->setToolTip(tr("The first render downloads and caches character models, lighting and Three.js."));
        m_labelRendererStatus->setStyleSheet(QStringLiteral("color: #15803d; font-weight: 600;"));
    }
    else
    {
        m_labelRendererStatus->setText(tr("World3D setup required"));
        m_labelRendererStatus->setStyleSheet(QStringLiteral("color: #b45309; font-weight: 600;"));
        m_labelRendererStatus->setToolTip(rendErr);
    }
    hdr->addWidget(m_labelRendererStatus);

    m_btnWriteStoryOnly = new QPushButton(tr("Write Story (Text)"), this);
    m_btnWriteStoryOnly->setObjectName(QStringLiteral("buttonWorld3dWriteStoryOnly"));
    m_btnWriteStoryOnly->setToolTip(tr(
        "Step 1–2 only: write and refine the new original story text (no 3D or video rendering yet) "
        "so you can validate the story first before rendering 3D."));
    hdr->addWidget(m_btnWriteStoryOnly);
    connect(m_btnWriteStoryOnly, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onRunStep1To2);

    m_btnStoryLab = new QPushButton(tr("Story Lab…"), this);
    m_btnStoryLab->setObjectName(QStringLiteral("buttonWorld3dStoryLab"));
    m_btnStoryLab->setToolTip(tr("Compare scripts and reader feedback without rendering any video."));
    hdr->addWidget(m_btnStoryLab);
    connect(m_btnStoryLab, &QPushButton::clicked, this, &WidgetWorld3dStudio::_openStoryLab);

    m_btnPreviewFinished = new QPushButton(tr("Preview finished…"), this);
    m_btnPreviewFinished->setObjectName(QStringLiteral("buttonWorld3dPreviewFinished"));
    m_btnPreviewFinished->setEnabled(false);
    m_btnPreviewFinished->setToolTip(tr("Watch finished parts and compare alternate openings."));
    m_finishedPulse = new QTimer(m_btnPreviewFinished);
    m_finishedPulse->setInterval(850);
    connect(m_finishedPulse, &QTimer::timeout, this, [this]() {
        if (m_btnPreviewFinished->isVisible())
            m_btnPreviewFinished->setStyleSheet(watchButtonStyle(m_btnPreviewFinished->styleSheet() != watchButtonStyle(true)));
    });
    hdr->addWidget(m_btnPreviewFinished);
    connect(m_btnPreviewFinished, &QPushButton::clicked, this, &WidgetWorld3dStudio::_openFinishedPreview);

    m_btnRunAll = new QPushButton(tr("▶ Run / Resume Part 1/1"), this);
    m_btnRunAll->setObjectName(QStringLiteral("buttonWorld3dRunAll"));
    m_btnRunAll->setStyleSheet(QStringLiteral(
        "QPushButton { background: #0f766e; color: white; font-weight: 700; padding: 5px 12px; border-radius: 5px; }"));
    m_btnRunAll->setToolTip(tr("Plan the full story, then render and generate only the next unfinished part. "
                               "Later parts require a separate click."));
    hdr->addWidget(m_btnRunAll);

    m_btnStop = new QPushButton(tr("■ Stop"), this);
    m_btnStop->setObjectName(QStringLiteral("buttonWorld3dStop"));
    m_btnStop->setEnabled(false);
    hdr->addWidget(m_btnStop);
    rootLay->addLayout(hdr);

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 9);
    m_progressBar->setValue(0);
    m_progressBar->setFormat(tr("Idle"));
    rootLay->addWidget(m_progressBar);

    auto *mainSplit = new QSplitter(Qt::Vertical, this);
    m_tabs = new QTabWidget(mainSplit);
    m_tabs->setObjectName(QStringLiteral("tabWidgetWorld3dStudio"));
    m_tabs->addTab(_buildSetupTab(), tr("1. Setup & Inputs"));
    m_tabs->addTab(_buildScriptScenesTab(), tr("2. Script & Scenes"));
    m_tabs->addTab(_buildSnapshotsTab(), tr("3. 3D World & Snapshots"));
    m_tabs->addTab(_buildFilmstripTab(), tr("4. Filmstrip, QA & Save"));
    m_publishingTab = new QStackedWidget(m_tabs);
    m_publishingTab->setObjectName(QStringLiteral("world3dPublishingTab"));
    m_tabs->addTab(m_publishingTab, tr("5. Publishing"));
    connect(m_tabs, &QTabWidget::currentChanged, this, [this]() {
        if (m_tabs->currentWidget() == m_publishingTab)
            emit publishingTabOpened();
    });
    mainSplit->addWidget(m_tabs);

    m_logConsole = new QPlainTextEdit(mainSplit);
    m_logConsole->setObjectName(QStringLiteral("plainTextWorld3dLog"));
    m_logConsole->setReadOnly(true);
    m_logConsole->setMaximumBlockCount(400);
    m_logConsole->setPlaceholderText(tr("3D World workflow progress logs appear here…"));
    mainSplit->addWidget(m_logConsole);
    mainSplit->setStretchFactor(0, 5);
    mainSplit->setStretchFactor(1, 1);
    rootLay->addWidget(mainSplit, 1);

    connect(m_btnRunAll, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onRunFullPipeline);
    connect(m_btnStop, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onStopClicked);

    connect(m_workflow, &World3d::World3dProductionWorkflow::logMessage,
            this, &WidgetWorld3dStudio::_appendLog);
    connect(m_workflow, &World3d::World3dProductionWorkflow::stageProgress,
            this, [this](int cur, int total, const QString &label) {
        m_progressBar->setRange(0, qMax(1, total));
        m_progressBar->setValue(cur);
        m_progressBar->setFormat(label);
        m_labelStage->setText(label);
    });
    connect(m_workflow, &World3d::World3dProductionWorkflow::stateChanged, this, [this]() {
        _syncUiFromState();
        const auto &st = m_workflow->state();
        if (!st.title.trimmed().isEmpty() || !st.hookText.trimmed().isEmpty())
        {
            emit metadataChanged(st.title, st.hookText);
        }
    });
    connect(m_workflow, &World3d::World3dProductionWorkflow::sceneUpdated, this, [this](int idx) {
        _refreshCharactersAndScenesTables();
        _refreshFilmstrip();
        _refreshSnapshotsInspector(idx);
        _refreshLearningJournalView();
    });

    _populateCliCombos();
    _populateStoryTemplates();
    if (m_storyTemplateStore)
    {
        connect(m_storyTemplateStore, &StoryTemplates::VideoStoryTemplateStore::templatesChanged,
                this, &WidgetWorld3dStudio::_populateStoryTemplates);
    }
    _populateVideoGeneratorCheckboxes();
    _populatePradizeProducts();
    _updatePsychologyTooltips();
    _updateProportionBadge();
    _updateThreeDOnlyState();
    _refreshLearningJournalView();
}

WidgetWorld3dStudio::~WidgetWorld3dStudio()
{
    m_workflow->cancel();
    stopPlayback();
}

QString WidgetWorld3dStudio::pickDefaultCliName(const QList<AbstractCli *> &clis,
                                                const QString &roleKey,
                                                const QString &savedName)
{
    auto findExact = [&](const QString &name) -> QString {
        if (name.trimmed().isEmpty()) return {};
        for (AbstractCli *c : clis)
        {
            if (c && c->getName().compare(name.trimmed(), Qt::CaseInsensitive) == 0)
            {
                return c->getName();
            }
        }
        return {};
    };

    if (const QString saved = findExact(savedName); !saved.isEmpty())
    {
        return saved;
    }

    auto findTokens = [&](const QStringList &requiredTokens, bool needImage = false) -> QString {
        for (AbstractCli *c : clis)
        {
            if (!c) continue;
            if (needImage && !c->canGenImages()) continue;
            const QString low = c->getName().toLower();
            bool allOk = true;
            for (const QString &tok : requiredTokens)
            {
                if (!low.contains(tok))
                {
                    allOk = false;
                    break;
                }
            }
            if (allOk)
            {
                return c->getName();
            }
        }
        return {};
    };

    if (roleKey == QLatin1String("script") || roleKey == QLatin1String("threeD"))
    {
        // Default: Astra High (e.g. "Codex - GPT-6.3-Astra (High)")
        if (const QString m = findTokens({QStringLiteral("astra"), QStringLiteral("high")}); !m.isEmpty()) return m;
        if (const QString m = findTokens({QStringLiteral("astra")}); !m.isEmpty()) return m;
        if (const QString m = findTokens({QStringLiteral("codex")}); !m.isEmpty()) return m;
    }
    else if (roleKey == QLatin1String("scenes"))
    {
        // Default: Gemini Neon XHigh (e.g. "Antigravity - Gemini Neon (XHigh)")
        if (const QString m = findTokens({QStringLiteral("neon"), QStringLiteral("xhigh")}); !m.isEmpty()) return m;
        if (const QString m = findTokens({QStringLiteral("gemini"), QStringLiteral("neon")}); !m.isEmpty()) return m;
        if (const QString m = findTokens({QStringLiteral("antigravity")}); !m.isEmpty()) return m;
    }
    else if (roleKey == QLatin1String("review") || roleKey == QLatin1String("qa"))
    {
        if (const QString m = findTokens({QStringLiteral("claude")}); !m.isEmpty()) return m;
        if (const QString m = findTokens({QStringLiteral("neon"), QStringLiteral("high")}); !m.isEmpty()) return m;
        if (const QString m = findTokens({QStringLiteral("gemini")}); !m.isEmpty()) return m;
    }
    else if (roleKey == QLatin1String("image"))
    {
        if (const QString m = findTokens({QStringLiteral("antigravity")}, true); !m.isEmpty()) return m;
        if (const QString m = findTokens({}, true); !m.isEmpty()) return m;
    }
    else if (roleKey == QLatin1String("policyFallback"))
    {
        // Default: Grok (base "Grok" first, then any "Grok - ...")
        if (const QString m = findExact(QStringLiteral("Grok")); !m.isEmpty()) return m;
        if (const QString m = findTokens({QStringLiteral("grok")}); !m.isEmpty()) return m;
        return {};
    }

    return clis.isEmpty() || !clis.first() ? QString{} : clis.first()->getName();
}

QWidget *WidgetWorld3dStudio::_buildSetupTab()
{
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto *body = new QWidget(scroll);
    auto *lay = new QVBoxLayout(body);
    lay->setSpacing(10);

    m_labelSetupReadOnlyBanner = new QLabel(body);
    m_labelSetupReadOnlyBanner->setObjectName(QStringLiteral("labelWorld3dSetupReadOnlyBanner"));
    m_labelSetupReadOnlyBanner->setWordWrap(true);
    m_labelSetupReadOnlyBanner->setStyleSheet(QStringLiteral(
        "background: #fef3c7; color: #92400e; border: 1px solid #f59e0b; border-radius: 5px; "
        "padding: 6px 10px; font-weight: 600;"));
    m_labelSetupReadOnlyBanner->setVisible(false);
    lay->addWidget(m_labelSetupReadOnlyBanner);

    // 1. Story Core & Psychology (PDF)
    auto *storyBox = new QGroupBox(tr("Story Core & Storytelling Psychology"), body);
    auto *storyForm = new QFormLayout(storyBox);

    m_comboStoryTemplate = new QComboBox(storyBox);
    m_comboStoryTemplate->setObjectName(QStringLiteral("comboWorld3dStoryTemplate"));
    m_comboStoryTemplate->setToolTip(tr(
        "Optional: reuse the emotional arc, pacing, shot mix, and target length from a saved "
        "Video Story Template (including subtitle-only DNA). Writes a brand-new original story "
        "first without copying source dialogue, then renders 3D part-by-part for validation."));
    connect(m_comboStoryTemplate, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &WidgetWorld3dStudio::_onStoryTemplateSelected);
    storyForm->addRow(tr("Story DNA template:"), m_comboStoryTemplate);

    m_labelStoryTemplateSummary = new QLabel(storyBox);
    m_labelStoryTemplateSummary->setWordWrap(true);
    m_labelStoryTemplateSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_labelStoryTemplateSummary->setStyleSheet(QStringLiteral("color: #0f766e; font-size: 11px;"));
    m_labelStoryTemplateSummary->setVisible(false);
    storyForm->addRow(QString{}, m_labelStoryTemplateSummary);

    m_editIdea = new QPlainTextEdit(storyBox);
    m_editIdea->setObjectName(QStringLiteral("plainTextWorld3dIdea"));
    m_editIdea->setFixedHeight(78);
    m_editIdea->setPlaceholderText(tr("Mandatory: enter your story idea (e.g. an underestimated designer reveals her secret creation at a gala)…"));
    storyForm->addRow(tr("Idea (*mandatory):"), m_editIdea);

    m_editOpeningIdea = new QPlainTextEdit(storyBox);
    m_editOpeningIdea->setObjectName(QStringLiteral("plainTextWorld3dOpeningIdea"));
    m_editOpeningIdea->setMinimumHeight(155);
    m_editOpeningIdea->setPlainText(m_workflow->state().config.openingIdea);
    m_editOpeningIdea->setToolTip(tr("Used with your idea for the opening, the full story and each alternate beginning."));
    storyForm->addRow(tr("Story direction"), m_editOpeningIdea);
    connect(m_editOpeningIdea, &QPlainTextEdit::textChanged, this, [this]() {
        if (!m_updatingUi)
        {
            m_workflow->mutableState().config.openingIdea = m_editOpeningIdea->toPlainText();
            m_workflow->saveManifest();
        }
    });

    m_comboSocialNeed = new QComboBox(storyBox);
    m_comboSocialNeed->setObjectName(QStringLiteral("comboWorld3dSocialNeed"));
    for (const auto &need : World3d::socialNeeds())
    {
        const int idx = m_comboSocialNeed->count();
        m_comboSocialNeed->addItem(need.label, need.id);
        m_comboSocialNeed->setItemData(idx, need.toolTip, Qt::ToolTipRole);
    }
    storyForm->addRow(tr("Main social need:"), m_comboSocialNeed);

    m_labelSocialNeedHint = new QLabel(storyBox);
    m_labelSocialNeedHint->setWordWrap(true);
    m_labelSocialNeedHint->setStyleSheet(QStringLiteral("color: #475569; font-size: 11px;"));
    storyForm->addRow(QString{}, m_labelSocialNeedHint);

    m_comboMechanism = new QComboBox(storyBox);
    m_comboMechanism->setObjectName(QStringLiteral("comboWorld3dMechanism"));
    for (const auto &mech : World3d::narrativeMechanisms())
    {
        const int idx = m_comboMechanism->count();
        m_comboMechanism->addItem(mech.label, mech.id);
        m_comboMechanism->setItemData(idx, mech.toolTip, Qt::ToolTipRole);
    }
    storyForm->addRow(tr("Narrative mechanism:"), m_comboMechanism);

    m_labelMechanismHint = new QLabel(storyBox);
    m_labelMechanismHint->setWordWrap(true);
    m_labelMechanismHint->setStyleSheet(QStringLiteral("color: #475569; font-size: 11px;"));
    storyForm->addRow(QString{}, m_labelMechanismHint);

    m_spinTargetMinutes = new QDoubleSpinBox(storyBox);
    m_spinTargetMinutes->setObjectName(QStringLiteral("spinWorld3dTargetMinutes"));
    m_spinTargetMinutes->setRange(5.0, 180.0);
    m_spinTargetMinutes->setSingleStep(0.5);
    m_spinTargetMinutes->setDecimals(1);
    m_spinTargetMinutes->setValue(5.0);
    m_spinTargetMinutes->setSuffix(tr(" min (min 5.0 min)"));
    storyForm->addRow(tr("Target duration:"), m_spinTargetMinutes);
    connect(m_spinTargetMinutes, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double mins) {
        if (m_updatingUi) return;
        const auto &cfg = m_workflow->state().config;
        if (!cfg.hasStoryTemplate()) return;
        const int sec = qMax(15, int(std::lround(mins * 60.0)));
        const bool matches = (cfg.sourceTemplateDurationSec >= 15 && std::abs(sec - cfg.sourceTemplateDurationSec) <= 1);
        const int displaySec = matches ? cfg.sourceTemplateDurationSec : sec;
        const QSignalBlocker b(m_spinTargetMinutes);
        m_spinTargetMinutes->setSuffix(matches
            ? tr(" min (%1s — matches subtitles)").arg(displaySec)
            : tr(" min (%1s)").arg(displaySec));
    });

    auto *partsBeginsRow = new QWidget(storyBox);
    auto *pbLay = new QHBoxLayout(partsBeginsRow);
    pbLay->setContentsMargins(0, 0, 0, 0);
    pbLay->setSpacing(10);

    m_spinTotalParts = new QSpinBox(partsBeginsRow);
    m_spinTotalParts->setObjectName(QStringLiteral("spinWorld3dTotalParts"));
    m_spinTotalParts->setRange(1, 60);
    m_spinTotalParts->setValue(1);
    m_spinTotalParts->setToolTip(tr(
        "Split long videos across sequential parts (e.g. 9 min with 3 parts). "
        "Part 1 is generated first so you can publish it and only generate Parts 2+ if viewers ask for the next part."));

    m_spinNumberOfBegins = new QSpinBox(partsBeginsRow);
    m_spinNumberOfBegins->setObjectName(QStringLiteral("spinWorld3dNumberOfBegins"));
    m_spinNumberOfBegins->setRange(1, 12);
    m_spinNumberOfBegins->setValue(1);
    m_spinNumberOfBegins->setToolTip(tr(
        "Number of alternate opening versions to generate (>1 enables Min sec begin). "
        "Combine with Flash-forward intense scene begins + Versions/intense scene to test multiple cuts of intense later scenes as opening previews."));

    m_spinMinSecBegin = new QSpinBox(partsBeginsRow);
    m_spinMinSecBegin->setObjectName(QStringLiteral("spinWorld3dMinSecBegin"));
    m_spinMinSecBegin->setRange(3, 60);
    m_spinMinSecBegin->setValue(10);
    m_spinMinSecBegin->setSuffix(tr(" s"));
    m_spinMinSecBegin->setEnabled(false);
    m_spinMinSecBegin->setToolTip(tr(
        "Minimum opening duration in seconds (enabled when Number of begins > 1). "
        "Complete small scenes are accumulated until strictly > this duration (never cut mid-scene)."));

    pbLay->addWidget(new QLabel(tr("Total parts:"), partsBeginsRow));
    pbLay->addWidget(m_spinTotalParts);
    pbLay->addWidget(new QLabel(tr("Initial openings:"), partsBeginsRow));
    pbLay->addWidget(m_spinNumberOfBegins);
    pbLay->addWidget(new QLabel(tr("Min sec begin:"), partsBeginsRow));
    pbLay->addWidget(m_spinMinSecBegin);
    pbLay->addStretch(1);
    storyForm->addRow(tr("Parts & Alternate Begins:"), partsBeginsRow);

    auto *ffRow = new QWidget(storyBox);
    auto *ffLay = new QHBoxLayout(ffRow);
    ffLay->setContentsMargins(0, 0, 0, 0);
    ffLay->setSpacing(10);

    m_chkFlashForwardBegins = new QCheckBox(tr("Flash-forward intense scene begins"), ffRow);
    m_chkFlashForwardBegins->setObjectName(QStringLiteral("checkWorld3dFlashForwardBegins"));
    m_chkFlashForwardBegins->setToolTip(tr(
        "When enabled, Begin 2+ lift intense later scenes to play FIRST as spoiler-free previews, then start from the true chronological beginning and replay those scenes later."));

    m_spinIntenseVersions = new QSpinBox(ffRow);
    m_spinIntenseVersions->setObjectName(QStringLiteral("spinWorld3dIntenseSceneVersions"));
    m_spinIntenseVersions->setRange(1, 4);
    m_spinIntenseVersions->setValue(1);
    m_spinIntenseVersions->setEnabled(false);
    m_spinIntenseVersions->setToolTip(tr(
        "How many alternate versions to generate for EACH picked intense scene (e.g. 2 intense scenes × 2 versions = 4 flash-forward preview begins)."));

    ffLay->addWidget(m_chkFlashForwardBegins);
    ffLay->addWidget(new QLabel(tr("Versions / intense scene:"), ffRow));
    ffLay->addWidget(m_spinIntenseVersions);
    ffLay->addStretch(1);
    storyForm->addRow(tr("Flash-Forward Previews:"), ffRow);

    connect(m_chkFlashForwardBegins, &QCheckBox::toggled,
            this, &WidgetWorld3dStudio::_updateBeginAndPartControls);

    connect(m_spinNumberOfBegins, qOverload<int>(&QSpinBox::valueChanged),
            this, &WidgetWorld3dStudio::_updateBeginAndPartControls);
    connect(m_spinTotalParts, qOverload<int>(&QSpinBox::valueChanged), this, [this](int newParts) {
        if (!m_updatingUi && m_storyTemplateStore && m_workflow->state().config.hasStoryTemplate())
        {
            StoryTemplates::VideoStoryTemplate tpl;
            if (m_storyTemplateStore->loadTemplate(m_workflow->state().config.sourceStoryTemplateId, &tpl))
            {
                m_workflow->mutableState().config.totalParts = newParts;
                m_workflow->mutableState().config.storyTemplateDnaBrief = tpl.buildWorld3dStoryDnaBrief(newParts);
                m_workflow->saveManifest();
            }
        }
        _updateBeginAndPartControls();
    });

    lay->addWidget(storyBox);

    // 2. Clip Type Proportions
    const auto &config = m_workflow->state().config;
    auto *propBox = new QGroupBox(tr("Clip Type Proportions (must sum to 100%)"), body);
    auto *propGrid = new QGridLayout(propBox);

    auto makePctSpin = [&](const QString &objName, int defVal, const QString &tip) {
        auto *sp = new QSpinBox(propBox);
        sp->setObjectName(objName);
        sp->setRange(0, 100);
        sp->setValue(defVal);
        sp->setSuffix(QStringLiteral("%"));
        sp->setToolTip(tip);
        connect(sp, qOverload<int>(&QSpinBox::valueChanged), this, &WidgetWorld3dStudio::_updateProportionBadge);
        return sp;
    };

    m_spinDialoguePct = makePctSpin(
        QStringLiteral("spinWorld3dDialoguePct"), config.dialoguePct,
        tr("2-5 sec clip: Advance conflict; alternate speaker and listener."));
    m_spinSilentEmotionPct = makePctSpin(
        QStringLiteral("spinWorld3dSilentEmotionPct"), config.silentEmotionPct,
        tr("1-3 sec clip: Reveal an emotional change without words."));
    m_spinEnvProductPct = makePctSpin(
        QStringLiteral("spinWorld3dEnvProductPct"), config.environmentDetailPct,
        tr("1-3 sec clip: Establish place, shoes and context."));
    m_spinOtherActionPct = makePctSpin(
        QStringLiteral("spinWorld3dOtherActionPct"), config.otherActionPct,
        tr("1-3 sec clip: Show a decision or meaningful movement."));

    propGrid->addWidget(new QLabel(tr("Spoken dialogue / narration (2-5s):"), propBox), 0, 0);
    propGrid->addWidget(m_spinDialoguePct, 0, 1);
    propGrid->addWidget(new QLabel(tr("Silent emotional reaction (1-3s):"), propBox), 0, 2);
    propGrid->addWidget(m_spinSilentEmotionPct, 0, 3);
    propGrid->addWidget(new QLabel(tr("Environment / product detail (1-3s):"), propBox), 1, 0);
    propGrid->addWidget(m_spinEnvProductPct, 1, 1);
    propGrid->addWidget(new QLabel(tr("Other silent action (1-3s):"), propBox), 1, 2);
    propGrid->addWidget(m_spinOtherActionPct, 1, 3);

    m_labelProportionSum = new QLabel(propBox);
    propGrid->addWidget(m_labelProportionSum, 2, 0, 1, 4);
    lay->addWidget(propBox);

    // 3. Visual Style, 3D-Only & Pradize Fashion Upgrade
    auto *styleBox = new QGroupBox(tr("Visual Style, 3D Mode & Fashion Upgrade"), body);
    auto *styleForm = new QFormLayout(styleBox);

    m_comboStyle = new QComboBox(styleBox);
    m_comboStyle->setObjectName(QStringLiteral("comboWorld3dStyle"));
    for (const auto &st : World3d::styles())
    {
        const int idx = m_comboStyle->count();
        m_comboStyle->addItem(st.label, st.id);
        m_comboStyle->setItemData(idx, st.toolTip, Qt::ToolTipRole);
    }
    styleForm->addRow(tr("Style (Step 6 3D + Step 7 Video):"), m_comboStyle);

    m_labelStyleHint = new QLabel(styleBox);
    m_labelStyleHint->setWordWrap(true);
    m_labelStyleHint->setStyleSheet(QStringLiteral("color: #475569; font-size: 11px;"));
    styleForm->addRow(QString{}, m_labelStyleHint);

    m_chkThreeDOnly = new QCheckBox(tr("3D generation only (skip Step 7 realistic/styled image & video regeneration)"), styleBox);
    m_chkThreeDOnly->setObjectName(QStringLiteral("checkWorld3dOnly"));
    styleForm->addRow(m_chkThreeDOnly);
    m_chkReviewStage = new QCheckBox(tr("Review sets, wardrobe and props before animation"), styleBox);
    m_chkReviewStage->setObjectName(QStringLiteral("checkWorld3dReviewStage"));
    m_chkReviewStage->setChecked(true);
    m_chkReviewStage->setToolTip(tr("Render sample images and ask the QA CLI to check them in groups of six. "
                                   "Approval starts the 3D animation only."));
    styleForm->addRow(m_chkReviewStage);
    connect(m_chkReviewStage, &QCheckBox::toggled, this, [this](bool checked) {
        if (!m_updatingUi)
        {
            m_workflow->mutableState().config.reviewStage = checked;
            m_workflow->saveManifest();
        }
    });
    m_chkHumanValidate = new QCheckBox(tr("Human validate 3D first"), styleBox);
    m_chkHumanValidate->setObjectName(QStringLiteral("checkWorld3dHumanValidate"));
    m_chkHumanValidate->setChecked(m_workflow->state().config.humanValidate3dFirst);
    m_chkHumanValidate->setToolTip(tr("Pause before generating realistic video. "
                                      "In Filmstrip, approve the selected part or all parts together."));
    styleForm->addRow(m_chkHumanValidate);
    connect(m_chkHumanValidate, &QCheckBox::toggled, this, [this](bool checked) {
        if (!m_updatingUi)
        {
            m_workflow->mutableState().config.humanValidate3dFirst = checked;
            m_workflow->saveManifest();
            _update3dReviewMode();
        }
    });

    m_chkUseNativeFlowAudio = new QCheckBox(
        tr("Use native dialogue (Google Flow first, Grok on prompt refusal)"),
        styleBox);
    m_chkUseNativeFlowAudio->setObjectName(QStringLiteral("checkWorld3dNativeFlowAudio"));
    m_chkUseNativeFlowAudio->setChecked(m_workflow->state().config.useNativeFlowAudio);
    m_chkUseNativeFlowAudio->setToolTip(tr(
        "3D previews use synthetic voices. Final dialogue starts with Google Flow. "
        "If Grok is selected for policy fallback, repeated prompt refusals trigger one Grok take "
        "with its own voice for this scene. The next scene starts with Flow. "
        "Quota, service and missing speech errors pause the run. Silent shots can use other generators."));
    styleForm->addRow(m_chkUseNativeFlowAudio);

    m_chkAddSubtitles = new QCheckBox(tr("Add subtitles (burn timed spoken dialogue captions onto clips)"), styleBox);
    m_chkAddSubtitles->setObjectName(QStringLiteral("checkWorld3dAddSubtitles"));
    m_chkAddSubtitles->setChecked(true);
    styleForm->addRow(m_chkAddSubtitles);

    m_chkFashionUpgrade = new QCheckBox(tr("Add Fashion Upgrade scenes when main woman changes clothes (highlights pradize.com)"), styleBox);
    m_chkFashionUpgrade->setObjectName(QStringLiteral("checkWorld3dFashionUpgrade"));
    styleForm->addRow(m_chkFashionUpgrade);

    m_chkShowPradizePrice = new QCheckBox(tr("Show product price on pradize.com upgrade card"), styleBox);
    m_chkShowPradizePrice->setObjectName(QStringLiteral("checkWorld3dShowPrice"));
    styleForm->addRow(m_chkShowPradizePrice);

    m_listPradizeProducts = new QListWidget(styleBox);
    m_listPradizeProducts->setObjectName(QStringLiteral("listWorld3dPradizeProducts"));
    m_listPradizeProducts->setMaximumHeight(96);
    styleForm->addRow(tr("Pradize catalog products:"), m_listPradizeProducts);
    lay->addWidget(styleBox);

    // 4. CLIs & Video Generators
    auto *cliBox = new QGroupBox(tr("AI CLIs & Video Clip Generators"), body);
    auto *cliForm = new QFormLayout(cliBox);

    m_comboScriptCli = new QComboBox(cliBox);
    m_comboScriptCli->setObjectName(QStringLiteral("comboWorld3dScriptCli"));
    m_comboSceneCli = new QComboBox(cliBox);
    m_comboSceneCli->setObjectName(QStringLiteral("comboWorld3dSceneCli"));
    m_comboReviewCli = new QComboBox(cliBox);
    m_comboReviewCli->setObjectName(QStringLiteral("comboWorld3dReviewCli"));
    m_comboThreeDCli = new QComboBox(cliBox);
    m_comboThreeDCli->setObjectName(QStringLiteral("comboWorld3dThreeDCli"));
    m_comboImageCli = new QComboBox(cliBox);
    m_comboImageCli->setObjectName(QStringLiteral("comboWorld3dImageCli"));
    m_comboQaCli = new QComboBox(cliBox);
    m_comboQaCli->setObjectName(QStringLiteral("comboWorld3dQaCli"));
    m_comboPolicyFallbackCli = new QComboBox(cliBox);
    m_comboPolicyFallbackCli->setObjectName(QStringLiteral("comboWorld3dPolicyFallbackCli"));
    m_comboPolicyFallbackCli->setToolTip(tr(
        "More permissive CLI (default: Grok) used ONLY as an extra fallback retry for policy-blocked "
        "image or video generation after primary attempts fail, before giving up. Conserves tight limits."));

    cliForm->addRow(tr("CLI for first Script (default Astra High):"), m_comboScriptCli);
    cliForm->addRow(tr("CLI for Scene Breakdown (default Gemini Neon XHigh):"), m_comboSceneCli);
    cliForm->addRow(tr("CLI for Review / Improve:"), m_comboReviewCli);
    cliForm->addRow(tr("CLI for 3D Generation:"), m_comboThreeDCli);
    cliForm->addRow(tr("CLI for Image Regeneration (Step 7):"), m_comboImageCli);
    cliForm->addRow(tr("CLI for QA Frame Check (Step 9):"), m_comboQaCli);
    cliForm->addRow(tr("Fallback CLI for policy/block retry (default Grok):"), m_comboPolicyFallbackCli);

    m_videoGeneratorsContainer = new QWidget(cliBox);
    auto *vgLay = new QHBoxLayout(m_videoGeneratorsContainer);
    vgLay->setContentsMargins(0, 0, 0, 0);
    vgLay->setSpacing(12);
    cliForm->addRow(tr("Video clip generators (check multiple to alternate & maximize credits; voice stays locked):"),
                    m_videoGeneratorsContainer);

    m_comboFaceExprGenerator = new QComboBox(cliBox);
    m_comboFaceExprGenerator->setObjectName(QStringLiteral("comboWorld3dFaceExprGenerator"));
    m_comboFaceExprGenerator->setToolTip(tr(
        "Preferred video generator for facial-expression ('silent_emotion') clips (default: Grok CLI). "
        "Used for at most 1 attempt on emotional reaction clips and automatically skipped for the rest "
        "of the run if its quota/limit is reached."));
    cliForm->addRow(tr("Preferred video generator for facial expression clips (default Grok):"),
                    m_comboFaceExprGenerator);
    lay->addWidget(cliBox);

    // 5. Retry & Escalation Budgets
    auto *retryBox = new QGroupBox(tr("Retry & Escalation Limits (Steps 7-9)"), body);
    auto *retryGrid = new QGridLayout(retryBox);

    m_spinImageRetries = new QSpinBox(retryBox);
    m_spinImageRetries->setObjectName(QStringLiteral("spinWorld3dImageRetries"));
    m_spinImageRetries->setRange(1, 10);
    m_spinImageRetries->setValue(2);

    m_spinVideoRetries = new QSpinBox(retryBox);
    m_spinVideoRetries->setObjectName(QStringLiteral("spinWorld3dVideoRetries"));
    m_spinVideoRetries->setRange(1, 10);
    m_spinVideoRetries->setValue(3);

    m_spinPolicyFallbackAfter = new QSpinBox(retryBox);
    m_spinPolicyFallbackAfter->setObjectName(QStringLiteral("spinWorld3dPolicyFallbackAfter"));
    m_spinPolicyFallbackAfter->setRange(1, 10);
    m_spinPolicyFallbackAfter->setValue(2);
    m_spinPolicyFallbackAfter->setToolTip(tr(
        "Number of failed primary attempts after which the permissive policy-fallback CLI (e.g. Grok) "
        "runs 1 extra retry before escalating or giving up."));

    m_spinTotalTweaks = new QSpinBox(retryBox);
    m_spinTotalTweaks->setObjectName(QStringLiteral("spinWorld3dTotalTweaks"));
    m_spinTotalTweaks->setRange(0, 100);
    m_spinTotalTweaks->setValue(15);
    m_spinTotalTweaks->setToolTip(tr(
        "If 3 video attempts fail for the same prompt, starting 3 new attempts on a tweaked "
        "prompt/image/scene counts as 1 retry after tweak."));

    retryGrid->addWidget(new QLabel(tr("Image retry on failure:"), retryBox), 0, 0);
    retryGrid->addWidget(m_spinImageRetries, 0, 1);
    retryGrid->addWidget(new QLabel(tr("Video retry on failure:"), retryBox), 0, 2);
    retryGrid->addWidget(m_spinVideoRetries, 0, 3);
    retryGrid->addWidget(new QLabel(tr("Policy fallback after fails:"), retryBox), 1, 0);
    retryGrid->addWidget(m_spinPolicyFallbackAfter, 1, 1);
    retryGrid->addWidget(new QLabel(tr("Total retry after tweak:"), retryBox), 1, 2);
    retryGrid->addWidget(m_spinTotalTweaks, 1, 3);
    m_spinExtraWarningTakes = new QSpinBox(retryBox);
    m_spinExtraWarningTakes->setObjectName(QStringLiteral("spinWorld3dExtraWarningTakes"));
    m_spinExtraWarningTakes->setRange(0, 2);
    m_spinExtraWarningTakes->setValue(1);
    m_spinExtraWarningTakes->setSpecialValueText(tr("0 (keep first)"));
    m_spinExtraWarningTakes->setToolTip(tr(
        "Each extra take can spend credits. Keep the highest-rated usable take and stop at the first clean pass. "
        "This applies only to minor visual warnings, including Grok fallback clips."));
    retryGrid->addWidget(new QLabel(tr("Extra takes after a QA warning:"), retryBox), 2, 0);
    retryGrid->addWidget(m_spinExtraWarningTakes, 2, 1);
    lay->addWidget(retryBox);

    lay->addStretch(1);
    scroll->setWidget(body);

    connect(m_comboSocialNeed, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &WidgetWorld3dStudio::_updatePsychologyTooltips);
    connect(m_comboMechanism, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &WidgetWorld3dStudio::_updatePsychologyTooltips);
    connect(m_comboStyle, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() {
        _updatePsychologyTooltips();
        _updateThreeDOnlyState();
    });
    connect(m_chkThreeDOnly, &QCheckBox::toggled,
            this, &WidgetWorld3dStudio::_updateThreeDOnlyState);
    connect(m_chkUseNativeFlowAudio, &QCheckBox::toggled,
            this, &WidgetWorld3dStudio::_syncConfigFromUi);
    connect(m_chkAddSubtitles, &QCheckBox::toggled,
            this, &WidgetWorld3dStudio::_syncConfigFromUi);
    connect(m_chkFashionUpgrade, &QCheckBox::toggled, this, [this](bool on) {
        m_chkShowPradizePrice->setEnabled(on);
        m_listPradizeProducts->setEnabled(on);
    });
    m_chkShowPradizePrice->setEnabled(false);
    m_listPradizeProducts->setEnabled(false);

    // Protect all combos and spinboxes inside the scrollable Setup tab from
    // accidental mouse-wheel edits while scrolling the form.
    auto *wheelGuard = new NoWheelUnlessFocusedFilter(body);
    for (QComboBox *cb : body->findChildren<QComboBox *>())
    {
        cb->setFocusPolicy(Qt::StrongFocus);
        cb->installEventFilter(wheelGuard);
    }
    for (QSpinBox *sb : body->findChildren<QSpinBox *>())
    {
        sb->setFocusPolicy(Qt::StrongFocus);
        sb->installEventFilter(wheelGuard);
    }
    for (QDoubleSpinBox *dsb : body->findChildren<QDoubleSpinBox *>())
    {
        dsb->setFocusPolicy(Qt::StrongFocus);
        dsb->installEventFilter(wheelGuard);
    }

    return scroll;
}

QWidget *WidgetWorld3dStudio::_buildScriptScenesTab()
{
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);

    auto *bar = new QHBoxLayout();
    m_btnRunStep1To2 = new QPushButton(tr("Steps 1-2: Script + Review"), w);
    m_btnRunStep3To5 = new QPushButton(tr("Steps 3-5: Scenes + Review + Upgrade"), w);
    m_btnRunStep6 = new QPushButton(tr("Step 6: Render 3D + Voices + Music"), w);
    m_btnInsertSceneTab2 = new QPushButton(tr("➕ Insert Scene with AI…"), w);
    bar->addWidget(m_btnRunStep1To2);
    bar->addWidget(m_btnRunStep3To5);
    bar->addWidget(m_btnRunStep6);
    bar->addWidget(m_btnInsertSceneTab2);
    bar->addStretch(1);
    lay->addLayout(bar);

    auto *split = new QSplitter(Qt::Vertical, w);

    auto *scriptWrap = new QWidget(split);
    auto *sLay = new QVBoxLayout(scriptWrap);
    sLay->setContentsMargins(0, 0, 0, 0);
    m_labelScriptReviews = new QLabel(tr("Script (Steps 1-2)"), scriptWrap);
    m_editScript = new QPlainTextEdit(scriptWrap);
    m_editScript->setPlaceholderText(tr("Generated speech-focused script appears here…"));
    sLay->addWidget(m_labelScriptReviews);
    sLay->addWidget(m_editScript);
    split->addWidget(scriptWrap);

    auto *charWrap = new QWidget(split);
    auto *cLay = new QVBoxLayout(charWrap);
    cLay->setContentsMargins(0, 0, 0, 0);
    cLay->addWidget(new QLabel(tr("Characters & Locked Kokoro Voices (consistent across every scene and video backend):"), charWrap));
    m_tableCharacters = new QTableWidget(0, 5, charWrap);
    m_tableCharacters->setHorizontalHeaderLabels({
        tr("ID"), tr("Name"), tr("Role"), tr("Locked Kokoro Voice"), tr("Outfit / Notes")
    });
    m_tableCharacters->horizontalHeader()->setStretchLastSection(true);
    m_tableCharacters->setMaximumHeight(130);
    cLay->addWidget(m_tableCharacters);
    split->addWidget(charWrap);

    auto *sceneWrap = new QWidget(split);
    auto *scLay = new QVBoxLayout(sceneWrap);
    scLay->setContentsMargins(0, 0, 0, 0);
    m_labelActualProportions = new QLabel(tr("Scene Breakdown: (no scenes yet)"), sceneWrap);
    scLay->addWidget(m_labelActualProportions);
    m_tableScenes = new QTableWidget(0, 9, sceneWrap);
    m_tableScenes->setObjectName(QStringLiteral("tableWorld3dScenes"));
    m_tableScenes->setHorizontalHeaderLabels({
        tr("#"), tr("Part"), tr("Scene ID"), tr("Type"), tr("Dur (s)"), tr("Speaker → Listener"),
        tr("People"), tr("Dialogue / Action"), tr("State")
    });
    m_tableScenes->horizontalHeader()->setStretchLastSection(true);
    m_tableScenes->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tableScenes->setSelectionMode(QAbstractItemView::SingleSelection);
    scLay->addWidget(m_tableScenes);
    split->addWidget(sceneWrap);

    lay->addWidget(split, 1);

    connect(m_btnRunStep1To2, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onRunStep1To2);
    connect(m_btnRunStep3To5, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onRunStep3To5);
    connect(m_btnRunStep6, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onRunStep6);
    connect(m_btnInsertSceneTab2, &QPushButton::clicked, this, [this]() { _onInsertSceneWithAi(true); });

    return w;
}

QWidget *WidgetWorld3dStudio::_buildSnapshotsTab()
{
    auto *w = new QWidget(this);
    auto *lay = new QHBoxLayout(w);

    m_listSnapshotScenes = new QListWidget(w);
    m_listSnapshotScenes->setMaximumWidth(230);
    lay->addWidget(m_listSnapshotScenes);

    auto *right = new QWidget(w);
    auto *rLay = new QVBoxLayout(right);
    auto *topBtns = new QHBoxLayout();
    m_btnRerender3dScene = new QPushButton(tr("Re-render Selected 3D Scene"), right);
    m_btnRunStep7To9 = new QPushButton(tr("Steps 7-9: Styled Images + Video + QA"), right);
    topBtns->addWidget(m_btnRerender3dScene);
    topBtns->addWidget(m_btnRunStep7To9);
    topBtns->addStretch(1);
    rLay->addLayout(topBtns);

    m_lblSnapshotMeta = new QLabel(tr("Select a scene to inspect 3D first/last frames vs styled frames."), right);
    m_lblSnapshotMeta->setWordWrap(true);
    rLay->addWidget(m_lblSnapshotMeta);

    auto *grid = new QGridLayout();
    auto makeFrameBox = [&](const QString &title, QLabel **outLbl) {
        auto *gb = new QGroupBox(title, right);
        auto *v = new QVBoxLayout(gb);
        auto *l = new QLabel(tr("(not rendered yet)"), gb);
        l->setAlignment(Qt::AlignCenter);
        l->setMinimumSize(210, 260);
        l->setStyleSheet(QStringLiteral("background: #0f172a; color: #94a3b8; border-radius: 4px;"));
        v->addWidget(l);
        *outLbl = l;
        return gb;
    };
    grid->addWidget(makeFrameBox(tr("3D First Frame (Step 6)"), &m_lblImg3dStart), 0, 0);
    grid->addWidget(makeFrameBox(tr("3D Last Frame (Step 6)"), &m_lblImg3dEnd), 0, 1);
    grid->addWidget(makeFrameBox(tr("Styled First Frame (Step 7)"), &m_lblImgStyledStart), 1, 0);
    grid->addWidget(makeFrameBox(tr("Styled Last Frame (Step 7)"), &m_lblImgStyledEnd), 1, 1);
    rLay->addLayout(grid, 1);
    lay->addWidget(right, 1);

    connect(m_listSnapshotScenes, &QListWidget::currentRowChanged,
            this, &WidgetWorld3dStudio::_refreshSnapshotsInspector);
    connect(m_btnRerender3dScene, &QPushButton::clicked, this, [this]() {
        const int idx = m_listSnapshotScenes->currentRow();
        if (idx >= 0)
        {
            _syncConfigFromUi();
            m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunStep6(idx, _selectedTargetPartNumber()));
        }
    });
    connect(m_btnRunStep7To9, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onRunStep7To9);
    return w;
}

QWidget *WidgetWorld3dStudio::_buildFilmstripTab()
{
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);

    auto *topSplit = new QSplitter(Qt::Horizontal, w);

    // Left: Filmstrip + scene controls + Part / Begin selectors
    auto *leftBox = new QWidget(topSplit);
    auto *lLay = new QVBoxLayout(leftBox);
    lLay->setContentsMargins(0, 0, 0, 0);
    auto *statsRow = new QHBoxLayout();
    m_labelTweaksCounter = new QLabel(tr("Tweaks used: 0 / 15"), leftBox);
    m_labelTweaksCounter->setStyleSheet(QStringLiteral("font-weight: 600;"));
    m_labelApprovedDuration = new QLabel(tr("Approved: 0 / 0 clips • 0.0s"), leftBox);
    m_labelApprovedDuration->setObjectName(QStringLiteral("labelWorld3dApprovedDuration"));
    m_labelApprovedDuration->setStyleSheet(QStringLiteral("color: #22c55e; font-weight: 700;"));
    statsRow->addWidget(m_labelTweaksCounter);
    statsRow->addStretch(1);
    statsRow->addWidget(m_labelApprovedDuration);
    lLay->addLayout(statsRow);

    auto *partRow = new QHBoxLayout();
    partRow->addWidget(new QLabel(tr("Delivery part:"), leftBox));
    m_comboActivePart = new QComboBox(leftBox);
    m_comboActivePart->setObjectName(QStringLiteral("comboWorld3dActivePart"));
    m_comboActivePart->setToolTip(tr("Clip start times reset for each part. Choose Full Combined for one continuous timeline. "
                                     "A ~ marks an estimate based on planned clip lengths."));
    m_comboActivePart->addItem(tr("Full Video"), 0);
    partRow->addWidget(m_comboActivePart, 1);
    lLay->addLayout(partRow);

    auto *beginRow = new QHBoxLayout();
    beginRow->addWidget(new QLabel(tr("Opening begin:"), leftBox));
    m_comboSelectedBegin = new QComboBox(leftBox);
    m_comboSelectedBegin->setObjectName(QStringLiteral("comboWorld3dSelectedBegin"));
    m_comboSelectedBegin->setEnabled(false);
    beginRow->addWidget(m_comboSelectedBegin, 1);
    m_btnPreviewBegin = new QPushButton(tr("▶ Preview Begin"), leftBox);
    m_btnPreviewBegin->setObjectName(QStringLiteral("buttonWorld3dPreviewBegin"));
    m_btnPreviewBegin->setEnabled(false);
    beginRow->addWidget(m_btnPreviewBegin);
    lLay->addLayout(beginRow);
    auto *openingReviewRow = new QHBoxLayout();
    m_btnApproveOpening = new QPushButton(tr("Approve opening"), leftBox);
    m_btnApproveOpening->setObjectName(QStringLiteral("buttonWorld3dApproveOpening"));
    m_btnApproveOpening->setToolTip(tr("Include this opening when exporting approved openings."));
    m_btnRejectOpening = new QPushButton(tr("Reject opening"), leftBox);
    m_btnRejectOpening->setObjectName(QStringLiteral("buttonWorld3dRejectOpening"));
    m_btnRejectOpening->setToolTip(tr("Exclude this opening from rendering and export. You can restore it later."));
    m_btnExportOpenings = new QPushButton(tr("Export approved openings…"), leftBox);
    m_btnExportOpenings->setObjectName(QStringLiteral("buttonWorld3dExportOpenings"));
    m_btnExportOpenings->setToolTip(tr("Export one video per approved opening with the shared story. For multipart stories, export Part 1."));
    openingReviewRow->addWidget(m_btnApproveOpening);
    openingReviewRow->addWidget(m_btnRejectOpening);
    openingReviewRow->addWidget(m_btnExportOpenings);
    lLay->addLayout(openingReviewRow);
    connect(m_btnApproveOpening, &QPushButton::clicked, this, [this]() {
        const int index = m_comboSelectedBegin->currentIndex();
        const auto &openings = m_workflow->state().beginVariants;
        if (m_busy || index < 0 || index >= openings.size() || openings[index].decision == World3d::OpeningDecision::Rejected) return;
        const auto decision = openings[index].decision == World3d::OpeningDecision::Approved
            ? World3d::OpeningDecision::Pending : World3d::OpeningDecision::Approved;
        _appendLog(m_workflow->setOpeningDecision(index, decision).message);
    });
    connect(m_btnRejectOpening, &QPushButton::clicked, this, [this]() {
        const int index = m_comboSelectedBegin->currentIndex();
        const auto &openings = m_workflow->state().beginVariants;
        if (m_busy || index < 0 || index >= openings.size()) return;
        const auto decision = openings[index].decision == World3d::OpeningDecision::Rejected
            ? World3d::OpeningDecision::Pending : World3d::OpeningDecision::Rejected;
        _appendLog(m_workflow->setOpeningDecision(index, decision).message);
    });
    connect(m_btnExportOpenings, &QPushButton::clicked, this, [this]() {
        if (m_busy) return;
        const auto directory = QFileDialog::getExistingDirectory(this, tr("Export approved openings"), m_projectDir);
        if (directory.isEmpty()) return;
        _syncConfigFromUi();
        m_activeTask = std::make_unique<QCoro::Task<void>>(_taskExportApprovedOpenings(directory));
    });
    m_btnGenerateExtraBegins = new QPushButton(tr("Generate more openings…"), leftBox);
    m_btnGenerateExtraBegins->setObjectName(QStringLiteral("buttonWorld3dGenerateExtraBegins"));
    m_btnGenerateExtraBegins->setToolTip(tr("Add 3D previews of new openings to compare with the current ones."));
    lLay->addWidget(m_btnGenerateExtraBegins);
    connect(m_btnGenerateExtraBegins, &QPushButton::clicked, this, [this]() {
        if (m_busy || m_workflow->state().scenes.isEmpty()) return;
        bool ok = false;
        const int count = QInputDialog::getInt(this, tr("Generate more openings"),
            tr("How many additional 3D openings?"), 2, 1, 5, 1, &ok);
        if (!ok) return;
        _syncConfigFromUi();
        m_activeTask = std::make_unique<QCoro::Task<void>>(_taskGenerateExtraBegins(count));
    });

    m_listFilmstrip = new QListWidget(leftBox);
    m_listFilmstrip->setObjectName(QStringLiteral("listWorld3dFilmstrip"));
    lLay->addWidget(m_listFilmstrip, 1);
    connect(m_comboActivePart, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0 || m_updatingUi) return;
        _updateSaveFinalLabel();
        // Changing the time reference should not reload the selected clip.
        const QSignalBlocker blocker(m_listFilmstrip);
        const int scroll = m_listFilmstrip->verticalScrollBar()->value();
        _refreshFilmstrip();
        m_listFilmstrip->verticalScrollBar()->setValue(scroll);
    });

    auto *insRow = new QHBoxLayout();
    auto *btnInsBefore = new QPushButton(tr("+ Insert Before"), leftBox);
    auto *btnInsAfter = new QPushButton(tr("+ Insert After"), leftBox);
    auto *btnDelScene = new QPushButton(tr("Delete Scene"), leftBox);
    insRow->addWidget(btnInsBefore);
    insRow->addWidget(btnInsAfter);
    insRow->addWidget(btnDelScene);
    lLay->addLayout(insRow);
    topSplit->addWidget(leftBox);

    // Right: Player + Human Review & Fix + Learning Journal
    auto *rightBox = new QWidget(topSplit);
    auto *rLay = new QVBoxLayout(rightBox);
    rLay->setContentsMargins(0, 0, 0, 0);

    m_labelPlayerCaption = new QLabel(tr("No clip loaded"), rightBox);
    rLay->addWidget(m_labelPlayerCaption);

    m_videoWidget = new QVideoWidget(rightBox);
    m_videoWidget->setMinimumHeight(210);
    m_player = new QMediaPlayer(this);
    m_audioOutput = new QAudioOutput(this);
    m_player->setAudioOutput(m_audioOutput);
    m_player->setVideoOutput(m_videoWidget);
    rLay->addWidget(m_videoWidget, 1);

    auto *playBtns = new QHBoxLayout();
    auto *btnPlay = new QPushButton(tr("▶ Play"), rightBox);
    auto *btnPause = new QPushButton(tr("⏸ Pause"), rightBox);
    m_btnPreviewApprovedSoFar = new QPushButton(tr("▶ Preview Approved So Far"), rightBox);
    m_btnPreviewApprovedSoFar->setObjectName(QStringLiteral("buttonWorld3dPreviewApprovedSoFar"));
    m_btnPreviewApprovedSoFar->setToolTip(tr(
        "Merges ONLY the contiguous [APPROVED] clips finished so far into a temporary preview MP4 and plays it "
        "(safe to click even while Step 7 generation is still running!)."));
    auto *btnPreview3d = new QPushButton(tr("Preview 3D"), rightBox);
    playBtns->addWidget(btnPlay);
    playBtns->addWidget(btnPause);
    playBtns->addWidget(m_btnPreviewApprovedSoFar);
    playBtns->addWidget(btnPreview3d);
    playBtns->addStretch(1);
    rLay->addLayout(playBtns);
    // Human surgical clip controls (matching Method 3 workflow)
    auto *fixBox = new QGroupBox(tr("Per-Clip Review, Fix & Escalation"), rightBox);
    auto *fixGrid = new QGridLayout(fixBox);
    m_editHumanFeedback = new QLineEdit(fixBox);
    m_editHumanFeedback->setPlaceholderText(tr("Describe what to fix in this clip (prompt / framing / action)…"));
    m_comboFixTier = new QComboBox(fixBox);
    m_comboFixTier->addItem(tr("Tier 1: Tweak video prompt"), 1);
    m_comboFixTier->addItem(tr("Tier 2: Regenerate styled images"), 2);
    m_comboFixTier->addItem(tr("Tier 3: Redesign scene & 3D"), 3);

    auto *btnApprove = new QPushButton(tr("✓ Approve"), fixBox);
    auto *btnQueueFix = new QPushButton(tr("🟠 Queue Fix"), fixBox);
    auto *btnRegenNow = new QPushButton(tr("🔄 Re-ask CLI & Regen Clip"), fixBox);

    m_spinTrimSec = new QDoubleSpinBox(fixBox);
    m_spinTrimSec->setRange(0.8, 12.0);
    m_spinTrimSec->setSingleStep(0.2);
    m_spinTrimSec->setValue(3.5);
    m_spinTrimSec->setSuffix(QStringLiteral(" s"));
    auto *btnTrim = new QPushButton(tr("✂ Trim Clip"), fixBox);

    fixGrid->addWidget(m_editHumanFeedback, 0, 0, 1, 3);
    fixGrid->addWidget(m_comboFixTier, 1, 0);
    fixGrid->addWidget(btnApprove, 1, 1);
    fixGrid->addWidget(btnQueueFix, 1, 2);
    fixGrid->addWidget(btnRegenNow, 2, 0);
    fixGrid->addWidget(m_spinTrimSec, 2, 1);
    fixGrid->addWidget(btnTrim, 2, 2);
    rLay->addWidget(fixBox);

    // Learning Journal inspector
    rLay->addWidget(new QLabel(tr("Working-Directory Learning Journal (world3d_learning_journal.json):"), rightBox));
    m_editJournalView = new QPlainTextEdit(rightBox);
    m_editJournalView->setReadOnly(true);
    m_editJournalView->setMaximumHeight(95);
    rLay->addWidget(m_editJournalView);

    topSplit->addWidget(rightBox);
    topSplit->setStretchFactor(0, 2);
    topSplit->setStretchFactor(1, 3);
    lay->addWidget(topSplit, 1);

    // Bottom assembly & save bar
    auto *saveBar = new QHBoxLayout();
    auto *btnAssemble = new QPushButton(tr("🎞 Assemble Preview"), w);
    m_btnSaveFinal = new QPushButton(w);
    m_btnSaveFinal->setObjectName(QStringLiteral("buttonWorld3dSaveFinal"));
    m_btnSaveFinal->setToolTip(tr("Save for manual publishing. Opens 5. Publishing to prepare captions or opt in to auto-publishing."));
    m_btnSaveFinal->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 6px 14px; border-radius: 5px; }"));
    saveBar->addWidget(btnAssemble);
    saveBar->addStretch(1);
    saveBar->addWidget(m_btnSaveFinal);
    lay->addLayout(saveBar);

    connect(btnPlay, &QPushButton::clicked, m_player, &QMediaPlayer::play);
    connect(btnPause, &QPushButton::clicked, m_player, &QMediaPlayer::pause);
    connect(m_btnPreviewApprovedSoFar, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onPreviewApprovedSoFar);
    connect(btnPreview3d, &QPushButton::clicked, this, [this]() {
        const auto &state = m_workflow->state();
        const int part = _selectedTargetPartNumber();
        const int previewPart = state.config.totalParts == 1 ? 1 : part;
        if (previewPart == 1 && state.config.humanValidate3dFirst && state.previewRevisions.value(1).isEmpty()
            && !state.partPreview3dPaths.value(1).isEmpty() && !m_busy)
        {
            m_activeTask = std::make_unique<QCoro::Task<void>>(_taskAssemble(true, 1));
            return;
        }
        const QString path = state.partPreview3dPaths.value(previewPart);
        _loadVideoIntoPlayer(path, part > 0 ? tr("Part %1 • 3D preview").arg(part) : tr("Full 3D preview"));
        if (m_player && !path.isEmpty() && QFileInfo::exists(path))
        {
            m_player->play();
        }
    });
    connect(m_comboSelectedBegin, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_updatingUi && idx >= 0)
        {
            m_workflow->selectBeginVariant(idx);
            _updateOpeningReviewControls();
        }
    });
    connect(m_btnPreviewBegin, &QPushButton::clicked, this, [this]() {
        const int idx = m_comboSelectedBegin->currentIndex();
        const auto &vars = m_workflow->state().beginVariants;
        if (idx >= 0 && idx < vars.size())
        {
            const QString path = !vars[idx].assembledPath.isEmpty() && QFileInfo::exists(vars[idx].assembledPath)
                ? vars[idx].assembledPath
                : vars[idx].preview3dPath;
            if (idx == 0 && (vars[idx].assembledPath.isEmpty() || !QFileInfo::exists(vars[idx].assembledPath)))
            {
                bool allApproved = !vars[idx].scenes.isEmpty();
                for (const auto &sc : vars[idx].scenes)
                {
                    if (sc.state != QLatin1String("APPROVED"))
                    {
                        allApproved = false;
                        break;
                    }
                }
                if (allApproved)
                {
                    _onPreviewApprovedSoFar();
                    return;
                }
            }
            _loadVideoIntoPlayer(path, vars[idx].label);
            if (m_player && !path.isEmpty() && QFileInfo::exists(path))
            {
                m_player->play();
            }
        }
    });
    connect(m_listFilmstrip, &QListWidget::currentRowChanged, this, [this](int row) {
        const auto &scenes = m_workflow->state().scenes;
        if (row >= 0 && row < scenes.size())
        {
            const auto &sc = scenes[row];
            m_editHumanFeedback->setText(sc.humanFeedback);
            const QString clip = !sc.finalClipPath.isEmpty() && QFileInfo::exists(sc.finalClipPath)
                ? sc.finalClipPath
                : sc.voiced3dClipPath;
            _loadVideoIntoPlayer(clip, QStringLiteral("%1 (%2)").arg(sc.sceneId, sc.clipType));
            if (sc.actualDurationSec > 0.8)
            {
                m_spinTrimSec->setValue(sc.actualDurationSec);
            }
        }
    });
    connect(btnInsBefore, &QPushButton::clicked, this, [this]() { _onInsertSceneWithAi(false); });
    connect(btnInsAfter, &QPushButton::clicked, this, [this]() { _onInsertSceneWithAi(true); });
    connect(btnDelScene, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onDeleteSelectedScene);
    connect(btnApprove, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onApproveSelectedScene);
    connect(btnQueueFix, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onQueueFixSelectedScene);
    connect(btnRegenNow, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onRegenerateSelectedScene);
    connect(btnTrim, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onTrimSelectedScene);
    connect(btnAssemble, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onAssemblePreview);
    connect(m_btnSaveFinal, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onSaveFinalCreative);

    m_filmstripPages = new QStackedWidget(this);
    m_filmstripPages->addWidget(w);
    auto *review = new QWidget(m_filmstripPages);
    auto *reviewLayout = new QVBoxLayout(review);
    m_labelReviewPart = new QLabel(review);
    m_labelReviewPart->setAlignment(Qt::AlignCenter);
    m_labelReviewPart->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700;"));
    auto *hint = new QLabel(tr("Review the 3D preview before starting realistic video generation."), review);
    hint->setAlignment(Qt::AlignCenter);
    hint->setWordWrap(true);
    m_btnOpen3dReview = new QPushButton(tr("Preview 3D…"), review);
    m_btnOpen3dReview->setObjectName(QStringLiteral("buttonWorld3dOpenReview"));
    m_btnOpen3dReview->setMinimumSize(180, 44);
    reviewLayout->addStretch();
    reviewLayout->addWidget(m_labelReviewPart);
    reviewLayout->addWidget(hint);
    reviewLayout->addWidget(m_btnOpen3dReview, 0, Qt::AlignHCenter);
    reviewLayout->addStretch();
    m_filmstripPages->addWidget(review);
    connect(m_btnOpen3dReview, &QPushButton::clicked, this, &WidgetWorld3dStudio::_open3dReview);
    return m_filmstripPages;
}

void WidgetWorld3dStudio::setProjectDir(const QString &projectDir)
{
    if (m_projectDir != projectDir)
    {
        m_in3dReviewMode = false;
        m_comboActivePart->setCurrentIndex(-1);
        m_comboSelectedBegin->blockSignals(true);
        m_comboSelectedBegin->clear();
        m_comboSelectedBegin->blockSignals(false);
    }
    m_projectDir = projectDir;
    m_workflow->setProjectDir(projectDir);
    _syncUiFromState();
    _refreshLearningJournalView();
    // Changing projects can leave the same tab selected without a currentChanged signal.
    if (m_tabs->currentWidget() == m_publishingTab)
        emit publishingTabOpened();
}

void WidgetWorld3dStudio::setAvailableClis(const QList<AbstractCli *> &clis)
{
    m_clis = clis;
    _populateCliCombos();
}

void WidgetWorld3dStudio::setSelectedPromptCli(const QString &cliName)
{
    Q_UNUSED(cliName);
}

void WidgetWorld3dStudio::refreshCatalogProducts()
{
    _populatePradizeProducts();
}

void WidgetWorld3dStudio::stopPlayback()
{
    if (m_player)
    {
        m_player->stop();
    }
}

void WidgetWorld3dStudio::openFilmstripTab()
{
    if (m_tabs)
    {
        m_tabs->setCurrentIndex(3);
    }
}

void WidgetWorld3dStudio::showPublishingContent(QWidget *page)
{
    if (auto *old = m_publishingTab->currentWidget())
    {
        m_publishingTab->removeWidget(old);
        old->deleteLater();
    }
    m_publishingTab->addWidget(page);
    // Saving opens the tab with a specific version already selected. Avoid a
    // second refresh that would immediately select the first opening again.
    const QSignalBlocker blocker(m_tabs);
    m_tabs->setCurrentWidget(m_publishingTab);
}

World3d::World3dProductionState WidgetWorld3dStudio::currentState() const
{
    return m_workflow->state();
}

void WidgetWorld3dStudio::saveManifestNow()
{
    _syncConfigFromUi();
    m_workflow->saveManifest();
}

void WidgetWorld3dStudio::hideEvent(QHideEvent *event)
{
    stopPlayback();
    QWidget::hideEvent(event);
}

void WidgetWorld3dStudio::_populateCliCombos()
{
    QSettings settings;
    settings.beginGroup(SETTINGS_GROUP);

    auto fillCombo = [&](QComboBox *combo, const QString &roleKey, const QString &stateName) {
        if (!combo) return;
        const QString saved = !stateName.isEmpty()
            ? stateName
            : settings.value(roleKey).toString();
        const QString preferred = pickDefaultCliName(m_clis, roleKey, saved);
        combo->blockSignals(true);
        combo->clear();
        for (AbstractCli *c : m_clis)
        {
            if (c)
            {
                combo->addItem(c->getName());
            }
        }
        const int idx = combo->findText(preferred, Qt::MatchFixedString);
        if (idx >= 0)
        {
            combo->setCurrentIndex(idx);
        }
        combo->blockSignals(false);
    };

    const auto &cfg = m_workflow->state().config;
    fillCombo(m_comboScriptCli, QStringLiteral("script"), cfg.scriptCliName);
    fillCombo(m_comboSceneCli, QStringLiteral("scenes"), cfg.sceneBreakdownCliName);
    fillCombo(m_comboReviewCli, QStringLiteral("review"), cfg.reviewCliName);
    fillCombo(m_comboThreeDCli, QStringLiteral("threeD"), cfg.threeDGenCliName);
    fillCombo(m_comboImageCli, QStringLiteral("image"), cfg.imageRegenCliName);
    fillCombo(m_comboQaCli, QStringLiteral("qa"), cfg.qaCliName);

    if (m_comboPolicyFallbackCli)
    {
        const bool hasSavedKey = settings.contains(QStringLiteral("policyFallback"));
        const QString saved = !cfg.policyFallbackCliName.isEmpty()
            ? cfg.policyFallbackCliName
            : (hasSavedKey ? settings.value(QStringLiteral("policyFallback")).toString()
                           : QStringLiteral("Grok"));
        const QString preferred = saved.isEmpty()
            ? QString{}
            : pickDefaultCliName(m_clis, QStringLiteral("policyFallback"), saved);

        m_comboPolicyFallbackCli->blockSignals(true);
        m_comboPolicyFallbackCli->clear();
        m_comboPolicyFallbackCli->addItem(tr("(Disabled)"), QString{});
        for (AbstractCli *c : m_clis)
        {
            if (c)
            {
                m_comboPolicyFallbackCli->addItem(c->getName(), c->getName());
            }
        }
        int idx = preferred.isEmpty()
            ? 0
            : m_comboPolicyFallbackCli->findData(preferred, Qt::UserRole, Qt::MatchFixedString);
        if (idx < 0) idx = 0;
        m_comboPolicyFallbackCli->setCurrentIndex(idx);
        m_comboPolicyFallbackCli->blockSignals(false);
    }
    settings.endGroup();
}

void WidgetWorld3dStudio::_populateVideoGeneratorCheckboxes()
{
    if (!m_videoGeneratorsContainer)
    {
        return;
    }
    auto *lay = qobject_cast<QHBoxLayout *>(m_videoGeneratorsContainer->layout());
    if (!lay)
    {
        return;
    }
    for (auto *chk : m_videoGenChecks)
    {
        lay->removeWidget(chk);
        chk->deleteLater();
    }
    m_videoGenChecks.clear();

    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    const QStringList selectedIds = m_workflow->state().config.videoGeneratorIds;
    for (auto it = allGens.cbegin(); it != allGens.cend(); ++it)
    {
        auto *chk = new QCheckBox(it.value()->getName(), m_videoGeneratorsContainer);
        chk->setObjectName(QStringLiteral("checkWorld3dGen_%1").arg(it.key()));
        // By default, only auto-check standard generators with positive defaultUsageWeight
        // (keeps tight-quota backends like Grok CLI out of the general alternating pool unless opted in).
        const bool defaultChecked = it.value()->defaultUsageWeight() > 0;
        chk->setChecked(selectedIds.isEmpty() ? defaultChecked : selectedIds.contains(it.key()));
        lay->addWidget(chk);
        m_videoGenChecks.insert(it.key(), chk);
    }
    lay->addStretch(1);

    if (m_comboFaceExprGenerator)
    {
        QSettings settings;
        settings.beginGroup(SETTINGS_GROUP);
        const QString stateFaceId = m_workflow->state().config.preferredFaceVideoGeneratorId;
        const bool hasSavedFace = settings.contains(QStringLiteral("preferredFaceGen"));
        const QString wantedFaceId = !stateFaceId.isEmpty()
            ? stateFaceId
            : (hasSavedFace ? settings.value(QStringLiteral("preferredFaceGen")).toString()
                            : VideoGeneratorGrok::GENERATOR_ID);
        settings.endGroup();

        m_comboFaceExprGenerator->blockSignals(true);
        m_comboFaceExprGenerator->clear();
        m_comboFaceExprGenerator->addItem(tr("(None — use normal generators)"), QString{});
        for (auto it = allGens.cbegin(); it != allGens.cend(); ++it)
        {
            if (it.value())
            {
                m_comboFaceExprGenerator->addItem(it.value()->getName(), it.key());
            }
        }
        int idx = wantedFaceId.isEmpty()
            ? 0
            : m_comboFaceExprGenerator->findData(wantedFaceId);
        if (idx < 0 && !wantedFaceId.isEmpty())
        {
            idx = m_comboFaceExprGenerator->findData(VideoGeneratorGrok::GENERATOR_ID);
        }
        if (idx < 0) idx = 0;
        m_comboFaceExprGenerator->setCurrentIndex(idx);
        m_comboFaceExprGenerator->blockSignals(false);
    }
}

void WidgetWorld3dStudio::_populatePradizeProducts()
{
    if (!m_listPradizeProducts)
    {
        return;
    }
    m_listPradizeProducts->clear();
    if (!m_researchStore)
    {
        return;
    }
    const QStringList selected = m_workflow->state().config.selectedProductIds;
    const QJsonArray prods = m_researchStore->allProductsWithManual();
    for (const QJsonValue &v : prods)
    {
        const QJsonObject p = v.toObject();
        const QString pid = p.value(QStringLiteral("id")).toString();
        const QString title = ResearchStore::productDisplayName(p);
        const QString type = ResearchStore::productEffectiveType(p);
        const QString price = ResearchStore::productFormattedPrice(p);
        auto *item = new QListWidgetItem(
            QStringLiteral("%1 (%2%3)").arg(title, type, price.isEmpty() ? QString{} : QStringLiteral(" • %1").arg(price)));
        item->setData(Qt::UserRole, pid);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(selected.contains(pid) ? Qt::Checked : Qt::Unchecked);
        m_listPradizeProducts->addItem(item);
    }
}

void WidgetWorld3dStudio::setStoryTemplateStore(StoryTemplates::VideoStoryTemplateStore *store)
{
    if (m_storyTemplateStore == store)
    {
        return;
    }
    if (m_storyTemplateStore)
    {
        disconnect(m_storyTemplateStore, nullptr, this, nullptr);
    }
    m_storyTemplateStore = store;
    if (m_storyTemplateStore)
    {
        connect(m_storyTemplateStore, &StoryTemplates::VideoStoryTemplateStore::templatesChanged,
                this, &WidgetWorld3dStudio::_populateStoryTemplates);
    }
    _populateStoryTemplates();
}

void WidgetWorld3dStudio::_populateStoryTemplates()
{
    if (!m_comboStoryTemplate)
    {
        return;
    }
    const QString selectedId = m_workflow->state().config.sourceStoryTemplateId;
    const QSignalBlocker blocker(m_comboStoryTemplate);
    m_comboStoryTemplate->clear();
    m_comboStoryTemplate->addItem(tr("(None — write from scratch, min 5.0 min)"), QString{});

    int matchIdx = 0;
    if (m_storyTemplateStore)
    {
        for (const auto &s : m_storyTemplateStore->listTemplates())
        {
            const bool subOnly = (s.inputMode == QLatin1String("subtitles_only") || s.sourceVideoPath.trimmed().isEmpty());
            const QString label = tr("%1 (%2 · %3 scenes · %4)")
                .arg(s.name,
                     subOnly ? tr("Subtitles") : tr("Video"),
                     QString::number(s.sceneCount),
                     StoryTemplates::SrtParser::formatCompactTimestamp(s.durationSec));
            m_comboStoryTemplate->addItem(label, s.id);
            if (!selectedId.isEmpty() && s.id == selectedId)
            {
                matchIdx = m_comboStoryTemplate->count() - 1;
            }
        }
    }
    if (!selectedId.isEmpty() && matchIdx == 0)
    {
        const QString savedName = m_workflow->state().config.sourceStoryTemplateName.isEmpty()
            ? selectedId
            : m_workflow->state().config.sourceStoryTemplateName;
        m_comboStoryTemplate->addItem(tr("%1 (saved snapshot)").arg(savedName), selectedId);
        matchIdx = m_comboStoryTemplate->count() - 1;
    }
    m_comboStoryTemplate->setCurrentIndex(matchIdx);
}

bool WidgetWorld3dStudio::applyStoryTemplateById(const QString &templateId)
{
    auto &cfg = m_workflow->mutableState().config;
    const QString cleanId = templateId.trimmed();
    if (cleanId.isEmpty())
    {
        cfg.sourceStoryTemplateId.clear();
        cfg.sourceStoryTemplateName.clear();
        cfg.storyTemplateDnaBrief.clear();
        cfg.sourceTemplateDurationSec = 0;
        if (cfg.targetDurationSec < 300)
        {
            cfg.targetDurationSec = 300;
        }
        m_workflow->saveManifest();
        _syncUiFromState();
        return true;
    }
    if (!m_storyTemplateStore)
    {
        return false;
    }
    StoryTemplates::VideoStoryTemplate tpl;
    QString err;
    if (!m_storyTemplateStore->loadTemplate(cleanId, &tpl, &err))
    {
        _appendLog(tr("Could not load Story DNA template '%1': %2").arg(cleanId, err));
        return false;
    }

    const int matchedSec = qMax(15, int(std::lround(tpl.durationSec)));
    const int suggestedParts = tpl.effectiveSuggestedPartCount();
    const auto props = tpl.computeWorld3dProportions();

    cfg.sourceStoryTemplateId = tpl.id;
    cfg.sourceStoryTemplateName = tpl.name;
    cfg.sourceTemplateDurationSec = matchedSec;
    cfg.targetDurationSec = matchedSec; // Match subtitles length by default!
    cfg.totalParts = suggestedParts;
    if (!tpl.socialNeedId.isEmpty())
    {
        cfg.socialNeedId = tpl.socialNeedId;
    }
    if (!tpl.narrativeMechanismId.isEmpty())
    {
        cfg.narrativeMechanismId = tpl.narrativeMechanismId;
    }
    cfg.dialoguePct = props.dialoguePct;
    cfg.silentEmotionPct = props.silentEmotionPct;
    cfg.environmentDetailPct = props.environmentDetailPct;
    cfg.otherActionPct = props.otherActionPct;
    if (!cfg.hasCustomOpeningIdea())
    {
        // Let Story DNA's own hook/escalation pattern drive the script instead of the default ultimatum template.
        cfg.openingIdea.clear();
    }
    cfg.storyTemplateDnaBrief = tpl.buildWorld3dStoryDnaBrief(cfg.totalParts, cfg.targetDurationSec);
    cfg.humanValidate3dFirst = true;
    if (tpl.hasColdOpenPreview)
    {
        cfg.enableFlashForwardBegins = true;
        cfg.numberOfBegins = qMax(cfg.numberOfBegins, 3);
        cfg.intenseSceneVersions = qMax(cfg.intenseSceneVersions, 2);
    }

    m_workflow->saveManifest();
    _syncUiFromState();
    _appendLog(tr("Applied Story DNA '%1' (%2s, %3 part(s), %4%% dialogue). "
                  "Enter your new Idea, run 'Write Story (Text)' or 'Story Lab…' first, "
                  "then validate each part in 3D.")
                   .arg(tpl.name)
                   .arg(matchedSec)
                   .arg(suggestedParts)
                   .arg(props.dialoguePct));
    return true;
}

void WidgetWorld3dStudio::_onStoryTemplateSelected(int comboIdx)
{
    if (m_updatingUi || !m_comboStoryTemplate || comboIdx < 0)
    {
        return;
    }
    const QString id = m_comboStoryTemplate->itemData(comboIdx).toString().trimmed();
    if (id == m_workflow->state().config.sourceStoryTemplateId)
    {
        return;
    }
    applyStoryTemplateById(id);
}

void WidgetWorld3dStudio::_updateTargetDurationWidgetBounds()
{
    if (!m_spinTargetMinutes)
    {
        return;
    }
    const auto &cfg = m_workflow->state().config;
    const QSignalBlocker b(m_spinTargetMinutes);
    if (cfg.hasStoryTemplate())
    {
        m_spinTargetMinutes->setRange(0.25, 180.0);
        m_spinTargetMinutes->setSingleStep(0.25);
        m_spinTargetMinutes->setDecimals(2);
        const double mins = qBound(0.25, cfg.targetDurationSec / 60.0, 180.0);
        m_spinTargetMinutes->setValue(mins);
        m_spinTargetMinutes->setSuffix(
            tr(" min (%1s — matches subtitles)").arg(cfg.targetDurationSec));
    }
    else
    {
        m_spinTargetMinutes->setRange(5.0, 180.0);
        m_spinTargetMinutes->setSingleStep(0.5);
        m_spinTargetMinutes->setDecimals(1);
        m_spinTargetMinutes->setValue(qBound(5.0, cfg.targetDurationSec / 60.0, 180.0));
        m_spinTargetMinutes->setSuffix(tr(" min (min 5.0 min)"));
    }
}

void WidgetWorld3dStudio::_syncUiFromState()
{
    m_updatingUi = true;
    const auto &st = m_workflow->state();
    const auto &cfg = st.config;

    _populateStoryTemplates();
    if (m_labelStoryTemplateSummary)
    {
        if (cfg.hasStoryTemplate())
        {
            const QString tplName = cfg.sourceStoryTemplateName.isEmpty()
                ? cfg.sourceStoryTemplateId
                : cfg.sourceStoryTemplateName;
            m_labelStoryTemplateSummary->setText(
                tr("DNA active: %1 · Target matches subtitles (%2s) · %3 part(s) · Flow: 1) Write Story (Text) → 2) Validate 3D → 3) Generate parts 1..%3")
                    .arg(tplName)
                    .arg(cfg.targetDurationSec)
                    .arg(cfg.totalParts));
            m_labelStoryTemplateSummary->setVisible(true);
        }
        else
        {
            m_labelStoryTemplateSummary->clear();
            m_labelStoryTemplateSummary->setVisible(false);
        }
    }

    if (m_editIdea->toPlainText() != cfg.idea)
    {
        m_editIdea->setPlainText(cfg.idea);
    }
    if (m_editOpeningIdea->toPlainText() != cfg.openingIdea)
    {
        m_editOpeningIdea->setPlainText(cfg.openingIdea);
    }
    if (const int idx = m_comboSocialNeed->findData(cfg.socialNeedId); idx >= 0)
    {
        m_comboSocialNeed->setCurrentIndex(idx);
    }
    if (const int idx = m_comboMechanism->findData(cfg.narrativeMechanismId); idx >= 0)
    {
        m_comboMechanism->setCurrentIndex(idx);
    }
    _updateTargetDurationWidgetBounds();
    m_spinTotalParts->setValue(qBound(1, cfg.totalParts, 60));
    m_spinNumberOfBegins->setValue(qBound(1, cfg.numberOfBegins, 12));
    m_spinMinSecBegin->setValue(qBound(3, cfg.minSecBegin, 60));
    if (m_chkFlashForwardBegins) m_chkFlashForwardBegins->setChecked(cfg.enableFlashForwardBegins);
    if (m_spinIntenseVersions) m_spinIntenseVersions->setValue(qBound(1, cfg.intenseSceneVersions, 4));
    m_spinDialoguePct->setValue(cfg.dialoguePct);
    m_spinSilentEmotionPct->setValue(cfg.silentEmotionPct);
    m_spinEnvProductPct->setValue(cfg.environmentDetailPct);
    m_spinOtherActionPct->setValue(cfg.otherActionPct);

    if (const int idx = m_comboStyle->findData(cfg.styleId); idx >= 0)
    {
        m_comboStyle->setCurrentIndex(idx);
    }
    if (cfg.styleId.trimmed().toLower() == QLatin1String("realistic"))
    {
        m_realisticThreeDOnlyPref = cfg.threeDOnly;
    }
    m_chkThreeDOnly->setChecked(cfg.effectiveThreeDOnly());
    m_chkReviewStage->setChecked(cfg.reviewStage);
    m_chkHumanValidate->setChecked(cfg.humanValidate3dFirst);
    if (m_chkUseNativeFlowAudio)
    {
        m_chkUseNativeFlowAudio->setChecked(cfg.useNativeFlowAudio);
    }
    if (m_chkAddSubtitles)
    {
        m_chkAddSubtitles->setChecked(cfg.addSubtitles);
    }
    m_chkFashionUpgrade->setChecked(cfg.fashionUpgradeEnabled);
    m_chkShowPradizePrice->setChecked(cfg.showPradizePrice);
    m_chkShowPradizePrice->setEnabled(cfg.fashionUpgradeEnabled);
    m_listPradizeProducts->setEnabled(cfg.fashionUpgradeEnabled);

    m_spinImageRetries->setValue(cfg.imageRetryLimit);
    m_spinVideoRetries->setValue(cfg.videoRetryLimit);
    m_spinExtraWarningTakes->setValue(cfg.extraWarningTakes);
    if (m_spinPolicyFallbackAfter)
    {
        m_spinPolicyFallbackAfter->setValue(cfg.policyFallbackAfterAttempts);
    }
    m_spinTotalTweaks->setValue(cfg.totalRetryAfterTweakLimit);

    _populateCliCombos();
    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    for (auto it = m_videoGenChecks.cbegin(); it != m_videoGenChecks.cend(); ++it)
    {
        const bool defOn = allGens.value(it.key()) && allGens.value(it.key())->defaultUsageWeight() > 0;
        it.value()->setChecked(cfg.videoGeneratorIds.isEmpty() ? defOn : cfg.videoGeneratorIds.contains(it.key()));
    }
    if (m_comboFaceExprGenerator)
    {
        int idx = cfg.preferredFaceVideoGeneratorId.isEmpty()
            ? 0
            : m_comboFaceExprGenerator->findData(cfg.preferredFaceVideoGeneratorId);
        if (idx < 0) idx = 0;
        m_comboFaceExprGenerator->setCurrentIndex(idx);
    }
    for (int i = 0; i < m_listPradizeProducts->count(); ++i)
    {
        auto *item = m_listPradizeProducts->item(i);
        item->setCheckState(cfg.selectedProductIds.contains(item->data(Qt::UserRole).toString())
                                ? Qt::Checked : Qt::Unchecked);
    }

    m_editScript->setPlainText(st.refinedScript.isEmpty() ? st.initialScript : st.refinedScript);
    m_labelScriptReviews->setText(tr("Script (Steps 1-2 — %1 review round(s))")
                                      .arg(st.scriptReviewHistory.size()));
    m_labelTweaksCounter->setText(tr("Retries after tweak: %1 / %2")
                                      .arg(st.totalTweaksUsed).arg(cfg.totalRetryAfterTweakLimit));

    m_updatingUi = false;
    _updatePsychologyTooltips();
    _updateProportionBadge();
    _updateThreeDOnlyState();
    _refreshCharactersAndScenesTables();
    _refreshFilmstrip();
}

void WidgetWorld3dStudio::_syncConfigFromUi()
{
    if (m_updatingUi || m_in3dReviewMode)
    {
        return;
    }
    auto &st = m_workflow->mutableState();
    auto &cfg = st.config;
    cfg.idea = m_editIdea->toPlainText().trimmed();
    cfg.openingIdea = m_editOpeningIdea->toPlainText().trimmed();
    cfg.socialNeedId = m_comboSocialNeed->currentData().toString();
    cfg.narrativeMechanismId = m_comboMechanism->currentData().toString();
    const int prevTargetSec = cfg.targetDurationSec;
    const int prevTotalParts = cfg.totalParts;
    const int spinSec = int(std::lround(m_spinTargetMinutes->value() * 60.0));
    if (cfg.hasStoryTemplate() && cfg.sourceTemplateDurationSec >= 15
        && std::abs(spinSec - cfg.sourceTemplateDurationSec) <= 1)
    {
        cfg.targetDurationSec = cfg.sourceTemplateDurationSec;
    }
    else
    {
        cfg.targetDurationSec = qMax(cfg.minTargetDurationSec(), spinSec);
    }
    cfg.totalParts = m_spinTotalParts->value();
    if (cfg.hasStoryTemplate() && m_storyTemplateStore
        && (cfg.targetDurationSec != prevTargetSec || cfg.totalParts != prevTotalParts))
    {
        StoryTemplates::VideoStoryTemplate tpl;
        if (m_storyTemplateStore->loadTemplate(cfg.sourceStoryTemplateId, &tpl))
        {
            cfg.storyTemplateDnaBrief = tpl.buildWorld3dStoryDnaBrief(cfg.totalParts, cfg.targetDurationSec);
        }
    }
    cfg.numberOfBegins = m_spinNumberOfBegins->value();
    cfg.minSecBegin = m_spinMinSecBegin->value();
    if (m_chkFlashForwardBegins) cfg.enableFlashForwardBegins = m_chkFlashForwardBegins->isChecked();
    if (m_spinIntenseVersions) cfg.intenseSceneVersions = m_spinIntenseVersions->value();
    cfg.dialoguePct = m_spinDialoguePct->value();
    cfg.silentEmotionPct = m_spinSilentEmotionPct->value();
    cfg.environmentDetailPct = m_spinEnvProductPct->value();
    cfg.otherActionPct = m_spinOtherActionPct->value();
    cfg.styleId = m_comboStyle->currentData().toString();
    cfg.threeDOnly = (cfg.styleId.trimmed().toLower() != QLatin1String("realistic"))
        ? true
        : m_chkThreeDOnly->isChecked();
    cfg.reviewStage = m_chkReviewStage->isChecked();
    cfg.humanValidate3dFirst = m_chkHumanValidate->isChecked();
    cfg.useNativeFlowAudio = m_chkUseNativeFlowAudio ? m_chkUseNativeFlowAudio->isChecked() : true;
    cfg.addSubtitles = m_chkAddSubtitles ? m_chkAddSubtitles->isChecked() : true;
    cfg.fashionUpgradeEnabled = m_chkFashionUpgrade->isChecked();
    cfg.showPradizePrice = m_chkShowPradizePrice->isChecked();
    cfg.scriptCliName = m_comboScriptCli->currentText();
    cfg.sceneBreakdownCliName = m_comboSceneCli->currentText();
    cfg.reviewCliName = m_comboReviewCli->currentText();
    cfg.threeDGenCliName = m_comboThreeDCli->currentText();
    cfg.imageRegenCliName = m_comboImageCli->currentText();
    cfg.qaCliName = m_comboQaCli->currentText();
    cfg.policyFallbackCliName = m_comboPolicyFallbackCli
        ? m_comboPolicyFallbackCli->currentData().toString()
        : QString{};
    cfg.preferredFaceVideoGeneratorId = m_comboFaceExprGenerator
        ? m_comboFaceExprGenerator->currentData().toString()
        : QString{};
    cfg.imageRetryLimit = m_spinImageRetries->value();
    cfg.videoRetryLimit = m_spinVideoRetries->value();
    cfg.extraWarningTakes = m_spinExtraWarningTakes->value();
    cfg.policyFallbackAfterAttempts = m_spinPolicyFallbackAfter
        ? m_spinPolicyFallbackAfter->value()
        : 2;
    cfg.totalRetryAfterTweakLimit = m_spinTotalTweaks->value();

    cfg.videoGeneratorIds.clear();
    for (auto it = m_videoGenChecks.cbegin(); it != m_videoGenChecks.cend(); ++it)
    {
        if (it.value()->isChecked())
        {
            cfg.videoGeneratorIds << it.key();
        }
    }

    cfg.selectedProductIds.clear();
    for (int i = 0; i < m_listPradizeProducts->count(); ++i)
    {
        auto *item = m_listPradizeProducts->item(i);
        if (item->checkState() == Qt::Checked)
        {
            cfg.selectedProductIds << item->data(Qt::UserRole).toString();
        }
    }

    // Persist CLI preferences in QSettings
    QSettings settings;
    settings.beginGroup(SETTINGS_GROUP);
    settings.setValue(QStringLiteral("script"), cfg.scriptCliName);
    settings.setValue(QStringLiteral("scenes"), cfg.sceneBreakdownCliName);
    settings.setValue(QStringLiteral("review"), cfg.reviewCliName);
    settings.setValue(QStringLiteral("threeD"), cfg.threeDGenCliName);
    settings.setValue(QStringLiteral("image"), cfg.imageRegenCliName);
    settings.setValue(QStringLiteral("qa"), cfg.qaCliName);
    settings.setValue(QStringLiteral("policyFallback"), cfg.policyFallbackCliName);
    settings.setValue(QStringLiteral("preferredFaceGen"), cfg.preferredFaceVideoGeneratorId);
    settings.endGroup();

    const QString editedScript = m_editScript->toPlainText().trimmed();
    if (!editedScript.isEmpty() && editedScript != st.refinedScript)
    {
        st.refinedScript = editedScript;
    }
}

void WidgetWorld3dStudio::_updatePsychologyTooltips()
{
    const auto &need = World3d::socialNeedById(m_comboSocialNeed->currentData().toString());
    m_comboSocialNeed->setToolTip(need.toolTip);
    m_labelSocialNeedHint->setText(tr("Fear: %1  |  Arc: %2  |  Reward: %3")
                                       .arg(need.underlyingFear, need.emotionalArc, need.reward));

    const auto &mech = World3d::narrativeMechanismById(m_comboMechanism->currentData().toString());
    m_comboMechanism->setToolTip(mech.toolTip);
    m_labelMechanismHint->setText(tr("%1  |  Needs: %2  |  Angle: %3")
                                      .arg(mech.drivesEngagement, mech.primaryNeeds, mech.femaleAudienceAngle));

    const auto &style = World3d::styleById(m_comboStyle->currentData().toString());
    m_comboStyle->setToolTip(style.toolTip);
    m_labelStyleHint->setText(style.toolTip);
}

void WidgetWorld3dStudio::_updateProportionBadge()
{
    const int total = m_spinDialoguePct->value() + m_spinSilentEmotionPct->value()
                      + m_spinEnvProductPct->value() + m_spinOtherActionPct->value();
    if (total == 100)
    {
        m_labelProportionSum->setText(tr("Total: 100% ✓"));
        m_labelProportionSum->setStyleSheet(QStringLiteral("color: #15803d; font-weight: 700;"));
    }
    else
    {
        m_labelProportionSum->setText(tr("Total: %1% (adjust to equal 100%)").arg(total));
        m_labelProportionSum->setStyleSheet(QStringLiteral("color: #dc2626; font-weight: 700;"));
    }
}

void WidgetWorld3dStudio::_updateThreeDOnlyState()
{
    const QString styleId = m_comboStyle
        ? m_comboStyle->currentData().toString().trimmed().toLower()
        : QStringLiteral("realistic");
    const bool isRealistic = (styleId == QLatin1String("realistic"));

    if (!isRealistic)
    {
        if (m_chkThreeDOnly->isEnabled())
        {
            m_realisticThreeDOnlyPref = m_chkThreeDOnly->isChecked();
        }
        m_chkThreeDOnly->blockSignals(true);
        m_chkThreeDOnly->setChecked(true);
        m_chkThreeDOnly->blockSignals(false);
        m_chkThreeDOnly->setEnabled(false);
        m_chkThreeDOnly->setToolTip(tr(
            "Locked ON for non-Realistic styles (only 'Realistic' supports Step 7 image & video regeneration)."));
    }
    else
    {
        const bool wasLocked = !m_chkThreeDOnly->isEnabled();
        m_chkThreeDOnly->setEnabled(true);
        if (wasLocked)
        {
            m_chkThreeDOnly->blockSignals(true);
            m_chkThreeDOnly->setChecked(m_realisticThreeDOnlyPref);
            m_chkThreeDOnly->blockSignals(false);
        }
        else if (!m_updatingUi)
        {
            m_realisticThreeDOnlyPref = m_chkThreeDOnly->isChecked();
        }
        m_chkThreeDOnly->setToolTip(tr(
            "Skip Step 7 realistic image & video regeneration and keep the Step 6 3D voiced video."));
    }

    const bool only3d = m_chkThreeDOnly->isChecked();
    m_chkHumanValidate->setEnabled(!only3d && !m_busy);
    if (m_chkUseNativeFlowAudio) m_chkUseNativeFlowAudio->setEnabled(!only3d && !m_busy);
    m_videoGeneratorsContainer->setEnabled(!only3d);
    m_comboImageCli->setEnabled(!only3d);
    if (m_comboPolicyFallbackCli) m_comboPolicyFallbackCli->setEnabled(!only3d);
    if (m_comboFaceExprGenerator) m_comboFaceExprGenerator->setEnabled(!only3d);
    m_spinImageRetries->setEnabled(!only3d);
    m_spinVideoRetries->setEnabled(!only3d);
    if (m_spinPolicyFallbackAfter) m_spinPolicyFallbackAfter->setEnabled(!only3d);
    m_spinTotalTweaks->setEnabled(!only3d);

    if (!m_updatingUi)
    {
        auto &config = m_workflow->mutableState().config;
        config.styleId = styleId;
        config.threeDOnly = only3d;
        _updateBeginAndPartControls();
    }
}

void WidgetWorld3dStudio::_updateSaveFinalLabel()
{
    const int part = _selectedTargetPartNumber();
    if (part > 0)
        m_btnSaveFinal->setText(tr("✅ Save Final Creative — Part %1").arg(part));
    else if (m_spinTotalParts->value() > 1)
        m_btnSaveFinal->setText(tr("✅ Save Final Creative — All Parts Combined"));
    else
        m_btnSaveFinal->setText(tr("✅ Save Final Creative — Full Video"));
}

void WidgetWorld3dStudio::_updateBeginAndPartControls()
{
    if (m_spinMinSecBegin && m_spinNumberOfBegins)
    {
        m_spinMinSecBegin->setEnabled(m_spinNumberOfBegins->value() > 1);
    }
    if (m_spinIntenseVersions && m_chkFlashForwardBegins)
    {
        m_spinIntenseVersions->setEnabled(m_chkFlashForwardBegins->isChecked());
    }

    const auto &st = m_workflow->state();
    const int parts = qMax(1, m_spinTotalParts ? m_spinTotalParts->value() : st.config.totalParts);
    if (m_btnGenerateExtraBegins)
        m_btnGenerateExtraBegins->setEnabled(!m_busy && !st.scenes.isEmpty());

    if (m_comboActivePart)
    {
        const int prevData = m_comboActivePart->currentIndex() < 0 ? 1 : m_comboActivePart->currentData().toInt();
        m_comboActivePart->blockSignals(true);
        m_comboActivePart->clear();
        if (parts <= 1)
        {
            m_comboActivePart->addItem(tr("Full Video"), 0);
        }
        else
        {
            for (int p = 1; p <= parts; ++p)
            {
                const bool ready = m_workflow->isPartComplete(p);
                const QString sc = st.partFinalizedShortCodes.value(p);
                QString lbl = tr("Part %1 / %2").arg(p).arg(parts);
                if (!sc.isEmpty()) lbl += tr(" (Saved: %1)").arg(sc);
                else if (ready) lbl += tr(" (Ready)");
                else if (st.config.humanValidate3dFirst && !st.config.effectiveThreeDOnly()
                         && !st.previewRevisions.value(p).isEmpty())
                    lbl += st.approved3dRevisions.value(p) == st.previewRevisions.value(p)
                        ? tr(" (3D approved)") : tr(" (Review 3D)");
                else lbl += tr(" (Pending)");
                m_comboActivePart->addItem(lbl, p);
            }
            m_comboActivePart->addItem(tr("Full Combined (Parts 1-%1)").arg(parts), 0);
        }
        int idx = m_comboActivePart->findData(prevData);
        if (idx < 0) idx = 0; // Default to Part 1 when parts > 1
        m_comboActivePart->setCurrentIndex(idx);
        m_comboActivePart->blockSignals(false);
        _updateSaveFinalLabel();
    }

    const int nextPart = _nextUnfinishedPart();
    m_btnRunAll->setText(nextPart > 0
        ? tr("▶ Run / Resume Part %1/%2").arg(nextPart).arg(parts)
        : tr("All parts generated"));
    m_btnRunAll->setEnabled(!m_busy && nextPart > 0);

    if (m_comboSelectedBegin && m_btnPreviewBegin)
    {
        const int reviewNumber = m_comboSelectedBegin->currentData().toInt();
        m_comboSelectedBegin->blockSignals(true);
        m_comboSelectedBegin->clear();
        for (const auto &bv : st.beginVariants)
        {
            QString decision;
            if (bv.decision == World3d::OpeningDecision::Approved) decision = tr(" • Approved");
            else if (bv.decision == World3d::OpeningDecision::Rejected) decision = tr(" • Rejected");
            m_comboSelectedBegin->addItem(
                tr("%1 (%2s — %3 scenes)%4%5")
                    .arg(bv.label)
                    .arg(bv.totalDurationSec(), 0, 'f', 1)
                    .arg(bv.scenes.size())
                    .arg(decision, bv.hookAngle.isEmpty() ? QString{} : QStringLiteral(" • %1").arg(bv.hookAngle.left(40))),
                bv.variantIndex);
        }
        const bool hasOpenings = !st.beginVariants.isEmpty();
        if (hasOpenings)
        {
            const int reviewed = m_comboSelectedBegin->findData(reviewNumber);
            m_comboSelectedBegin->setCurrentIndex(reviewed >= 0 ? reviewed : qMax(0, st.activeBeginIndex()));
        }
        m_comboSelectedBegin->setEnabled(hasOpenings && !m_busy);
        m_btnPreviewBegin->setEnabled(hasOpenings);
        m_comboSelectedBegin->blockSignals(false);
        _updateOpeningReviewControls();
    }
    _update3dReviewMode();
}

void WidgetWorld3dStudio::_updateOpeningReviewControls()
{
    const auto &openings = m_workflow->state().beginVariants;
    const int index = m_comboSelectedBegin->currentIndex();
    const bool valid = index >= 0 && index < openings.size();
    const auto decision = valid ? openings[index].decision : World3d::OpeningDecision::Pending;
    m_btnApproveOpening->setText(decision == World3d::OpeningDecision::Approved
        ? tr("Remove approval") : tr("Approve opening"));
    m_btnRejectOpening->setText(decision == World3d::OpeningDecision::Rejected
        ? tr("Restore opening") : tr("Reject opening"));
    m_btnApproveOpening->setEnabled(!m_busy && valid && decision != World3d::OpeningDecision::Rejected);
    m_btnRejectOpening->setEnabled(!m_busy && valid);
    m_btnExportOpenings->setEnabled(!m_busy && std::any_of(openings.cbegin(), openings.cend(), [](const auto &opening) {
        return opening.decision == World3d::OpeningDecision::Approved;
    }));
}

int WidgetWorld3dStudio::_pending3dReviewPart() const
{
    const auto &state = m_workflow->state();
    if (!state.config.humanValidate3dFirst || state.config.effectiveThreeDOnly()) return 0;
    const int part = _nextUnfinishedPart();
    if (part == 0 || !QFileInfo::exists(state.partPreview3dPaths.value(part))) return 0;
    const auto revision = state.previewRevisions.value(part);
    return revision.isEmpty() || state.approved3dRevisions.value(part) != revision ? part : 0;
}

void WidgetWorld3dStudio::_setSetupTabReadOnly(bool readOnly, int pendingPart)
{
    if (m_labelSetupReadOnlyBanner)
    {
        m_labelSetupReadOnlyBanner->setVisible(readOnly);
        if (readOnly)
        {
            m_labelSetupReadOnlyBanner->setText(tr(
                "Setup is read-only while Part %1/%2 awaits 3D approval — you can view and copy-paste your idea, "
                "direction, and settings here. Open Tab 4 (Filmstrip, QA & Save) to approve or review the 3D preview.")
                .arg(pendingPart).arg(m_workflow->state().config.totalParts));
        }
    }

    // Keep text fields enabled and read-only so the user can highlight and copy-paste freely.
    if (m_editIdea)
    {
        m_editIdea->setEnabled(true);
        m_editIdea->setReadOnly(readOnly || m_busy);
    }
    if (m_editOpeningIdea)
    {
        m_editOpeningIdea->setEnabled(true);
        m_editOpeningIdea->setReadOnly(readOnly || m_busy);
    }

    const bool editable = !readOnly;
    auto setEn = [&](QWidget *w, bool on) {
        if (w) w->setEnabled(on);
    };
    setEn(m_comboStoryTemplate, editable);
    setEn(m_comboSocialNeed, editable);
    setEn(m_comboMechanism, editable);
    setEn(m_spinTargetMinutes, editable);
    setEn(m_spinTotalParts, editable);
    setEn(m_spinNumberOfBegins, editable);
    setEn(m_spinDialoguePct, editable);
    setEn(m_spinSilentEmotionPct, editable);
    setEn(m_spinEnvProductPct, editable);
    setEn(m_spinOtherActionPct, editable);
    setEn(m_comboStyle, editable);
    setEn(m_chkAddSubtitles, editable);
    setEn(m_chkFashionUpgrade, editable);
    setEn(m_comboScriptCli, editable);
    setEn(m_comboSceneCli, editable);
    setEn(m_comboReviewCli, editable);
    setEn(m_comboThreeDCli, editable);
    setEn(m_comboQaCli, editable);

    if (readOnly)
    {
        setEn(m_spinMinSecBegin, false);
        setEn(m_chkFlashForwardBegins, false);
        setEn(m_spinIntenseVersions, false);
        setEn(m_chkThreeDOnly, false);
        setEn(m_chkReviewStage, false);
        setEn(m_chkHumanValidate, false);
        setEn(m_chkUseNativeFlowAudio, false);
        setEn(m_chkShowPradizePrice, false);
        setEn(m_listPradizeProducts, false);
        setEn(m_videoGeneratorsContainer, false);
        setEn(m_comboImageCli, false);
        setEn(m_comboPolicyFallbackCli, false);
        setEn(m_comboFaceExprGenerator, false);
        setEn(m_spinImageRetries, false);
        setEn(m_spinVideoRetries, false);
        setEn(m_spinPolicyFallbackAfter, false);
        setEn(m_spinTotalTweaks, false);
    }
    else
    {
        const QString styleId = m_comboStyle
            ? m_comboStyle->currentData().toString().trimmed().toLower()
            : QStringLiteral("realistic");
        const bool isRealistic = (styleId == QLatin1String("realistic"));
        const bool only3d = !isRealistic || (m_chkThreeDOnly && m_chkThreeDOnly->isChecked());
        const bool fashionOn = m_chkFashionUpgrade && m_chkFashionUpgrade->isChecked();

        setEn(m_spinMinSecBegin, m_spinNumberOfBegins && m_spinNumberOfBegins->value() > 1);
        setEn(m_chkFlashForwardBegins, true);
        setEn(m_spinIntenseVersions, m_chkFlashForwardBegins && m_chkFlashForwardBegins->isChecked());
        setEn(m_chkThreeDOnly, isRealistic);
        setEn(m_chkReviewStage, !m_busy);
        setEn(m_chkHumanValidate, !only3d && !m_busy);
        setEn(m_chkUseNativeFlowAudio, !only3d && !m_busy);
        setEn(m_chkShowPradizePrice, fashionOn);
        setEn(m_listPradizeProducts, fashionOn);
        setEn(m_videoGeneratorsContainer, !only3d);
        setEn(m_comboImageCli, !only3d);
        setEn(m_comboPolicyFallbackCli, !only3d);
        setEn(m_comboFaceExprGenerator, !only3d);
        setEn(m_spinImageRetries, !only3d);
        setEn(m_spinVideoRetries, !only3d);
        setEn(m_spinPolicyFallbackAfter, !only3d);
        setEn(m_spinTotalTweaks, !only3d);
    }
}

void WidgetWorld3dStudio::_update3dReviewMode()
{
    const int part = _pending3dReviewPart();
    const bool enteringReview = (part > 0 && !m_in3dReviewMode);
    m_in3dReviewMode = (part > 0);

    m_filmstripPages->setCurrentIndex(part > 0 ? 1 : 0);
    // Keep Tab 0 (Setup & Inputs) accessible in read-only mode so the user can view and copy-paste
    // their idea, story direction, and settings even while a 3D preview awaits approval.
    m_tabs->setTabEnabled(0, true);
    for (int tab = 1; tab < 3; ++tab)
        m_tabs->setTabEnabled(tab, part == 0);
    _setSetupTabReadOnly(part > 0, part);

    if (m_btnWriteStoryOnly) m_btnWriteStoryOnly->setEnabled(!m_busy && part == 0);
    m_btnStoryLab->setEnabled(!m_busy && part == 0);
    m_btnRunAll->setEnabled(!m_busy && part == 0 && _nextUnfinishedPart() > 0);
    m_btnOpen3dReview->setEnabled(!m_busy);
    _updateFinishedPreview();
    if (part > 0)
    {
        m_labelReviewPart->setText(tr("Part %1/%2 is ready for 3D review")
            .arg(part).arg(m_workflow->state().config.totalParts));
        const int curTab = m_tabs->currentIndex();
        if (enteringReview || curTab == 1 || curTab == 2)
        {
            m_tabs->setCurrentIndex(3);
        }
        if (!m_busy)
        {
            const QString status = tr("Part %1 • Awaiting 3D approval").arg(part);
            m_labelStage->setText(status);
            m_progressBar->setValue(6);
            m_progressBar->setFormat(status);
        }
    }
    else if (!m_busy && m_workflow->state().stage == QLatin1String("PAUSED_FLOW"))
    {
        m_labelStage->setText(tr("Paused — check dialogue generation"));
        m_progressBar->setValue(7);
        m_progressBar->setFormat(tr("Check the log, then click Run / Resume to retry this scene with Google Flow"));
    }
    emit reviewControlsChanged();
}

void WidgetWorld3dStudio::_updateFinishedPreview()
{
    const auto &state = m_workflow->state();
    const int previous = m_finishedPart;
    m_finishedPart = 0;
    QDateTime newest;
    QString path;
    for (int part = 1; part <= state.config.totalParts; ++part)
    {
        const QString file = m_workflow->finishedPartPath(part);
        if (file.isEmpty()) continue;
        const auto modified = QFileInfo(file).lastModified();
        if (m_finishedPart == 0 || modified >= newest)
        {
            newest = modified;
            path = file;
            m_finishedPart = part;
        }
    }
    m_btnPreviewFinished->setEnabled(m_finishedPart > 0);
    const bool ready = !m_busy && !m_in3dReviewMode && m_finishedPart > 0
        && state.stage == QLatin1String("ASSEMBLED");
    const bool highlight = ready && QSettings().value(previewOpenedKey(path)).toDateTime() != newest;
    if (highlight)
    {
        m_btnPreviewFinished->setText(tr("▶ Watch Part %1").arg(m_finishedPart));
        if (!m_finishedPulse->isActive())
        {
            m_btnPreviewFinished->setStyleSheet(watchButtonStyle(true));
            m_finishedPulse->start();
        }
    }
    else if (m_finishedPulse->isActive())
    {
        m_finishedPulse->stop();
        m_btnPreviewFinished->setStyleSheet({});
        m_btnPreviewFinished->setText(tr("Preview finished…"));
    }
    if (ready)
    {
        m_labelStage->setText(tr("Part %1/%2 finished").arg(m_finishedPart).arg(state.config.totalParts));
        m_progressBar->setValue(m_progressBar->maximum());
        m_progressBar->setFormat(highlight
            ? tr("Click “Watch Part %1” to review the finished video").arg(m_finishedPart)
            : tr("Part %1 finished • Use Preview finished to watch again").arg(m_finishedPart));
    }
    else if (previous && !m_busy && !m_in3dReviewMode)
    {
        m_labelStage->setText(tr("3D World Studio — Ready"));
        m_progressBar->setValue(0);
        m_progressBar->setFormat(tr("Idle"));
    }
}

void WidgetWorld3dStudio::_openStoryLab()
{
    if (m_busy || m_projectDir.isEmpty()) return;
    _syncConfigFromUi();
    const QString project = m_projectDir;
    const auto empty = [this]() {
        const auto &state = m_workflow->state();
        return state.scenes.isEmpty() && state.initialScript.isEmpty() && state.refinedScript.isEmpty()
               && state.beginVariants.isEmpty();
    };
    DialogStoryLab dialog(m_workflow->state().config, project, empty(), this);
    if (dialog.exec() != QDialog::Accepted || project != m_projectDir || !empty() || m_busy) return;

    const auto row = dialog.selection();
    const auto topic = row.value("topic").toObject();
    const auto settings = row.value("settings").toObject();
    auto state = m_workflow->state();
    auto &cfg = state.config;
    const int parts = settings.value("parts").toInt();
    const int seconds = settings.value("seconds").toInt();
    const auto idea = topic.value("idea").toString().trimmed();
    const auto need = topic.value("need").toString();
    const auto mechanism = topic.value("mechanism").toString();
    const auto script = row.value("script").toString().trimmed();
    if (parts < 1 || parts > 60 || seconds < cfg.minTargetDurationSec() || seconds > 10800 || idea.isEmpty() || script.isEmpty()
        || m_comboSocialNeed->findData(need) < 0 || m_comboMechanism->findData(mechanism) < 0
        || script.count(QStringLiteral("=== PART ")) != parts)
    {
        QMessageBox::warning(this, tr("Story Lab"), tr("The selected script or its settings are incompatible with this project."));
        return;
    }
    if ((idea != cfg.idea || parts != cfg.totalParts || seconds != cfg.targetDurationSec
         || need != cfg.socialNeedId || mechanism != cfg.narrativeMechanismId
         || topic.value("direction").toString(cfg.openingIdea) != cfg.openingIdea)
        && QMessageBox::question(this, tr("Import story settings"),
             tr("Use this script’s idea, story direction, social need, mechanism, duration and part count? "
                "Your current clip proportions and rendering settings will be kept.")) != QMessageBox::Yes) return;
    cfg.idea = idea;
    cfg.openingIdea = topic.value("direction").toString(cfg.openingIdea);
    cfg.socialNeedId = need;
    cfg.narrativeMechanismId = mechanism;
    cfg.totalParts = parts;
    cfg.targetDurationSec = seconds;
    state.title = row.value("title").toString();
    state.hookText = row.value("hook").toString();
    state.postDescription = row.value("description").toString();
    state.initialScript = state.refinedScript = script;
    state.stage = QStringLiteral("SCRIPT_REVIEW");
    state.scriptReviewHistory = {{QStringLiteral("story_lab"), 1, true,
        tr("Selected %1 in Story Lab (%2/100)").arg(row.value("mode").toString()).arg(row.value("score").toDouble()),
        QString::fromUtf8(QJsonDocument(row.value("reviews").toObject()).toJson(QJsonDocument::Compact))}};
    if (!state.saveToFile(m_workflow->manifestPath()))
    {
        QMessageBox::warning(this, tr("Story Lab"), tr("Could not save this script to the project."));
        return;
    }
    m_workflow->setState(state);
    m_tabs->setCurrentIndex(1);
    _appendLog(tr("Script saved. Run / Resume will continue with the scene breakdown."));
}

void WidgetWorld3dStudio::_openFinishedPreview()
{
    struct Cut
    {
        QString label;
        QString path;
        QStringList clips;
    };
    QList<Cut> cuts;
    int initialCut = 0;
    const auto &state = m_workflow->state();
    for (int part = 1; part <= state.config.totalParts; ++part)
    {
        const auto path = m_workflow->finishedPartPath(part);
        if (path.isEmpty()) continue;
        if (part == m_finishedPart) initialCut = int(cuts.size());
        const QString label = tr("Part %1").arg(part);
        const int active = state.activeBeginIndex();
        if (part != 1 || active < 0 || state.beginVariants.size() <= 1)
        {
            cuts.append({label, path, {}});
            continue;
        }

        const auto &opening = state.beginVariants[active];
        cuts.append({tr("Part 1 — %1").arg(opening.label), path, {}});
        for (int i = 0; i < state.beginVariants.size(); ++i)
        {
            if (i == active) continue;
            const auto clips = m_workflow->finishedOpeningClips(i);
            if (!clips.isEmpty())
                cuts.append({tr("Part 1 — %1").arg(state.beginVariants[i].label), {}, clips});
        }
    }
    if (state.config.totalParts > 1)
    {
        const auto combined = m_workflow->finishedPartPath(0);
        if (!combined.isEmpty()) cuts.append({tr("Full combined video"), combined, {}});
    }
    if (cuts.isEmpty()) return;

    stopPlayback();
    auto directory = std::make_shared<QTemporaryDir>();
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("dialogWorld3dFinishedPreview"));
    dialog.setWindowTitle(tr("Preview finished videos"));
    const auto screenSize = screen()->availableGeometry().size();
    dialog.resize(qMin(980, screenSize.width() - 48), qMin(940, screenSize.height() - 48));

    auto *layout = new QVBoxLayout(&dialog);
    auto *choices = new QComboBox(&dialog);
    choices->setObjectName(QStringLiteral("comboWorld3dFinishedCut"));
    for (const auto &cut : cuts) choices->addItem(cut.label);
    choices->setCurrentIndex(initialCut);
    layout->addWidget(choices);

    auto *player = addPreviewPlayer(&dialog, layout);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);
    connect(player, &QMediaPlayer::errorOccurred, status,
        [status](QMediaPlayer::Error, const QString &error) { status->setText(error); });
    auto *close = new QPushButton(tr("Close"), &dialog);
    layout->addWidget(close, 0, Qt::AlignRight);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    QCoro::Task<void> previewTask;
    const auto playCut = [&](int index) {
        const auto &cut = cuts[index];
        const QString filename = QStringLiteral("cut_%1.mp4").arg(index);
        const QString cached = directory->filePath(filename);
        const QString path = cut.path.isEmpty() ? cached : cut.path;
        status->clear();
        if (QFileInfo::exists(path))
        {
            player->setSource(QUrl::fromLocalFile(path));
            player->play();
            return;
        }

        player->setSource({});
        if (!directory->isValid() || cut.clips.isEmpty())
        {
            status->setText(tr("The preview file is unavailable."));
            return;
        }
        choices->setEnabled(false);
        status->setText(tr("Assembling this opening with the rest of Part 1…"));
        previewTask = assembleOpeningPreview(cut.clips, filename, directory, player, choices, status);
    };
    connect(choices, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, playCut);
    const QString path = cuts[initialCut].path;
    QSettings().setValue(previewOpenedKey(path), QFileInfo(path).lastModified());
    _updateFinishedPreview();
    playCut(initialCut);
    dialog.exec();
    player->setSource({});
}

void WidgetWorld3dStudio::_open3dReview()
{
    const int part = _pending3dReviewPart();
    if (m_busy || part == 0) return;

    stopPlayback();
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("dialogWorld3dReview"));
    dialog.setWindowTitle(tr("3D Review • Part %1").arg(part));
    const auto screenSize = screen()->availableGeometry().size();
    dialog.resize(qMin(980, screenSize.width() - 48), qMin(940, screenSize.height() - 48));

    auto *layout = new QVBoxLayout(&dialog);
    auto *previewBar = new QHBoxLayout();
    auto *previews = new QComboBox(&dialog);
    previews->setObjectName(QStringLiteral("comboWorld3dReviewPreview"));
    previewBar->addWidget(previews, 1);
    auto *playFullPart = new QCheckBox(tr("Play full Part 1 with this opening"), &dialog);
    playFullPart->setObjectName(QStringLiteral("checkWorld3dPlayFullPartWithOpening"));
    playFullPart->setChecked(true);
    playFullPart->setToolTip(tr(
        "When checked, selecting any Begin immediately plays the whole Part 1 starting with that opening "
        "(cached for instant switching). Uncheck to play only the opening clip."));
    playFullPart->setVisible(part == 1 && !m_workflow->state().beginVariants.isEmpty());
    previewBar->addWidget(playFullPart);
    layout->addLayout(previewBar);
    auto *player = addPreviewPlayer(&dialog, layout);

    auto *openingActions = new QHBoxLayout();
    auto *approveOpening = new QPushButton(tr("Approve opening"), &dialog);
    auto *rejectOpening = new QPushButton(tr("Reject opening"), &dialog);
    auto *useOpening = new QPushButton(tr("Use in Part 1 preview"), &dialog);
    auto *more = new QPushButton(tr("Generate more openings…"), &dialog);
    for (auto *button : {approveOpening, rejectOpening, useOpening, more})
    {
        button->setVisible(part == 1);
        openingActions->addWidget(button);
    }
    layout->addLayout(openingActions);

    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    layout->addWidget(status);

    auto *progress = new QProgressBar(&dialog);
    progress->setObjectName(QStringLiteral("progressWorld3dReview"));
    progress->setTextVisible(true);
    progress->setFixedHeight(18);
    progress->setVisible(false);
    layout->addWidget(progress);

    bool quickAssembling = false;
    QString quickStatus;
    quint64 quickSeq = 0;
    QMap<int, QString> fullPartOpeningPaths;
    QCoro::Task<void> quickTask;
    QPointer<QDialog> dialogGuard(&dialog);

    const auto updateProgressBar = [progress, this, &quickAssembling](const QString &label) {
        if (!m_busy && !quickAssembling)
        {
            progress->setVisible(false);
            return;
        }
        progress->setVisible(true);
        QString cleaned = label;
        static const QRegularExpression kStepPrefix(
            QStringLiteral("^\\s*Step\\s+\\d+(?:[a-z])?(?:-\\d+)?\\s*/\\s*\\d+\\s*:?\\s*"),
            QRegularExpression::CaseInsensitiveOption);
        cleaned.remove(kStepPrefix);
        static const QRegularExpression kRatioRe(QStringLiteral("(\\d+)\\s*/\\s*(\\d+)"));
        const QRegularExpressionMatch m = kRatioRe.match(cleaned);
        if (m.hasMatch())
        {
            const int cur = m.captured(1).toInt();
            const int tot = m.captured(2).toInt();
            if (tot > 0 && cur >= 0 && cur <= tot)
            {
                progress->setRange(0, tot);
                progress->setValue(cur);
                progress->setFormat(QStringLiteral("%p% (%1/%2)").arg(cur).arg(tot));
                return;
            }
        }
        progress->setRange(0, 0);
        progress->setFormat({});
    };
    auto *actions = new QHBoxLayout();
    auto *refreshPreview = new QPushButton(tr("Refresh part preview"), &dialog);
    refreshPreview->setObjectName(QStringLiteral("buttonWorld3dRefreshReviewPreview"));
    auto *refreshPulse = new QTimer(&dialog);
    refreshPulse->setInterval(850);
    const QString refreshStyle = QStringLiteral(
        "QPushButton { background-color: %1; color: white; font-weight: 700; "
        "border: 1px solid #fbbf24; border-radius: 4px; padding: 4px 8px; }");
    const QString brightRefresh = refreshStyle.arg(QStringLiteral("#9a4a0d"));
    const QString dimRefresh = refreshStyle.arg(QStringLiteral("#64330e"));
    connect(refreshPulse, &QTimer::timeout, refreshPreview, [refreshPreview, brightRefresh, dimRefresh]() {
        refreshPreview->setStyleSheet(refreshPreview->styleSheet() == brightRefresh ? dimRefresh : brightRefresh);
    });
    const auto updateRefreshButton = [&](bool needed, bool canRefresh) {
        refreshPreview->setVisible(needed);
        refreshPreview->setEnabled(canRefresh);
        if (needed && canRefresh)
        {
            if (!refreshPulse->isActive())
            {
                refreshPreview->setStyleSheet(brightRefresh);
                refreshPulse->start();
            }
        }
        else
        {
            refreshPulse->stop();
            refreshPreview->setStyleSheet({});
        }
    };
    auto *stop = new QPushButton(tr("Stop"), &dialog);
    auto *close = new QPushButton(tr("Close"), &dialog);
    auto *approvePart = new QPushButton(tr("Approve 3D and generate Part %1").arg(part), &dialog);
    approvePart->setObjectName(QStringLiteral("buttonWorld3dApprovePart"));
    approvePart->setAutoDefault(false);
    for (auto *button : {refreshPreview, stop, close, approvePart})
        actions->addWidget(button);
    layout->addLayout(actions);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(stop, &QPushButton::clicked, this, &WidgetWorld3dStudio::_onStopClicked);

    std::function<void()> update;
    auto startQuickPart1Assembly = [&](int openingIndex, bool updateActivePart) {
        if (m_busy || part != 1 || !m_workflow->hasCurrentStage(1)) return;
        const auto &openings = m_workflow->state().beginVariants;
        if (openingIndex < 0 || openingIndex >= openings.size()) return;
        const quint64 seq = ++quickSeq;
        quickAssembling = true;
        quickStatus = tr("Assembling Full Part 1 with Begin %1…")
            .arg(openings[openingIndex].variantIndex);
        if (update) update();
        quickTask = [&, openingIndex, seq, updateActivePart]() -> QCoro::Task<void> {
            const auto res = co_await m_workflow->assemblePart1PreviewForOpening(openingIndex);
            if (!dialogGuard || seq != quickSeq) co_return;
            quickAssembling = false;
            quickStatus.clear();
            if (res.ok && QFileInfo::exists(res.outputPath))
            {
                fullPartOpeningPaths.insert(openingIndex, res.outputPath);
            }
            else if (!res.ok)
            {
                quickStatus = res.message;
            }
            Q_UNUSED(updateActivePart);
            if (update) update();
        }();
    };

    update = [&]() {
        const auto &state = m_workflow->state();
        const int selected = previews->currentData().toInt() - 1;
        const int active = state.activeBeginIndex();
        const auto &openings = state.beginVariants;
        const bool showingOpening = part == 1 && selected >= 0 && selected < openings.size();
        const auto decision = showingOpening ? openings[selected].decision : World3d::OpeningDecision::Pending;
        const bool rejected = decision == World3d::OpeningDecision::Rejected;
        const bool stageReady = m_workflow->hasCurrentStage(part);
        const bool current = !state.previewRevisions.value(part).isEmpty() && stageReady;
        const bool wantsFullOpeningCut = showingOpening && playFullPart->isChecked() && stageReady;
        QString path;
        if (showingOpening)
        {
            if (wantsFullOpeningCut)
            {
                path = (selected == active && current && QFileInfo::exists(state.partPreview3dPaths.value(part)))
                    ? state.partPreview3dPaths.value(part)
                    : fullPartOpeningPaths.value(selected);
            }
            else
            {
                path = openings[selected].preview3dPath;
            }
        }
        else
        {
            path = state.partPreview3dPaths.value(part);
        }
        const bool needsQuickOpeningBuild = wantsFullOpeningCut && !QFileInfo::exists(path) && !m_busy && !quickAssembling;
        const bool needsQuickActiveBuild = !showingOpening && part == 1 && !current && stageReady
            && active >= 0 && !m_busy && !quickAssembling;
        const bool playable = QFileInfo::exists(path) && (showingOpening || current);
        {
            const QSignalBlocker blocker(previews);
            previews->clear();
            const QString activeSuffix = (part == 1 && active >= 0 && active < openings.size())
                ? tr(" (Begin %1)").arg(openings[active].variantIndex)
                : QString{};
            previews->addItem(tr("Full Part %1 preview%2").arg(part).arg(activeSuffix), 0);
            if (part == 1)
            {
                for (int i = 0; i < openings.size(); ++i)
                {
                    const auto &opening = openings[i];
                    QString label = opening.label;
                    if (i == active) label += tr(" • In Part 1");
                    if (opening.decision == World3d::OpeningDecision::Approved) label += tr(" • Approved");
                    if (opening.decision == World3d::OpeningDecision::Rejected) label += tr(" • Rejected");
                    previews->addItem(label, i + 1);
                }
            }
            previews->setCurrentIndex(showingOpening ? selected + 1 : 0);
        }
        playFullPart->setVisible(part == 1 && !openings.isEmpty());
        playFullPart->setEnabled(!m_busy && !quickAssembling && showingOpening);
        const QUrl source = playable && !m_busy && !quickAssembling ? QUrl::fromLocalFile(path) : QUrl{};
        if (player->source() != source)
        {
            player->setSource(source);
            if (!source.isEmpty()) player->play();
        }
        previews->setEnabled(!m_busy && !quickAssembling);
        approveOpening->setText(decision == World3d::OpeningDecision::Approved
            ? tr("Remove approval") : tr("Approve opening"));
        rejectOpening->setText(rejected ? tr("Restore opening") : tr("Reject opening"));
        const bool openingClipPlayable = showingOpening && QFileInfo::exists(openings[selected].preview3dPath);
        approveOpening->setEnabled(!m_busy && !quickAssembling && showingOpening && (playable || openingClipPlayable) && !rejected);
        rejectOpening->setEnabled(!m_busy && !quickAssembling && showingOpening);
        useOpening->setEnabled(!m_busy && !quickAssembling && showingOpening && (playable || openingClipPlayable) && !rejected && selected != active);
        more->setEnabled(!m_busy && !quickAssembling && !state.scenes.isEmpty());
        updateRefreshButton(!current && !quickAssembling,
                            !m_busy && !quickAssembling && (part != 1 || openings.isEmpty() || active >= 0));
        stop->setVisible(m_busy);
        const bool watchingActiveFullPart = (!showingOpening && playable)
            || (wantsFullOpeningCut && selected == active && current && playable);
        approvePart->setEnabled(!m_busy && !quickAssembling && watchingActiveFullPart);
        if (m_busy) status->setText(m_labelStage->text());
        else if (quickAssembling) status->setText(quickStatus);
        else if (!quickStatus.isEmpty()) status->setText(quickStatus);
        else if (part == 1 && !openings.isEmpty() && active < 0)
            status->setText(tr("Restore an opening or generate a new one to review Part 1."));
        else if (!current) status->setText(tr("Next: click Refresh part preview, then review the updated cut."));
        else if (wantsFullOpeningCut) status->setText(tr("Playing Full Part 1 with this opening. Click Use in Part 1 preview to switch active opening, or Approve/Reject."));
        else if (showingOpening) status->setText(tr("Approve openings for export and reject openings to skip during realistic generation."));
        else status->setText(tr("Approving the full part starts realistic generation for this part and any openings you kept."));
        updateProgressBar(m_busy ? m_labelStage->text() : quickStatus);

        if (needsQuickOpeningBuild)
        {
            startQuickPart1Assembly(selected, false);
        }
        else if (needsQuickActiveBuild)
        {
            startQuickPart1Assembly(active, true);
        }
    };

    connect(this, &WidgetWorld3dStudio::reviewControlsChanged, &dialog, [&]() {
        if (!m_workflow->hasCurrentStage(part))
        {
            fullPartOpeningPaths.clear();
        }
        update();
    });
    connect(previews, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, update);
    connect(playFullPart, &QCheckBox::toggled, &dialog, update);
    connect(m_workflow, &World3d::World3dProductionWorkflow::stageProgress, &dialog,
        [status, updateProgressBar](int, int, const QString &label) {
            status->setText(label);
            updateProgressBar(label);
        });
    connect(approveOpening, &QPushButton::clicked, &dialog, [&]() {
        const int index = previews->currentData().toInt() - 1;
        const auto decision = m_workflow->state().beginVariants[index].decision == World3d::OpeningDecision::Approved
            ? World3d::OpeningDecision::Pending : World3d::OpeningDecision::Approved;
        const auto result = m_workflow->setOpeningDecision(index, decision);
        if (!result.ok) status->setText(result.message);
    });
    connect(rejectOpening, &QPushButton::clicked, &dialog, [&]() {
        const int index = previews->currentData().toInt() - 1;
        const auto decision = m_workflow->state().beginVariants[index].decision == World3d::OpeningDecision::Rejected
            ? World3d::OpeningDecision::Pending : World3d::OpeningDecision::Rejected;
        const auto result = m_workflow->setOpeningDecision(index, decision);
        if (!result.ok)
        {
            status->setText(result.message);
            return;
        }
        const int active = m_workflow->state().activeBeginIndex();
        if (part == 1 && active >= 0 && m_workflow->hasCurrentStage(1))
        {
            startQuickPart1Assembly(active, true);
        }
    });
    connect(useOpening, &QPushButton::clicked, &dialog, [&]() {
        const int index = previews->currentData().toInt() - 1;
        m_workflow->selectBeginVariant(index);
        if (part == 1 && m_workflow->hasCurrentStage(1))
        {
            startQuickPart1Assembly(index, true);
        }
    });
    connect(more, &QPushButton::clicked, &dialog, [&]() {
        bool ok = false;
        const int count = QInputDialog::getInt(&dialog, tr("Generate more openings"),
            tr("How many additional 3D openings?"), 2, 1, 5, 1, &ok);
        if (ok) m_activeTask = std::make_unique<QCoro::Task<void>>(_taskGenerateExtraBegins(count));
    });
    connect(refreshPreview, &QPushButton::clicked, &dialog, [&]() {
        previews->setCurrentIndex(0);
        const int active = m_workflow->state().activeBeginIndex();
        if (part == 1 && active >= 0 && m_workflow->hasCurrentStage(1))
        {
            startQuickPart1Assembly(active, true);
        }
        else if (m_workflow->hasCurrentStage(part))
        {
            m_activeTask = std::make_unique<QCoro::Task<void>>(_taskAssemble(true, part));
        }
        else
        {
            m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunStep6(-1, part));
        }
    });
    connect(approvePart, &QPushButton::clicked, &dialog, [&]() {
        const auto result = m_workflow->approve3dPart(part);
        _appendLog(result.message);
        if (result.ok) dialog.accept();
        else
        {
            status->setText(result.message);
            updateRefreshButton(true, true);
        }
    });

    update();
    if (dialog.exec() == QDialog::Accepted)
    {
        player->stop();
        player->setSource({});
        const int target = m_workflow->state().config.totalParts == 1 ? 0 : part;
        m_comboActivePart->setCurrentIndex(m_comboActivePart->findData(target));
        m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunFullPipeline(target));
    }
}

int WidgetWorld3dStudio::_nextUnfinishedPart() const
{
    const int parts = m_spinTotalParts->value();
    for (int part = 1; part <= parts; ++part)
    {
        if (!m_workflow->isPartComplete(part)) return part;
    }
    return 0;
}

int WidgetWorld3dStudio::_selectedTargetPartNumber() const
{
    if (!m_comboActivePart)
    {
        return (m_spinTotalParts && m_spinTotalParts->value() > 1) ? 1 : 0;
    }
    return m_comboActivePart->currentData().toInt();
}

void WidgetWorld3dStudio::_refreshCharactersAndScenesTables()
{
    const auto &st = m_workflow->state();

    m_tableCharacters->setRowCount(int(st.characters.size()));
    for (int i = 0; i < st.characters.size(); ++i)
    {
        const auto &ch = st.characters[i];
        m_tableCharacters->setItem(i, 0, new QTableWidgetItem(ch.id));
        m_tableCharacters->setItem(i, 1, new QTableWidgetItem(ch.name));
        m_tableCharacters->setItem(i, 2, new QTableWidgetItem(ch.role));

        auto *voiceCombo = new QComboBox(m_tableCharacters);
        for (const auto &opt : World3d::voiceOptions())
        {
            voiceCombo->addItem(opt.label, opt.voiceId);
        }
        if (const int vIdx = voiceCombo->findData(ch.voiceId); vIdx >= 0)
        {
            voiceCombo->setCurrentIndex(vIdx);
        }
        connect(voiceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, i, voiceCombo]() {
            auto &chars = m_workflow->mutableState().characters;
            if (i >= 0 && i < chars.size())
            {
                const QString vid = voiceCombo->currentData().toString();
                chars[i].voiceId = vid;
                chars[i].voiceLang = World3d::voiceOptionById(vid).lang;
                m_workflow->saveManifest();
            }
        });
        m_tableCharacters->setCellWidget(i, 3, voiceCombo);
        m_tableCharacters->setItem(i, 4, new QTableWidgetItem(ch.baseOutfit));
    }

    const World3d::ClipProportions props = World3d::computeClipProportions(st.scenes);
    m_labelActualProportions->setText(
        tr("Scenes: %1 | Runtime: %2s (%3 min) | Dialogue %4% • Silent Emotion %5% • Env/Product %6% • Other Action %7%")
            .arg(st.scenes.size())
            .arg(props.totalDurationSec, 0, 'f', 1)
            .arg(props.totalDurationSec / 60.0, 0, 'f', 2)
            .arg(props.dialoguePct(), 0, 'f', 0)
            .arg(props.silentEmotionPct(), 0, 'f', 0)
            .arg(props.environmentDetailPct(), 0, 'f', 0)
            .arg(props.otherActionPct(), 0, 'f', 0));

    m_tableScenes->setRowCount(int(st.scenes.size()));
    m_listSnapshotScenes->clear();
    for (int i = 0; i < st.scenes.size(); ++i)
    {
        const auto &sc = st.scenes[i];
        const double dur = sc.actualDurationSec > 0.2 ? sc.actualDurationSec : sc.targetDurationSec;
        m_tableScenes->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
        m_tableScenes->setItem(i, 1, new QTableWidgetItem(QStringLiteral("P%1").arg(sc.partNumber)));
        m_tableScenes->setItem(i, 2, new QTableWidgetItem(sc.sceneId));
        m_tableScenes->setItem(i, 3, new QTableWidgetItem(sc.isFashionUpgrade ? tr("Upgrade (pradize.com)") : sc.clipType));
        m_tableScenes->setItem(i, 4, new QTableWidgetItem(QString::number(dur, 'f', 1)));
        const QString spk = sc.speakerId.isEmpty() ? QStringLiteral("—")
            : (sc.listenerId.isEmpty() ? sc.speakerId : QStringLiteral("%1 → %2").arg(sc.speakerId, sc.listenerId));
        m_tableScenes->setItem(i, 5, new QTableWidgetItem(spk));
        m_tableScenes->setItem(i, 6, new QTableWidgetItem(sc.hasPeople ? tr("Yes") : tr("No")));
        m_tableScenes->setItem(i, 7, new QTableWidgetItem(sc.dialogueText.isEmpty() ? sc.actionSummary : sc.dialogueText));
        m_tableScenes->setItem(i, 8, new QTableWidgetItem(sc.state));

        m_listSnapshotScenes->addItem(QStringLiteral("%1. [P%2] %3 [%4]").arg(i + 1).arg(sc.partNumber).arg(sc.sceneId, sc.state));
    }
}

void WidgetWorld3dStudio::_refreshSnapshotsInspector(int sceneIndex)
{
    const auto &scenes = m_workflow->state().scenes;
    if (sceneIndex < 0 || sceneIndex >= scenes.size())
    {
        return;
    }
    const auto &sc = scenes[sceneIndex];
    m_lblSnapshotMeta->setText(tr("%1 (%2) | Style: %3 | Generator: %4 | Tier: %5\n%6")
                                   .arg(sc.sceneId, sc.clipType, m_workflow->state().config.styleId,
                                        sc.usedVideoGeneratorId.isEmpty() ? tr("3D") : sc.usedVideoGeneratorId)
                                   .arg(sc.escalationTier)
                                   .arg(sc.visualDescription));
    setPixmapFit(m_lblImg3dStart, sc.startFrame3dPath, tr("(no 3D start frame)"));
    setPixmapFit(m_lblImg3dEnd, sc.endFrame3dPath, tr("(no 3D end frame)"));
    setPixmapFit(m_lblImgStyledStart, sc.styledStartImagePath, tr("(no styled start frame)"));
    setPixmapFit(m_lblImgStyledEnd, sc.styledEndImagePath, tr("(no styled end frame)"));
}

void WidgetWorld3dStudio::_refreshFilmstrip()
{
    const int prevRow = m_listFilmstrip->currentRow();
    m_listFilmstrip->clear();
    const auto &st = m_workflow->state();
    int approvedCount = 0;
    double approvedSec = 0.0;
    const bool perPart = _selectedTargetPartNumber() > 0;
    double elapsedSec = 0.0;
    bool estimated = false;
    int replacedRows = 0;
    // Match deliveryClips without changing the row indices used by the scene editor.
    const int begin = st.activeBeginIndex();
    if (begin >= 0 && st.openingPrefixSceneCount > 0)
    {
        const auto &opening = st.beginVariants[begin];
        if (begin > 0 || opening.isFlashForwardPreview())
        {
            elapsedSec = opening.totalDurationSec();
            estimated = std::any_of(opening.scenes.cbegin(), opening.scenes.cend(),
                                    [](const auto &scene) { return scene.actualDurationSec <= 0.2; });
            if (!opening.isFlashForwardPreview()) replacedRows = st.openingPrefixSceneCount;
        }
    }
    for (int i = 0; i < st.scenes.size(); ++i)
    {
        const auto &sc = st.scenes[i];
        if (perPart && i > 0 && sc.partNumber != st.scenes[i - 1].partNumber)
        {
            elapsedSec = 0.0;
            estimated = false;
        }
        const double dur = sc.actualDurationSec > 0.2 ? sc.actualDurationSec : sc.targetDurationSec;
        const QString genTag = sc.usedVideoGeneratorId.isEmpty() ? QStringLiteral("3D") : sc.usedVideoGeneratorId;
        QString label = QStringLiteral("%1. %2 [%3] (%4s | %5 | %6)")
                            .arg(i + 1).arg(sc.sceneId, sc.state)
                            .arg(dur, 0, 'f', 1).arg(sc.clipType, genTag);
        if (sc.queuedForFix)
        {
            label = QStringLiteral("🟠 FIX QUEUED • ") + label;
        }
        const bool warning = sc.state == QLatin1String("APPROVED") && sc.qaVerdict == QLatin1String("WARN");
        if (warning) label += tr(" • QA warning");
        QString time = tr("Replaced");
        if (i >= replacedRows)
        {
            time = StoryTemplates::SrtParser::formatCompactTimestamp(elapsedSec);
            if (estimated) time.prepend(QLatin1Char('~'));
            elapsedSec += dur;
            if (sc.actualDurationSec <= 0.2) estimated = true;
        }
        label.prepend(perPart ? tr("[%1] P%2  ").arg(time).arg(sc.partNumber)
                              : QStringLiteral("[%1]  ").arg(time));
        auto *item = new QListWidgetItem(label);
        if (warning) item->setToolTip(sc.qaNotes.toHtmlEscaped());
        if (sc.queuedForFix)
        {
            item->setBackground(QColor(QStringLiteral("#ffedd5")));
            item->setForeground(QColor(QStringLiteral("#9a3412")));
        }
        else if (sc.state == QLatin1String("FAILED"))
        {
            item->setBackground(QColor(QStringLiteral("#fee2e2")));
            item->setForeground(QColor(QStringLiteral("#991b1b")));
        }
        else if (sc.state == QLatin1String("APPROVED"))
        {
            item->setBackground(QColor(QStringLiteral("#dcfce7")));
            item->setForeground(QColor(QStringLiteral("#166534")));
            ++approvedCount;
            approvedSec += dur;
        }
        m_listFilmstrip->addItem(item);
    }
    if (m_labelApprovedDuration)
    {
        const int wholeSec = int(std::floor(approvedSec));
        const int mins = wholeSec / 60;
        const int remSec = wholeSec % 60;
        const QString minStr = mins > 0
            ? QStringLiteral(" (%1m %2s)").arg(mins).arg(remSec, 2, 10, QLatin1Char('0'))
            : QString{};
        m_labelApprovedDuration->setText(
            tr("Approved: %1 / %2 clips • %3s%4")
                .arg(approvedCount).arg(st.scenes.size())
                .arg(approvedSec, 0, 'f', 1)
                .arg(minStr));
    }
    if (prevRow >= 0 && prevRow < m_listFilmstrip->count())
    {
        m_listFilmstrip->setCurrentRow(prevRow);
    }
}

void WidgetWorld3dStudio::_refreshLearningJournalView()
{
    const QString dir = m_workingDirPath.isEmpty() ? m_projectDir : m_workingDirPath;
    if (dir.isEmpty())
    {
        m_editJournalView->setPlainText(tr("(No learning notes yet)"));
        return;
    }
    World3d::World3dLearningJournal journal(dir);
    const QString txt = journal.buildPromptGuidance({}, {}, 20);
    m_editJournalView->setPlainText(txt.isEmpty() ? tr("(No learning notes recorded yet)") : txt);
}

void WidgetWorld3dStudio::_loadVideoIntoPlayer(const QString &videoPath, const QString &labelText)
{
    if (videoPath.isEmpty() || !QFileInfo::exists(videoPath))
    {
        m_labelPlayerCaption->setText(tr("%1 — file not generated yet").arg(labelText));
        return;
    }
    m_labelPlayerCaption->setText(QStringLiteral("%1 — %2").arg(labelText, QFileInfo(videoPath).fileName()));
    m_player->setSource(QUrl::fromLocalFile(videoPath));
}

void WidgetWorld3dStudio::_setBusy(bool busy)
{
    m_busy = busy;
    m_btnStoryLab->setEnabled(!busy && _pending3dReviewPart() == 0);
    m_editOpeningIdea->setReadOnly(busy);
    m_chkUseNativeFlowAudio->setEnabled(!busy && !m_chkThreeDOnly->isChecked());
    if (m_btnWriteStoryOnly) m_btnWriteStoryOnly->setEnabled(!busy && _pending3dReviewPart() == 0);
    m_btnRunAll->setEnabled(!busy && _nextUnfinishedPart() > 0);
    m_btnGenerateExtraBegins->setEnabled(!busy && !m_workflow->state().scenes.isEmpty());
    m_comboSelectedBegin->setEnabled(!busy && !m_workflow->state().beginVariants.isEmpty());
    _updateOpeningReviewControls();
    m_chkHumanValidate->setEnabled(!busy && !m_chkThreeDOnly->isChecked());
    m_chkReviewStage->setEnabled(!busy);
    m_btnStop->setEnabled(busy);
    m_btnRunStep1To2->setEnabled(!busy);
    m_btnRunStep3To5->setEnabled(!busy);
    m_btnRunStep6->setEnabled(!busy);
    m_btnRunStep7To9->setEnabled(!busy);
    m_btnRerender3dScene->setEnabled(!busy);
    m_btnSaveFinal->setEnabled(!busy);
    _update3dReviewMode();
}

void WidgetWorld3dStudio::_appendLog(const QString &line)
{
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("[yyyy-MM-dd HH:mm:ss] "));
    m_logConsole->appendPlainText(stamp + line);
}

AbstractCli *WidgetWorld3dStudio::_cliFromCombo(QComboBox *combo) const
{
    if (!combo) return nullptr;
    const QString name = combo->currentText();
    for (AbstractCli *c : m_clis)
    {
        if (c && c->getName().compare(name, Qt::CaseInsensitive) == 0)
        {
            return c;
        }
    }
    return m_clis.isEmpty() ? nullptr : m_clis.first();
}

AbstractCli *WidgetWorld3dStudio::_optionalCliFromCombo(QComboBox *combo) const
{
    if (!combo) return nullptr;
    const QString name = combo->currentData().toString().trimmed();
    if (name.isEmpty())
    {
        return nullptr;
    }
    for (AbstractCli *c : m_clis)
    {
        if (c && c->getName().compare(name, Qt::CaseInsensitive) == 0)
        {
            return c;
        }
    }
    return nullptr;
}

World3d::World3dProductionWorkflow::RunContext WidgetWorld3dStudio::_buildRunContext()
{
    World3d::World3dProductionWorkflow::RunContext ctx;
    ctx.scriptCli = _cliFromCombo(m_comboScriptCli);
    ctx.sceneBreakdownCli = _cliFromCombo(m_comboSceneCli);
    ctx.reviewCli = _cliFromCombo(m_comboReviewCli);
    ctx.threeDGenCli = _cliFromCombo(m_comboThreeDCli);
    ctx.imageRegenCli = _cliFromCombo(m_comboImageCli);
    ctx.qaCli = _cliFromCombo(m_comboQaCli);
    ctx.policyFallbackCli = _optionalCliFromCombo(m_comboPolicyFallbackCli);
    ctx.generationSettings = m_generationSettings;
    ctx.researchStore = m_researchStore;
    ctx.workingDirPath = m_workingDirPath;
    ctx.reviewStageInteractive = [this, project = m_projectDir, hasThreeDCli = (ctx.threeDGenCli != nullptr)](
        const QList<QPair<QString, QString>> &cards,
        const QString &feedback) -> World3d::World3dProductionWorkflow::RunContext::StageReviewAction {
        World3d::World3dProductionWorkflow::RunContext::StageReviewAction action;
        if (project != m_projectDir || cards.isEmpty()) return action;
        QDialog dialog(QApplication::activeModalWidget() ? QApplication::activeModalWidget()
                                                        : this);
        dialog.setObjectName(QStringLiteral("dialogWorld3dReferences"));
        dialog.setWindowTitle(tr("Review sets, wardrobe and props"));
        dialog.resize(1040, 880);
        auto *layout = new QVBoxLayout(&dialog);
        auto *heading = new QLabel(tr("Check clothing, locations and key objects before animation. "
                                       "Use 'Redesign with feedback…' under any card to regenerate its 3D prop/fixture, "
                                       "or stop here and resume with the same samples."), &dialog);
        heading->setWordWrap(true);
        layout->addWidget(heading);
        auto *report = new QPlainTextEdit(feedback, &dialog);
        report->setReadOnly(true);
        report->setMaximumHeight(105);
        layout->addWidget(report);
        auto *scroll = new QScrollArea(&dialog);
        scroll->setWidgetResizable(true);
        auto *panel = new QWidget(scroll);
        auto *grid = new QGridLayout(panel);
        for (int i = 0; i < cards.size(); ++i)
        {
            auto *image = new QLabel(panel);
            image->setPixmap(QPixmap(cards[i].first).scaledToHeight(440, Qt::SmoothTransformation));
            image->setAlignment(Qt::AlignCenter);
            auto *description = new QLabel(panel);
            description->setTextFormat(Qt::PlainText);
            description->setText(QString::number(i + 1) + ". " + cards[i].second);
            description->setWordWrap(true);
            description->setMaximumWidth(305);
            auto *redesign = new QPushButton(tr("Redesign with feedback…"), panel);
            redesign->setObjectName(QStringLiteral("buttonRedesignReference_%1").arg(i + 1));
            redesign->setAutoDefault(false);
            redesign->setEnabled(hasThreeDCli);
            redesign->setToolTip(hasThreeDCli
                ? tr("Enter a short correction for sample %1 and regenerate its 3D model right here.").arg(i + 1)
                : tr("Select a 3D Generation CLI in Setup to redesign samples."));
            connect(redesign, &QPushButton::clicked, &dialog, [&, i]() {
                bool ok = false;
                const QString note = QInputDialog::getMultiLineText(
                    &dialog,
                    tr("Redesign sample %1").arg(i + 1),
                    tr("Describe what to change in sample %1 (e.g. 'add diamond swallow clips on the vamps, remove pearl ankle straps'):").arg(i + 1),
                    QString{},
                    &ok);
                if (ok && !note.trimmed().isEmpty())
                {
                    action.approve = false;
                    action.redesignIndex = i;
                    action.feedback = note.trimmed();
                    dialog.accept();
                }
            });
            grid->addWidget(image, (i / 3) * 3, i % 3, Qt::AlignCenter);
            grid->addWidget(description, (i / 3) * 3 + 1, i % 3, Qt::AlignTop | Qt::AlignHCenter);
            grid->addWidget(redesign, (i / 3) * 3 + 2, i % 3, Qt::AlignTop | Qt::AlignHCenter);
        }
        scroll->setWidget(panel);
        layout->addWidget(scroll, 1);
        auto *actions = new QHBoxLayout();
        auto *stop = new QPushButton(tr("Stop before animation"), &dialog);
        auto *approve = new QPushButton(tr("Approve references and animate"), &dialog);
        approve->setAutoDefault(false);
        stop->setDefault(true);
        actions->addWidget(stop);
        actions->addStretch();
        actions->addWidget(approve);
        layout->addLayout(actions);
        connect(approve, &QPushButton::clicked, &dialog, [&]() {
            action.approve = true;
            action.redesignIndex = -1;
            dialog.accept();
        });
        connect(stop, &QPushButton::clicked, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted || project != m_projectDir)
        {
            return {};
        }
        return action;
    };

    return ctx;
}

void WidgetWorld3dStudio::_onRunFullPipeline()
{
    if (m_busy) return;
    _syncConfigFromUi();
    const QStringList issues = World3d::validateConfig(m_workflow->state().config);
    if (!issues.isEmpty())
    {
        QMessageBox::warning(this, tr("Check 3D World Inputs"), issues.join(QStringLiteral("\n")));
        return;
    }
    const int nextPart = _nextUnfinishedPart();
    if (nextPart == 0) return;
    m_workflow->saveManifest();
    const int targetPart = m_workflow->state().config.totalParts == 1 ? 0 : nextPart;
    m_comboActivePart->setCurrentIndex(m_comboActivePart->findData(targetPart));
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunFullPipeline(targetPart));
}

int WidgetWorld3dStudio::_selectedGenerationPart()
{
    const int part = _selectedTargetPartNumber();
    if (part > 0 || m_workflow->state().config.totalParts == 1) return part;
    QMessageBox::information(this, tr("Select a part"),
                             tr("Choose a delivery part in Filmstrip before running this step."));
    return -1;
}

void WidgetWorld3dStudio::_onRunStep1To2()
{
    if (m_busy) return;
    _syncConfigFromUi();
    const QStringList issues = World3d::validateConfig(m_workflow->state().config);
    if (!issues.isEmpty())
    {
        QMessageBox::warning(this, tr("Check 3D World Inputs"), issues.join(QStringLiteral("\n")));
        return;
    }
    m_workflow->saveManifest();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunStep1To2());
}

void WidgetWorld3dStudio::_onRunStep3To5()
{
    _syncConfigFromUi();
    m_workflow->saveManifest();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunStep3To5());
}

void WidgetWorld3dStudio::_onRunStep6()
{
    _syncConfigFromUi();
    const int part = _selectedGenerationPart();
    if (part < 0) return;
    m_workflow->saveManifest();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunStep6(-1, part));
}

void WidgetWorld3dStudio::_onRunStep7To9()
{
    _syncConfigFromUi();
    const int part = _selectedGenerationPart();
    if (part < 0) return;
    m_workflow->saveManifest();
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskRunStep7To9(-1, part));
}

void WidgetWorld3dStudio::_onStopClicked()
{
    m_workflow->cancel();
    _appendLog(tr("Stop requested — finishing current subprocess cleanly…"));
}

void WidgetWorld3dStudio::_onInsertSceneWithAi(bool afterSelected)
{
    if (m_busy) return;
    _syncConfigFromUi();
    bool ok = false;
    const QString req = QInputDialog::getMultiLineText(
        this,
        tr("Insert Scene with AI"),
        tr("Describe the scene to insert (existing characters keep their locked Kokoro voices; simple grounded actions only):"),
        {},
        &ok);
    if (!ok || req.trimmed().isEmpty())
    {
        return;
    }
    int sel = m_tabs->currentIndex() == 3 ? m_listFilmstrip->currentRow() : m_tableScenes->currentRow();
    if (sel < 0) sel = int(m_workflow->state().scenes.size()) - 1;
    const int insertPos = afterSelected ? (sel + 1) : qMax(0, sel);
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskInsertScene(insertPos, req.trimmed()));
}

void WidgetWorld3dStudio::_onRegenerateSelectedScene()
{
    if (m_busy) return;
    const int idx = m_listFilmstrip->currentRow();
    if (idx < 0) return;
    _syncConfigFromUi();
    const int tier = m_comboFixTier->currentData().toInt();
    m_activeTask = std::make_unique<QCoro::Task<void>>(
        _taskRegenerateScene(idx, m_editHumanFeedback->text().trimmed(), tier));
}

void WidgetWorld3dStudio::_onQueueFixSelectedScene()
{
    const int idx = m_listFilmstrip->currentRow();
    auto &scenes = m_workflow->mutableState().scenes;
    if (idx < 0 || idx >= scenes.size()) return;
    scenes[idx].queuedForFix = !scenes[idx].queuedForFix;
    scenes[idx].humanFeedback = m_editHumanFeedback->text().trimmed();
    m_workflow->saveManifest();
    _refreshFilmstrip();
}

void WidgetWorld3dStudio::_onApproveSelectedScene()
{
    if (m_busy) return;
    const int idx = m_listFilmstrip->currentRow();
    auto &scenes = m_workflow->mutableState().scenes;
    if (idx < 0 || idx >= scenes.size()) return;
    scenes[idx].state = QStringLiteral("APPROVED");
    scenes[idx].queuedForFix = false;
    m_workflow->saveManifest();
    _refreshFilmstrip();
}

void WidgetWorld3dStudio::_onTrimSelectedScene()
{
    if (m_busy) return;
    const int idx = m_listFilmstrip->currentRow();
    if (idx < 0) return;
    m_activeTask = std::make_unique<QCoro::Task<void>>(_taskTrimScene(idx, m_spinTrimSec->value()));
}

void WidgetWorld3dStudio::_onDeleteSelectedScene()
{
    if (m_busy) return;
    const int idx = m_listFilmstrip->currentRow();
    auto &scenes = m_workflow->mutableState().scenes;
    if (idx < 0 || idx >= scenes.size()) return;
    const int part = scenes[idx].partNumber;
    m_workflow->mutableState().approved3dRevisions.remove(part);
    m_workflow->mutableState().previewRevisions.remove(part);
    scenes.removeAt(idx);
    for (int i = 0; i < scenes.size(); ++i) scenes[i].orderIndex = i;
    m_workflow->saveManifest();
    _syncUiFromState();
}

void WidgetWorld3dStudio::_onAssemblePreview()
{
    if (m_busy) return;
    _syncConfigFromUi();
    m_activeTask = std::make_unique<QCoro::Task<void>>(
        _taskAssemble(m_workflow->state().config.effectiveThreeDOnly()
                      || !m_workflow->check3dApproval(_selectedTargetPartNumber()).ok,
                      _selectedTargetPartNumber()));
}

void WidgetWorld3dStudio::_onPreviewApprovedSoFar()
{
    // Safe to invoke while the pipeline is busy — uses dedicated m_previewTask and never writes manifest.
    m_previewTask = std::make_unique<QCoro::Task<void>>(
        _taskPreviewApprovedSoFar(_selectedTargetPartNumber()));
}

void WidgetWorld3dStudio::_onSaveFinalCreative()
{
    _syncConfigFromUi();
    const auto &st = m_workflow->state();
    const int part = _selectedTargetPartNumber();
    const QString videoPath = st.config.effectiveThreeDOnly()
        ? st.partPreview3dPaths.value(st.config.totalParts == 1 ? 1 : part, st.config.totalParts == 1
            ? st.preview3dVideoPath : QString{})
        : st.partAssembledVideoPaths.value(part, st.config.totalParts == 1 ? st.assembledVideoPath : QString{});
    if (videoPath.isEmpty() || !QFileInfo::exists(videoPath))
    {
        QMessageBox::information(this, tr("No Assembled Video Yet"),
                                 tr("Assemble or complete the 3D World video before saving it as a final creative."));
        return;
    }
    m_workflow->saveManifest();
    const QString deliveryPart = (part > 0 && st.config.totalParts > 1)
        ? QStringLiteral("part%1").arg(part)
        : QStringLiteral("full");
    emit assembledVideoReady(videoPath, m_workflow->state(), deliveryPart);
}

QCoro::Task<void> WidgetWorld3dStudio::_taskRunFullPipeline(int targetPartNumber)
{
    _setBusy(true);
    const auto res = co_await m_workflow->runFullPipeline(_buildRunContext(), targetPartNumber);
    _setBusy(false);
    _syncUiFromState();
    _refreshLearningJournalView();
    if (!res.ok)
    {
        _appendLog(tr("Pipeline stopped: %1").arg(res.message));
    }
    else
    {
        _appendLog(res.message);
        m_tabs->setCurrentIndex(3);
        if (_pending3dReviewPart() == 0)
        {
            _loadVideoIntoPlayer(res.outputPath, targetPartNumber > 0
                ? tr("Assembled Part %1").arg(targetPartNumber) : tr("Assembled 3D World Video"));
        }
    }
}

QCoro::Task<void> WidgetWorld3dStudio::_taskRunStep1To2()
{
    _setBusy(true);
    const auto ctx = _buildRunContext();
    auto res = co_await m_workflow->runStep1InitialScript(ctx);
    if (res.ok && !m_workflow->isCancelled())
    {
        res = co_await m_workflow->runStep2ScriptReviewLoop(ctx);
    }
    _setBusy(false);
    _syncUiFromState();
    if (res.ok)
    {
        m_tabs->setCurrentIndex(1);
        _appendLog(tr("New story ready (text only). Review/edit it here, then click Run / Resume Part 1/%1 to render 3D for validation.")
                       .arg(m_workflow->state().config.totalParts));
    }
    else
    {
        _appendLog(tr("Steps 1-2 failed: %1").arg(res.message));
    }
}

QCoro::Task<void> WidgetWorld3dStudio::_taskRunStep3To5()
{
    _setBusy(true);
    const auto ctx = _buildRunContext();
    auto res = co_await m_workflow->runStep3SceneBreakdown(ctx);
    if (res.ok && !m_workflow->isCancelled())
    {
        res = co_await m_workflow->runStep4SceneReviewLoop(ctx);
    }
    if (res.ok && !m_workflow->isCancelled() && m_workflow->state().config.fashionUpgradeEnabled)
    {
        res = co_await m_workflow->runStep5FashionUpgradePass(ctx);
    }
    if (res.ok && !m_workflow->isCancelled())
    {
        res = co_await m_workflow->runOpeningHookOptimization(ctx);
    }
    if (res.ok && !m_workflow->isCancelled())
    {
        res = co_await m_workflow->generateBeginVariants(ctx);
    }
    _setBusy(false);
    _syncUiFromState();
    _appendLog(res.ok ? tr("Steps 3-5 finished.") : tr("Steps 3-5 failed: %1").arg(res.message));
}

QCoro::Task<void> WidgetWorld3dStudio::_taskRunStep6(int onlySceneIdx, int targetPartNumber)
{
    _setBusy(true);
    const auto res = co_await m_workflow->runStep6Render3dWorld(_buildRunContext(), onlySceneIdx, targetPartNumber);
    _setBusy(false);
    _syncUiFromState();
    _appendLog(res.ok ? tr("Step 6 finished: %1").arg(res.message)
                      : tr("Step 6 failed: %1").arg(res.message));
}

QCoro::Task<void> WidgetWorld3dStudio::_taskRunStep7To9(int onlySceneIdx, int targetPartNumber)
{
    _setBusy(true);
    const auto res = co_await m_workflow->runStep7To9StyledVideoAndQa(_buildRunContext(), onlySceneIdx, targetPartNumber);
    _setBusy(false);
    _syncUiFromState();
    _refreshLearningJournalView();
    _appendLog(res.ok ? tr("Steps 7-9 finished: %1").arg(res.message)
                      : tr("Steps 7-9 stopped: %1").arg(res.message));
}

QCoro::Task<void> WidgetWorld3dStudio::_taskGenerateExtraBegins(int count)
{
    _setBusy(true);
    m_workflow->resetCancel();
    const auto ctx = _buildRunContext();
    const auto previousCount = m_workflow->state().beginVariants.size();
    const auto result = co_await m_workflow->generateBeginVariants(ctx, count);
    _appendLog(result.message);
    if (!m_workflow->isCancelled() && m_workflow->state().beginVariants.size() > previousCount)
    {
        m_comboSelectedBegin->setCurrentIndex(int(m_workflow->state().beginVariants.size()) - 1);
        const auto preview = co_await m_workflow->runStep6Render3dWorld(ctx, -1, 1);
        if (preview.ok)
        {
            const auto &opening = m_workflow->state().beginVariants.last();
            if (const int partIndex = m_comboActivePart->findData(1); partIndex >= 0)
                m_comboActivePart->setCurrentIndex(partIndex);
            _loadVideoIntoPlayer(opening.preview3dPath, opening.label);
            _appendLog(tr("New 3D openings are ready. Use the opening selector and Preview Begin to compare them."));
        }
        else
        {
            _appendLog(preview.message);
        }
    }
    _setBusy(false);
    _syncUiFromState();
}

QCoro::Task<void> WidgetWorld3dStudio::_taskExportApprovedOpenings(QString directory)
{
    _setBusy(true);
    m_workflow->resetCancel();
    const auto result = co_await m_workflow->exportApprovedOpenings(directory);
    _setBusy(false);
    _appendLog(result.message + QStringLiteral("\n") + directory);
    if (result.ok)
        QMessageBox::information(this, tr("Opening videos exported"), result.message + QStringLiteral("\n") + directory);
    else
        QMessageBox::warning(this, tr("Opening export"), result.message);
}

QCoro::Task<void> WidgetWorld3dStudio::_taskInsertScene(int insertAt, QString requestText)
{
    _setBusy(true);
    const bool alreadyRendered = !m_workflow->state().preview3dVideoPath.isEmpty();
    const auto res = co_await m_workflow->insertSceneWithAi(
        _buildRunContext(), insertAt, requestText, alreadyRendered);
    _setBusy(false);
    _syncUiFromState();
    _appendLog(res.ok ? tr("Scene inserted: %1").arg(res.message)
                      : tr("Scene insertion failed: %1").arg(res.message));
}

QCoro::Task<void> WidgetWorld3dStudio::_taskRegenerateScene(int sceneIdx, QString feedback, int tier)
{
    _setBusy(true);
    const auto res = co_await m_workflow->regenerateSingleScene(_buildRunContext(), sceneIdx, feedback, tier);
    _setBusy(false);
    _syncUiFromState();
    _refreshLearningJournalView();
    _appendLog(res.ok ? tr("Clip regenerated: %1").arg(res.message)
                      : tr("Clip regeneration failed: %1").arg(res.message));
}

QCoro::Task<void> WidgetWorld3dStudio::_taskTrimScene(int sceneIdx, double targetSec)
{
    _setBusy(true);
    const auto res = co_await m_workflow->trimSceneClip(sceneIdx, targetSec);
    _setBusy(false);
    _syncUiFromState();
    _appendLog(res.ok ? res.message : tr("Trim failed: %1").arg(res.message));
}

QCoro::Task<void> WidgetWorld3dStudio::_taskAssemble(bool force3dOnly, int targetPartNumber)
{
    _setBusy(true);
    const auto res = co_await m_workflow->assembleFinalVideo(force3dOnly, targetPartNumber);
    _setBusy(false);
    _syncUiFromState();
    if (res.ok)
    {
        _loadVideoIntoPlayer(res.outputPath,
                             targetPartNumber > 0 ? tr("Assembled Part %1").arg(targetPartNumber) : tr("Assembled Preview"));
    }
    _appendLog(res.ok ? res.message : tr("Assembly failed: %1").arg(res.message));
}

QCoro::Task<void> WidgetWorld3dStudio::_taskPreviewApprovedSoFar(int targetPartNumber)
{
    if (m_btnPreviewApprovedSoFar)
    {
        m_btnPreviewApprovedSoFar->setEnabled(false);
    }
    _appendLog(tr("Merging finished [APPROVED] clips so far into temporary preview…"));
    const auto res = co_await m_workflow->assembleApprovedSoFar(targetPartNumber);
    if (m_btnPreviewApprovedSoFar)
    {
        m_btnPreviewApprovedSoFar->setEnabled(true);
    }
    if (res.ok && !res.outputPath.isEmpty())
    {
        _loadVideoIntoPlayer(res.outputPath, tr("Approved So Far"));
        if (m_player)
        {
            m_player->play();
        }
        _appendLog(tr("%1\nPath: %2").arg(res.message, res.outputPath));
    }
    else
    {
        _appendLog(tr("Preview approved so far: %1").arg(res.message));
    }
}
