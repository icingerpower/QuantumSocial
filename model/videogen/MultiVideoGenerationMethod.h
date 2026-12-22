#ifndef MULTIVIDEOGENERATIONMETHOD_H
#define MULTIVIDEOGENERATIONMETHOD_H

#include "AbstractGenerationMethod.h"

class MultiVideoGenerationMethod : public AbstractGenerationMethod
{
public:
    QString getId() const override;
    QString getDisplayName() const override;
    int sortOrder() const override;
    QString defaultProjectNamePrefix() const override;
    bool supportsAutoGeneration() const override;
    QStringList manifestFileNames() const override;

    QString generationTypeLabel(const QDir &generationDir) const override;
    QList<PromptEntry> extractPromptEntries(
        const QDir &projectDir,
        const QDir &projectGenerationsDir,
        const QDir &generationDir,
        const QDir &generationTempDir,
        const QString &shortCode,
        const QString &projectFallbackPrompt) const override;

    QString activeWorkflowShortCode(const QDir &projectDir,
                                    const QDir &projectGenerationsDir) const override;
    bool isSupersededDraftGeneration(const QDir &generationDir,
                                     const QString &activeShortCode) const override;
};

#endif // MULTIVIDEOGENERATIONMETHOD_H
