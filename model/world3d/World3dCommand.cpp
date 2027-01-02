#pragma GCC optimize("O1")

#include "World3dCommand.h"

#include "AbstractCli.h"
#include "World3dProductionWorkflow.h"
#include "model/research/ResearchStore.h"
#include "model/videogen/TableGenerationSettings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <iostream>
#include <memory>

namespace
{
AbstractCli *resolveOptionalCli(const QString &name, const QList<AbstractCli *> &allClis)
{
    if (name.trimmed().isEmpty())
    {
        return nullptr;
    }
    if (AbstractCli *found = AbstractCli::findByName(name.trimmed(), true))
    {
        return found;
    }
    for (AbstractCli *c : allClis)
    {
        if (c && c->getName().compare(name.trimmed(), Qt::CaseInsensitive) == 0)
        {
            return c;
        }
    }
    return nullptr;
}

AbstractCli *resolveCliOrFallback(const QString &name, const QList<AbstractCli *> &allClis)
{
    if (AbstractCli *found = resolveOptionalCli(name, allClis))
    {
        return found;
    }
    return allClis.isEmpty() ? nullptr : allClis.first();
}

QCoro::Task<void> runWorld3dTask(World3d::World3dProductionWorkflow *workflow,
                                 World3d::World3dProductionWorkflow::RunContext ctx,
                                 int partNumber,
                                 bool beginsOnly,
                                 bool scriptOnly,
                                 int *outExitCode)
{
    World3d::World3dProductionWorkflow::StepResult res;
    if (scriptOnly)
    {
        res = co_await workflow->runStep1InitialScript(ctx);
        if (res.ok && !workflow->isCancelled())
        {
            res = co_await workflow->runStep2ScriptReviewLoop(ctx);
        }
    }
    else
    {
        res = beginsOnly
            ? co_await workflow->runStep7To9BeginVariantsOnly(ctx)
            : co_await workflow->runFullPipeline(ctx, partNumber);
    }
    if (res.ok)
    {
        std::cout << "SUCCESS: " << res.message.toStdString()
                  << "\nOUTPUT: " << res.outputPath.toStdString() << std::endl;
        if (outExitCode) *outExitCode = 0;
    }
    else
    {
        std::cerr << "FAILED: " << res.message.toStdString() << std::endl;
        if (outExitCode) *outExitCode = 1;
    }
    QCoreApplication::exit(outExitCode ? *outExitCode : 1);
}
} // namespace

int World3dCommand::run(const QStringList &arguments)
{
    if (arguments.size() < 4)
    {
        std::cerr << "Usage: QuantumSocial world3d <projectDir> <workingDir> [partNumber] [--approve-3d | --begins-only]\n";
        return 2;
    }

    const QString projectDir = QDir(arguments.at(2)).absolutePath();
    const QString workingDir = QDir(arguments.at(3)).absolutePath();
    int partNumber = 1;
    if (arguments.size() >= 5)
    {
        bool ok = false;
        const int parsed = arguments.at(4).toInt(&ok);
        if (ok && parsed >= 0)
        {
            partNumber = parsed;
        }
    }

    if (!QFileInfo::exists(QDir(projectDir).absoluteFilePath(QStringLiteral("world_3d_production.json"))))
    {
        std::cerr << "No world_3d_production.json found in " << projectDir.toStdString() << '\n';
        return 1;
    }

    World3d::World3dProductionWorkflow workflow;
    workflow.setProjectDir(projectDir);

    const auto &cfg = workflow.state().config;
    const bool beginsOnly = arguments.contains(QStringLiteral("--begins-only"));
    const bool scriptOnly = arguments.contains(QStringLiteral("--script-only"));
    if (arguments.contains(QStringLiteral("--approve-3d")))
    {
        if (beginsOnly || partNumber > cfg.totalParts || !cfg.humanValidate3dFirst || cfg.effectiveThreeDOnly())
        {
            std::cerr << "Approval requires a valid part and a realistic project with manual 3D review enabled.\n";
            return 2;
        }
        const auto result = workflow.approve3dPart(cfg.totalParts == 1 ? 1 : partNumber);
        auto &stream = result.ok ? std::cout : std::cerr;
        stream << result.message.toStdString() << std::endl;
        return result.ok ? 0 : 1;
    }

    TableGenerationSettings genSettings(workingDir);
    ResearchStore researchStore(workingDir);
    const QList<AbstractCli *> allClis = AbstractCli::ALL_CLIS();

    World3d::World3dProductionWorkflow::RunContext ctx;
    ctx.scriptCli = resolveCliOrFallback(cfg.scriptCliName, allClis);
    ctx.sceneBreakdownCli = resolveCliOrFallback(cfg.sceneBreakdownCliName, allClis);
    ctx.reviewCli = resolveCliOrFallback(cfg.reviewCliName, allClis);
    ctx.threeDGenCli = resolveCliOrFallback(cfg.threeDGenCliName, allClis);
    ctx.imageRegenCli = resolveCliOrFallback(cfg.imageRegenCliName, allClis);
    ctx.qaCli = resolveCliOrFallback(cfg.qaCliName, allClis);
    ctx.policyFallbackCli = resolveOptionalCli(cfg.policyFallbackCliName, allClis);
    ctx.generationSettings = &genSettings;
    ctx.researchStore = &researchStore;
    ctx.workingDirPath = workingDir;

    std::cout << "World3D CLI runner starting:"
              << "\n  projectDir : " << projectDir.toStdString()
              << "\n  workingDir : " << workingDir.toStdString()
              << "\n  targetPart : " << partNumber
              << "\n  stage      : " << workflow.state().stage.toStdString()
              << "\n  scriptCli  : " << (ctx.scriptCli ? ctx.scriptCli->getName().toStdString() : "<none>")
              << "\n  scenesCli  : " << (ctx.sceneBreakdownCli ? ctx.sceneBreakdownCli->getName().toStdString() : "<none>")
              << "\n  reviewCli  : " << (ctx.reviewCli ? ctx.reviewCli->getName().toStdString() : "<none>")
              << "\n  imageCli   : " << (ctx.imageRegenCli ? ctx.imageRegenCli->getName().toStdString() : "<none>")
              << "\n  qaCli      : " << (ctx.qaCli ? ctx.qaCli->getName().toStdString() : "<none>")
              << "\n  policyCli  : " << (ctx.policyFallbackCli ? ctx.policyFallbackCli->getName().toStdString() : "<disabled>")
              << "\n  faceGenId  : " << (cfg.preferredFaceVideoGeneratorId.isEmpty() ? "<none>" : cfg.preferredFaceVideoGeneratorId.toStdString())
              << std::endl;

    QObject::connect(&workflow, &World3d::World3dProductionWorkflow::logMessage,
                     [](const QString &msg) {
        std::cout << msg.toStdString() << std::endl;
    });
    QObject::connect(&workflow, &World3d::World3dProductionWorkflow::stageProgress,
                     [](int cur, int tot, const QString &label) {
        std::cout << "[Progress " << cur << "/" << tot << "] " << label.toStdString() << std::endl;
    });

    int exitCode = 1;
    std::unique_ptr<QCoro::Task<void>> activeTask;
    QTimer::singleShot(0, [&]() {
        activeTask = std::make_unique<QCoro::Task<void>>(
            runWorld3dTask(&workflow, ctx, partNumber, beginsOnly, scriptOnly, &exitCode));
    });

    return QCoreApplication::exec();
}
