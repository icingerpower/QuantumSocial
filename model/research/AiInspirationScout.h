#ifndef AIINSPIRATIONSCOUT_H
#define AIINSPIRATIONSCOUT_H

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

#include <QCoro/QCoroTask>

class AbstractCli;
class ResearchStore;
class TableVideos;

class AiInspirationScout
{
public:
    struct Config
    {
        bool enabled = false;
        bool browsePinterest = true;
        bool browseTikTok = true;
        bool browseKeywords = true;
        bool browseRegisteredAccounts = true;
        bool allowAiPostProcess = true;
        QString splitMode = QStringLiteral("auto"); // "auto" or "manual"
        int manualAiSharePct = 50;                  // 0..100 when splitMode == "manual"
        int minActiveAiPool = 8;
        int maxCandidatesPerRun = 10;
        int maxPicksPerRun = 4;
        QString customStyleGuidance;

        // Optional in-memory override for deterministic offline tests
        QString spyUrlOverride;

        static Config fromProfile(const QJsonObject &profile);
        void writeToProfile(QJsonObject &profile) const;
    };

    struct BrowseTarget
    {
        QString platformId;   // "pinterest" or "tiktok"
        QString queryOrUrl;   // Search query or registered account URL
        QString influencerId; // Non-empty when browsing a registered account
        QString productId;    // Linked target product when browsing by keyword
        QString description;
    };

    struct CandidateVerdict
    {
        int index = 0;
        bool pick = false;
        double productMatch = 0.0;
        double femaleAppeal = 0.0;
        double productSpotlight = 0.0;
        bool seasonalClash = false;
        double overallScore = 0.0;
        QString triageVerdict; // "pure_inspiration" | "reproducible_via_elements" | "reject_brand_dependent" | "reject_male_gaze"
        QStringList reproducibleDrivers;
        QStringList detectedBrands;
        QJsonObject styleDna;
        QString reason;
        QString adaptationNotes;
        bool needsPostProcess = false;
        QStringList postProcessActions;
        QString postProcessInstruction;
    };

    struct ScoutRunResult
    {
        bool attempted = false;
        QString platformId;
        QString targetDescription;
        int browsedCount = 0;
        int evaluatedCount = 0;
        int pickedCount = 0;
        int postProcessedCount = 0;
        int skippedCount = 0;
        QStringList pickedReferenceIds;
        QString errorMessage;
    };

    static int activeAiReferenceCount(const ResearchStore *store, const QString &accountId);
    static int effectiveAiSharePct(const Config &config, const TableVideos *videos);
    // Deterministic pre-filter catching known male-gaze/fetish accounts & keywords or pure luxury unboxings.
    // Returns empty string if clean, or a human-readable rejection reason if risky.
    static QString riskyReferenceReason(const QString &title, const QString &author, const QString &url);

    static BrowseTarget selectNextBrowseTarget(
        const ResearchStore *store,
        const QString &accountId,
        const QStringList &checkedProductIds,
        const Config &config,
        int rotationCursor = 0);

    static QCoro::Task<ScoutRunResult> runScoutPass(
        ResearchStore *store,
        const QString &accountId,
        const QStringList &checkedProductIds,
        const Config &config,
        AbstractCli *promptCli,
        AbstractCli *imageCli,
        const TableVideos *videos = nullptr,
        std::function<void(const QString &)> logCallback = {},
        std::shared_ptr<bool> cancelToken = {});
};

#endif // AIINSPIRATIONSCOUT_H
