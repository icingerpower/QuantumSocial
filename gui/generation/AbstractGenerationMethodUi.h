#ifndef ABSTRACTGENERATIONMETHODUI_H
#define ABSTRACTGENERATIONMETHODUI_H

#include <QList>
#include <QMap>
#include <QString>

#include "GenerationPaneHost.h"
#include "model/videogen/AbstractGenerationMethod.h"

class QWidget;

// GUI-layer self-registering counterpart to AbstractGenerationMethod.
//
// Each generation method registers one AbstractGenerationMethodUi subclass via
// DECLARE_GENERATION_METHOD_UI(). PaneGeneration builds its project-creation
// buttons, optional embedded studio pages + mode switcher bar, project-level
// toolbar actions, and per-creative continuation actions dynamically from
// orderedMethods(), so adding or removing a method adapts the entire UI
// without modifying PaneGeneration.
class AbstractGenerationMethodUi
{
public:
    virtual ~AbstractGenerationMethodUi() = default;

    // Matches AbstractGenerationMethod::getId() (e.g. "single", "multi_video", "story", "world_3d").
    virtual QString methodId() const = 0;

    AbstractGenerationMethod *modelMethod() const;
    int sortOrder() const;

    // Creation button descriptor in PaneGeneration's left toolbar
    virtual QString addButtonLabel() const = 0;
    virtual QString addButtonObjectName() const = 0;
    virtual QString addButtonToolTip() const { return QString{}; }
    virtual QString addButtonStyleSheet() const { return QString{}; }

    // Triggered when the user clicks this method's creation button / menu action.
    virtual void onAddProjectClicked(GenerationPaneHost &host) = 0;

    // Optional embedded right-pane studio widget (e.g. WidgetStoryStudio for
    // "story", or a future WidgetWorld3dStudio for "world_3d"). Methods that
    // use the standard Source + Saved Generations QToolBox return false/nullptr.
    virtual bool hasCustomWorkspace() const { return false; }
    virtual QString workspaceButtonLabel() const { return QString{}; }
    virtual bool supportsWorkspacePopOut() const { return false; }
    virtual QWidget *createWorkspaceWidget(GenerationPaneHost &host,
                                           QWidget *parent) {
        Q_UNUSED(host);
        Q_UNUSED(parent);
        return nullptr;
    }
    virtual void onPopOutWorkspace(GenerationPaneHost &host,
                                   int row,
                                   QWidget *workspaceWidget) {
        Q_UNUSED(host);
        Q_UNUSED(row);
        Q_UNUSED(workspaceWidget);
    }

    // Optional method-specific toolbar controls shown on the Generation page
    // when a project of this method is selected (e.g. Resume / Reset step for
    // multi_video; Open Story Studio for story).
    virtual QWidget *createProjectToolbarWidget(GenerationPaneHost &host,
                                                QWidget *parent) {
        Q_UNUSED(host);
        Q_UNUSED(parent);
        return nullptr;
    }

    // Optional per-creative action controls shown in the Generation page's
    // secondary toolbar (e.g. "Fix Part / Part 2..." for story).
    virtual QWidget *createCreativeActionsWidget(GenerationPaneHost &host,
                                                 QWidget *parent) {
        Q_UNUSED(host);
        Q_UNUSED(parent);
        return nullptr;
    }

    // Invoked when the user clicks the main "Generate" button on a project of this method.
    virtual void onGenerateClicked(GenerationPaneHost &host, int row) = 0;

    // Invoked when resuming or reviewing an existing multi-stage workflow for `row`.
    virtual void onResumeOrReviewClicked(GenerationPaneHost &host, int row) {
        onGenerateClicked(host, row);
    }

    // Lifecycle & selection hooks
    virtual void onProjectSelected(GenerationPaneHost &host,
                                   int row,
                                   QWidget *workspaceWidget,
                                   QWidget *toolbarWidget,
                                   QWidget *creativeActionsWidget);
    virtual void refreshToolbarState(GenerationPaneHost &host,
                                     int row,
                                     const TableVideos::VideoRecord *selectedRecord,
                                     QWidget *toolbarWidget,
                                     QWidget *creativeActionsWidget);

    virtual bool scopesFileTreeToSelectedGeneration() const { return false; }

    // External continuation entry point (e.g. opening Part 2 or surgical fix for a shortCode).
    virtual bool openContinuationForShortCode(GenerationPaneHost &host,
                                              int row,
                                              const TableVideos::VideoRecord *record,
                                              QWidget *workspaceWidget) {
        Q_UNUSED(host);
        Q_UNUSED(row);
        Q_UNUSED(record);
        Q_UNUSED(workspaceWidget);
        return false;
    }

    virtual void onPaneHidden(QWidget *workspaceWidget) { Q_UNUSED(workspaceWidget); }
    virtual void onAvailableClisChanged(const QList<AbstractCli *> &clis,
                                        QWidget *workspaceWidget) {
        Q_UNUSED(clis);
        Q_UNUSED(workspaceWidget);
    }
    virtual void onSelectedPromptCliChanged(const QString &cliName,
                                            QWidget *workspaceWidget) {
        Q_UNUSED(cliName);
        Q_UNUSED(workspaceWidget);
    }
    virtual void onCatalogProductsRefreshed(QWidget *workspaceWidget) {
        Q_UNUSED(workspaceWidget);
    }
    virtual void cancelActiveWork() {}

    static const QMap<QString, AbstractGenerationMethodUi *> &ALL_GENERATION_METHOD_UIS();
    static QList<AbstractGenerationMethodUi *> orderedMethods();
    static AbstractGenerationMethodUi *uiForMethodId(const QString &id);

    class Recorder
    {
    public:
        explicit Recorder(AbstractGenerationMethodUi *uiMethod);
        ~Recorder();

    private:
        QString m_id;
        AbstractGenerationMethodUi *m_uiMethod = nullptr;
        AbstractGenerationMethodUi *m_previous = nullptr;
    };

private:
    static QMap<QString, AbstractGenerationMethodUi *> &getMethodUis();
};

#define DECLARE_GENERATION_METHOD_UI(NEW_CLASS)                                        \
    NEW_CLASS instance##NEW_CLASS;                                                     \
    AbstractGenerationMethodUi::Recorder recorder##NEW_CLASS{&instance##NEW_CLASS};

#endif // ABSTRACTGENERATIONMETHODUI_H
