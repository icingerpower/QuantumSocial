#include "SingleVideoGenerationMethod.h"

#include <QObject>

DECLARE_GENERATION_METHOD(SingleVideoGenerationMethod)

QString SingleVideoGenerationMethod::getId() const
{
    return QStringLiteral("single");
}

QString SingleVideoGenerationMethod::getDisplayName() const
{
    return QObject::tr("Single");
}

int SingleVideoGenerationMethod::sortOrder() const
{
    return 10;
}

QString SingleVideoGenerationMethod::defaultProjectNamePrefix() const
{
    return QObject::tr("Project");
}

bool SingleVideoGenerationMethod::supportsAutoGeneration() const
{
    return true;
}
