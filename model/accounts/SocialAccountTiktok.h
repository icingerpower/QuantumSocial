#ifndef SOCIALACCOUNTTIKTOK_H
#define SOCIALACCOUNTTIKTOK_H

#include "AbstractSocialAccount.h"

class SocialAccountTiktok : public AbstractSocialAccount
{
public:
    QString getId() const override;
    QString getName() const override;
    QCoro::Task<Statistics> fetchStatistics(const QString &url) const override;
    QSet<StatSource> supportedVideoStatSources() const override;
    QCoro::Task<VideoStatistics> fetchVideoStatistics(
        const QString &postUrl, StatSource source) const override;
    bool supportsAccountVideoStatistics() const override;
    QCoro::Task<AccountVideosResult> fetchAccountVideoStatistics(
        const QString &profileUrl,
        const QStringList &knownShortCodes = {}) const override;
    bool supportsAccountAnalyticsStatistics() const override;
    QCoro::Task<AccountAnalyticsResult> fetchAccountAnalyticsStatistics(
        const AccountAnalyticsRequest &request,
        const std::function<void(const QString &)> &onLog = {},
        std::shared_ptr<bool> cancelFlag = {}) const override;
    bool supportsSpyScrollAndSave() const override;
    QString defaultSpySearchUrl(const QString &query) const override;
    QString defaultSpyHomeUrl() const override;
    QCoro::Task<SpyResult> spyScrollAndSaveMode(
        const QString &queryOrUrl,
        const QString &downloadDir,
        int maxPosts,
        SpyMode mode,
        int minEngagement = 0,
        const QJsonObject &spyContext = {},
        int maxDaysOld = 0) const override;
    bool supportsAutoPublish() const override;
    QCoro::Task<PublishResult> publishCreative(
        const PublishRequest &request,
        const std::function<void(const QString &)> &onLog = {},
        std::shared_ptr<bool> cancelFlag = {}) const override;
};

#endif // SOCIALACCOUNTTIKTOK_H
