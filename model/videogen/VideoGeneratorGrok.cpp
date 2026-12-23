// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "VideoGeneratorGrok.h"

#include "AbstractCli.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

const QString VideoGeneratorGrok::GENERATOR_ID = QStringLiteral("grok-cli");

namespace
{

bool isGrokQuotaOrLimitText(const QString &text, const AbstractCli *cli)
{
    if (cli)
    {
        const CliErrorKind kind = cli->classifyError(text);
        if (kind == CliErrorKind::QuotaExceeded || kind == CliErrorKind::AuthRequired)
        {
            return true;
        }
    }
    static const char *const kLimitNeedles[] = {
        "weekly limit",
        "usage limit",
        "plan limit",
        "rate limit",
        "rate limited",
        "quota",
        "limit reached",
        "limit exceeded",
        "too many requests",
        "not available for this account",
        "access required",
        "disabled in private inference",
        "permission denied",
        "RESOURCE_EXHAUSTED",
        "429",
    };
    for (const char *needle : kLimitNeedles)
    {
        if (text.contains(QLatin1String(needle), Qt::CaseInsensitive))
        {
            return true;
        }
    }
    return false;
}

bool isGrokPolicyRejectionText(const QString &text)
{
    static const char *const kPolicyNeedles[] = {
        "blocked due to content safety",
        "content safety polic",
        "content policy",
        "safety filter",
        "safety policy",
        "moderation",
        "violates our",
        "cannot generate",
        "refused",
    };
    for (const char *needle : kPolicyNeedles)
    {
        if (text.contains(QLatin1String(needle), Qt::CaseInsensitive))
        {
            return true;
        }
    }
    return false;
}

QString extractMp4PathFromOutput(const QString &output,
                                 const QString &outputDir,
                                 const QDateTime &callStart)
{
    // 1. Prefer an explicit absolute .mp4 path printed in CLI output (created/updated during this call).
    static const QRegularExpression reAbsMp4(
        QStringLiteral(R"((/[A-Za-z0-9_./+\-@% ]+?\.mp4))"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator it = reAbsMp4.globalMatch(output);
    QString newestMatchedPath;
    QDateTime newestMatchedTime;
    while (it.hasNext())
    {
        const QString cand = it.next().captured(1).trimmed();
        const QFileInfo fi(cand);
        if (fi.exists() && fi.isFile() && fi.size() > 1024
            && (!callStart.isValid() || fi.lastModified().addSecs(3) >= callStart))
        {
            if (newestMatchedPath.isEmpty() || fi.lastModified() > newestMatchedTime)
            {
                newestMatchedPath = fi.absoluteFilePath();
                newestMatchedTime = fi.lastModified();
            }
        }
    }
    if (!newestMatchedPath.isEmpty())
    {
        return newestMatchedPath;
    }

    // 2. Scan outputDir (including nested folders up to depth 2) for any newly produced MP4.
    const QString direct = QDir(outputDir).absoluteFilePath(QStringLiteral("grok_clip.mp4"));
    const QFileInfo directFi(direct);
    if (directFi.exists() && directFi.size() > 1024
        && (!callStart.isValid() || directFi.lastModified().addSecs(3) >= callStart))
    {
        return directFi.absoluteFilePath();
    }

    QFileInfo newestInDir;
    QDirIterator dit(outputDir, {QStringLiteral("*.mp4")}, QDir::Files, QDirIterator::Subdirectories);
    while (dit.hasNext())
    {
        const QFileInfo fi(dit.next());
        if (fi.size() > 1024
            && (!callStart.isValid() || fi.lastModified().addSecs(3) >= callStart))
        {
            if (!newestInDir.exists() || fi.lastModified() > newestInDir.lastModified())
            {
                newestInDir = fi;
            }
        }
    }
    return newestInDir.exists() ? newestInDir.absoluteFilePath() : QString{};
}

} // namespace

QString VideoGeneratorGrok::getId() const
{
    return GENERATOR_ID;
}

QString VideoGeneratorGrok::getName() const
{
    return QStringLiteral("Grok (CLI)");
}

int VideoGeneratorGrok::defaultPriority() const
{
    return 50;
}

int VideoGeneratorGrok::defaultUsageWeight() const
{
    // 0 = opt-in / targeted use only so automatic batch routing never burns
    // Grok's tight weekly quota unless the user explicitly assigns a weight.
    return 0;
}

AbstractVideoGenerator::Capabilities VideoGeneratorGrok::capabilities() const
{
    Capabilities caps;
    caps.supportsSubjectReferenceImages = true;
    // Grok's private-inference endpoint ignores last_frame_path while still
    // billing the clip (per imagine-video skill), so keep Start+End disabled.
    caps.supportsStartEndFrames = false;
    caps.supportsStrictFirstFrameLock = true;
    caps.supportsNativeContinuation = false;
    caps.supportsTimelineExtensions = false;
    caps.minDurationSec = 1;
    caps.maxDurationSec = 15;
    return caps;
}

QList<AbstractVideoGenerator::SettingSpec> VideoGeneratorGrok::availableSettings() const
{
    return {
        {QStringLiteral("cliName"),
         QObject::tr("Grok CLI registry entry to invoke (default 'Grok')"),
         QStringLiteral("Grok")},
        {QStringLiteral("resolution"),
         QObject::tr("Target Grok video resolution ('480p' or '720p')"),
         QStringLiteral("720p")},
        {QStringLiteral("aspectRatio"),
         QObject::tr("Target aspect ratio ('9:16', '16:9', '1:1', '3:4', '4:3')"),
         QStringLiteral("9:16")},
        {QStringLiteral("durationSec"),
         QObject::tr("Default clip duration in whole seconds (1 to 15; default 6)"),
         6},
    };
}

QCoro::Task<AbstractVideoGenerator::Result> VideoGeneratorGrok::generate(
    const QString &prompt,
    const QStringList &imagePaths,
    const QString &outputDir,
    const QVariantMap &settings) const
{
    const QString cliName = settings.value(QStringLiteral("cliName"), QStringLiteral("Grok")).toString().trimmed();
    AbstractCli *cli = AbstractCli::findByName(cliName.isEmpty() ? QStringLiteral("Grok") : cliName);
    if (!cli)
    {
        cli = AbstractCli::findByName(QStringLiteral("Grok"));
    }
    co_return co_await generateWithCli(cli, prompt, imagePaths, outputDir, settings);
}

QCoro::Task<AbstractVideoGenerator::Result> VideoGeneratorGrok::generateWithCli(
    const AbstractCli *cli,
    const QString &prompt,
    const QStringList &imagePaths,
    const QString &outputDir,
    const QVariantMap &settings)
{
    Result result;
    if (!cli)
    {
        result.errorMessage = QObject::tr("Grok CLI is not registered.");
        result.retryable = false;
        result.quotaExceeded = true; // Treat missing backend as unavailable so callers can skip cleanly
        co_return result;
    }
    if (!cli->isInstalled())
    {
        result.errorMessage = QObject::tr("CLI '%1' (%2) is not installed on PATH.")
            .arg(cli->getName(), cli->getExecutable());
        result.retryable = false;
        result.quotaExceeded = true;
        co_return result;
    }

    QDir outDir(outputDir);
    outDir.mkpath(QStringLiteral("."));

    // Stage readable local paths inside outputDir so the CLI can read every input image reliably.
    QStringList stagedImages;
    for (int i = 0; i < imagePaths.size(); ++i)
    {
        const QFileInfo fi(imagePaths.at(i));
        if (!fi.exists() || !fi.isFile())
        {
            continue;
        }
        const QString ext = fi.suffix().isEmpty() ? QStringLiteral("png") : fi.suffix().toLower();
        const QString localCopy = outDir.absoluteFilePath(
            QStringLiteral("input_ref_%1.%2").arg(i).arg(ext));
        if (QFileInfo(localCopy).canonicalFilePath() != fi.canonicalFilePath())
        {
            QFile::remove(localCopy);
            if (QFile::copy(fi.absoluteFilePath(), localCopy))
            {
                stagedImages << localCopy;
            }
            else
            {
                stagedImages << fi.absoluteFilePath();
            }
        }
        else
        {
            stagedImages << fi.absoluteFilePath();
        }
    }

    if (stagedImages.isEmpty())
    {
        result.errorMessage = QObject::tr("Grok CLI video generation requires at least one readable input image.");
        result.retryable = false;
        co_return result;
    }

    const int durationSec = qBound(1, settings.value(QStringLiteral("durationSec"), 6).toInt(), 15);
    const QString resolution = settings.value(QStringLiteral("resolution"), QStringLiteral("720p")).toString().trimmed();
    const QString aspectRatio = settings.value(QStringLiteral("aspectRatio"), QStringLiteral("9:16")).toString().trimmed();
    const ImageInputMode mode = imageInputModeFromString(
        settings.value(QStringLiteral("imageInputMode"), QStringLiteral("auto")).toString());
    const bool useRefMode = (mode == ImageInputMode::SubjectReference) || (stagedImages.size() > 1 && mode != ImageInputMode::ComposedStartFrame);

    const QString targetFilename = QStringLiteral("grok_clip.mp4");
    const QString targetAbsPath = outDir.absoluteFilePath(targetFilename);
    QFile::remove(targetAbsPath);

    QString toolDirective;
    if (useRefMode)
    {
        toolDirective = QStringLiteral(
            "Call your `reference_to_video` (or `GenerateVideo`) tool ONCE with:\n"
            "- reference_image_paths: [%1]\n")
            .arg(stagedImages.join(QStringLiteral(", ")));
    }
    else
    {
        toolDirective = QStringLiteral(
            "Call your `image_to_video` (or `GenerateVideo`) tool ONCE with:\n"
            "- image_path: %1\n")
            .arg(stagedImages.first());
    }

    const QString cliPrompt = QStringLiteral(
        "TASK: Generate ONE short video clip using your built-in video generation tool.\n"
        "%1"
        "- duration: %2\n"
        "- aspect_ratio: %3\n"
        "- resolution: %4\n"
        "- filename: %5\n"
        "- prompt: %6\n\n"
        "STRICT RULES:\n"
        "1. Call the video generation tool AT MOST ONCE. Never retry in a loop (quota is strictly limited).\n"
        "2. Do NOT pass last_frame_path or keyframes.\n"
        "3. Do NOT fabricate a video with ffmpeg, python, or slideshows.\n"
        "4. If the tool returns a saved MP4 outside the current working directory, copy it to '%7'.\n"
        "5. If the tool reports a usage/weekly/plan/rate limit or safety/content policy block, STOP immediately and print the exact error message.\n"
        "6. Reply ONLY with the absolute path to the saved MP4 file (or the exact error message if failed).\n")
        .arg(toolDirective)
        .arg(durationSec)
        .arg(aspectRatio.isEmpty() ? QStringLiteral("9:16") : aspectRatio,
             resolution.isEmpty() ? QStringLiteral("720p") : resolution,
             targetFilename,
             prompt.trimmed(),
             targetAbsPath);

    const QDateTime callStart = QDateTime::currentDateTime();
    CliRunResult cliRes;
    cliRes = co_await cli->runPrompt(cliPrompt, outDir.absolutePath());
    result.promptSubmitted = cliRes.processStarted;

    const QString combined = (cliRes.errorOutput + QLatin1Char('\n') + cliRes.output).trimmed();
    if (!cliRes.processStarted)
    {
        result.errorMessage = QObject::tr("Failed to start CLI '%1' (%2).")
            .arg(cli->getName(), cli->getExecutable());
        result.retryable = false;
        result.quotaExceeded = true;
        co_return result;
    }

    const QString producedPath = extractMp4PathFromOutput(cliRes.output, outDir.absolutePath(), callStart);
    if (!producedPath.isEmpty() && QFileInfo::exists(producedPath))
    {
        if (QFileInfo(producedPath).canonicalFilePath() != QFileInfo(targetAbsPath).canonicalFilePath())
        {
            QFile::remove(targetAbsPath);
            if (QFile::copy(producedPath, targetAbsPath))
            {
                result.videoPath = targetAbsPath;
                co_return result;
            }
        }
        result.videoPath = producedPath;
        co_return result;
    }

    if (isGrokQuotaOrLimitText(combined, cli))
    {
        result.quotaExceeded = true;
        QDateTime resetUtc = parseUsageResetTime(combined);
        if (!resetUtc.isValid())
        {
            resetUtc = queryUsageResetTime(cli);
        }
        if (resetUtc.isValid())
        {
            result.quotaResetAtIso = resetUtc.toUTC().toString(Qt::ISODate);
            const qint64 secs = QDateTime::currentDateTimeUtc().secsTo(resetUtc.toUTC());
            if (secs > 0)
            {
                result.retryAfterSec = static_cast<int>(qMin<qint64>(secs, 35LL * 86400LL));
            }
        }
        result.errorMessage = combined.isEmpty()
            ? QObject::tr("%1 reached its usage/rate limit.").arg(cli->getName())
            : combined.left(400);
        co_return result;
    }

    if (isGrokPolicyRejectionText(combined))
    {
        result.rejected = true;
        result.errorMessage = combined.left(400);
        co_return result;
    }

    if (combined.contains(QLatin1String("504"), Qt::CaseInsensitive)
        || combined.contains(QLatin1String("timed out"), Qt::CaseInsensitive))
    {
        result.retryable = false;
        result.errorMessage = combined.left(400);
        co_return result;
    }

    result.errorMessage = combined.isEmpty()
        ? QObject::tr("%1 did not produce a video file (exit code %2).")
              .arg(cli->getName()).arg(cliRes.exitCode)
        : combined.left(400);
    co_return result;
}

QDateTime VideoGeneratorGrok::parseUsageResetTime(const QString &usageOutput,
                                                  const QDateTime &nowLocal)
{
    if (usageOutput.trimmed().isEmpty())
    {
        return {};
    }
    static const QHash<QString, int> kMonths{
        {QStringLiteral("jan"), 1}, {QStringLiteral("january"), 1},
        {QStringLiteral("feb"), 2}, {QStringLiteral("february"), 2},
        {QStringLiteral("mar"), 3}, {QStringLiteral("march"), 3},
        {QStringLiteral("apr"), 4}, {QStringLiteral("april"), 4},
        {QStringLiteral("may"), 5},
        {QStringLiteral("jun"), 6}, {QStringLiteral("june"), 6},
        {QStringLiteral("jul"), 7}, {QStringLiteral("july"), 7},
        {QStringLiteral("aug"), 8}, {QStringLiteral("august"), 8},
        {QStringLiteral("sep"), 9}, {QStringLiteral("sept"), 9}, {QStringLiteral("september"), 9},
        {QStringLiteral("oct"), 10}, {QStringLiteral("october"), 10},
        {QStringLiteral("nov"), 11}, {QStringLiteral("november"), 11},
        {QStringLiteral("dec"), 12}, {QStringLiteral("december"), 12},
    };
    const QDateTime refNow = nowLocal.isValid() ? nowLocal : QDateTime::currentDateTime();

    // Example: "Next reset: December 30, 11:25" or "Next reset: Dec 30, 2026 11:25 AM"
    static const QRegularExpression reNextReset(
        QStringLiteral(R"(Next\s+reset\s*:\s*([A-Za-z]+)\.?\s+(\d{1,2})(?:\s*,?\s*(20\d{2}))?(?:\s*,?\s*(?:at\s+)?(\d{1,2}):(\d{2})(?:\s*(AM|PM))?)?)"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = reNextReset.match(usageOutput);
    if (!m.hasMatch())
    {
        return {};
    }

    const int month = kMonths.value(m.captured(1).toLower(), 0);
    const int day = m.captured(2).toInt();
    int year = m.captured(3).isEmpty() ? refNow.date().year() : m.captured(3).toInt();
    int hour = m.captured(4).isEmpty() ? 0 : m.captured(4).toInt();
    const int minute = m.captured(5).isEmpty() ? 0 : m.captured(5).toInt();
    const QString ampm = m.captured(6).toLower();
    if (month <= 0 || day < 1 || day > 31 || minute < 0 || minute > 59)
    {
        return {};
    }
    if (!ampm.isEmpty())
    {
        if (hour < 1 || hour > 12) return {};
        if (ampm == QLatin1String("pm") && hour != 12) hour += 12;
        else if (ampm == QLatin1String("am") && hour == 12) hour = 0;
    }
    else if (hour < 0 || hour > 23)
    {
        return {};
    }

    QDate date(year, month, day);
    if (!date.isValid())
    {
        return {};
    }
    QDateTime cand(date, QTime(hour, minute, 0), refNow.timeZone());
    if (m.captured(3).isEmpty() && refNow.secsTo(cand) < -12 * 3600)
    {
        date = QDate(year + 1, month, day);
        if (!date.isValid()) return {};
        cand = QDateTime(date, QTime(hour, minute, 0), refNow.timeZone());
    }
    if (refNow.secsTo(cand) <= 0)
    {
        return {};
    }
    return cand.toUTC();
}

QDateTime VideoGeneratorGrok::queryUsageResetTime(const AbstractCli *cli)
{
    if (!cli)
    {
        return {};
    }
    const QString exe = cli->getExecutable().trimmed();
    if (exe.isEmpty())
    {
        return {};
    }
    const QString resolved = QFileInfo::exists(exe) ? exe : QStandardPaths::findExecutable(exe);
    if (resolved.isEmpty())
    {
        return {};
    }
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(resolved, {QStringLiteral("usage")});
    if (!proc.waitForStarted(3000))
    {
        return {};
    }
    if (!proc.waitForFinished(8000))
    {
        proc.kill();
        proc.waitForFinished(1000);
        return {};
    }
    const QString out = QString::fromUtf8(proc.readAllStandardOutput());
    return parseUsageResetTime(out);
}

DECLARE_VIDEO_GENERATOR(VideoGeneratorGrok)
