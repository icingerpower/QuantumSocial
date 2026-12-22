#ifndef SINGLEVIDEOGENERATIONMETHOD_H
#define SINGLEVIDEOGENERATIONMETHOD_H

#include "AbstractGenerationMethod.h"

class SingleVideoGenerationMethod : public AbstractGenerationMethod
{
public:
    QString getId() const override;
    QString getDisplayName() const override;
    int sortOrder() const override;
    QString defaultProjectNamePrefix() const override;
    bool supportsAutoGeneration() const override;
};

#endif // SINGLEVIDEOGENERATIONMETHOD_H
