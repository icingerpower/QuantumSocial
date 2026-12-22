#ifndef ABSTRACTGENERATIONMETHOD_H
#define ABSTRACTGENERATIONMETHOD_H

#include <QDir>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

// Model-layer base class for project generation methods (e.g. "single",
// "multi_video", "story", and future long-form workflows like "world_3d").
//
// Subclasses self-register at startup via DECLARE_GENERATION_METHOD() and are
// discovered dynamically through ALL_GENERATION_METHODS() / orderedMethods().
// Keeping this registry free of QWidget dependencies allows TableProjects,
// automatic batch generation checks, and statistics models to query every
// registered method cleanly, while the GUI counterpart
// (AbstractGenerationMethodUi) provides each method's creation dialog,
// optional embedded studio widget, and adaptive toolbar actions.
class AbstractGenerationMethod
{
public:
    struct PromptEntry
    {
        QString label;
        QString prompt;
    };

    virtual ~AbstractGenerationMethod() = default;

    // Stable persisted identifier stored in TableProjects::IND_TYPE.
    virtual QString getId() const = 0;

    // Human-readable label shown in TableProjects's Type column.
    virtual QString getDisplayName() const = 0;

    // Ordering for creation buttons and menus (lower = earlier).
    virtual int sortOrder() const { return 100; }

    // Default project name prefix when created with an empty title/keyword
    // (e.g. "Project", "Multi-Video", "Story Video").
    virtual QString defaultProjectNamePrefix() const = 0;

    // Whether this method is eligible for unattended Automatic Batch Generation
    // (PaneWorkflow / PaneGeneration::startAutoBatch). Long multi-stage video
    // workflows ("story", and future "world_3d") return false: a human triggers
    // and reviews them interactively in PaneGeneration, and once finalized into
    // projects/generations/<slug>/<shortCode>/ they automatically join the
    // eligible creative pool for auto-publication (PanePublishing).
    virtual bool supportsAutoGeneration() const = 0;

    // Manifest file names that identify this method in legacy/imported project
    // folders when IND_TYPE was empty or overridden on disk.
    virtual QStringList manifestFileNames() const { return {}; }

    // True when projectDir or projectGenerationsDir contains manifest files
    // belonging to this method.
    virtual bool matchesProjectDirectories(const QDir &projectDir,
                                           const QDir &projectGenerationsDir) const;

    // Human-readable creative kind for treeViewGenerations column 1.
    virtual QString generationTypeLabel(const QDir &generationDir) const;

    // Extracts the prompt(s) that produced a creative for display/copying in
    // treeViewGenerations and for publish-time caption generation context.
    virtual QList<PromptEntry> extractPromptEntries(
        const QDir &projectDir,
        const QDir &projectGenerationsDir,
        const QDir &generationDir,
        const QDir &generationTempDir,
        const QString &shortCode,
        const QString &projectFallbackPrompt) const;

    // Optional deduplication hooks for resumable multi-take workflows whose
    // active generation folder supersedes older unpublished draft folders.
    virtual QString activeWorkflowShortCode(const QDir &projectDir,
                                            const QDir &projectGenerationsDir) const;
    virtual bool isSupersededDraftGeneration(const QDir &generationDir,
                                             const QString &activeShortCode) const;

    static QString normalizeTypeId(const QString &rawType);
    static const QMap<QString, AbstractGenerationMethod *> &ALL_GENERATION_METHODS();
    static QList<AbstractGenerationMethod *> orderedMethods();
    static QList<AbstractGenerationMethod *> autoGenerationMethods();
    static AbstractGenerationMethod *methodById(const QString &id);
    static bool isAutoGenerationAvailable(const QString &id);
    static AbstractGenerationMethod *resolveForProject(
        const QString &storedType,
        const QDir &projectDir,
        const QDir &projectGenerationsDir);

    class Recorder
    {
    public:
        explicit Recorder(AbstractGenerationMethod *method);
        ~Recorder();

    private:
        QString m_id;
        AbstractGenerationMethod *m_method = nullptr;
        AbstractGenerationMethod *m_previous = nullptr;
    };

private:
    static QMap<QString, AbstractGenerationMethod *> &getMethods();
};

#define DECLARE_GENERATION_METHOD(NEW_CLASS)                                      \
    NEW_CLASS instance##NEW_CLASS;                                                \
    AbstractGenerationMethod::Recorder recorder##NEW_CLASS{&instance##NEW_CLASS};

#endif // ABSTRACTGENERATIONMETHOD_H
