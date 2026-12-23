#ifndef VIDEOGENERATORGROK_H
#define VIDEOGENERATORGROK_H

#include "AbstractVideoGenerator.h"

class AbstractCli;

// Generates short MP4 clips via the local Grok Build CLI (`grok`) using its
// native `image_to_video` / `reference_to_video` tools — no browser or
// Playwright required.
//
// defaultUsageWeight() is 0 so automatic multi-backend batches never burn
// Grok's tight weekly quota unexpectedly; Grok is intended for targeted use
// (preferred facial-expression clips while limits remain, and permissive
// fallback retries on policy-blocked shots).
class VideoGeneratorGrok : public AbstractVideoGenerator
{
public:
    static const QString GENERATOR_ID;

    QString getId() const override;
    QString getName() const override;
    int defaultPriority() const override;
    int defaultUsageWeight() const override;
    Capabilities capabilities() const override;
    QList<SettingSpec> availableSettings() const override;
    QCoro::Task<Result> generate(const QString &prompt,
                                 const QStringList &imagePaths,
                                 const QString &outputDir,
                                 const QVariantMap &settings) const override;

    // Generates a clip by invoking an explicit AbstractCli instance (used both
    // by generate() and by Method 4's policy-fallback CLI override).
    static QCoro::Task<Result> generateWithCli(const AbstractCli *cli,
                                               const QString &prompt,
                                               const QStringList &imagePaths,
                                               const QString &outputDir,
                                               const QVariantMap &settings);
};

#endif // VIDEOGENERATORGROK_H
