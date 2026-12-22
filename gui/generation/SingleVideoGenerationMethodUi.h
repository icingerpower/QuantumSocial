#ifndef SINGLEVIDEOGENERATIONMETHODUI_H
#define SINGLEVIDEOGENERATIONMETHODUI_H

#include "AbstractGenerationMethodUi.h"

class SingleVideoGenerationMethodUi : public AbstractGenerationMethodUi
{
public:
    QString methodId() const override;
    QString addButtonLabel() const override;
    QString addButtonObjectName() const override;
    QString addButtonToolTip() const override;

    void onAddProjectClicked(GenerationPaneHost &host) override;
    void onGenerateClicked(GenerationPaneHost &host, int row) override;
};

#endif // SINGLEVIDEOGENERATIONMETHODUI_H
