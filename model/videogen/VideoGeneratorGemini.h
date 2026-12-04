#ifndef VIDEOGENERATORGEMINI_H
#define VIDEOGENERATORGEMINI_H

#include "AbstractVideoGenerator.h"

// Generates videos with Gemini (Veo) driven through a browser — the web app
// is used rather than an API so an existing Google subscription is enough.
class VideoGeneratorGemini : public AbstractVideoGenerator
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
    QCoro::Task<void> deleteConversation(const QString &conversationUrl,
                                         const QVariantMap &settings) const override;
    QCoro::Task<DeleteConversationsResult> deleteConversations(
        const QStringList &conversationUrls,
        const QVariantMap &settings) const override;
};

#endif // VIDEOGENERATORGEMINI_H
