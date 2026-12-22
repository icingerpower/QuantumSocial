#include "MultiVideoGenerationMethodUi.h"

#include "../DialogMultiVideoGeneration.h"
#include "../DialogPickIntroVideo.h"
#include "../panes/PaneGeneration.h"
#include "model/TableProjects.h"
#include "model/videogen/TableGenerationSettings.h"

#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QWidget>

namespace {
const QString MULTI_VIDEO_MANIFEST = QStringLiteral("multi_video_workflow.json");
}

DECLARE_GENERATION_METHOD_UI(MultiVideoGenerationMethodUi)

MultiVideoGenerationMethodUi::MultiVideoGenerationMethodUi(QObject *parent)
    : QObject(parent)
{
}

QString MultiVideoGenerationMethodUi::methodId() const
{
    return QStringLiteral("multi_video");
}

QString MultiVideoGenerationMethodUi::addButtonLabel() const
{
    return tr("Add multi video");
}

QString MultiVideoGenerationMethodUi::addButtonObjectName() const
{
    return QStringLiteral("buttonProjectAddMultiVideo");
}

QString MultiVideoGenerationMethodUi::addButtonToolTip() const
{
    return tr("Create a multi-video project with steps and multiple product takes");
}

QString MultiVideoGenerationMethodUi::_resolveManifestPath(GenerationPaneHost &host, int row) const
{
    TableProjects *projects = host.projectsModel();
    if (!projects || row < 0 || row >= projects->rowCount())
    {
        return QString{};
    }
    const QString genManifest = projects->projectGenerationsDir(row).absoluteFilePath(MULTI_VIDEO_MANIFEST);
    if (QFile::exists(genManifest))
    {
        return genManifest;
    }
    return projects->projectDir(row).absoluteFilePath(MULTI_VIDEO_MANIFEST);
}

void MultiVideoGenerationMethodUi::onAddProjectClicked(GenerationPaneHost &host)
{
    DialogMultiVideoGeneration dialog{
        host.availableClis(),
        host.savedPromptsModel(),
        host.propertiesModel(),
        host.videosModel(),
        host.paneWidget()};
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    const auto stepImages = dialog.stepImages();
    QString firstImagePath;
    for (const auto &stepImgs : stepImages)
    {
        if (!stepImgs.isEmpty() && !stepImgs.first().originalPath.isEmpty())
        {
            firstImagePath = stepImgs.first().originalPath;
            break;
        }
    }

    TableProjects *projects = host.projectsModel();
    const int row = projects->addProjectForMethod(methodId(), dialog.keyword(), firstImagePath);
    host.selectProjectRow(row);

    const QUuid projectId = projects->projectId(row);
    const QString projPath = projects->projectDir(row).absolutePath();
    const QString genPath = projects->projectGenerationsDir(row).absolutePath();

    auto *workflow = new ProductShowcaseMultiVideoWorkflow(host.paneWidget());
    workflow->configure(dialog.totalSteps(),
                        dialog.introPrompt(), dialog.introTakes(),
                        dialog.afterIntroPrompt(), dialog.afterIntroTakes(),
                        stepImages);

    const QString manifestPath = QDir{projPath}.absoluteFilePath(MULTI_VIDEO_MANIFEST);
    workflow->saveToFile(manifestPath);

    const QVariantMap settings = host.generationSettingsModel()
        ? host.generationSettingsModel()->settingsFor(dialog.generatorId())
        : QVariantMap{};
    _startWorkflow(host, row, projectId, workflow);
    workflow->start(projPath, genPath, dialog.generatorId(), settings,
                    dialog.decisionCli(), dialog.imageCli(), dialog.videoFormatLabel());
}

QWidget *MultiVideoGenerationMethodUi::createProjectToolbarWidget(
    GenerationPaneHost &host, QWidget *parent)
{
    auto *container = new QWidget{parent};
    auto *layout = new QHBoxLayout{container};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    auto *btnResume = new QPushButton{tr("Resume generation"), container};
    btnResume->setObjectName(QStringLiteral("buttonResumeGeneration"));
    btnResume->setEnabled(false);
    btnResume->setToolTip(tr("Resume generation of remaining videos once limits are lifted"));

    auto *btnResetStep = new QPushButton{tr("Reset step..."), container};
    btnResetStep->setObjectName(QStringLiteral("buttonResetStep"));
    btnResetStep->setEnabled(false);
    btnResetStep->setToolTip(tr("Reset or regenerate specific steps of the multi-video showcase"));

    layout->addWidget(btnResume);
    layout->addWidget(btnResetStep);

    connect(btnResume, &QPushButton::clicked, container, [this, &host]() {
        const int row = host.currentProjectRow();
        if (row >= 0)
        {
            _resumeOrReview(host, row);
        }
    });
    connect(btnResetStep, &QPushButton::clicked, container, [this, &host, btnResetStep]() {
        const int row = host.currentProjectRow();
        if (row >= 0)
        {
            _openResetStepMenu(host, row, btnResetStep);
        }
    });

    return container;
}

void MultiVideoGenerationMethodUi::onGenerateClicked(GenerationPaneHost &host, int row)
{
    const QString manifestPath = _resolveManifestPath(host, row);
    if (!manifestPath.isEmpty() && QFile::exists(manifestPath))
    {
        _resumeOrReview(host, row);
        return;
    }

    TableProjects *projects = host.projectsModel();
    DialogMultiVideoGeneration dialog{
        host.availableClis(),
        host.savedPromptsModel(),
        host.propertiesModel(),
        host.videosModel(),
        host.paneWidget()};
    if (projects && row >= 0)
    {
        dialog.setKeyword(
            projects->data(projects->index(row, TableProjects::IND_KEYWORD)).toString());
    }
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    const QUuid projectId = projects->projectId(row);
    const QString projPath = projects->projectDir(row).absolutePath();
    const QString genPath = projects->projectGenerationsDir(row).absolutePath();

    auto *workflow = new ProductShowcaseMultiVideoWorkflow(host.paneWidget());
    workflow->configure(dialog.totalSteps(),
                        dialog.introPrompt(), dialog.introTakes(),
                        dialog.afterIntroPrompt(), dialog.afterIntroTakes(),
                        dialog.stepImages());
    workflow->saveToFile(QDir{projPath}.absoluteFilePath(MULTI_VIDEO_MANIFEST));

    const QVariantMap settings = host.generationSettingsModel()
        ? host.generationSettingsModel()->settingsFor(dialog.generatorId())
        : QVariantMap{};
    _startWorkflow(host, row, projectId, workflow);
    workflow->start(projPath, genPath, dialog.generatorId(), settings,
                    dialog.decisionCli(), dialog.imageCli(), dialog.videoFormatLabel());
}

void MultiVideoGenerationMethodUi::onResumeOrReviewClicked(GenerationPaneHost &host, int row)
{
    _resumeOrReview(host, row);
}

void MultiVideoGenerationMethodUi::refreshToolbarState(
    GenerationPaneHost &host,
    int row,
    const TableVideos::VideoRecord *selectedRecord,
    QWidget *toolbarWidget,
    QWidget *creativeActionsWidget)
{
    Q_UNUSED(selectedRecord);
    Q_UNUSED(creativeActionsWidget);
    if (!toolbarWidget)
    {
        return;
    }
    auto *btnResume = toolbarWidget->findChild<QPushButton *>(QStringLiteral("buttonResumeGeneration"));
    auto *btnReset = toolbarWidget->findChild<QPushButton *>(QStringLiteral("buttonResetStep"));
    if (!btnResume || !btnReset)
    {
        return;
    }

    const QString manifestPath = _resolveManifestPath(host, row);
    ProductShowcaseMultiVideoWorkflow workflow;
    if (row < 0 || manifestPath.isEmpty() || !QFile::exists(manifestPath)
        || !workflow.loadFromFile(manifestPath))
    {
        btnResume->setEnabled(false);
        btnResume->setText(tr("Resume generation"));
        btnResume->setToolTip(tr("Resume generation of remaining videos once limits are lifted"));
        btnReset->setEnabled(false);
        return;
    }

    btnReset->setEnabled(true);
    const int total = workflow.totalVideoCount();
    const int completed = workflow.completedVideoCount();
    if (completed < total)
    {
        btnResume->setEnabled(true);
        btnResume->setText(tr("Resume generation (%1/%2 done)").arg(completed).arg(total));
        btnResume->setToolTip(
            tr("Resume generation (%1 of %2 videos done).\n%3")
                .arg(completed).arg(total)
                .arg(workflow.pauseReason().isEmpty()
                         ? tr("Click to generate remaining videos.")
                         : tr("Paused: %1").arg(workflow.pauseReason())));
        return;
    }

    bool hasMultiTakes = false;
    for (const auto &step : workflow.steps())
    {
        if (step.videoCount > 1)
        {
            hasMultiTakes = true;
            break;
        }
    }
    if (hasMultiTakes)
    {
        btnResume->setEnabled(true);
        btnResume->setText(tr("Review / select takes (%1/%2)").arg(completed).arg(total));
        btnResume->setToolTip(
            tr("All %1 videos have been generated. Click to review or change preferred takes for each step.")
                .arg(total));
    }
    else
    {
        btnResume->setEnabled(false);
        btnResume->setText(tr("Generation complete (%1/%2)").arg(completed).arg(total));
        btnResume->setToolTip(tr("All %1 videos have been generated.").arg(total));
    }
}

void MultiVideoGenerationMethodUi::cancelActiveWork()
{
    if (m_activeWorkflow)
    {
        m_activeWorkflow->cancel();
    }
}

void MultiVideoGenerationMethodUi::_resumeOrReview(GenerationPaneHost &host, int row)
{
    TableProjects *projects = host.projectsModel();
    if (!projects || row < 0)
    {
        return;
    }
    const QUuid projectId = projects->projectId(row);
    const QDir projDir = projects->projectDir(row);
    const QString manifestPath = _resolveManifestPath(host, row);

    ProductShowcaseMultiVideoWorkflow *workflow = nullptr;
    if (QWidget *pane = host.paneWidget())
    {
        for (auto *candidate : pane->findChildren<ProductShowcaseMultiVideoWorkflow *>())
        {
            if (candidate->isMerging()
                && candidate->toJson().value(QStringLiteral("projectDir")).toString()
                    == projDir.absolutePath())
            {
                workflow = candidate;
                break;
            }
        }
    }
    if (!workflow)
    {
        workflow = new ProductShowcaseMultiVideoWorkflow(host.paneWidget());
        if (!workflow->loadFromFile(manifestPath))
        {
            QMessageBox::warning(host.paneWidget(), tr("Cannot resume"),
                                 tr("Could not load multi-video state from %1").arg(manifestPath));
            delete workflow;
            return;
        }
    }

    if (workflow->completedVideoCount() == workflow->totalVideoCount())
    {
        _connectMerge(host, workflow, row);
        if (!_prepareGenerationRecord(host, row, workflow))
        {
            workflow->deleteLater();
            return;
        }
        for (int sIdx = 0; sIdx < workflow->steps().size(); ++sIdx)
        {
            const auto &st = workflow->steps().at(sIdx);
            if (st.videoCount > 1)
            {
                QList<AbstractMultiVideoWorkflow::TakeInfo> stepTakes;
                for (const auto &t : workflow->takes())
                {
                    if (t.stepIndex == sIdx && t.completed)
                    {
                        stepTakes << t;
                    }
                }
                if (!stepTakes.isEmpty() && !_promptTakeSelection(host, workflow, sIdx, stepTakes, row))
                {
                    break;
                }
            }
        }
        workflow->updateMergedVideo();
        if (workflow->state() != AbstractMultiVideoWorkflow::State::Running && !workflow->isMerging())
        {
            workflow->deleteLater();
        }
        return;
    }

    const QString genPath = projects->projectGenerationsDir(row).absolutePath();
    const QString genId = !workflow->toJson().value(QStringLiteral("generatorId")).toString().isEmpty()
        ? workflow->toJson().value(QStringLiteral("generatorId")).toString()
        : QStringLiteral("gemini-browser");
    const QVariantMap settings = host.generationSettingsModel()
        ? host.generationSettingsModel()->settingsFor(genId)
        : QVariantMap{};

    _startWorkflow(host, row, projectId, workflow);
    workflow->start(projDir.absolutePath(), genPath, genId, settings,
                    host.selectedPromptCli(), host.defaultImageCli(),
                    QStringLiteral("vertical (9:16)"));
}

void MultiVideoGenerationMethodUi::_openResetStepMenu(
    GenerationPaneHost &host, int row, QWidget *anchorButton)
{
    TableProjects *projects = host.projectsModel();
    if (!projects || row < 0)
    {
        return;
    }
    const QUuid projectId = projects->projectId(row);
    const QString manifestPath = _resolveManifestPath(host, row);
    if (manifestPath.isEmpty() || !QFile::exists(manifestPath))
    {
        QMessageBox::information(host.paneWidget(), tr("No workflow"),
                                 tr("No multi-video workflow manifest was found for this project."));
        return;
    }

    ProductShowcaseMultiVideoWorkflow workflow;
    if (!workflow.loadFromFile(manifestPath))
    {
        QMessageBox::warning(host.paneWidget(), tr("Cannot read workflow"),
                             tr("Could not read workflow from %1").arg(manifestPath));
        return;
    }

    QMenu menu(host.paneWidget());
    menu.setTitle(tr("Reset / Regenerate Multi-Video Steps"));

    const auto &steps = workflow.steps();
    for (int sIdx = 0; sIdx < steps.size(); ++sIdx)
    {
        const auto &step = steps.at(sIdx);
        int completedTakes = 0;
        for (const auto &t : workflow.takes())
        {
            if (t.stepIndex == sIdx && t.completed)
            {
                ++completedTakes;
            }
        }
        const QString stepLabel = step.title.isEmpty() ? tr("Step %1").arg(sIdx + 1) : step.title;
        auto *actReset = menu.addAction(tr("Reset %1 (%2/%3 takes done)...")
                                            .arg(stepLabel)
                                            .arg(completedTakes)
                                            .arg(step.videoCount));
        connect(actReset, &QAction::triggered, &menu, [this, &host, row, projectId, sIdx, stepLabel]() {
            if (QMessageBox::question(
                    host.paneWidget(),
                    tr("Reset Step"),
                    tr("Are you sure you want to reset %1?\nGenerated video files for this step will be deleted so you can regenerate them.")
                        .arg(stepLabel),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No)
                == QMessageBox::Yes)
            {
                _resetStep(host, row, projectId, nullptr, sIdx, false);
            }
        });
    }

    if (steps.size() > 1)
    {
        menu.addSeparator();
        auto *actResetAfterIntro = menu.addAction(tr("Reset from Step 2 onwards (keep Step 1 Intro)..."));
        connect(actResetAfterIntro, &QAction::triggered, &menu, [this, &host, row, projectId]() {
            if (QMessageBox::question(
                    host.paneWidget(),
                    tr("Reset Steps from Step 2"),
                    tr("Are you sure you want to reset all steps after Step 1?\nGenerated video files for Step 2 and subsequent steps will be deleted while keeping your chosen Intro video."),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No)
                == QMessageBox::Yes)
            {
                _resetStep(host, row, projectId, nullptr, 1, true);
            }
        });

        auto *actResetAll = menu.addAction(tr("Reset all steps (including Intro)..."));
        connect(actResetAll, &QAction::triggered, &menu, [this, &host, row, projectId]() {
            if (QMessageBox::question(
                    host.paneWidget(),
                    tr("Reset All Steps"),
                    tr("Are you sure you want to reset ALL steps?\nAll generated video files for this showcase will be deleted so you can restart cleanly."),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No)
                == QMessageBox::Yes)
            {
                _resetStep(host, row, projectId, nullptr, 0, true);
            }
        });
    }

    menu.addSeparator();
    auto *subMenuAddTakes = menu.addMenu(tr("Generate again (add more takes)..."));
    for (int sIdx = 0; sIdx < steps.size(); ++sIdx)
    {
        const auto &step = steps.at(sIdx);
        const QString stepLabel = step.title.isEmpty() ? tr("Step %1").arg(sIdx + 1) : step.title;
        auto *actAdd = subMenuAddTakes->addAction(tr("Add takes to %1...").arg(stepLabel));
        connect(actAdd, &QAction::triggered, &menu, [this, &host, row, projectId, sIdx, stepLabel]() {
            bool ok = false;
            const int count = QInputDialog::getInt(
                host.paneWidget(),
                tr("Add Takes"),
                tr("How many new takes to generate for %1?").arg(stepLabel),
                1, 1, 10, 1, &ok);
            if (ok && count > 0)
            {
                _regenerateStep(host, row, projectId, nullptr, sIdx, count, false);
            }
        });
    }

    const QPoint pos = anchorButton
        ? anchorButton->mapToGlobal(QPoint{0, anchorButton->height()})
        : QCursor::pos();
    menu.exec(pos);
}

void MultiVideoGenerationMethodUi::_connectMerge(
    GenerationPaneHost &host, ProductShowcaseMultiVideoWorkflow *workflow, int row)
{
    if (workflow->property("mergeUiConnected").toBool())
    {
        return;
    }
    workflow->setProperty("mergeUiConnected", true);
    connect(workflow, &ProductShowcaseMultiVideoWorkflow::mergedVideoUpdated,
            host.paneWidget(), [&host, row](const QString &path, const QString &error) {
        if (!error.isEmpty())
        {
            QMessageBox::warning(host.paneWidget(), QObject::tr("Could not merge videos"), error);
            return;
        }
        host.refreshGenerationsView(row);
        if (!path.isEmpty())
        {
            host.logProgress(QObject::tr("Final video ready: %1").arg(path));
        }
    });
}

bool MultiVideoGenerationMethodUi::_prepareGenerationRecord(
    GenerationPaneHost &host, int row, ProductShowcaseMultiVideoWorkflow *workflow)
{
    TableProjects *projects = host.projectsModel();
    TableVideos *videos = host.videosModel();
    const QUuid projectId = projects->projectId(row);
    QString code = workflow->generationShortCode();
    const auto *record = videos->recordFromShortCode(code);
    if (!record || record->projectId != projectId)
    {
        const QUuid id = videos->addVideo({}, {}, QStringLiteral("compilation"), projectId);
        code = videos->recordFromId(id)->shortCode;
    }
    QString error;
    if (!workflow->prepareGeneration(code, &error))
    {
        QMessageBox::warning(host.paneWidget(), tr("Could not save multi-video generation"), error);
        return false;
    }
    host.recordRunGeneration(projects->generationDir(row, code), code);
    host.refreshGenerationsView(row);
    return true;
}

void MultiVideoGenerationMethodUi::_startWorkflow(
    GenerationPaneHost &host, int row, const QUuid &projectId,
    ProductShowcaseMultiVideoWorkflow *workflow)
{
    const bool isNewInstance = (m_activeWorkflow != workflow);
    m_activeWorkflow = workflow;
    _connectMerge(host, workflow, row);
    host.openProgressDialog();
    host.logProgress(tr("Multi-video generation started (%1/%2 completed)...")
                         .arg(workflow->completedVideoCount())
                         .arg(workflow->totalVideoCount()));

    if (isNewInstance)
    {
        connect(workflow, &ProductShowcaseMultiVideoWorkflow::progress,
                host.paneWidget(), [&host](const QString &msg) {
            host.logProgress(msg);
        });

        connect(workflow, &ProductShowcaseMultiVideoWorkflow::takeCompleted,
                host.paneWidget(), [&host, row](int, int, const QString &) {
            host.refreshGenerationsView(row);
            host.refreshMethodToolbar();
        });

        connect(workflow, &ProductShowcaseMultiVideoWorkflow::paused,
                host.paneWidget(), [&host](const QString &reason, int completed, int total) {
            const QString advice = (reason.contains(QStringLiteral("quota"), Qt::CaseInsensitive)
                                    || reason.contains(QStringLiteral("limit"), Qt::CaseInsensitive))
                ? QObject::tr("Click 'Resume generation' once limits are lifted.")
                : QObject::tr("Click 'Resume generation' to continue.");
            host.finishProgress(QObject::tr("Generation paused (%1/%2 videos generated): %3\n%4")
                                    .arg(completed)
                                    .arg(total)
                                    .arg(reason, advice));
            host.refreshMethodToolbar();
        });

        connect(workflow, &ProductShowcaseMultiVideoWorkflow::allCompleted,
                host.paneWidget(), [this, &host, row, projectId, workflow](const QStringList &videoPaths) {
            Q_UNUSED(projectId);
            host.stopVideoGeneratorsIfConfigured();
            if (!videoPaths.isEmpty())
            {
                if (!_prepareGenerationRecord(host, row, workflow))
                {
                    return;
                }
                workflow->updateMergedVideo();
            }
            host.finishProgress(
                tr("All %1 takes are ready. The selected clips will be merged into one final video.")
                    .arg(videoPaths.size()));
            host.refreshMethodToolbar();

            for (int sIdx = 1; sIdx < workflow->steps().size(); ++sIdx)
            {
                const auto &st = workflow->steps().at(sIdx);
                if (st.videoCount > 1 && workflow->selectedTakeIndex(sIdx) < 0)
                {
                    QList<AbstractMultiVideoWorkflow::TakeInfo> stepTakes;
                    for (const auto &t : workflow->takes())
                    {
                        if (t.stepIndex == sIdx && t.completed)
                        {
                            stepTakes << t;
                        }
                    }
                    if (!stepTakes.isEmpty() && !_promptTakeSelection(host, workflow, sIdx, stepTakes, row))
                    {
                        break;
                    }
                }
            }
        });

        connect(workflow, &ProductShowcaseMultiVideoWorkflow::introSelectionRequested,
                host.paneWidget(),
                [this, &host, workflow, row](const QList<AbstractMultiVideoWorkflow::TakeInfo> &introTakes) {
            _promptIntroSelection(host, workflow, introTakes, row);
        });

        connect(workflow, &ProductShowcaseMultiVideoWorkflow::takeSelectionRequested,
                host.paneWidget(),
                [this, &host, workflow, row](int stepIndex,
                                             const QList<AbstractMultiVideoWorkflow::TakeInfo> &takes) {
            if (stepIndex == 0)
            {
                return;
            }
            _promptTakeSelection(host, workflow, stepIndex, takes, row);
        });

        connect(workflow, &ProductShowcaseMultiVideoWorkflow::failed,
                host.paneWidget(), [&host](const QString &err) {
            host.stopVideoGeneratorsIfConfigured();
            host.finishProgress(QObject::tr("Multi-video generation failed: %1").arg(err));
            host.refreshMethodToolbar();
        });
    }
}

void MultiVideoGenerationMethodUi::_resetStep(
    GenerationPaneHost &host, int row, const QUuid &projectId,
    ProductShowcaseMultiVideoWorkflow *workflow,
    int stepIndex, bool resetSubsequentSteps)
{
    Q_UNUSED(projectId);
    TableProjects *projects = host.projectsModel();
    const QDir projDir = projects->projectDir(row);
    const QString manifestPath = _resolveManifestPath(host, row);

    bool ownWorkflow = false;
    if (!workflow)
    {
        workflow = new ProductShowcaseMultiVideoWorkflow(host.paneWidget());
        if (!workflow->loadFromFile(manifestPath))
        {
            delete workflow;
            return;
        }
        ownWorkflow = true;
    }

    workflow->resetStep(stepIndex, resetSubsequentSteps);
    workflow->saveToFile(manifestPath);
    if (projDir.absoluteFilePath(MULTI_VIDEO_MANIFEST) != manifestPath)
    {
        workflow->saveToFile(projDir.absoluteFilePath(MULTI_VIDEO_MANIFEST));
    }

    host.refreshGenerationsView(row);
    host.refreshMethodToolbar();
    host.finishProgress(
        tr("Reset completed (%1/%2 videos ready). Click 'Resume generation' to generate remaining videos.")
            .arg(workflow->completedVideoCount())
            .arg(workflow->totalVideoCount()));

    if (ownWorkflow)
    {
        delete workflow;
    }
}

void MultiVideoGenerationMethodUi::_regenerateStep(
    GenerationPaneHost &host, int row, const QUuid &projectId,
    ProductShowcaseMultiVideoWorkflow *workflow,
    int stepIndex, int count, bool replaceExisting)
{
    TableProjects *projects = host.projectsModel();
    const QDir projDir = projects->projectDir(row);
    const QString genPath = projects->projectGenerationsDir(row).absolutePath();
    const QString manifestPath = _resolveManifestPath(host, row);

    if (!workflow)
    {
        workflow = new ProductShowcaseMultiVideoWorkflow(host.paneWidget());
        if (!workflow->loadFromFile(manifestPath))
        {
            delete workflow;
            return;
        }
    }

    workflow->regenerateStep(stepIndex, count, replaceExisting);
    workflow->saveToFile(manifestPath);
    if (projDir.absoluteFilePath(MULTI_VIDEO_MANIFEST) != manifestPath)
    {
        workflow->saveToFile(projDir.absoluteFilePath(MULTI_VIDEO_MANIFEST));
    }

    host.refreshGenerationsView(row);
    host.refreshMethodToolbar();

    const QString genId = !workflow->toJson().value(QStringLiteral("generatorId")).toString().isEmpty()
        ? workflow->toJson().value(QStringLiteral("generatorId")).toString()
        : QStringLiteral("gemini-browser");
    const QVariantMap settings = host.generationSettingsModel()
        ? host.generationSettingsModel()->settingsFor(genId)
        : QVariantMap{};

    _startWorkflow(host, row, projectId, workflow);
    workflow->start(projDir.absolutePath(), genPath, genId, settings,
                    host.selectedPromptCli(), host.defaultImageCli(),
                    QStringLiteral("vertical (9:16)"));
}

bool MultiVideoGenerationMethodUi::_promptIntroSelection(
    GenerationPaneHost &host,
    ProductShowcaseMultiVideoWorkflow *workflow,
    const QList<AbstractMultiVideoWorkflow::TakeInfo> &introTakes,
    int row)
{
    if (!workflow || introTakes.isEmpty())
    {
        return false;
    }
    TableProjects *projects = host.projectsModel();
    DialogPickIntroVideo dlg(introTakes, qMax(0, workflow->selectedIntroTakeIndex()), host.paneWidget());
    if (dlg.exec() == QDialog::Accepted)
    {
        if (dlg.isRegenerateRequested())
        {
            if (!dlg.extraPrompt().isEmpty() && !workflow->steps().isEmpty())
            {
                auto &st = workflow->steps()[0];
                st.prompt = PaneGeneration::appendExtraPromptPhrase(st.prompt, dlg.extraPrompt());
            }
            host.logProgress(tr("Generating %1 more take(s) for Step 1 (Intro)...")
                                 .arg(dlg.regenerateCount()));
            _regenerateStep(host, row, projects->projectId(row), workflow, 0, dlg.regenerateCount(), false);
            return false;
        }
        if (dlg.isResetRequested())
        {
            host.logProgress(tr("Reset Step 1 (Intro)."));
            _resetStep(host, row, projects->projectId(row), workflow, 0, false);
            return false;
        }

        const int chosenIndex = dlg.selectedTakeIndex();
        host.logProgress(tr("Selected intro take %1 as base for subsequent steps.")
                             .arg(chosenIndex + 1));
        if (workflow->state() == AbstractMultiVideoWorkflow::State::Paused
            && workflow->completedVideoCount() < workflow->totalVideoCount())
        {
            host.openProgressDialog();
        }
        workflow->selectIntroTake(chosenIndex);
        host.refreshMethodToolbar();
        return true;
    }

    host.finishProgress(tr("Multi-video paused: waiting for intro video selection.\n"
                           "Click 'Resume generation' to choose your intro video and continue."));
    host.refreshMethodToolbar();
    return false;
}

bool MultiVideoGenerationMethodUi::_promptTakeSelection(
    GenerationPaneHost &host,
    ProductShowcaseMultiVideoWorkflow *workflow,
    int stepIndex,
    const QList<AbstractMultiVideoWorkflow::TakeInfo> &takes,
    int row)
{
    if (!workflow || takes.isEmpty())
    {
        return false;
    }
    TableProjects *projects = host.projectsModel();
    const QString stepTitle = (stepIndex >= 0 && stepIndex < workflow->steps().size())
        ? workflow->steps().at(stepIndex).title
        : QString{};

    DialogPickIntroVideo dlg(stepIndex, stepTitle, takes,
                             qMax(0, workflow->selectedTakeIndex(stepIndex)),
                             host.paneWidget());
    if (dlg.exec() == QDialog::Accepted)
    {
        if (dlg.isRegenerateRequested())
        {
            if (!dlg.extraPrompt().isEmpty() && stepIndex >= 0 && stepIndex < workflow->steps().size())
            {
                auto &st = workflow->steps()[stepIndex];
                st.prompt = PaneGeneration::appendExtraPromptPhrase(st.prompt, dlg.extraPrompt());
            }
            host.logProgress(tr("Generating %1 more take(s) for %2...")
                                 .arg(dlg.regenerateCount())
                                 .arg(stepTitle.isEmpty() ? tr("Step %1").arg(stepIndex + 1) : stepTitle));
            _regenerateStep(host, row, projects->projectId(row), workflow, stepIndex, dlg.regenerateCount(), false);
            return false;
        }
        if (dlg.isResetRequested())
        {
            host.logProgress(tr("Reset %1.")
                                 .arg(stepTitle.isEmpty() ? tr("Step %1").arg(stepIndex + 1) : stepTitle));
            _resetStep(host, row, projects->projectId(row), workflow, stepIndex, false);
            return false;
        }

        const int chosenIndex = dlg.selectedTakeIndex();
        host.logProgress(tr("Selected take %1 for %2.")
                             .arg(chosenIndex + 1)
                             .arg(stepTitle.isEmpty() ? tr("Step %1").arg(stepIndex + 1) : stepTitle));
        if (workflow->state() == AbstractMultiVideoWorkflow::State::Paused
            && workflow->completedVideoCount() < workflow->totalVideoCount())
        {
            host.openProgressDialog();
        }
        workflow->selectTake(stepIndex, chosenIndex);
        host.refreshMethodToolbar();
        return true;
    }

    if (workflow->completedVideoCount() < workflow->totalVideoCount())
    {
        host.finishProgress(
            tr("Multi-video paused: waiting for video selection for %1.\n"
               "Click 'Resume generation' to choose your video and continue.")
                .arg(stepTitle.isEmpty() ? tr("step %1").arg(stepIndex + 1) : stepTitle));
    }
    host.refreshMethodToolbar();
    return false;
}
