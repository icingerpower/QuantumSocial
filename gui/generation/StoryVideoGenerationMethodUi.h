#ifndef STORYVIDEOGENERATIONMETHODUI_H
#define STORYVIDEOGENERATIONMETHODUI_H

#include "AbstractGenerationMethodUi.h"

namespace Storytelling { struct StoryProductionState; }

class StoryVideoGenerationMethodUi : public AbstractGenerationMethodUi
{
public:
    QString methodId() const override;
    QString addButtonLabel() const override;
    QString addButtonObjectName() const override;
    QString addButtonToolTip() const override;
    QString addButtonStyleSheet() const override;

    void onAddProjectClicked(GenerationPaneHost &host) override;

    bool hasCustomWorkspace() const override { return true; }
    QString workspaceButtonLabel() const override;
    bool supportsWorkspacePopOut() const override { return true; }
    QWidget *createWorkspaceWidget(GenerationPaneHost &host, QWidget *parent) override;
    void onPopOutWorkspace(GenerationPaneHost &host, int row, QWidget *workspaceWidget) override;

    QWidget *createProjectToolbarWidget(GenerationPaneHost &host, QWidget *parent) override;
    QWidget *createCreativeActionsWidget(GenerationPaneHost &host, QWidget *parent) override;

    void onGenerateClicked(GenerationPaneHost &host, int row) override;
    void onProjectSelected(GenerationPaneHost &host,
                           int row,
                           QWidget *workspaceWidget,
                           QWidget *toolbarWidget,
                           QWidget *creativeActionsWidget) override;
    void refreshToolbarState(GenerationPaneHost &host,
                             int row,
                             const TableVideos::VideoRecord *selectedRecord,
                             QWidget *toolbarWidget,
                             QWidget *creativeActionsWidget) override;

    bool openContinuationForShortCode(GenerationPaneHost &host,
                                      int row,
                                      const TableVideos::VideoRecord *record,
                                      QWidget *workspaceWidget) override;

    void onPaneHidden(QWidget *workspaceWidget) override;
    void onAvailableClisChanged(const QList<AbstractCli *> &clis, QWidget *workspaceWidget) override;
    void onSelectedPromptCliChanged(const QString &cliName, QWidget *workspaceWidget) override;
    void onCatalogProductsRefreshed(QWidget *workspaceWidget) override;

    static QString finalizeStoryCreative(GenerationPaneHost &host,
                                         int row,
                                         const QUuid &projectId,
                                         const QString &assembledVideoPath,
                                         const Storytelling::StoryProductionState &state,
                                         const QString &deliveryPart);

private:
    void _openStoryStudioDialog(GenerationPaneHost &host,
                                int row,
                                const QString &storyDir,
                                bool jumpToPatchTab = false,
                                const QString &existingVideoPath = {});
};

#endif // STORYVIDEOGENERATIONMETHODUI_H
