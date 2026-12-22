#include "SingleVideoGenerationMethodUi.h"

#include "../DialogNewProject.h"
#include "model/TableProjects.h"

#include <QObject>

DECLARE_GENERATION_METHOD_UI(SingleVideoGenerationMethodUi)

QString SingleVideoGenerationMethodUi::methodId() const
{
    return QStringLiteral("single");
}

QString SingleVideoGenerationMethodUi::addButtonLabel() const
{
    return QObject::tr("Add");
}

QString SingleVideoGenerationMethodUi::addButtonObjectName() const
{
    return QStringLiteral("buttonProjectAdd");
}

QString SingleVideoGenerationMethodUi::addButtonToolTip() const
{
    return QObject::tr("Create a project for single-clip video, image, or carousel generation");
}

void SingleVideoGenerationMethodUi::onAddProjectClicked(GenerationPaneHost &host)
{
    DialogNewProject dialog{host.paneWidget()};
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    const int row = host.projectsModel()->addProjectForMethod(
        methodId(),
        dialog.keyword(),
        dialog.imagePath(),
        dialog.imagePath2(),
        dialog.hookIdea());
    host.selectProjectRow(row);
}

void SingleVideoGenerationMethodUi::onGenerateClicked(GenerationPaneHost &host, int row)
{
    host.runStandardSingleGeneration(row);
}
