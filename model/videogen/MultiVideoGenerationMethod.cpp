#include "MultiVideoGenerationMethod.h"

#include "ProductShowcaseMultiVideoWorkflow.h"

#include <QFile>
#include <QObject>

namespace {
const QString MULTI_VIDEO_MANIFEST = QStringLiteral("multi_video_workflow.json");
}

DECLARE_GENERATION_METHOD(MultiVideoGenerationMethod)

QString MultiVideoGenerationMethod::getId() const
{
    return QStringLiteral("multi_video");
}

QString MultiVideoGenerationMethod::getDisplayName() const
{
    return QObject::tr("Multi-video");
}

int MultiVideoGenerationMethod::sortOrder() const
{
    return 20;
}

QString MultiVideoGenerationMethod::defaultProjectNamePrefix() const
{
    return QObject::tr("Multi-Video");
}

bool MultiVideoGenerationMethod::supportsAutoGeneration() const
{
    return true;
}

QStringList MultiVideoGenerationMethod::manifestFileNames() const
{
    return {MULTI_VIDEO_MANIFEST};
}

QString MultiVideoGenerationMethod::generationTypeLabel(const QDir &generationDir) const
{
    if (generationDir.exists(QStringLiteral("final_video.mp4")))
    {
        return QObject::tr("Final merged video");
    }
    if (generationDir.exists(QStringLiteral("takes"))
        && generationDir.exists(MULTI_VIDEO_MANIFEST))
    {
        return QObject::tr("Multi-video (select takes / merging)");
    }
    return AbstractGenerationMethod::generationTypeLabel(generationDir);
}

QList<AbstractGenerationMethod::PromptEntry>
MultiVideoGenerationMethod::extractPromptEntries(const QDir &projectDir,
                                                 const QDir &projectGenerationsDir,
                                                 const QDir &generationDir,
                                                 const QDir &generationTempDir,
                                                 const QString &shortCode,
                                                 const QString &projectFallbackPrompt) const
{
    ProductShowcaseMultiVideoWorkflow workflow;
    bool loaded = false;
    if (generationDir.exists(MULTI_VIDEO_MANIFEST))
    {
        loaded = workflow.loadFromFile(generationDir.absoluteFilePath(MULTI_VIDEO_MANIFEST));
    }
    if (!loaded && generationTempDir.exists(MULTI_VIDEO_MANIFEST))
    {
        loaded = workflow.loadFromFile(generationTempDir.absoluteFilePath(MULTI_VIDEO_MANIFEST));
    }
    if (!loaded && projectGenerationsDir.exists())
    {
        const QString projGenManifest = projectGenerationsDir.absoluteFilePath(MULTI_VIDEO_MANIFEST);
        if (QFile::exists(projGenManifest) && workflow.loadFromFile(projGenManifest)
            && workflow.generationShortCode() == shortCode)
        {
            loaded = true;
        }
    }
    if (!loaded && projectDir.exists())
    {
        const QString projManifest = projectDir.absoluteFilePath(MULTI_VIDEO_MANIFEST);
        if (QFile::exists(projManifest) && workflow.loadFromFile(projManifest)
            && workflow.generationShortCode() == shortCode)
        {
            loaded = true;
        }
    }

    if (loaded)
    {
        QList<PromptEntry> entries;
        const auto &steps = workflow.steps();
        for (int i = 0; i < steps.size(); ++i)
        {
            const auto &step = steps[i];
            const QString prompt = step.prompt.trimmed();
            if (prompt.isEmpty())
            {
                continue;
            }
            QString title = step.title.trimmed();
            if (title.isEmpty())
            {
                title = (step.type == AbstractMultiVideoWorkflow::StepType::Intro)
                    ? QObject::tr("Intro")
                    : QObject::tr("Step %1").arg(i + 1);
            }
            entries.append({title, prompt});
        }
        if (!entries.isEmpty())
        {
            return entries;
        }
    }

    return AbstractGenerationMethod::extractPromptEntries(
        projectDir, projectGenerationsDir, generationDir, generationTempDir,
        shortCode, projectFallbackPrompt);
}

QString MultiVideoGenerationMethod::activeWorkflowShortCode(
    const QDir &projectDir, const QDir &projectGenerationsDir) const
{
    ProductShowcaseMultiVideoWorkflow workflow;
    if (projectGenerationsDir.exists()
        && workflow.loadFromFile(projectGenerationsDir.absoluteFilePath(MULTI_VIDEO_MANIFEST)))
    {
        return workflow.generationShortCode();
    }
    if (projectDir.exists()
        && workflow.loadFromFile(projectDir.absoluteFilePath(MULTI_VIDEO_MANIFEST)))
    {
        return workflow.generationShortCode();
    }
    return QString{};
}

bool MultiVideoGenerationMethod::isSupersededDraftGeneration(
    const QDir &generationDir, const QString &activeShortCode) const
{
    if (activeShortCode.isEmpty())
    {
        return false;
    }
    ProductShowcaseMultiVideoWorkflow previous;
    if (previous.loadFromFile(generationDir.absoluteFilePath(MULTI_VIDEO_MANIFEST))
        && previous.generationShortCode() == activeShortCode)
    {
        return true;
    }
    return generationTypeLabel(generationDir) == QObject::tr("(files deleted)")
        && !generationDir.exists(MULTI_VIDEO_MANIFEST);
}
