// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "VideoGeneratorGoogleFlow.h"

#include <QProcess>
#include <QStandardPaths>

QString VideoGeneratorGoogleFlow::getId() const
{
    return QStringLiteral("google-flow-browser");
}

QString VideoGeneratorGoogleFlow::getName() const
{
    return QStringLiteral("Google Flow (browser)");
}

int VideoGeneratorGoogleFlow::defaultPriority() const
{
    return 20;
}

int VideoGeneratorGoogleFlow::defaultUsageWeight() const
{
    return 100;
}

AbstractVideoGenerator::Capabilities VideoGeneratorGoogleFlow::capabilities() const
{
    Capabilities caps;
    caps.supportsSubjectReferenceImages = true;
    caps.supportsStartEndFrames = true;
    caps.supportsStrictFirstFrameLock = true;
    caps.supportsNativeContinuation = true;
    caps.supportsTimelineExtensions = true;
    caps.minDurationSec = 3;
    caps.maxDurationSec = 15;
    return caps;
}

QList<AbstractVideoGenerator::SettingSpec> VideoGeneratorGoogleFlow::availableSettings() const
{
    return {
        {QStringLiteral("closeBrowserOnFinish"),
         QObject::tr("Automatically close the browser once video generation is complete (releases Chrome profile lock)"),
         true},
        {QStringLiteral("continuationDurationSec"),
         QObject::tr("New segment duration in multi-video continuations (seconds; matches extensionDurationSec by default, 0 disables trimming)"),
         6.0},
        {QStringLiteral("validationFramesCount"),
         QObject::tr("Number of key frames to extract for CLI content validation (5 to 10)"),
         5},
        {QStringLiteral("maxTriesPerPrompt"),
         QObject::tr("Tries with small prompt variations before the CLI rewrites "
                     "the prompt or changes the source image"),
         10},
        {QStringLiteral("generationTimeoutSec"),
         QObject::tr("Maximum seconds to wait for one Google Flow generation"),
         900},
        {QStringLiteral("inPageRejectionRetries"),
         QObject::tr("After a refusal, quick retries in the same browser with "
                     "a tiny prompt edit before giving up"),
         3},
        {QStringLiteral("capacityCooldownSec"),
         QObject::tr("Base cooldown seconds to wait when Google Flow reports high traffic / full capacity before retrying"),
         30},
        {QStringLiteral("attemptStallTimeoutSec"),
         QObject::tr("Seconds without any progress before one attempt is considered stalled and retried"),
         300},
        {QStringLiteral("veoModel"),
         QObject::tr("Preferred Google Flow model label ('Omni 1.2 Flash', 'Veo 3.1 - Lite', 'Veo 3.1 - Lite [Lower Priority]'; empty keeps Flow default)"),
         QStringLiteral("Omni 1.2 Flash")},
        {QStringLiteral("resolution"),
         QObject::tr("Preferred Google Flow resolution when supported ('720p' or '360p' draft)"),
         QStringLiteral("720p")},
        {QStringLiteral("imageInputMode"),
         QObject::tr("How Flow uses input images: 'auto' (Ingredients for raw product photos, Frames for composed scenes), 'ingredients', 'frames', or 'start_end_frames'"),
         QStringLiteral("auto")},
        {QStringLiteral("durationSec"),
         QObject::tr("Target video duration in seconds (3 to 15 for Omni 1.2 Flash; 4, 6, or 8 for Veo 3.1 - Lite)"),
         8},
        {QStringLiteral("extensionDurationSec"),
         QObject::tr("Duration in seconds for each native Extend (Prolonger) continuation step"),
         6},
        {QStringLiteral("outputsPerPrompt"),
         QObject::tr("Outputs per prompt to select in Google Flow settings (1 minimizes credit usage)"),
         1},
        {QStringLiteral("useSystemChromeProfile"),
         QObject::tr("Use the system Google Chrome with its default profile — no "
                     "login needed, but Chrome must be closed; falls back to the "
                     "shared dedicated Google profile (~/.cache/quantumsocial/gemini-profile) when unavailable"),
         true},
        {QStringLiteral("flowUrl"),
         QObject::tr("Google Flow URL"),
         QStringLiteral("https://flow.google.com/")},
    };
}

double VideoGeneratorGoogleFlow::continuationDurationSeconds(const QVariantMap &settings) const
{
    const double fallbackExt = settings.value(QStringLiteral("extensionDurationSec"), 6.0).toDouble();
    return qMax(0.0, settings.value(QStringLiteral("continuationDurationSec"), fallbackExt).toDouble());
}

QCoro::Task<AbstractVideoGenerator::Result> VideoGeneratorGoogleFlow::generate(
    const QString &prompt, const QStringList &imagePaths,
    const QString &outputDir, const QVariantMap &settings) const
{
    const QString python = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (python.isEmpty())
    {
        Result result;
        result.errorMessage = QObject::tr("python3 was not found on PATH.");
        result.retryable = false;
        co_return result;
    }

    QProcess dependencyCheck;
    dependencyCheck.start(python,
        {QStringLiteral("-c"), QStringLiteral("import playwright")});
    if (!dependencyCheck.waitForStarted(5000)
        || !dependencyCheck.waitForFinished(10000)
        || dependencyCheck.exitStatus() != QProcess::NormalExit
        || dependencyCheck.exitCode() != 0)
    {
        Result result;
        result.errorMessage = QObject::tr(
            "Python Playwright is not installed for %1. Install it with "
            "'python3 -m pip install playwright', then retry.").arg(python);
        result.retryable = false;
        co_return result;
    }

    co_return co_await runGeneratorScript(QStringLiteral("generate_video_flow.py"),
                                          prompt, imagePaths, outputDir, settings);
}

DECLARE_VIDEO_GENERATOR(VideoGeneratorGoogleFlow)
