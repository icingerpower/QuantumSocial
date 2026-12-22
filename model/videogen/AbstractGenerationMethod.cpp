#include "AbstractGenerationMethod.h"

#include "VideoGenerationRecipe.h"
#include "model/PromptLessons.h"

#include <algorithm>

#include <QFile>
#include <QObject>
#include <QRegularExpression>

namespace {

QString cleanPromptFormatSuffix(QString p)
{
    p = PromptLessons::stripPromptSection(p);
    static const QRegularExpression formatRe{QStringLiteral("\\s*Video format:.*$")};
    const QString cleaned = p.remove(formatRe).trimmed();
    return cleaned.isEmpty() ? p.trimmed() : cleaned;
}

} // namespace

QMap<QString, AbstractGenerationMethod *> &AbstractGenerationMethod::getMethods()
{
    static QMap<QString, AbstractGenerationMethod *> methods;
    return methods;
}

const QMap<QString, AbstractGenerationMethod *> &
AbstractGenerationMethod::ALL_GENERATION_METHODS()
{
    return getMethods();
}

QString AbstractGenerationMethod::normalizeTypeId(const QString &rawType)
{
    QString norm = rawType.trimmed().toLower();
    norm.replace(QLatin1Char('-'), QLatin1Char('_'));
    return norm;
}

QList<AbstractGenerationMethod *> AbstractGenerationMethod::orderedMethods()
{
    QList<AbstractGenerationMethod *> list = getMethods().values();
    std::sort(list.begin(), list.end(),
              [](const AbstractGenerationMethod *a, const AbstractGenerationMethod *b) {
        if (a->sortOrder() != b->sortOrder())
        {
            return a->sortOrder() < b->sortOrder();
        }
        return a->getId() < b->getId();
    });
    return list;
}

QList<AbstractGenerationMethod *> AbstractGenerationMethod::autoGenerationMethods()
{
    QList<AbstractGenerationMethod *> result;
    for (AbstractGenerationMethod *m : orderedMethods())
    {
        if (m && m->supportsAutoGeneration())
        {
            result << m;
        }
    }
    return result;
}

AbstractGenerationMethod *AbstractGenerationMethod::methodById(const QString &id)
{
    return getMethods().value(normalizeTypeId(id), nullptr);
}

bool AbstractGenerationMethod::isAutoGenerationAvailable(const QString &id)
{
    AbstractGenerationMethod *m = methodById(id);
    return m != nullptr && m->supportsAutoGeneration();
}

AbstractGenerationMethod *AbstractGenerationMethod::resolveForProject(
    const QString &storedType,
    const QDir &projectDir,
    const QDir &projectGenerationsDir)
{
    const QString norm = normalizeTypeId(storedType);
    if (!norm.isEmpty() && norm != QLatin1String("single"))
    {
        if (AbstractGenerationMethod *direct = methodById(norm))
        {
            return direct;
        }
    }

    // Check manifest-bearing methods so legacy rows with empty or default
    // "single" type still detect an on-disk workflow manifest cleanly.
    for (AbstractGenerationMethod *candidate : orderedMethods())
    {
        if (candidate && !candidate->manifestFileNames().isEmpty()
            && candidate->matchesProjectDirectories(projectDir, projectGenerationsDir))
        {
            return candidate;
        }
    }

    if (!norm.isEmpty())
    {
        if (AbstractGenerationMethod *direct = methodById(norm))
        {
            return direct;
        }
    }
    return methodById(QStringLiteral("single"));
}

bool AbstractGenerationMethod::matchesProjectDirectories(
    const QDir &projectDir, const QDir &projectGenerationsDir) const
{
    for (const QString &manifest : manifestFileNames())
    {
        if (manifest.isEmpty())
        {
            continue;
        }
        if ((projectDir.exists() && projectDir.exists(manifest))
            || (projectGenerationsDir.exists() && projectGenerationsDir.exists(manifest)))
        {
            return true;
        }
    }
    return false;
}

QString AbstractGenerationMethod::generationTypeLabel(const QDir &generationDir) const
{
    if (generationDir.exists(QStringLiteral("final_video.mp4")))
    {
        return QObject::tr("Final merged video");
    }
    const int videoCount = generationDir.entryList(
        {QStringLiteral("*.mp4"), QStringLiteral("*.mov"),
         QStringLiteral("*.webm"), QStringLiteral("*.mkv")},
        QDir::Files).size();
    if (videoCount > 1)
    {
        return QObject::tr("Multi-Video (%1 parts)").arg(videoCount);
    }
    if (videoCount == 1)
    {
        return QObject::tr("Video");
    }
    const int imageCount = generationDir.entryList(
        {QStringLiteral("*.png"), QStringLiteral("*.jpg"),
         QStringLiteral("*.jpeg"), QStringLiteral("*.webp")},
        QDir::Files).size();
    if (imageCount > 1)
    {
        return QObject::tr("Slideshow (%1)").arg(imageCount);
    }
    if (imageCount == 1)
    {
        return QObject::tr("Image");
    }
    return QObject::tr("(files deleted)");
}

QList<AbstractGenerationMethod::PromptEntry>
AbstractGenerationMethod::extractPromptEntries(const QDir &projectDir,
                                               const QDir &projectGenerationsDir,
                                               const QDir &generationDir,
                                               const QDir &generationTempDir,
                                               const QString &shortCode,
                                               const QString &projectFallbackPrompt) const
{
    Q_UNUSED(projectDir);
    Q_UNUSED(projectGenerationsDir);
    Q_UNUSED(shortCode);

    QList<PromptEntry> entries;
    QString promptText;

    QFile promptFile{generationTempDir.filePath(QStringLiteral("generation_prompt.txt"))};
    if (!promptFile.exists())
    {
        promptFile.setFileName(generationDir.filePath(QStringLiteral("generation_prompt.txt")));
    }
    if (promptFile.open(QIODevice::ReadOnly))
    {
        promptText = QString::fromUtf8(promptFile.readAll()).trimmed();
    }

    if (promptText.isEmpty())
    {
        VideoGenerationRecipe recipe;
        QString err;
        if (generationTempDir.exists(QStringLiteral("generation_config.json"))
            && VideoGenerationRecipe::load(generationTempDir, &recipe, &err))
        {
            promptText = recipe.prompt.trimmed();
        }
        else if (generationDir.exists(QStringLiteral("generation_config.json"))
                 && VideoGenerationRecipe::load(generationDir, &recipe, &err))
        {
            promptText = recipe.prompt.trimmed();
        }
    }

    if (promptText.isEmpty())
    {
        promptText = projectFallbackPrompt.trimmed();
    }

    if (!promptText.isEmpty())
    {
        entries.append({QObject::tr("Prompt"), cleanPromptFormatSuffix(promptText)});
    }
    return entries;
}

QString AbstractGenerationMethod::activeWorkflowShortCode(
    const QDir &projectDir, const QDir &projectGenerationsDir) const
{
    Q_UNUSED(projectDir);
    Q_UNUSED(projectGenerationsDir);
    return QString{};
}

bool AbstractGenerationMethod::isSupersededDraftGeneration(
    const QDir &generationDir, const QString &activeShortCode) const
{
    Q_UNUSED(generationDir);
    Q_UNUSED(activeShortCode);
    return false;
}

AbstractGenerationMethod::Recorder::Recorder(AbstractGenerationMethod *method)
    : m_method(method)
{
    if (!method)
    {
        return;
    }
    m_id = normalizeTypeId(method->getId());
    auto &methods = getMethods();
    m_previous = methods.value(m_id, nullptr);
    methods.insert(m_id, method);
}

AbstractGenerationMethod::Recorder::~Recorder()
{
    if (m_id.isEmpty())
    {
        return;
    }
    auto &methods = getMethods();
    if (methods.value(m_id, nullptr) == m_method)
    {
        if (m_previous)
        {
            methods.insert(m_id, m_previous);
        }
        else
        {
            methods.remove(m_id);
        }
    }
}
