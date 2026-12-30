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

    // Both rendering and enabling automatic publication are manual decisions.
    bool supportsAutoGeneration() const override;
    static bool autoPublishEnabled(const QDir &generationDir, const QString &shortCode);
    static bool setAutoPublishEnabled(const QDir &generationDir, const QString &shortCode, bool enabled);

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
