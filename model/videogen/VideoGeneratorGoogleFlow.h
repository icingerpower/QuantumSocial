#ifndef VIDEOGENERATORGOOGLEFLOW_H
#define VIDEOGENERATORGOOGLEFLOW_H

#include "AbstractVideoGenerator.h"

// Generates videos with Google Flow (labs.google/fx/tools/flow) driven through
// a browser. Flow uses a separate AI-credit quota from the Gemini web app, so
// registering both backends allows QuantumSocial to combine both quotas via
// sequential failover or weighted sharing.
class VideoGeneratorGoogleFlow : public AbstractVideoGenerator
{
public:
    QString getId() const override;
    QString getName() const override;
    int defaultPriority() const override;
    int defaultUsageWeight() const override;
    Capabilities capabilities() const override;
    QList<SettingSpec> availableSettings() const override;
    double continuationDurationSeconds(const QVariantMap &settings) const override;
    QCoro::Task<Result> generate(const QString &prompt,
                                 const QStringList &imagePaths,
                                 const QString &outputDir,
                                 const QVariantMap &settings) const override;
};

#endif // VIDEOGENERATORGOOGLEFLOW_H
