#include "World3dGenerationMethod.h"

#include "World3dSchemas.h"

#include <QObject>
#include <QFile>
#include <QSaveFile>

namespace
{
const QString WORLD3D_MANIFEST = QStringLiteral("world_3d_production.json");
const QString AUTO_PUBLISH_FILE = QStringLiteral("world3d_auto_publish.txt");
}

DECLARE_GENERATION_METHOD(World3dGenerationMethod)

QString World3dGenerationMethod::getId() const
{
    return QStringLiteral("world_3d");
}

QString World3dGenerationMethod::getDisplayName() const
{
    return QObject::tr("3D World");
}

int World3dGenerationMethod::sortOrder() const
{
    return 40;
}

QString World3dGenerationMethod::defaultProjectNamePrefix() const
{
    return QObject::tr("3D World Video");
}

bool World3dGenerationMethod::supportsAutoGeneration() const
{
    return false;
}

bool World3dGenerationMethod::autoPublishEnabled(const QDir &generationDir, const QString &shortCode)
{
    QFile file(generationDir.filePath(AUTO_PUBLISH_FILE));
    return !shortCode.isEmpty() && file.open(QIODevice::ReadOnly)
        && file.readAll().trimmed() == shortCode.toUtf8();
}

bool World3dGenerationMethod::setAutoPublishEnabled(const QDir &generationDir, const QString &shortCode,
                                                    bool enabled)
{
    const QString path = generationDir.filePath(AUTO_PUBLISH_FILE);
    if (!enabled) return !QFile::exists(path) || QFile::remove(path);
    if (shortCode.isEmpty() || !generationDir.exists()) return false;
    QSaveFile file(path);
    const QByteArray code = shortCode.toUtf8();
    return file.open(QIODevice::WriteOnly) && file.write(code) == code.size() && file.commit();
}

QStringList World3dGenerationMethod::manifestFileNames() const
{
    return {WORLD3D_MANIFEST};
}

QList<AbstractGenerationMethod::PromptEntry>
World3dGenerationMethod::extractPromptEntries(const QDir &projectDir,
                                              const QDir &projectGenerationsDir,
                                              const QDir &generationDir,
                                              const QDir &generationTempDir,
                                              const QString &shortCode,
                                              const QString &projectFallbackPrompt) const
{
    World3d::World3dProductionState state;
    bool loaded = false;
    if (generationDir.exists(WORLD3D_MANIFEST))
    {
        loaded = World3d::World3dProductionState::loadFromFile(
            generationDir.absoluteFilePath(WORLD3D_MANIFEST), &state);
    }
    if (!loaded && projectDir.exists(WORLD3D_MANIFEST))
    {
        World3d::World3dProductionState rootState;
        if (World3d::World3dProductionState::loadFromFile(
                projectDir.absoluteFilePath(WORLD3D_MANIFEST), &rootState)
            && (rootState.finalizedShortCode == shortCode || rootState.finalizedShortCode.isEmpty()))
        {
            state = rootState;
            loaded = true;
        }
    }

    if (loaded)
    {
        QList<PromptEntry> entries;
        if (!state.config.idea.trimmed().isEmpty())
        {
            entries.append({QObject::tr("3D World Idea"), state.config.idea.trimmed()});
        }
        for (int i = 0; i < state.scenes.size(); ++i)
        {
            const auto &sc = state.scenes[i];
            const QString p = !sc.videoPrompt.trimmed().isEmpty()
                ? sc.videoPrompt.trimmed()
                : sc.visualDescription.trimmed();
            if (!p.isEmpty())
            {
                entries.append({QObject::tr("Scene %1 (%2)").arg(i + 1).arg(sc.clipType), p});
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
