#include "StoryVideoGenerationMethodUi.h"

#include "../DialogStoryGeneration.h"
#include "../WidgetStoryStudio.h"
#include "model/TableProjects.h"
#include "model/research/ProductVideoIndex.h"
#include "model/research/ResearchStore.h"
#include "model/storytelling/StoryDevelopment.h"
#include "model/storytelling/StorySchemas.h"
#include "model/videos/CreativeCaptionService.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QObject>
#include <QPushButton>
#include <QSaveFile>

namespace {
const QString STORY_MANIFEST = QStringLiteral("story_production.json");
}

DECLARE_GENERATION_METHOD_UI(StoryVideoGenerationMethodUi)

QString StoryVideoGenerationMethodUi::methodId() const
{
    return QStringLiteral("story");
}

QString StoryVideoGenerationMethodUi::addButtonLabel() const
{
    return QObject::tr("🎬 Story Video");
}

QString StoryVideoGenerationMethodUi::addButtonObjectName() const
{
    return QStringLiteral("buttonProjectAddStory");
}

QString StoryVideoGenerationMethodUi::addButtonToolTip() const
{
    return QObject::tr(
        "Create a Pradize AI Story Video project right inside PaneGeneration "
        "(Product Picker, Batch Per-Clip Feedback, Google Flow, and optional gaming/luxury upgrade overlay).");
}

QString StoryVideoGenerationMethodUi::addButtonStyleSheet() const
{
    return QStringLiteral(
        "QPushButton { background: #2563eb; color: white; font-weight: 700; "
        "padding: 3px 8px; border-radius: 5px; }");
}

QString StoryVideoGenerationMethodUi::workspaceButtonLabel() const
{
    return QObject::tr("🎬 Story Studio (Human-in-the-Loop)");
}

void StoryVideoGenerationMethodUi::onAddProjectClicked(GenerationPaneHost &host)
{
    const int row = host.projectsModel()->addProjectForMethod(
        methodId(), QObject::tr("Story Video"));
    host.selectProjectRow(row);
    host.setWorkspaceViewActive(true);
}

QWidget *StoryVideoGenerationMethodUi::createWorkspaceWidget(
    GenerationPaneHost &host, QWidget *parent)
{
    auto *studio = new WidgetStoryStudio(
        host.availableClis(),
        host.generationSettingsModel(),
        host.researchStoreModel(),
        parent);
    studio->setObjectName(QStringLiteral("widgetEmbeddedStoryStudio"));

    QObject::connect(
        studio,
        &WidgetStoryStudio::assembledVideoReady,
        studio,
        [this, &host](const QString &videoPath,
                      const Storytelling::StoryProductionState &state,
                      const QString &deliveryPart) {
        const int r = host.currentProjectRow();
        if (r >= 0 && host.projectsModel())
        {
            const QString sc = finalizeStoryCreative(
                host, r, host.projectsModel()->projectId(r), videoPath, state, deliveryPart);
            if (!sc.isEmpty())
            {
                QMessageBox::information(
                    host.paneWidget(),
                    QObject::tr("Story Video Saved"),
                    QObject::tr("Saved confirmed story video (%1) as %2.\n"
                                "Switch to 'Saved Generations & Publish Status' anytime to publish, "
                                "patch a failed part, or generate Part 2 later.")
                        .arg(deliveryPart, sc));
            }
        }
    });

    QObject::connect(
        studio,
        &WidgetStoryStudio::storyMetadataChanged,
        studio,
        [this, &host](const QString &title, const QString &hookText, const QString &) {
        const int r = host.currentProjectRow();
        TableProjects *projects = host.projectsModel();
        if (r >= 0 && projects && projects->projectType(r) == methodId())
        {
            if (!title.trimmed().isEmpty())
            {
                projects->setData(projects->index(r, TableProjects::IND_NAME), title.trimmed());
            }
            if (!hookText.trimmed().isEmpty())
            {
                projects->setData(projects->index(r, TableProjects::IND_HOOK), hookText.trimmed());
            }
        }
    });

    return studio;
}

void StoryVideoGenerationMethodUi::onPopOutWorkspace(
    GenerationPaneHost &host, int row, QWidget *workspaceWidget)
{
    Q_UNUSED(workspaceWidget);
    if (!host.projectsModel() || row < 0 || row >= host.projectsModel()->rowCount())
    {
        return;
    }
    _openStoryStudioDialog(host, row, host.projectsModel()->projectDir(row).absolutePath());
}

QWidget *StoryVideoGenerationMethodUi::createProjectToolbarWidget(
    GenerationPaneHost &host, QWidget *parent)
{
    auto *container = new QWidget{parent};
    auto *lay = new QHBoxLayout{container};
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    auto *btnOpen = new QPushButton{QObject::tr("Open Story Studio…"), container};
    btnOpen->setObjectName(QStringLiteral("buttonStoryOpenStudio"));
    btnOpen->setToolTip(QObject::tr(
        "Open the AI Story Video Studio to edit shots, resume Google Flow generation, "
        "complete a teaser story, or re-assemble."));
    lay->addWidget(btnOpen);

    QObject::connect(btnOpen, &QPushButton::clicked, container, [&host]() {
        host.setWorkspaceViewActive(true);
    });
    return container;
}

QWidget *StoryVideoGenerationMethodUi::createCreativeActionsWidget(
    GenerationPaneHost &host, QWidget *parent)
{
    auto *container = new QWidget{parent};
    auto *lay = new QHBoxLayout{container};
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    auto *btnFix = new QPushButton{QObject::tr("🔧 Fix Part / Part 2…"), container};
    btnFix->setObjectName(QStringLiteral("buttonGenerationFixStoryPart"));
    btnFix->setToolTip(QObject::tr(
        "Open the selected saved storytelling creative directly in the Shot Filmstrip & Surgical Patch UI "
        "to fix a failed segment OR generate & upload standalone Part 2 later."));
    lay->addWidget(btnFix);

    QObject::connect(btnFix, &QPushButton::clicked, container, [this, &host]() {
        const TableVideos::VideoRecord *rec = host.selectedVideoRecord();
        const int row = host.currentProjectRow();
        if (!rec || row < 0)
        {
            QMessageBox::information(
                host.paneWidget(),
                QObject::tr("Select a Creative"),
                QObject::tr("Select a saved storytelling creative in the Generations list first."));
            return;
        }
        if (!openContinuationForShortCode(host, row, rec, nullptr))
        {
            QMessageBox::information(
                host.paneWidget(),
                QObject::tr("Not a Storytelling Creative"),
                QObject::tr("Creative %1 was not created by the Story Studio (no story_production.json found).")
                    .arg(rec->shortCode));
        }
    });
    return container;
}

void StoryVideoGenerationMethodUi::onGenerateClicked(GenerationPaneHost &host, int row)
{
    if (!host.projectsModel() || row < 0)
    {
        return;
    }
    _openStoryStudioDialog(host, row, host.projectsModel()->projectDir(row).absolutePath());
}

void StoryVideoGenerationMethodUi::onProjectSelected(GenerationPaneHost &host,
                                                     int row,
                                                     QWidget *workspaceWidget,
                                                     QWidget *toolbarWidget,
                                                     QWidget *creativeActionsWidget)
{
    if (auto *studio = qobject_cast<WidgetStoryStudio *>(workspaceWidget))
    {
        studio->refreshCatalogProducts();
        if (host.projectsModel() && row >= 0)
        {
            studio->setProjectDir(host.projectsModel()->projectDir(row).absolutePath());
        }
        host.setWorkspaceViewActive(true);
    }
    refreshToolbarState(host, row, host.selectedVideoRecord(),
                        toolbarWidget, creativeActionsWidget);
}

void StoryVideoGenerationMethodUi::refreshToolbarState(
    GenerationPaneHost &host,
    int row,
    const TableVideos::VideoRecord *selectedRecord,
    QWidget *toolbarWidget,
    QWidget *creativeActionsWidget)
{
    Q_UNUSED(selectedRecord);
    Q_UNUSED(creativeActionsWidget);
    if (!toolbarWidget || !host.projectsModel() || row < 0)
    {
        return;
    }
    auto *btnOpen = toolbarWidget->findChild<QPushButton *>(QStringLiteral("buttonStoryOpenStudio"));
    if (!btnOpen)
    {
        return;
    }
    Storytelling::StoryProductionState st;
    const QString storyManifest = host.projectsModel()->projectDir(row).absoluteFilePath(STORY_MANIFEST);
    int approved = 0;
    int total = 0;
    if (Storytelling::StoryProductionState::loadFromFile(storyManifest, &st))
    {
        total = int(st.shots.size());
        for (const auto &s : st.shots)
        {
            if (s.state == QLatin1String("APPROVED"))
            {
                ++approved;
            }
        }
    }
    btnOpen->setEnabled(true);
    btnOpen->setText(total > 0
                         ? QObject::tr("Open Story Studio… (%1/%2 shots)").arg(approved).arg(total)
                         : QObject::tr("Open Story Studio…"));
}

bool StoryVideoGenerationMethodUi::openContinuationForShortCode(
    GenerationPaneHost &host,
    int row,
    const TableVideos::VideoRecord *record,
    QWidget *workspaceWidget)
{
    Q_UNUSED(workspaceWidget);
    TableProjects *projects = host.projectsModel();
    if (!projects || !record || row < 0)
    {
        return false;
    }
    const QDir genDir = projects->generationDir(row, record->shortCode, false);
    const QString genManifest = genDir.absoluteFilePath(STORY_MANIFEST);
    const QDir projDir = projects->projectDir(row);
    const QString projManifest = projDir.absoluteFilePath(STORY_MANIFEST);

    QString targetDir;
    if (QFileInfo::exists(genManifest))
    {
        Storytelling::StoryProductionState st;
        if (Storytelling::StoryProductionState::loadFromFile(genManifest, &st) && !st.storyId.isEmpty())
        {
            const QString dedicatedDir = projDir.absoluteFilePath(
                QStringLiteral("stories/story_%1").arg(st.storyId));
            if (QFileInfo::exists(QDir{dedicatedDir}.absoluteFilePath(STORY_MANIFEST)))
            {
                targetDir = dedicatedDir;
            }
            else if (QFileInfo::exists(projManifest))
            {
                Storytelling::StoryProductionState rootSt;
                if (Storytelling::StoryProductionState::loadFromFile(projManifest, &rootSt)
                    && rootSt.storyId == st.storyId)
                {
                    targetDir = projDir.absolutePath();
                }
            }
            if (targetDir.isEmpty())
            {
                QDir{}.mkpath(dedicatedDir);
                QFile::copy(genManifest, QDir{dedicatedDir}.absoluteFilePath(STORY_MANIFEST));
                targetDir = dedicatedDir;
            }
        }
    }
    if (targetDir.isEmpty() && QFileInfo::exists(projManifest))
    {
        targetDir = projDir.absolutePath();
    }
    if (targetDir.isEmpty())
    {
        return false;
    }

    QString savedMp4;
    const QFileInfoList vids = genDir.entryInfoList(
        {QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")},
        QDir::Files, QDir::Name);
    if (!vids.isEmpty())
    {
        savedMp4 = vids.first().absoluteFilePath();
    }

    host.selectProjectRow(row);
    host.setWorkspaceViewActive(false);
    _openStoryStudioDialog(host, row, targetDir, /*jumpToPatchTab=*/true, savedMp4);
    return true;
}

void StoryVideoGenerationMethodUi::onPaneHidden(QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetStoryStudio *>(workspaceWidget))
    {
        studio->stopPlayback();
    }
}

void StoryVideoGenerationMethodUi::onAvailableClisChanged(
    const QList<AbstractCli *> &clis, QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetStoryStudio *>(workspaceWidget))
    {
        studio->setAvailableClis(clis);
    }
}

void StoryVideoGenerationMethodUi::onSelectedPromptCliChanged(
    const QString &cliName, QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetStoryStudio *>(workspaceWidget))
    {
        studio->setSelectedPromptCli(cliName);
    }
}

void StoryVideoGenerationMethodUi::onCatalogProductsRefreshed(QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetStoryStudio *>(workspaceWidget))
    {
        studio->refreshCatalogProducts();
    }
}

void StoryVideoGenerationMethodUi::_openStoryStudioDialog(
    GenerationPaneHost &host,
    int row,
    const QString &storyDir,
    bool jumpToPatchTab,
    const QString &existingVideoPath)
{
    TableProjects *projects = host.projectsModel();
    if (!projects || row < 0 || row >= projects->rowCount() || storyDir.isEmpty())
    {
        return;
    }
    const QUuid projectId = projects->projectId(row);
    QDir{}.mkpath(storyDir);

    DialogStoryGeneration dlg(
        storyDir,
        host.availableClis(),
        host.generationSettingsModel(),
        host.researchStoreModel(),
        host.paneWidget());
    if (jumpToPatchTab)
    {
        dlg.openProductionPatchTab(existingVideoPath);
    }
    QObject::connect(
        &dlg,
        &DialogStoryGeneration::assembledVideoReady,
        &dlg,
        [this, &host, row, projectId](const QString &videoPath,
                                      const Storytelling::StoryProductionState &state,
                                      const QString &deliveryPart) {
        finalizeStoryCreative(host, row, projectId, videoPath, state, deliveryPart);
    });
    dlg.exec();

    if (QDir::cleanPath(storyDir) == QDir::cleanPath(projects->projectDir(row).absolutePath()))
    {
        const auto finalState = dlg.currentState();
        if (!finalState.title.trimmed().isEmpty())
        {
            projects->setData(projects->index(row, TableProjects::IND_NAME), finalState.title.trimmed());
        }
        if (!finalState.hookText.trimmed().isEmpty())
        {
            projects->setData(projects->index(row, TableProjects::IND_HOOK), finalState.hookText.trimmed());
        }
    }
    host.refreshGenerationsView(row);
    host.refreshMethodToolbar();
}

QString StoryVideoGenerationMethodUi::finalizeStoryCreative(
    GenerationPaneHost &host,
    int row,
    const QUuid &projectId,
    const QString &assembledVideoPath,
    const Storytelling::StoryProductionState &state,
    const QString &deliveryPart)
{
    TableProjects *projects = host.projectsModel();
    if (!projects || row < 0 || assembledVideoPath.isEmpty() || !QFileInfo::exists(assembledVideoPath))
    {
        return QString{};
    }
    const QString cleanPart = deliveryPart.trimmed().toLower().isEmpty()
        ? QStringLiteral("full")
        : deliveryPart.trimmed().toLower();
    const int part = Storytelling::Development::deliveryNumber(cleanPart);
    const auto issues = Storytelling::Development::saveIssues(state, part, assembledVideoPath);
    if (!issues.isEmpty())
    {
        host.logProgress(QObject::tr("Story draft cannot be finalized. %1")
                             .arg(issues.join(QStringLiteral(", "))));
        return QString{};
    }

    const QDir staging(projects->stagingDir(row).absoluteFilePath(
        QStringLiteral("story_%1").arg(QDateTime::currentMSecsSinceEpoch())));
    staging.mkpath(QStringLiteral("."));

    const QString destName = (cleanPart == QLatin1String("part1"))
        ? QStringLiteral("story_part1.mp4")
        : (cleanPart == QLatin1String("part2")
               ? QStringLiteral("story_part2.mp4")
               : (cleanPart == QLatin1String("part3")
                      ? QStringLiteral("story_part3.mp4")
                      : QStringLiteral("story_video.mp4")));
    const QString stagedVideo = staging.absoluteFilePath(destName);
    QFile::remove(stagedVideo);
    if (!QFile::copy(assembledVideoPath, stagedVideo))
    {
        return QString{};
    }

    QString shortCode;
    const QDir genDir = host.finalizeCreative(row, projectId, {stagedVideo}, staging, {}, &shortCode);
    const QDir tempDir = projects->generationTempDir(row, shortCode);

    Storytelling::StoryProductionState savedState = state;
    savedState.finalizedShortCode = shortCode;
    if (cleanPart == QLatin1String("part1")) savedState.part1ShortCode = shortCode;
    else if (cleanPart == QLatin1String("part2")) savedState.part2ShortCode = shortCode;
    else if (cleanPart == QLatin1String("part3")) savedState.part3ShortCode = shortCode;
    else savedState.fullShortCode = shortCode;
    savedState.saveToFile(genDir.absoluteFilePath(STORY_MANIFEST));
    savedState.saveToFile(projects->projectDir(row).absoluteFilePath(STORY_MANIFEST));
    if (!savedState.storyId.isEmpty())
    {
        const QString dedicatedManifest = projects->projectDir(row).absoluteFilePath(
            QStringLiteral("stories/story_%1/story_production.json").arg(savedState.storyId));
        if (QFileInfo::exists(dedicatedManifest))
        {
            savedState.saveToFile(dedicatedManifest);
        }
    }

    const QString baseHook = !state.hookText.trimmed().isEmpty() ? state.hookText.trimmed() : state.title;
    QString hook = baseHook;
    if (cleanPart == QLatin1String("part2") && !baseHook.contains(QLatin1String("Part 2"), Qt::CaseInsensitive))
    {
        hook = QStringLiteral("Part 2: %1").arg(baseHook);
    }
    else if (cleanPart == QLatin1String("part3") && !baseHook.contains(QLatin1String("Part 3"), Qt::CaseInsensitive))
    {
        hook = QStringLiteral("Part 3: %1").arg(baseHook);
    }
    QString desc = !state.postDescription.trimmed().isEmpty()
        ? state.postDescription.trimmed()
        : QStringLiteral("#pradize #highheels #outfitupgrade #fashionstory");
    if (part > 0 && !state.storyArc.isEmpty())
    {
        const auto chapter = Storytelling::Development::chapter(state, part);
        hook = chapter.value(QStringLiteral("hook")).toString(hook);
        desc = chapter.value(QStringLiteral("description")).toString(desc);
    }
    QList<QPair<QString, QString>> hooksList = state.suggestedHooks;
    if (hooksList.isEmpty())
    {
        hooksList << qMakePair(hook, desc);
    }
    CreativeCaptionService::saveHooksFile(tempDir, hooksList, shortCode, state.userBrief);
    CreativeCaptionService::saveHooksFile(genDir, hooksList, shortCode, state.userBrief);
    host.saveChosenHookDescription(row, {{genDir, shortCode}}, hook, desc);

    QJsonObject dna = savedState.toCreativeDna(shortCode, {}, cleanPart);
    QJsonObject prodObj;
    if (ResearchStore *store = host.researchStoreModel())
    {
        if (!state.bible.productId.isEmpty())
        {
            prodObj = store->product(state.bible.productId);
            if (!prodObj.isEmpty())
            {
                ProductVideoIndex::applyProductFieldsToDna(dna, prodObj);
            }
        }
    }
    {
        QSaveFile df(genDir.absoluteFilePath(QStringLiteral("creative_dna.json")));
        if (df.open(QIODevice::WriteOnly))
        {
            df.write(QJsonDocument(dna).toJson(QJsonDocument::Indented));
            df.commit();
        }
    }
    if (!prodObj.isEmpty())
    {
        ProductVideoIndex::writeGenerationMetadata(
            genDir, prodObj, shortCode, projectId.toString(QUuid::WithoutBraces));
    }

    host.refreshGenerationsView(row);
    host.showGenerationPreview(genDir);
    host.notifyCreativeGenerated(shortCode);
    return shortCode;
}
