#ifndef WORLD3DGENERATIONMETHODUI_H
#define WORLD3DGENERATIONMETHODUI_H

#include "AbstractGenerationMethodUi.h"

namespace World3d { struct World3dProductionState; }

class World3dGenerationMethodUi : public AbstractGenerationMethodUi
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
    bool supportsWorkspacePopOut() const override { return false; }
    QWidget *createWorkspaceWidget(GenerationPaneHost &host, QWidget *parent) override;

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

    static QString finalizeWorld3dCreative(GenerationPaneHost &host,
                                           int row,
                                           const QUuid &projectId,
                                           const QString &assembledVideoPath,
                                           const World3d::World3dProductionState &state,
                                           const QString &deliveryPart = QStringLiteral("full"),
                                           int openingOverride = -1);
};

#endif // WORLD3DGENERATIONMETHODUI_H
