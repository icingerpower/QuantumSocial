#include "World3dGenerationMethodUi.h"

#include "../WidgetWorld3dStudio.h"
#include "model/TableProjects.h"
#include "model/videos/CreativeCaptionService.h"
#include "model/world3d/World3dSchemas.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QMessageBox>
#include <QObject>
#include <QPushButton>
#include <QSaveFile>

namespace
{
const QString WORLD3D_MANIFEST = QStringLiteral("world_3d_production.json");
}

DECLARE_GENERATION_METHOD_UI(World3dGenerationMethodUi)

QString World3dGenerationMethodUi::methodId() const
{
    return QStringLiteral("world_3d");
}

QString World3dGenerationMethodUi::addButtonLabel() const
{
    return QObject::tr("🌐 3D World");
}

QString World3dGenerationMethodUi::addButtonObjectName() const
{
    return QStringLiteral("buttonProjectAddWorld3d");
}

QString World3dGenerationMethodUi::addButtonToolTip() const
{
    return QObject::tr(
        "Create a long-form 3D Animated World drama (5+ min, locked Kokoro character voices, "
        "optional realistic/manga/cartoon image & multi-backend video pass, QA + learning journal).");
}

QString World3dGenerationMethodUi::addButtonStyleSheet() const
{
    return QStringLiteral(
        "QPushButton { background: #0f766e; color: white; font-weight: 700; "
        "padding: 3px 8px; border-radius: 5px; }");
}

QString World3dGenerationMethodUi::workspaceButtonLabel() const
{
    return QObject::tr("🌐 3D World Studio");
}

void World3dGenerationMethodUi::onAddProjectClicked(GenerationPaneHost &host)
{
    const int row = host.projectsModel()->addProjectForMethod(
        methodId(), QObject::tr("3D World Video"));
    host.selectProjectRow(row);
    host.setWorkspaceViewActive(true);
}

QWidget *World3dGenerationMethodUi::createWorkspaceWidget(
    GenerationPaneHost &host, QWidget *parent)
{
    const QString wd = host.projectsModel() ? host.projectsModel()->workingDir().absolutePath() : QString{};
    auto *studio = new WidgetWorld3dStudio(
        host.availableClis(),
        host.generationSettingsModel(),
        host.researchStoreModel(),
        wd,
        parent,
        host.storyTemplateStoreModel());
    studio->setObjectName(QStringLiteral("widgetEmbeddedWorld3dStudio"));

    QObject::connect(
        studio,
        &WidgetWorld3dStudio::assembledVideoReady,
        studio,
        [&host](const QString &videoPath,
                const World3d::World3dProductionState &state,
                const QString &deliveryPart) {
        const int r = host.currentProjectRow();
        if (r >= 0 && host.projectsModel())
        {
            const QString sc = finalizeWorld3dCreative(
                host, r, host.projectsModel()->projectId(r), videoPath, state, deliveryPart);
            if (sc.isEmpty())
            {
                QMessageBox::warning(host.paneWidget(), QObject::tr("Save failed"),
                                     QObject::tr("Could not save this video for publishing."));
            }
        }
    });

    QObject::connect(
        studio,
        &WidgetWorld3dStudio::metadataChanged,
        studio,
        [this, &host](const QString &title, const QString &hookText) {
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

QWidget *World3dGenerationMethodUi::createProjectToolbarWidget(
    GenerationPaneHost &host, QWidget *parent)
{
    auto *container = new QWidget(parent);
    auto *lay = new QHBoxLayout(container);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    auto *btnOpen = new QPushButton(QObject::tr("Open 3D World Studio…"), container);
    btnOpen->setObjectName(QStringLiteral("buttonWorld3dOpenStudio"));
    lay->addWidget(btnOpen);

    QObject::connect(btnOpen, &QPushButton::clicked, container, [&host]() {
        host.setWorkspaceViewActive(true);
    });
    return container;
}

QWidget *World3dGenerationMethodUi::createCreativeActionsWidget(
    GenerationPaneHost &host, QWidget *parent)
{
    auto *container = new QWidget(parent);
    auto *lay = new QHBoxLayout(container);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    auto *btnFix = new QPushButton(QObject::tr("🔧 Fix / Insert Scene…"), container);
    btnFix->setObjectName(QStringLiteral("buttonGenerationFixWorld3dScene"));
    btnFix->setToolTip(QObject::tr("Jump to the 3D World Filmstrip to fix a clip or insert a new scene."));
    lay->addWidget(btnFix);

    QObject::connect(btnFix, &QPushButton::clicked, container, [&host]() {
        host.setWorkspaceViewActive(true);
    });
    return container;
}

void World3dGenerationMethodUi::onGenerateClicked(GenerationPaneHost &host, int row)
{
    Q_UNUSED(row);
    host.setWorkspaceViewActive(true);
}

void World3dGenerationMethodUi::onProjectSelected(GenerationPaneHost &host,
                                                  int row,
                                                  QWidget *workspaceWidget,
                                                  QWidget *toolbarWidget,
                                                  QWidget *creativeActionsWidget)
{
    if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(workspaceWidget))
    {
        studio->refreshCatalogProducts();
        if (host.projectsModel() && row >= 0)
        {
            studio->setProjectDir(host.projectsModel()->projectDir(row).absolutePath());
        }
        host.setWorkspaceViewActive(true);
    }
    refreshToolbarState(host, row, host.selectedVideoRecord(), toolbarWidget, creativeActionsWidget);
}

void World3dGenerationMethodUi::refreshToolbarState(GenerationPaneHost &host,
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
    auto *btnOpen = toolbarWidget->findChild<QPushButton *>(QStringLiteral("buttonWorld3dOpenStudio"));
    if (!btnOpen)
    {
        return;
    }
    World3d::World3dProductionState st;
    const QString manifest = host.projectsModel()->projectDir(row).absoluteFilePath(WORLD3D_MANIFEST);
    int approved = 0;
    int total = 0;
    if (World3d::World3dProductionState::loadFromFile(manifest, &st))
    {
        total = int(st.scenes.size());
        for (const auto &sc : st.scenes)
        {
            if (sc.state == QLatin1String("APPROVED"))
            {
                ++approved;
            }
        }
    }
    btnOpen->setText(total > 0
                         ? QObject::tr("Open 3D World Studio… (%1/%2 scenes)").arg(approved).arg(total)
                         : QObject::tr("Open 3D World Studio…"));
}

bool World3dGenerationMethodUi::openContinuationForShortCode(
    GenerationPaneHost &host,
    int row,
    const TableVideos::VideoRecord *record,
    QWidget *workspaceWidget)
{
    if (!host.projectsModel() || !record || row < 0)
    {
        return false;
    }
    host.selectProjectRow(row);
    host.setWorkspaceViewActive(true);
    if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(workspaceWidget))
    {
        studio->openFilmstripTab();
    }
    return true;
}

void World3dGenerationMethodUi::onPaneHidden(QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(workspaceWidget))
    {
        studio->stopPlayback();
    }
}

void World3dGenerationMethodUi::onAvailableClisChanged(
    const QList<AbstractCli *> &clis, QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(workspaceWidget))
    {
        studio->setAvailableClis(clis);
    }
}

void World3dGenerationMethodUi::onSelectedPromptCliChanged(
    const QString &cliName, QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(workspaceWidget))
    {
        studio->setSelectedPromptCli(cliName);
    }
}

void World3dGenerationMethodUi::onCatalogProductsRefreshed(QWidget *workspaceWidget)
{
    if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(workspaceWidget))
    {
        studio->refreshCatalogProducts();
    }
}

QString World3dGenerationMethodUi::finalizeWorld3dCreative(
    GenerationPaneHost &host,
    int row,
    const QUuid &projectId,
    const QString &assembledVideoPath,
    const World3d::World3dProductionState &state,
    const QString &deliveryPart,
    int openingOverride)
{
    TableProjects *projects = host.projectsModel();
    if (!projects || row < 0 || assembledVideoPath.isEmpty() || !QFileInfo::exists(assembledVideoPath))
    {
        return QString{};
    }

    const QString cleanPart = deliveryPart.trimmed().toLower().isEmpty()
        ? QStringLiteral("full")
        : deliveryPart.trimmed().toLower();
    const QDir staging(projects->stagingDir(row).absoluteFilePath(
        QStringLiteral("world3d_%1").arg(QDateTime::currentMSecsSinceEpoch())));
    staging.mkpath(QStringLiteral("."));

    const QString destName = (cleanPart == QLatin1String("full"))
        ? QStringLiteral("world3d_video.mp4")
        : QStringLiteral("world3d_%1.mp4").arg(cleanPart);
    const QString stagedVideo = staging.absoluteFilePath(destName);
    QFile::remove(stagedVideo);
    if (!QFile::copy(assembledVideoPath, stagedVideo))
    {
        return QString{};
    }

    QString shortCode;
    const QDir genDir = host.finalizeCreative(row, projectId, {stagedVideo}, staging, {}, &shortCode);
    if (shortCode.isEmpty() || !genDir.exists(destName)) return {};
    const QDir tempDir = projects->generationTempDir(row, shortCode);

    World3d::World3dProductionState savedState = state;
    if (state.activeBeginIndex() >= 0)
        savedState.selectedBeginIndex = state.activeBeginIndex();
    if (openingOverride >= 0)
    {
        // An alternate cut has its own caption context. Never change the working
        // project's selected opening, approvals or assembled Part 1.
        savedState.selectedBeginIndex = openingOverride;
        savedState.assembledVideoPath = genDir.filePath(destName);
        savedState.partAssembledVideoPaths.insert(cleanPart == QLatin1String("full") ? 0 : 1,
                                                  savedState.assembledVideoPath);
    }
    savedState.finalizedShortCode = shortCode;
    if (cleanPart.startsWith(QLatin1String("part")))
    {
        bool ok = false;
        const int pNum = cleanPart.mid(4).toInt(&ok);
        if (ok && pNum > 0)
        {
            savedState.partFinalizedShortCodes.insert(pNum, shortCode);
        }
    }
    savedState.stage = QStringLiteral("FINALIZED");
    savedState.saveToFile(genDir.absoluteFilePath(WORLD3D_MANIFEST));
    if (openingOverride < 0)
        savedState.saveToFile(projects->projectDir(row).absoluteFilePath(WORLD3D_MANIFEST));

    // A project-wide caption may spoil later parts or refer to another opening.
    // For individual cuts, generate suggestions from their own saved scenes on demand.
    const QString desc = savedState.postDescription.trimmed();
    if (cleanPart == QLatin1String("full") && savedState.beginVariants.size() <= 1
        && CreativeCaptionService::hasPublishableDescriptionAndHashtags(desc))
    {
        const QString hook = savedState.hookText.trimmed().isEmpty()
            ? savedState.title.trimmed() : savedState.hookText.trimmed();
        const QList<QPair<QString, QString>> hooksList{{hook, desc}};
        CreativeCaptionService::saveHooksFile(tempDir, hooksList, shortCode, savedState.config.idea);
        CreativeCaptionService::saveHooksFile(genDir, hooksList, shortCode, savedState.config.idea);
        host.saveChosenHookDescription(row, {{genDir, shortCode}}, hook, desc);
    }

    const QJsonObject dna = savedState.toCreativeDna(shortCode, cleanPart);
    {
        QSaveFile df(genDir.absoluteFilePath(QStringLiteral("creative_dna.json")));
        if (df.open(QIODevice::WriteOnly))
        {
            df.write(QJsonDocument(dna).toJson(QJsonDocument::Indented));
            df.commit();
        }
    }

    host.refreshGenerationsView(row);
    host.showGenerationPreview(genDir);
    host.notifyCreativeGenerated(shortCode);
    return shortCode;
}
