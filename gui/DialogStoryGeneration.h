#ifndef DIALOGSTORYGENERATION_H
#define DIALOGSTORYGENERATION_H

#include "model/storytelling/StorySchemas.h"

#include <QDialog>
#include <QList>
#include <QString>

class AbstractCli;
class ResearchStore;
class TableGenerationSettings;
class WidgetStoryStudio;

// Modal dialog wrapper around WidgetStoryStudio (used e.g. from PaneWorkflow Step 2
// "Complete Teaser / Open Story…" while PaneGeneration embeds WidgetStoryStudio directly).
class DialogStoryGeneration : public QDialog
{
    Q_OBJECT

public:
    explicit DialogStoryGeneration(const QString &projectDir,
                                   const QList<AbstractCli *> &availableClis,
                                   TableGenerationSettings *generationSettings,
                                   ResearchStore *researchStore,
                                   QWidget *parent = nullptr);
    ~DialogStoryGeneration() override = default;

    void loadState(const Storytelling::StoryProductionState &state);
    Storytelling::StoryProductionState currentState() const;
    void openProductionPatchTab(const QString &existingVideoPath = {});

signals:
    void assembledVideoReady(const QString &videoPath,
                             const Storytelling::StoryProductionState &state,
                             const QString &deliveryPart);

private:
    WidgetStoryStudio *m_studio = nullptr;
};

#endif // DIALOGSTORYGENERATION_H
