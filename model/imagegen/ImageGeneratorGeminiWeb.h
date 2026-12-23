#ifndef IMAGEGENERATORGEMINIWEB_H
#define IMAGEGENERATORGEMINIWEB_H

#include "AbstractImageGenerator.h"

#include <memory>

class QProcess;

// Generates images via Gemini Web (https://gemini.google.com) using Playwright
// and Google AI Ultra (defaulting to `cbettingerpro@gmail.com` with strict
// email + Ultra badge verification, adapted from WebsiteEcom's Gemini Web
// image runner).
//
// Gives QuantumSocial a separate image generation quota pool from CLI/API
// backends (such as Antigravity's gemini-nano-banana-3).
class ImageGeneratorGeminiWeb : public AbstractImageGenerator
{
public:
    static const QString GENERATOR_ID;

    ImageGeneratorGeminiWeb();
    ~ImageGeneratorGeminiWeb() override;

    QString getId() const override;
    QString getName() const override;
    QList<SettingSpec> availableSettings() const override;

    QCoro::Task<Result> generate(const QString &prompt,
                                 const QStringList &referenceImagePaths,
                                 int imageCount, const QString &outputDir,
                                 const QVariantMap &settings,
                                 AbstractCli *cli,
                                 const std::function<void(const QString &)>
                                     &logProgress = {},
                                 const std::function<void(const QString &)>
                                     &recordLesson = {}) const override;

    void stopWorker() override;
    bool isWorkerRunning() const override;

private:
    void _stopWorkerInternal() const;
    mutable std::unique_ptr<QProcess> m_worker;
};

#endif // IMAGEGENERATORGEMINIWEB_H
