#ifndef STORYVIDEOGENERATIONMETHOD_H
#define STORYVIDEOGENERATIONMETHOD_H

#include "model/videogen/AbstractGenerationMethod.h"

class StoryVideoGenerationMethod : public AbstractGenerationMethod
{
public:
    QString getId() const override;
    QString getDisplayName() const override;
    int sortOrder() const override;
    QString defaultProjectNamePrefix() const override;

    // Long multi-shot storytelling production is human-triggered only (too long
    // for unattended automatic batch runs); finalized creatives join the pool
    // for auto-publication automatically.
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

#endif // STORYVIDEOGENERATIONMETHOD_H
