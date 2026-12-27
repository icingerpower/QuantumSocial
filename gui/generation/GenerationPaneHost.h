#ifndef GENERATIONPANEHOST_H
#define GENERATIONPANEHOST_H

#include <QDir>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUuid>

#include "model/videos/TableVideos.h"

class AbstractCli;
class FavoriteHooks;
class PreferredHashtags;
class PromptLessons;
class QDialog;
class QPushButton;
class QWidget;
class ResearchStore;
class SavedPrompts;
class TableGenerationSettings;
class TableProjects;
class TreeProperties;
namespace StoryTemplates { class VideoStoryTemplateStore; }

// Narrow host facade exposed by PaneGeneration to registered
// AbstractGenerationMethodUi plugins so each generation method can drive its
// own creation flow, embedded studio workspace, resumable workflows, and
// creative finalization without coupling to PaneGeneration internals.
class GenerationPaneHost
{
public:
    virtual ~GenerationPaneHost() = default;

    virtual QWidget *paneWidget() = 0;

    // Shared models
    virtual TableProjects *projectsModel() const = 0;
    virtual TableVideos *videosModel() const = 0;
    virtual TableGenerationSettings *generationSettingsModel() const = 0;
    virtual TreeProperties *propertiesModel() const = 0;
    virtual SavedPrompts *savedPromptsModel() const = 0;
    virtual ResearchStore *researchStoreModel() const = 0;
    virtual PreferredHashtags *hashtagsModel() const = 0;
    virtual FavoriteHooks *favoriteHooksModel() const = 0;
    virtual PromptLessons *promptLessonsModel() const = 0;
    virtual StoryTemplates::VideoStoryTemplateStore *storyTemplateStoreModel() const { return nullptr; }

    // CLI access
    virtual QList<AbstractCli *> availableClis() const = 0;
    virtual AbstractCli *selectedPromptCli() const = 0;
    virtual AbstractCli *defaultImageCli() const = 0;

    // Project & generation selection
    virtual int currentProjectRow() const = 0;
    virtual void selectProjectRow(int row) = 0;
    virtual const TableVideos::VideoRecord *selectedVideoRecord() const = 0;
    virtual void selectGenerationByShortCode(const QString &shortCode) = 0;

    // Right-pane workspace switcher (custom Studio widget vs Saved Generations QToolBox)
    virtual void setWorkspaceViewActive(bool showWorkspace) = 0;

    // Shared progress dialog & cancellation
    virtual QDialog *openProgressDialog() = 0;
    virtual QDialog *currentProgressDialog() const = 0;
    virtual QPushButton *progressCancelButton() const = 0;
    virtual void logProgress(const QString &message) = 0;
    virtual void finishProgress(const QString &message) = 0;
    virtual bool isBatchCancelled() const = 0;
    virtual void stopVideoGeneratorsIfConfigured() = 0;

    // Creative persistence & UI refresh
    virtual QDir finalizeCreative(int row,
                                  const QUuid &projectId,
                                  const QStringList &outputPaths,
                                  const QDir &jobStaging,
                                  const QList<QUuid> &keptValueIds,
                                  QString *outShortCode = nullptr) = 0;
    virtual void recordRunGeneration(const QDir &generationDir, const QString &shortCode) = 0;
    virtual void saveChosenHookDescription(int row,
                                           const QList<QPair<QDir, QString>> &generations,
                                           const QString &hook,
                                           const QString &description) = 0;
    virtual void refreshGenerationsView(int row) = 0;
    virtual void showGenerationPreview(const QDir &generationDir) = 0;
    virtual void notifyCreativeGenerated(const QString &shortCode) = 0;
    virtual void refreshMethodToolbar() = 0;

    // Standard single-creative ("Add") interactive generation runner
    virtual void runStandardSingleGeneration(int row) = 0;
};

#endif // GENERATIONPANEHOST_H
