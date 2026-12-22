#include "StoryVideoGenerationMethod.h"

#include "StorySchemas.h"

#include <QFile>
#include <QObject>

namespace {
const QString STORY_MANIFEST = QStringLiteral("story_production.json");
}

DECLARE_GENERATION_METHOD(StoryVideoGenerationMethod)

QString StoryVideoGenerationMethod::getId() const
{
    return QStringLiteral("story");
}

QString StoryVideoGenerationMethod::getDisplayName() const
{
    return QObject::tr("Story");
}

int StoryVideoGenerationMethod::sortOrder() const
{
    return 30;
}

QString StoryVideoGenerationMethod::defaultProjectNamePrefix() const
{
    return QObject::tr("Story Video");
}

bool StoryVideoGenerationMethod::supportsAutoGeneration() const
{
    return false;
}

QStringList StoryVideoGenerationMethod::manifestFileNames() const
{
    return {STORY_MANIFEST};
}

QList<AbstractGenerationMethod::PromptEntry>
StoryVideoGenerationMethod::extractPromptEntries(const QDir &projectDir,
                                                 const QDir &projectGenerationsDir,
                                                 const QDir &generationDir,
                                                 const QDir &generationTempDir,
                                                 const QString &shortCode,
                                                 const QString &projectFallbackPrompt) const
{
    Storytelling::StoryProductionState state;
    bool loaded = false;
    if (generationDir.exists(STORY_MANIFEST))
    {
        loaded = Storytelling::StoryProductionState::loadFromFile(
            generationDir.absoluteFilePath(STORY_MANIFEST), &state);
    }
    if (!loaded && projectDir.exists(STORY_MANIFEST))
    {
        Storytelling::StoryProductionState rootState;
        if (Storytelling::StoryProductionState::loadFromFile(
                projectDir.absoluteFilePath(STORY_MANIFEST), &rootState)
            && (rootState.finalizedShortCode == shortCode
                || rootState.part1ShortCode == shortCode
                || rootState.part2ShortCode == shortCode
                || rootState.part3ShortCode == shortCode
                || rootState.fullShortCode == shortCode))
        {
            state = rootState;
            loaded = true;
        }
    }

    if (loaded)
    {
        QList<PromptEntry> entries;
        if (!state.userBrief.trimmed().isEmpty())
        {
            entries.append({QObject::tr("Story Brief"), state.userBrief.trimmed()});
        }
        for (int i = 0; i < state.shots.size(); ++i)
        {
            const auto &shot = state.shots[i];
            const QString vp = shot.videoPrompt.trimmed();
            if (!vp.isEmpty())
            {
                entries.append({QObject::tr("Shot %1").arg(i + 1), vp});
            }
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
