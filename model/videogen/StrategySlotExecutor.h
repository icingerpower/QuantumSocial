#ifndef STRATEGYSLOTEXECUTOR_H
#define STRATEGYSLOTEXECUTOR_H

#include <QCoro/QCoroTask>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUuid>

#include <functional>

#include "../research/McpCatalogClient.h"
#include "../research/StrategyEvolution.h"
#include "../research/WinnerVideoSelector.h"

class TableVideos;

// Clean, modular executor for v3 multi-beat, MCP-powered, gaming-HUD, narrative,
// sisterhood, career-switch, and winner-video-reuse strategies — extracted out of
// PaneGeneration::_runAutoBatch so adding new creative strategies stays maintainable
// and unit-testable.
class StrategySlotExecutor
{
public:
    struct ClipGenRequest
    {
        QString prompt;
        QString imagePath;
        QString outputDir;
        QString stepLabel;
        QString contextSummary;
        int durationSec = 6;
        bool strictStartFrameContinuity = false;
        bool preferGemini = false;
    };

    struct ClipGenResult
    {
        QString videoPath;
        QString usedGeneratorId;
        bool quotaExhausted = false;
        QString error;
    };

    struct Context
    {
        StrategyEvolution::StrategyCard card;
        QJsonObject primaryProduct;
        QList<QJsonObject> extraProducts; // Local selected/pool products (fallback when MCP disabled/unavailable)
        McpCatalogClient::Config mcpConfig;
        bool mcpEnabled = false;
        QString workingDir;
        QString slotStagingDir;
        QString slotTag;
        QString videoFormatLabel = QStringLiteral("vertical (9:16)");
        QString variantDirection;
        QString productSeasonRule;
        QString productSummary;
        QString stagedProdPath;
        QString stagedProdName;
        QString preferredCategory;
        int slotSeed = 0;
        const TableVideos *videosModel = nullptr;
        WinnerVideoSelector::Criteria winnerCriteria;

        std::function<void(const QString &)> logProgress;
        std::function<bool()> isCancelled;
        std::function<QCoro::Task<bool>(const QString &fileName, const QString &prompt)> generateImageFrame;
        std::function<QCoro::Task<ClipGenResult>(const ClipGenRequest &)> generateVideoClip;
    };

    struct Result
    {
        QString outputVideoPath;
        QString hook;
        QString description;
        QString usedVideoGeneratorId;
        QString derivation = QStringLiteral("original"); // "original" | "compilation" | "remix"
        QList<QUuid> sourceVideoIds;
        QStringList sourceWinnerShortCodes;
        QString winnerCombinationKey;
        QString remixMode;
        QList<int> usedMcpIds;
        QStringList twoWordProductTags;
        bool hitHardStopError = false;
        QString hardStopReason;
        QString error;
    };

    // True for all executionFormat IDs handled natively by this executor.
    static bool handlesExecutionFormat(const QString &executionFormat);

    // Executes the slot end-to-end (MCP fetch if applicable -> frame/video beats -> FFmpeg merge
    // -> deterministic UpgradeOverlayComposer HUD/title/SFX -> final output MP4).
    static QCoro::Task<Result> execute(Context ctx);
};

#endif // STRATEGYSLOTEXECUTOR_H
