#ifndef WORLD3DGENERATIONMETHOD_H
#define WORLD3DGENERATIONMETHOD_H

#include "model/videogen/AbstractGenerationMethod.h"

class World3dGenerationMethod : public AbstractGenerationMethod
{
public:
    QString getId() const override;
    QString getDisplayName() const override;
    int sortOrder() const override;
    QString defaultProjectNamePrefix() const override;

    // Long multi-stage 3D world + realistic/styled video workflow is human-triggered
    // only (too long for automatic batch generation); once finalized into
    // projects/generations/<slug>/<shortCode>/, its creatives automatically join
    // auto-publication (PanePublishing).
    bool supportsAutoGeneration() const override;

    QStringList manifestFileNames() const override;

    QList<PromptEntry> extractPromptEntries(
        const QDir &projectDir,
        const QDir &projectGenerationsDir,
        const QDir &generationDir,
        const QDir &generationTempDir,
        const QString &shortCode,
        const QString &projectFallbackPrompt) const override;
};

#endif // WORLD3DGENERATIONMETHOD_H
