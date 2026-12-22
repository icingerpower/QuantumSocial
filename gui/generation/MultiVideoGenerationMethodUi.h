#ifndef MULTIVIDEOGENERATIONMETHODUI_H
#define MULTIVIDEOGENERATIONMETHODUI_H

#include "AbstractGenerationMethodUi.h"
#include "model/videogen/ProductShowcaseMultiVideoWorkflow.h"

#include <QObject>
#include <QPointer>

class MultiVideoGenerationMethodUi : public QObject, public AbstractGenerationMethodUi
{
    Q_OBJECT

public:
    explicit MultiVideoGenerationMethodUi(QObject *parent = nullptr);

    QString methodId() const override;
    QString addButtonLabel() const override;
    QString addButtonObjectName() const override;
    QString addButtonToolTip() const override;

    void onAddProjectClicked(GenerationPaneHost &host) override;
    QWidget *createProjectToolbarWidget(GenerationPaneHost &host, QWidget *parent) override;
    void onGenerateClicked(GenerationPaneHost &host, int row) override;
    void onResumeOrReviewClicked(GenerationPaneHost &host, int row) override;
    void refreshToolbarState(GenerationPaneHost &host,
                             int row,
                             const TableVideos::VideoRecord *selectedRecord,
                             QWidget *toolbarWidget,
                             QWidget *creativeActionsWidget) override;
    bool scopesFileTreeToSelectedGeneration() const override { return true; }
    void cancelActiveWork() override;

private:
    QString _resolveManifestPath(GenerationPaneHost &host, int row) const;
    void _resumeOrReview(GenerationPaneHost &host, int row);
    void _openResetStepMenu(GenerationPaneHost &host, int row, QWidget *anchorButton);
    void _connectMerge(GenerationPaneHost &host, ProductShowcaseMultiVideoWorkflow *workflow, int row);
    bool _prepareGenerationRecord(GenerationPaneHost &host, int row, ProductShowcaseMultiVideoWorkflow *workflow);
    void _startWorkflow(GenerationPaneHost &host, int row, const QUuid &projectId,
                        ProductShowcaseMultiVideoWorkflow *workflow);
    void _resetStep(GenerationPaneHost &host, int row, const QUuid &projectId,
                    ProductShowcaseMultiVideoWorkflow *workflow,
                    int stepIndex, bool resetSubsequentSteps = false);
    void _regenerateStep(GenerationPaneHost &host, int row, const QUuid &projectId,
                         ProductShowcaseMultiVideoWorkflow *workflow,
                         int stepIndex, int count, bool replaceExisting = false);
    bool _promptIntroSelection(GenerationPaneHost &host,
                               ProductShowcaseMultiVideoWorkflow *workflow,
                               const QList<AbstractMultiVideoWorkflow::TakeInfo> &introTakes,
                               int row);
    bool _promptTakeSelection(GenerationPaneHost &host,
                              ProductShowcaseMultiVideoWorkflow *workflow,
                              int stepIndex,
                              const QList<AbstractMultiVideoWorkflow::TakeInfo> &takes,
                              int row);

    QPointer<ProductShowcaseMultiVideoWorkflow> m_activeWorkflow;
};

#endif // MULTIVIDEOGENERATIONMETHODUI_H
