// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "VideoGenerationWorkflow.h"
#include "VideoClipProcessing.h"

#include <chrono>

#include <QCoro/QCoroTimer>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

#include "AbstractCli.h"

#include "AbstractVideoGenerator.h"
#include "model/PromptLessons.h"

#include <QRegularExpression>

namespace {

// Small "add/remove a bit" variations tried within one round: odd attempts
// append a softening clause, even attempts also drop the prompt's last
// sentence. Deterministic on purpose — attempt N always produces the same
// variant, so logs stay reproducible.
const QStringList SOFTENERS{
    QStringLiteral(" Tasteful and brand-safe."),
    QStringLiteral(" Family-friendly styling."),
    QStringLiteral(" Soft, elegant studio lighting."),
    QStringLiteral(" Classy fashion-editorial look."),
    QStringLiteral(" Keep it subtle and refined."),
};

QString perturbPrompt(const QString &base, int attempt)
{
    if (attempt == 0)
    {
        return base;
    }
    const QString trimmed = base.trimmed();
    if (attempt % 2 == 1)
    {
        return trimmed + SOFTENERS[(attempt / 2) % SOFTENERS.size()];
    }
    // Remove a bit: drop the last sentence when the prompt is long enough
    // for that to leave something meaningful.
    const qsizetype cut = trimmed.lastIndexOf(QLatin1Char('.'), trimmed.size() - 2);
    const QString shortened = cut > 40 ? trimmed.left(cut + 1) : trimmed;
    return shortened + SOFTENERS[(attempt / 2 + 2) % SOFTENERS.size()];
}

// CLIs are asked for strict JSON but may wrap it anyway: parse between the
// first '{' and the last '}'.
QJsonObject parseJsonReply(const QString &raw)
{
    const qsizetype first = raw.indexOf(QLatin1Char('{'));
    const qsizetype last = raw.lastIndexOf(QLatin1Char('}'));
    if (first < 0 || last <= first)
    {
        return QJsonObject{};
    }
    return QJsonDocument::fromJson(raw.mid(first, last - first + 1).toUtf8()).object();
}

QString fileReference(const QString &path, const QString &workingDir)
{
    return path.startsWith(workingDir) ? QFileInfo{path}.fileName() : path;
}

QString aspectRatioFromFormatLabel(const QString &videoFormatLabel)
{
    const int openParen = videoFormatLabel.indexOf(QLatin1Char('('));
    const int closeParen = videoFormatLabel.indexOf(QLatin1Char(')'), openParen + 1);
    if (openParen >= 0 && closeParen > openParen)
    {
        return videoFormatLabel.mid(openParen + 1, closeParen - openParen - 1).trimmed();
    }
    if (videoFormatLabel.contains(QLatin1String("1:1"))) return QStringLiteral("1:1");
    if (videoFormatLabel.contains(QLatin1String("16:9"))) return QStringLiteral("16:9");
    if (videoFormatLabel.contains(QLatin1String("9:16"))) return QStringLiteral("9:16");
    return {};
}

bool recoverImageOutputFile(const QString &outputDir,
                            const QString &fileName,
                            const AbstractCli *cli,
                            const QDateTime &callStart,
                            const QString &cliStdout,
                            const QString &excludedCanonicalPath = {})
{
    const QString targetPath = QDir(outputDir).absoluteFilePath(fileName);
    if (QFileInfo::exists(targetPath) && QFileInfo{targetPath}.size() > 0)
    {
        return true;
    }

    if (!cliStdout.isEmpty())
    {
        static const QRegularExpression reAbsImg(
            QStringLiteral(R"((/[A-Za-z0-9_./+\-@% ]+?\.(?:png|jpg|jpeg|webp)))"),
            QRegularExpression::CaseInsensitiveOption);
        QRegularExpressionMatchIterator it = reAbsImg.globalMatch(cliStdout);
        QFileInfo newestMentioned;
        while (it.hasNext())
        {
            const QFileInfo fi(it.next().captured(1).trimmed());
            if (!fi.exists() || !fi.isFile() || fi.size() <= 64)
            {
                continue;
            }
            if (!excludedCanonicalPath.isEmpty() && fi.canonicalFilePath() == excludedCanonicalPath)
            {
                continue;
            }
            if (callStart.isValid() && fi.lastModified().addSecs(3) < callStart)
            {
                continue;
            }
            if (!newestMentioned.exists() || fi.lastModified() > newestMentioned.lastModified())
            {
                newestMentioned = fi;
            }
        }
        if (newestMentioned.exists())
        {
            QFile::remove(targetPath);
            if (QFile::copy(newestMentioned.absoluteFilePath(), targetPath))
            {
                return true;
            }
        }
    }

    if (cli)
    {
        for (const QString &fallbackDir : cli->outputFallbackDirs())
        {
            const QString fallbackPath = QDir{fallbackDir}.absoluteFilePath(fileName);
            const QFileInfo fallbackInfo{fallbackPath};
            if (!fallbackInfo.exists() || fallbackInfo.size() <= 0
                || (callStart.isValid() && fallbackInfo.lastModified().addSecs(2) < callStart))
            {
                continue;
            }
            QFile::remove(targetPath);
            if (QFile::rename(fallbackPath, targetPath)
                || (QFile::copy(fallbackPath, targetPath) && QFile::remove(fallbackPath)))
            {
                return true;
            }
        }
    }

    return false;
}

} // namespace

// Ensures the prompt begins with an explicit imperative command like
// "Generate a video: " so video models (like Gemini / Veo) do not treat
// descriptive prompts as prompt-critique requests.
QString ensureImperativeVideoPrefix(const QString &prompt)
{
    const QString trimmed = prompt.trimmed();
    if (trimmed.isEmpty())
    {
        return trimmed;
    }

    // Matches if the prompt already begins with an imperative video instruction:
    // e.g. "Generate a video:", "Generate video of", "Create a video",
    // "Make a video", "Produce a video", "Génère une vidéo", "Générer une vidéo",
    // "Generate a 9:16 vertical video of...", etc.
    static const QRegularExpression imperativeRe(
        QStringLiteral(R"(^\s*(?:generate|create|make|produce|génère|générer)\s+(?:an?\s+|une?\s+)?(?:[\w:()-]+\s+){0,3}vid[eé]o\b)"),
        QRegularExpression::CaseInsensitiveOption);
    if (imperativeRe.match(trimmed).hasMatch())
    {
        return trimmed;
    }

    // Convert "Video of ..." to "Generate a video of ..."
    static const QRegularExpression videoOfRe(
        QStringLiteral(R"(^\s*vid[eé]o\s+of\b\s*)"),
        QRegularExpression::CaseInsensitiveOption);
    if (videoOfRe.match(trimmed).hasMatch())
    {
        QString copy = trimmed;
        copy.replace(videoOfRe, QStringLiteral("Generate a video of "));
        return copy;
    }

    // Convert "Video: ..." to "Generate a video: ..."
    static const QRegularExpression videoColonRe(
        QStringLiteral(R"(^\s*vid[eé]o\s*:\s*)"),
        QRegularExpression::CaseInsensitiveOption);
    if (videoColonRe.match(trimmed).hasMatch())
    {
        QString copy = trimmed;
        copy.replace(videoColonRe, QStringLiteral("Generate a video: "));
        return copy;
    }

    // Default: prepend "Generate a video: "
    return QStringLiteral("Generate a video: %1").arg(trimmed);
}

// Gemini's aspect-ratio UI selector only reacts to the literal ratio digits
// (e.g. "9:16") appearing in the prompt (see generate_video_gemini.py's
// _select_aspect()). The INITIAL prompt already has this ensured by the
// caller (PaneGeneration's ensureVideoFormatStated) — but the decision CLI
// can wholesale-REPLACE the prompt after a failed round ("action": "prompt"
// below) with no guarantee the replacement still mentions it, so this must
// be re-checked every time the prompt changes, not just once at the start.
QString ensureFormatStated(const QString &prompt, const QString &videoFormatLabel)
{
    if (videoFormatLabel.isEmpty())
    {
        return prompt;
    }
    const int openParen = videoFormatLabel.indexOf(QLatin1Char('('));
    const int closeParen = videoFormatLabel.indexOf(QLatin1Char(')'), openParen + 1);
    const QString ratio = (openParen >= 0 && closeParen > openParen)
        ? videoFormatLabel.mid(openParen + 1, closeParen - openParen - 1)
        : videoFormatLabel;
    if (!ratio.isEmpty() && prompt.contains(ratio, Qt::CaseInsensitive))
    {
        return prompt;
    }
    return prompt.trimmed() + QStringLiteral(" Video format: %1.").arg(videoFormatLabel);
}

QString ensureVideoPrompt(const QString &prompt, const QString &videoFormatLabel)
{
    return ensureFormatStated(ensureImperativeVideoPrefix(prompt), videoFormatLabel);
}

namespace {

QString perturbPreservingFormat(const QString &prompt, int attempt, const QString &videoFormatLabel)
{
    if (attempt == 0)
    {
        return ensureFormatStated(prompt, videoFormatLabel);
    }
    static const QRegularExpression formatRe{QStringLiteral("\\s*(Video format:\\s*[^\\n]+)$")};
    const auto match = formatRe.match(prompt);
    if (match.hasMatch())
    {
        const QString body = prompt.left(match.capturedStart(0)).trimmed();
        const QString formatSuffix = match.captured(1).trimmed();
        return perturbPrompt(body, attempt).trimmed() + QLatin1Char(' ') + formatSuffix;
    }
    return ensureFormatStated(perturbPrompt(prompt, attempt), videoFormatLabel);
}

// result.errorMessage/_emit() (see generate_video_gemini.py) appends
// " [debug log: /tmp/.../gemini_<timestamp>.log]" to every error — a NEW
// path every single process launch. Comparing raw errorMessage strings to
// detect "the same technical error repeating" therefore NEVER matched, even
// when the substantive error was byte-for-byte identical every time: this
// silently disabled the circuit breaker below and was root-caused live
// after a UI-selector error ("Could not find Gemini's video (Veo) tool
// button") repeated 60+ rounds over 4+ hours, needlessly asking the CLI to
// rewrite the prompt each time even though no prompt could ever fix it.
// Stripping the noisy per-run suffix before comparing is the fix.
QString withoutDebugLogSuffix(const QString &message)
{
    const qsizetype idx = message.indexOf(QStringLiteral(" [debug log:"));
    return idx >= 0 ? message.left(idx) : message;
}

// After this many content-check refusals, the last rejected clip is
// accepted anyway rather than looping indefinitely — matches
// ImageGeneratorCli's kMaxContentCheckRounds so both pipelines apply the
// same "two strikes and it's as good as it'll get" rule.
constexpr int kMaxContentCheckFailures = 2;

} // namespace

VideoGenerationWorkflow::VideoGenerationWorkflow(QObject *parent)
    : QObject(parent)
{
}

bool VideoGenerationWorkflow::isRunning() const
{
    return m_running;
}

void VideoGenerationWorkflow::start(const Request &request)
{
    if (m_running)
    {
        return;
    }
    m_running = true;
    m_cancelled = false;
    m_promptSubmitted = false;
    m_quotaExceeded = false;
    m_lastConversationUrl.clear();
    m_nativeMergedVideoPath.clear();
    m_task = _run(request);
}

void VideoGenerationWorkflow::cancel()
{
    m_cancelled = true;
    emit progress(tr("Cancelling after the current step..."));
}

void VideoGenerationWorkflow::_finish(const QString &videoPath, const QString &errorMessage)
{
    m_running = false;
    emit finished(videoPath, errorMessage);
}

QCoro::Task<void> VideoGenerationWorkflow::_run(Request request)
{
    request.prompt = PromptLessons::stripPromptSection(request.prompt);
    AbstractVideoGenerator *generator
        = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(request.generatorId);
    if (!generator)
    {
        _finish({}, tr("Unknown video backend \"%1\".").arg(request.generatorId));
        co_return;
    }
    AbstractVideoGenerator *const primaryGenerator = generator;
    m_usedGeneratorId = generator->getId();
    if (request.repeatUnchanged)
    {
        QStringList images = request.extraImagePaths;
        if (!request.imagePath.isEmpty())
        {
            images.prepend(request.imagePath);
        }
        QVariantMap settings = request.settings;
        settings.insert(QStringLiteral("preservePrompt"), true);
        if (!request.videoFormatLabel.isEmpty())
        {
            settings.insert(QStringLiteral("videoFormatLabel"), request.videoFormatLabel);
        }
        if (request.imageInputMode != AbstractVideoGenerator::ImageInputMode::Auto
            && settings.value(QStringLiteral("imageInputMode"), QStringLiteral("auto")).toString().trimmed().toLower() == QLatin1String("auto"))
        {
            settings.insert(QStringLiteral("imageInputMode"),
                            AbstractVideoGenerator::imageInputModeToString(request.imageInputMode));
        }
        if (request.durationSec > 0)
        {
            settings.insert(QStringLiteral("durationSec"), request.durationSec);
        }
        if (!request.timelineSegments.isEmpty())
        {
            QVariantList segList;
            for (const auto &seg : request.timelineSegments)
            {
                QVariantMap m;
                m.insert(QStringLiteral("prompt"), seg.prompt);
                m.insert(QStringLiteral("images"), seg.imagePaths);
                m.insert(QStringLiteral("durationSec"), seg.durationSec);
                segList << m;
            }
            settings.insert(QStringLiteral("timelineSegments"), segList);
        }
        if (!request.chatMode.isEmpty())
        {
            settings.insert(QStringLiteral("chatMode"), request.chatMode);
        }
        if (!request.messageAction.isEmpty())
        {
            settings.insert(QStringLiteral("messageAction"), request.messageAction);
        }
        if (!request.conversationUrl.isEmpty())
        {
            settings.insert(QStringLiteral("conversationUrl"), request.conversationUrl);
        }
        emit progress(tr("Generating another video with the saved prompt and configuration..."));
        AbstractVideoGenerator::Result result;
        constexpr int maxBrowserRecoveries = 2;
        constexpr int maxRejectionRetries = 2;
        int browserRecoveries = 0;
        int rejectionRetries = 0;
        while (true)
        {
            if (m_cancelled)
            {
                _finish({}, tr("Cancelled."));
                co_return;
            }
            const QString attemptPrompt = perturbPreservingFormat(
                request.prompt, rejectionRetries, request.videoFormatLabel);
            result = co_await generator->generate(attemptPrompt, images, request.outputDir, settings);
            if (!result.conversationUrl.isEmpty())
            {
                m_lastConversationUrl = result.conversationUrl;
            }
            if (!result.videoPath.isEmpty() || !result.retryable || result.quotaExceeded || m_cancelled)
            {
                if (result.quotaExceeded)
                {
                    m_quotaExceeded = true;
                }
                break;
            }
            if (result.browserLost && browserRecoveries < maxBrowserRecoveries)
            {
                ++browserRecoveries;
                emit progress(tr("Browser connection lost. Relaunching and retrying the same "
                                 "prompt and images (%1/%2)...")
                    .arg(browserRecoveries).arg(maxBrowserRecoveries));
                co_await QCoro::sleepFor(std::chrono::milliseconds(500));
                continue;
            }
            if (result.rejected && rejectionRetries < maxRejectionRetries)
            {
                ++rejectionRetries;
                emit progress(tr("Rejected by %1 — retrying with a lightly softened prompt variant (%2/%3)...")
                    .arg(generator->getName()).arg(rejectionRetries).arg(maxRejectionRetries));
                continue;
            }
            if (result.rejected && !request.policyFallbackGeneratorId.isEmpty()
                && generator->getId() != request.policyFallbackGeneratorId)
            {
                AbstractVideoGenerator *fallbackGen
                    = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(request.policyFallbackGeneratorId, nullptr);
                if (fallbackGen)
                {
                    emit progress(tr("⚠ %1 blocked by policy %2 times — attempting %3 takeover...")
                        .arg(generator->getName()).arg(rejectionRetries + 1).arg(fallbackGen->getName()));
                    QVariantMap fbSettings = settings;
                    fbSettings.remove(QStringLiteral("conversationUrl"));
                    const auto fbRes = co_await fallbackGen->generate(
                        ensureVideoPrompt(request.prompt, request.videoFormatLabel),
                        images, request.outputDir, fbSettings);
                    if (!fbRes.videoPath.isEmpty())
                    {
                        m_usedGeneratorId = fallbackGen->getId();
                        result = fbRes;
                    }
                }
            }
            break;
        }
        // Preserve a completed take even if Cancel was clicked while it ran;
        // the pane stops the remaining jobs in the batch.
        _finish(result.videoPath, result.errorMessage);
        co_return;
    }
    if (!request.decisionCli)
    {
        _finish({}, tr("No CLI available to drive the generation workflow."));
        co_return;
    }
    int maxTries = request.settings.value(QStringLiteral("maxTriesPerPrompt"), 10).toInt();
    if (maxTries < 1)
    {
        maxTries = 10;
    }

    QString currentPrompt = ensureImperativeVideoPrefix(request.prompt);
    QString currentImage = request.imagePath;
    int round = 0;
    int contentCheckFailures = 0;
    bool didImageFix = false;
    int consecutivePolicyRejections = 0;
    bool switchedToPolicyFallback = false;
    bool policyFallbackExhausted = false;
    // Re-prepended at every use rather than folded once into currentPrompt:
    // the decision CLI can wholesale-replace currentPrompt with a rewritten
    // one later (see "action": "prompt" below), which would otherwise lose
    // this prefix entirely from that round onward.
    const QString pitfallsPrefix = request.knownPitfalls.isEmpty()
        ? QString{} : request.knownPitfalls + QStringLiteral("\n");
    bool promptPostedInChat = (request.messageAction == QLatin1String("edit_last"));

    while (true)
    {
        ++round;

        // --- One round: up to maxTries attempts with small variations. ---
        QString videoPath;
        QString lastError;
        int sameTechnicalErrors = 0;
        for (int attempt = 0; attempt < maxTries && !m_cancelled; ++attempt)
        {
            const QString perturbed = perturbPrompt(currentPrompt, attempt);
            // The format line is re-ensured HERE, on the final text actually
            // sent, rather than living inside currentPrompt — perturbPrompt()
            // deliberately DROPS THE LAST SENTENCE on even attempts, which
            // silently ate the format line every other try (observed live:
            // "...slit midi dress. Classy fashion-editorial look." with the
            // "Video format: vertical (9:16)." gone). Keeping it out of
            // currentPrompt also means the perturbation varies real content
            // instead of chewing on boilerplate.
            // ensureVideoPrompt also enforces that an imperative command
            // ("Generate a video: ") is present so backends do not mistake
            // prompts for discussion.
            const QString variantPrompt
                = ensureVideoPrompt(perturbed, request.videoFormatLabel);
            emit progress(tr("Round %1 — try %2/%3 with %4...")
                .arg(round).arg(attempt + 1).arg(maxTries).arg(generator->getName()));

            QStringList images;
            if (!currentImage.isEmpty() && QFileInfo::exists(currentImage))
            {
                images << currentImage;
            }
            // Static extra reference image(s) — always included, never
            // subject to the self-correction loop above (which only ever
            // regenerates currentImage).
            images << request.extraImagePaths;
            const QString outputDirLocal = request.outputDir;
            QVariantMap settingsLocal = request.settings;
            if (!request.videoFormatLabel.isEmpty())
            {
                settingsLocal.insert(QStringLiteral("videoFormatLabel"), request.videoFormatLabel);
            }
            if (switchedToPolicyFallback)
            {
                if (!request.policyFallbackCliName.isEmpty())
                {
                    settingsLocal.insert(QStringLiteral("cliName"), request.policyFallbackCliName);
                }
                if (!settingsLocal.contains(QStringLiteral("aspectRatio")))
                {
                    const QString ratio = aspectRatioFromFormatLabel(request.videoFormatLabel);
                    if (!ratio.isEmpty())
                    {
                        settingsLocal.insert(QStringLiteral("aspectRatio"), ratio);
                    }
                }
            }
            if (request.imageInputMode != AbstractVideoGenerator::ImageInputMode::Auto
                && settingsLocal.value(QStringLiteral("imageInputMode"), QStringLiteral("auto")).toString().trimmed().toLower() == QLatin1String("auto"))
            {
                settingsLocal.insert(QStringLiteral("imageInputMode"),
                                     AbstractVideoGenerator::imageInputModeToString(request.imageInputMode));
            }
            if (request.durationSec > 0)
            {
                settingsLocal.insert(QStringLiteral("durationSec"), request.durationSec);
            }
            if (!request.timelineSegments.isEmpty())
            {
                QVariantList segList;
                for (const auto &seg : request.timelineSegments)
                {
                    QVariantMap m;
                    m.insert(QStringLiteral("prompt"), seg.prompt);
                    m.insert(QStringLiteral("images"), seg.imagePaths);
                    m.insert(QStringLiteral("durationSec"), seg.durationSec);
                    segList << m;
                }
                settingsLocal.insert(QStringLiteral("timelineSegments"), segList);
            }
            if (!request.chatMode.isEmpty())
            {
                settingsLocal.insert(QStringLiteral("chatMode"), request.chatMode);
            }
            if (!request.conversationUrl.isEmpty())
            {
                settingsLocal.insert(QStringLiteral("conversationUrl"), request.conversationUrl);
            }
            const QString currentAction = (round == 1 && attempt == 0)
                ? request.messageAction
                : (request.chatMode == QLatin1String("conversation") && promptPostedInChat
                    ? QStringLiteral("edit_last")
                    : request.messageAction);
            settingsLocal.insert(QStringLiteral("messageAction"), currentAction);

            AbstractVideoGenerator::Result result;
            result = co_await generator->generate(variantPrompt, images,
                                                  outputDirLocal, settingsLocal);
            m_promptSubmitted |= result.promptSubmitted || result.rejected || !result.videoPath.isEmpty();
            if (m_promptSubmitted)
            {
                promptPostedInChat = true;
            }
            if (!result.conversationUrl.isEmpty())
            {
                m_lastConversationUrl = result.conversationUrl;
                request.conversationUrl = result.conversationUrl;
            }
            if (!result.videoPath.isEmpty())
            {
                videoPath = result.videoPath;
                m_usedGeneratorId = generator->getId();
                // Without the pitfalls prefix — it is re-added from
                // pitfallsPrefix on every future use, never folded in here,
                // so it can never end up duplicated across rounds.
                currentPrompt = perturbed;
                break;
            }
            if (result.quotaExceeded)
            {
                if (switchedToPolicyFallback)
                {
                    emit progress(tr("⚠ %1 takeover quota reached (%2) — returning to %3.")
                        .arg(generator->getName(), result.errorMessage, primaryGenerator->getName()));
                    policyFallbackExhausted = true;
                    switchedToPolicyFallback = false;
                    generator = primaryGenerator;
                    m_usedGeneratorId = generator->getId();
                    sameTechnicalErrors = 0;
                    lastError = result.errorMessage;
                    break;
                }
                m_quotaExceeded = true;
                _finish({}, result.errorMessage);
                co_return;
            }
            if (!result.quotaExceeded && request.decisionCli && !result.errorMessage.isEmpty())
            {
                static const QStringList quotaClues = {
                    QStringLiteral("quota"), QStringLiteral("limit"), QStringLiteral("allowance"),
                    QStringLiteral("tomorrow"), QStringLiteral("today"), QStringLiteral("demain"),
                    QStringLiteral("aujourd'hui"), QStringLiteral("rate limit"), QStringLiteral("rate-limit"),
                    QStringLiteral("try again later"), QStringLiteral("plus de vidéo")
                };
                const QString lowerErr = result.errorMessage.toLower();
                bool hasClue = false;
                for (const auto &clue : quotaClues)
                {
                    if (lowerErr.contains(clue))
                    {
                        hasClue = true;
                        break;
                    }
                }
                if (hasClue)
                {
                    const QString checkPrompt = tr(
                        "An automated video generator gave this message instead of generating a video:\n"
                        "\"%1\"\n\n"
                        "Did the user hit an account rate limit, hourly limit, or daily quota for video creation?\n"
                        "Reply with STRICT JSON only:\n"
                        "{\"quota\": true, \"reason\": \"<brief explanation>\"} or {\"quota\": false}")
                        .arg(result.errorMessage);
                    CliRunResult checkRes = co_await request.decisionCli->runPrompt(checkPrompt, outputDirLocal);
                    const QJsonObject replyObj = parseJsonReply(checkRes.output);
                    if (replyObj.value(QStringLiteral("quota")).toBool())
                    {
                        result.quotaExceeded = true;
                        m_quotaExceeded = true;
                        const QString reason = replyObj.value(QStringLiteral("reason")).toString();
                        _finish({}, tr("Video quota reached (%1): %2")
                            .arg(generator->getName(), reason.isEmpty() ? result.errorMessage : reason));
                        co_return;
                    }
                }
            }
            if (!result.retryable)
            {
                if (switchedToPolicyFallback)
                {
                    emit progress(tr("⚠ %1 takeover unavailable (%2) — returning to %3.")
                        .arg(generator->getName(), result.errorMessage, primaryGenerator->getName()));
                    policyFallbackExhausted = true;
                    switchedToPolicyFallback = false;
                    generator = primaryGenerator;
                    m_usedGeneratorId = generator->getId();
                    sameTechnicalErrors = 0;
                    lastError = result.errorMessage;
                    break;
                }
                _finish({}, tr("Video generator setup error: %1")
                    .arg(result.errorMessage));
                co_return;
            }
            if (result.rejected)
            {
                ++consecutivePolicyRejections;
                if (!switchedToPolicyFallback && !policyFallbackExhausted
                    && !request.policyFallbackGeneratorId.isEmpty()
                    && request.policyFallbackAfterRejections > 0
                    && consecutivePolicyRejections >= request.policyFallbackAfterRejections
                    && generator->getId() != request.policyFallbackGeneratorId)
                {
                    AbstractVideoGenerator *fallbackGen
                        = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(request.policyFallbackGeneratorId, nullptr);
                    if (fallbackGen)
                    {
                        emit progress(tr("⚠ %1 blocked by policy %2 time(s) (%3) — switching automatically to %4 takeover!")
                            .arg(generator->getName())
                            .arg(consecutivePolicyRejections)
                            .arg(result.errorMessage, fallbackGen->getName()));
                        generator = fallbackGen;
                        m_usedGeneratorId = generator->getId();
                        switchedToPolicyFallback = true;
                        sameTechnicalErrors = 0;
                        lastError.clear();
                        request.conversationUrl.clear();
                        promptPostedInChat = false;
                        attempt = -1; // Start immediately at Try 1 on the takeover backend with the clean prompt & image!
                        continue;
                    }
                }
            }
            else if (!result.rejected)
            {
                consecutivePolicyRejections = 0;
            }
            // A technical failure repeating identically is deterministic
            // (broken selector, missing dependency...) — retrying or asking
            // the CLI for a new prompt cannot fix it: stop and report.
            // Rejections are prompt-dependent and keep retrying.
            if (!result.rejected
                && withoutDebugLogSuffix(result.errorMessage) == withoutDebugLogSuffix(lastError))
            {
                if (++sameTechnicalErrors >= 2)
                {
                    _finish({}, tr("Stopped: the same technical error repeats "
                        "— it will not fix itself. %1").arg(result.errorMessage));
                    co_return;
                }
            }
            else if (!result.rejected)
            {
                sameTechnicalErrors = 0;
            }
            lastError = result.errorMessage;
            emit progress((result.rejected
                ? tr("Rejected by %1: %2") : tr("Failed: %2 (%1)"))
                .arg(generator->getName(), result.errorMessage));
        }
        if (m_cancelled)
        {
            _finish({}, tr("Cancelled."));
            co_return;
        }

        // --- Whole round failed: the CLI decides prompt vs source image. ---
        if (videoPath.isEmpty())
        {
            emit progress(tr("%1 tries failed — asking %2 how to unblock...")
                .arg(maxTries).arg(request.decisionCli->getName()));

            QString decisionPrompt = tr(
                "The video generator (%1) rejected or failed our prompt %2 times "
                "in a row (last error: %3).\n"
                "Video brief: %4\n"
                "%6"
                "Current prompt:\n%5\n\n"
                "First, if the error indicates that the account reached a daily limit, "
                "rate limit, or video creation quota (e.g. daily limit reached, come back tomorrow, etc.), "
                "reply with:\n"
                "{\"action\": \"quota\", \"reason\": \"<explanation>\"}\n\n"
                "Otherwise, decide how to unblock generation. Reply with STRICT JSON only:\n"
                "{\"action\": \"prompt\", \"prompt\": \"<a rewritten prompt that "
                "keeps the intent, avoids the rejection and known pitfalls, and contains only the video scene description>\"}")
                .arg(generator->getName()).arg(maxTries)
                .arg(lastError, request.contextSummary, currentPrompt, pitfallsPrefix);
            const bool imagePossible = request.imageCli
                && !currentImage.isEmpty() && QFileInfo::exists(currentImage);
            if (imagePossible)
            {
                decisionPrompt += tr("\nor {\"action\": \"image\"} to regenerate the "
                    "source image instead (the prompt is kept).");
            }

            const QString outputDirLocal = request.outputDir;
            CliRunResult decision;
            decision = co_await request.decisionCli->runPrompt(decisionPrompt,
                                                               outputDirLocal);
            if (m_cancelled)
            {
                _finish({}, tr("Cancelled."));
                co_return;
            }

            const QJsonObject reply = parseJsonReply(decision.output);
            if (reply.value(QStringLiteral("action")).toString() == QLatin1String("quota"))
            {
                m_quotaExceeded = true;
                const QString reason = reply.value(QStringLiteral("reason")).toString();
                _finish({}, tr("Video quota reached (%1): %2")
                    .arg(generator->getName(), reason.isEmpty() ? lastError : reason));
                co_return;
            }
            if (imagePossible
                && reply.value(QStringLiteral("action")).toString()
                    == QLatin1String("image"))
            {
                emit progress(tr("Regenerating the source image with %1...")
                    .arg(request.imageCli->getName()));
                const QString instruction = tr(
                    "Generate a NEW image that is close to it but clearly "
                    "different: same subject, theme, mood and overall style, but "
                    "a different scene, angle or composition, with no social "
                    "network icons, watermarks or text.");
                // Named local, assigned (not copy-initialized) from the
                // co_await expression: GCC 13 ICEs on temporaries owned by a
                // co_await call.
                QString newImage;
                newImage = co_await _regenerateImage(currentImage, outputDirLocal,
                    request.videoFormatLabel, instruction, request.imageCli,
                    request.policyFallbackImageCli, request.policyFallbackAfterRejections);
                if (!newImage.isEmpty())
                {
                    currentImage = newImage;
                    didImageFix = true;
                }
                else
                {
                    emit progress(tr("Image regeneration produced no file — "
                                     "keeping the current image."));
                }
            }
            else
            {
                const QString newPrompt = PromptLessons::stripPromptSection(
                    reply.value(QStringLiteral("prompt")).toString().trimmed());
                if (!newPrompt.isEmpty())
                {
                    // No format line folded in here: it is re-ensured on the
                    // final text at every use (see variantPrompt above), so
                    // a rewrite can never drop it either.
                    currentPrompt = ensureImperativeVideoPrefix(newPrompt);
                    emit progress(tr("Prompt rewritten by the CLI."));
                }
                else
                {
                    emit progress(tr("Unusable CLI reply — keeping the prompt "
                                     "(variations will differ anyway)."));
                }
            }
            continue; // next round
        }

        m_nativeMergedVideoPath.clear();
        if (request.multiVideoContinuation)
        {
            emit progress(tr("Preparing the new video segment..."));
            const double duration = generator->continuationDurationSeconds(request.settings);
            const auto clip = co_await VideoClipProcessing::prepareContinuation(
                videoPath, request.previousStepVideoPath, duration);
            if (!clip.error.isEmpty())
            {
                _finish({}, tr("Could not prepare the video segment: %1").arg(clip.error));
                co_return;
            }
            videoPath = clip.path;
            m_nativeMergedVideoPath = clip.nativeMergedPath;
        }

        // --- A video exists: extract key frames and judge the clip. ---
        emit progress(tr("Video downloaded — extracting key frames..."));
        const QString framesDir = QDir(request.outputDir).absoluteFilePath(
            QStringLiteral("frames_check"));
        QString frameError;
        QStringList frames;
        const int frameCount = qBound(5, request.settings.value(QStringLiteral("validationFramesCount"),
                                         request.settings.value(QStringLiteral("extractedFramesCount"), 5)).toInt(), 10);
        frames = co_await _extractKeyFrames(videoPath, framesDir, &frameError, frameCount);
        if (m_cancelled)
        {
            _finish({}, tr("Cancelled."));
            co_return;
        }
        if (frames.isEmpty())
        {
            // No frames means no check is possible: hand the video over
            // rather than throwing away a completed generation.
            emit progress(tr("Frame extraction failed (%1) — skipping the "
                             "content check.").arg(frameError));
            _finish(videoPath, {});
            co_return;
        }

        emit progress(tr("Checking the clip against the brief with %1...")
            .arg(request.decisionCli->getName()));
        QStringList frameRefs;
        for (const QString &frame : frames)
        {
            frameRefs << QStringLiteral("frames_check/") + frame;
        }
        const bool imageFixPossible = request.imageCli
            && !currentImage.isEmpty() && QFileInfo::exists(currentImage);
        const bool expectsMultiAngleCuts =
            currentPrompt.contains(QLatin1String("camera view"), Qt::CaseInsensitive)
            || currentPrompt.contains(QLatin1String("alternating"), Qt::CaseInsensitive);
        VideoClipProcessing::MotionGrade motionGrade;
        motionGrade = co_await VideoClipProcessing::gradeClipMotion(videoPath, expectsMultiAngleCuts);
        QString motionTelemetryNote;
        if (motionGrade.error.isEmpty() && motionGrade.durationSec >= 2.8)
        {
            motionTelemetryNote = tr("\nObjective ffmpeg motion telemetry: duration=%1s, openingFreeze=%2s, cameraAngleCuts=%3.")
                .arg(QString::number(motionGrade.durationSec, 'f', 1))
                .arg(QString::number(motionGrade.openingFreezeSec, 'f', 2))
                .arg(motionGrade.sceneCutCount);
            if (motionGrade.openingFreezeSec >= 1.2)
            {
                motionTelemetryNote += tr(" WARNING: Video starts frozen on a static image for %1s before motion begins!")
                    .arg(QString::number(motionGrade.openingFreezeSec, 'f', 1));
            }
        }
        // Inform the Vision QA critic whether the video backend received a composed
        // starting frame (and whether the backend strictly pixel-locks Frame 0, like
        // Google Flow Frames/Début, vs using it as visual guidance like Gemini) or a
        // raw product ingredient, and always pass the actual source image path so the
        // critic can visually verify subject count, outfit, product, and room match.
        QString effectiveInputMode = request.settings.value(
            QStringLiteral("imageInputMode"), QStringLiteral("auto")).toString().trimmed().toLower();
        if (effectiveInputMode.isEmpty() || effectiveInputMode == QLatin1String("auto"))
        {
            if (request.imageInputMode != AbstractVideoGenerator::ImageInputMode::Auto)
            {
                effectiveInputMode = AbstractVideoGenerator::imageInputModeToString(request.imageInputMode);
            }
            else if (!currentImage.isEmpty())
            {
                const QString baseLower = QFileInfo{currentImage}.fileName().toLower();
                effectiveInputMode = (baseLower.contains(QLatin1String("generation_source"))
                                      || baseLower.contains(QLatin1String("start_frame"))
                                      || baseLower.contains(QLatin1String("last_frame")))
                    ? QStringLiteral("frames")
                    : QStringLiteral("ingredients");
            }
        }
        const bool hasSourceImage = !currentImage.isEmpty() && QFileInfo::exists(currentImage);
        const QString sourceImageRef = hasSourceImage
            ? fileReference(currentImage, request.outputDir)
            : QString{};
        const bool isComposedStartFrame =
            (effectiveInputMode == QLatin1String("frames")
             || effectiveInputMode == QLatin1String("start_end_frames")
             || effectiveInputMode == QLatin1String("composed_start_frame"));
        const bool strictFirstFrameLocked =
            isComposedStartFrame && generator->capabilities().supportsStrictFirstFrameLock;

        QString inputModeGuidance;
        if (isComposedStartFrame)
        {
            if (strictFirstFrameLocked)
            {
                inputModeGuidance = tr(
                    "\nVideo backend input mode: PIXEL-LOCKED FIRST FRAME (%1). "
                    "%2"
                    "The input image IS literally Frame 0 of the video, NOT loose inspiration. "
                    "Verify that frame_01 and all subsequent frames preserve the exact subject count, "
                    "person, outfit, footwear, and environment shown in the source image without "
                    "freezing (openingFreeze >= 1.2s) or abruptly jump-cutting/morphing away. "
                    "If the clip starts frozen, jump-cuts, or the prompt contradicts the source image, "
                    "set cause=\"prompt\" and rewrite \"improvedPrompt\" to begin immediate physical motion "
                    "on frame 1 from ONLY the exact subject(s), pose, outfit, and framing already shown in the source image "
                    "(remove any opening-cut, scene-setup, or contradictory subject/wardrobe phrasing). "
                    "Only set cause=\"image\" if the defect is visibly baked into the source image itself.")
                    .arg(generator->getName(),
                         hasSourceImage
                             ? tr("Source starting frame file: '%1' (open and inspect it side-by-side with the extracted frames). ").arg(sourceImageRef)
                             : QString{});
            }
            else
            {
                inputModeGuidance = tr(
                    "\nVideo backend input mode: VISUAL STARTING-FRAME REFERENCE (%1 does NOT strictly pixel-lock Frame 0, "
                    "so it can ignore the starting image if the prompt contradicts it or drifts). "
                    "%2"
                    "Compare the source starting frame directly against frame_01 and all subsequent frames: "
                    "the video MUST preserve the EXACT SAME subject count (e.g., 1 woman stays 1 woman — NEVER spawning a 2nd person), "
                    "same person, same outfit/garments, same footwear, and same room/setting! "
                    "If frame_01 changed the number of people, replaced the model, or swapped the outfit/setting from the source image, "
                    "you MUST reply ok=false! "
                    "Check whether the prompt text itself contradicted the source image (e.g. asking for 'both women' or a dress when "
                    "the source image shows one woman in trousers): if so, set cause=\"prompt\" and rewrite \"improvedPrompt\" to animate "
                    "ONLY the exact subject(s), outfit, and environment actually visible in the source image. "
                    "If the prompt already matches the source image accurately and the backend simply ignored it, set cause=\"randomness\".")
                    .arg(generator->getName(),
                         hasSourceImage
                             ? tr("Source starting frame file: '%1' (open and inspect it side-by-side with the extracted frames). ").arg(sourceImageRef)
                             : QString{});
            }
            if (request.strictStartFrameContinuity)
            {
                inputModeGuidance += tr(
                    "\nCRITICAL CONTINUITY REQUIREMENT: Earlier still beats showing this exact woman, outfit progression, "
                    "and room will be stitched IMMEDIATELY before frame_01. Any jump in subject count, person identity, "
                    "outfit, or room between the source starting frame and frame_01 ruins the stitched video and MUST be rejected (ok=false).");
            }
            if (expectsMultiAngleCuts)
            {
                inputModeGuidance += tr(
                    "\nMULTI-CAMERA-VIEW CUTS ARE INTENTIONAL: This prompt explicitly requests multiple rapid camera "
                    "views/angles of the EXACT SAME subject(s), outfit, setting, and catalog footwear. Do NOT reject "
                    "the clip for intentional camera-angle cuts between views — instead verify that frame_01 opens "
                    "cleanly from the starting scene and that every camera angle keeps the exact same person(s), "
                    "outfit, footwear, and environment without morphing or freezing.");
            }
        }
        else if (effectiveInputMode == QLatin1String("ingredients")
                 || effectiveInputMode == QLatin1String("subject_reference"))
        {
            inputModeGuidance = tr(
                "\nVideo backend input mode: SUBJECT INGREDIENT (product reference, NOT Frame 0). "
                "%1"
                "Do NOT set cause=\"image\" just because the source product photo has a plain/studio backdrop — "
                "use cause=\"prompt\" to refine the generated scene, model, outfit, lighting, or motion.")
                .arg(hasSourceImage
                         ? tr("Reference product image file: '%1' (inspect it to verify exact product design fidelity). ").arg(sourceImageRef)
                         : QString{});
        }

        QString checkPrompt = tr(
            "The files %1 in the current working directory are key frames "
            "extracted from a generated video.%4%5\n"
            "Video brief: %2\n"
            "Prompt used:\n%3\n\n"
            "Look at the frames and judge: is the clip on topic for the brief, "
            "and technically sound (no failed render, no blank or garbled "
            "frames, no unwanted text or watermarks, and any specific "
            "product mentioned in the brief kept its real design)?\n"
            "CRITICAL PROP, ACCESSORY & ANATOMY CONTINUITY CHECK across ALL frames:\n"
            "- Carefully inspect both hands, arms, legs, footwear, and any carried handbag/bag/accessory in EVERY frame.\n"
            "- You MUST reply ok=false (cause=\"randomness\" if the source image was clean, or cause=\"image\" if already broken in the source image) if:\n"
            "  * A handbag/clutch/prop duplicates into BOTH hands (double bag / second ghost bag appearing in the opposite hand),\n"
            "  * A handbag/accessory teleports or switches from one hand to the other mid-clip, or disappears/spawns out of thin air,\n"
            "  * Shoes change color/design mid-clip, or hands/feet/legs deform or duplicate.\n"
            "Reply with STRICT JSON only:\n"
            "{\"ok\": true|false, \"reason\": \"...\", \"cause\": "
            "\"image\"|\"prompt\"|\"randomness\", \"imageFix\": \"...\", "
            "\"improvedPrompt\": \"...\"}\n"
            "When ok is false, decide WHERE the problem actually lives:\n"
            "- \"image\": the defect is baked into the SOURCE IMAGE itself (a "
            "watermark/logo/brand text visible in it, wrong wardrobe/subject "
            "shown in it...) — no prompt rewrite can fix something the video "
            "backend is only animating from a fixed picture.\n"
            "- \"prompt\": the problem is about the motion/action/camera work "
            "the PROMPT TEXT ITSELF asked for (wrong pacing, wrong framing "
            "described in the prompt...) — a rewrite should target that "
            "specifically.\n"
            "- \"randomness\": the prompt and image are both fine, but THIS "
            "PARTICULAR render drifted for no describable reason (e.g. a "
            "product's design came out subtly different this one take even "
            "though nothing in the prompt or image asked for that) — "
            "retrying the EXACT SAME prompt and image, unchanged, is more "
            "likely to fix this than rewriting anything, since there is "
            "nothing wrong to describe a fix for.\n"
            "- \"imageFix\" (only when cause is \"image\"): a short, "
            "specific instruction describing what to remove or change IN THE "
            "IMAGE (e.g. \"Remove the watermark/logo text visible in the "
            "bottom-right corner.\"), keeping everything else about it "
            "identical.\n"
            "- \"improvedPrompt\" (only when cause is \"prompt\"): an "
            "improved version of the prompt that should avoid the problem. "
            "Omit both \"imageFix\" and \"improvedPrompt\" when cause is "
            "\"randomness\".")
            .arg(frameRefs.join(QStringLiteral(", ")),
                 request.contextSummary, currentPrompt, motionTelemetryNote, inputModeGuidance);
        if (!imageFixPossible)
        {
            checkPrompt += tr("\nNo image regeneration is available this run — "
                "never reply \"image\", use \"prompt\" or \"randomness\" "
                "instead even for an image-rooted issue.");
        }

        const QString outputDirLocal = request.outputDir;
        CliRunResult check;
        check = co_await request.decisionCli->runPrompt(checkPrompt, outputDirLocal);
        if (m_cancelled)
        {
            _finish({}, tr("Cancelled."));
            co_return;
        }
        const QJsonObject verdict = parseJsonReply(check.output);
        if (!verdict.contains(QStringLiteral("ok"))
            || verdict.value(QStringLiteral("ok")).toBool())
        {
            if (!verdict.contains(QStringLiteral("ok")))
            {
                emit progress(tr("Unusable check reply — accepting the video."));
            }
            _finish(videoPath, {});
            co_return;
        }

        // Clip refused: set it aside and start over — the Gemini web session
        // cannot be continued, but the prompt/image can carry over.
        const QString reason = verdict.value(QStringLiteral("reason")).toString();
        emit progress(tr("Clip refused by the check: %1").arg(reason));
        if (!reason.isEmpty() && request.recordLesson)
        {
            // Recorded regardless of whether this refusal is about to hit
            // the acceptance cap below — a real, concrete pitfall was just
            // found either way, and it should inform every future
            // generation (see PromptLessons), not just this run's
            // remaining rounds.
            request.recordLesson(reason);
        }
        ++contentCheckFailures;
        const int effectiveMaxFailures = kMaxContentCheckFailures + (didImageFix ? 1 : 0);
        if (contentCheckFailures >= effectiveMaxFailures)
        {
            // Repeated failures against the same brief is treated as evidence
            // the prompt/image are about as good as they will get, not a
            // signal to keep spending browser-automation rounds chasing
            // perfection that may never converge — accept this clip as
            // final instead of quarantining it and looping again.
            emit progress(tr("Accepting the video despite failing the "
                "content check %1 time(s) — further retries are unlikely "
                "to converge (%2).").arg(contentCheckFailures).arg(reason));
            _finish(videoPath, {});
            co_return;
        }
        m_nativeMergedVideoPath.clear();
        const QString rejectedPath = QDir(request.outputDir).absoluteFilePath(
            QStringLiteral("rejected_round%1.mp4").arg(round));
        QFile::remove(rejectedPath);
        QFile::rename(videoPath, rejectedPath);

        const QString cause = verdict.value(QStringLiteral("cause")).toString();
        if (imageFixPossible && cause == QLatin1String("image"))
        {
            // A prompt rewrite cannot remove something baked into the
            // source image (a watermark, in the case that motivated this) —
            // regenerate the image with the SPECIFIC fix instead of blindly
            // retrying the same flawed picture every round.
            const QString imageFix
                = verdict.value(QStringLiteral("imageFix")).toString().trimmed();
            if (!imageFix.isEmpty())
            {
                emit progress(tr("Image-side issue — regenerating with %1: %2")
                    .arg(request.imageCli->getName(), imageFix));
                const QString instruction = tr(
                    "Fix this specific issue: %1\nOtherwise keep the image "
                    "identical — same subject, pose, outfit, background and "
                    "lighting.").arg(imageFix);
                // Named local, assigned (not copy-initialized) from the
                // co_await expression: GCC 13 ICEs on temporaries owned by a
                // co_await call.
                QString newImage;
                newImage = co_await _regenerateImage(currentImage, request.outputDir,
                    request.videoFormatLabel, instruction, request.imageCli,
                    request.policyFallbackImageCli, request.policyFallbackAfterRejections);
                if (!newImage.isEmpty())
                {
                    currentImage = newImage;
                    didImageFix = true;
                }
                else
                {
                    emit progress(tr("Image regeneration produced no file — "
                                     "keeping the current image."));
                }
                continue;
            }
            emit progress(tr("Check flagged an image-side issue but gave no "
                             "fix instruction — retrying unchanged instead."));
        }
        else if (cause == QLatin1String("randomness"))
        {
            // Neither the prompt nor the image is actually wrong — this
            // particular render just drifted (observed live: a product's
            // design came out subtly different on one take with nothing
            // describable to fix) — rewriting anything here would only
            // drift an already-good prompt further away for no reason.
            // currentPrompt/currentImage intentionally left untouched.
            emit progress(tr("Likely one-off rendering variance, not a "
                "prompt or image problem — retrying the same prompt and "
                "image unchanged."));
        }
        else
        {
            const QString improved = PromptLessons::stripPromptSection(
                verdict.value(QStringLiteral("improvedPrompt")).toString().trimmed());
            if (!improved.isEmpty())
            {
                // Same as the rewrite path above: the format line is added
                // on the final text at every use, never folded in here.
                currentPrompt = ensureImperativeVideoPrefix(improved);
            }
        }
    }
}

QCoro::Task<QString> VideoGenerationWorkflow::_regenerateImage(
    QString currentImage, QString outputDir, QString videoFormatLabel,
    QString instruction, AbstractCli *imageCli,
    AbstractCli *policyFallbackImageCli, int policyFallbackAfter)
{
    const QString targetName = QStringLiteral("generation_source.png");
    const QString newImage = QDir(outputDir).absoluteFilePath(targetName);
    const bool hasFallback = policyFallbackImageCli
        && policyFallbackImageCli != imageCli
        && policyFallbackImageCli->canGenImages();

    QString inputRefPath = currentImage;
    QString backupPath;
    if (hasFallback && QFileInfo::exists(newImage)
        && QFileInfo{currentImage}.canonicalFilePath() == QFileInfo{newImage}.canonicalFilePath())
    {
        backupPath = QDir(outputDir).absoluteFilePath(QStringLiteral("regen_input_source.png"));
        QFile::remove(backupPath);
        if (QFile::copy(newImage, backupPath))
        {
            QFile::remove(newImage);
            inputRefPath = backupPath;
        }
    }
    const QString excludedInputCanon = QFileInfo::exists(inputRefPath)
        ? QFileInfo{inputRefPath}.canonicalFilePath()
        : QString{};

    const QString imagePrompt = tr(
        "You are given the image file '%1' in the current working directory "
        "as inspiration.\n%2\nUse a %3 format. Save the result in the current "
        "working directory as exactly 'generation_source.png'. Reply with "
        "just the file name.")
        .arg(fileReference(inputRefPath, outputDir), instruction,
             videoFormatLabel.isEmpty() ? tr("vertical (9:16)") : videoFormatLabel);

    const int primaryAttempts = hasFallback ? qBound(1, policyFallbackAfter, 10) : 1;
    bool produced = false;
    for (int attempt = 1; attempt <= primaryAttempts && !m_cancelled; ++attempt)
    {
        const QDateTime callStart = QDateTime::currentDateTime();
        // Named local, assigned (not copy-initialized) from the co_await
        // expression: GCC 13 ICEs on temporaries owned by a co_await call.
        CliRunResult imageResult;
        imageResult = co_await imageCli->runPrompt(imagePrompt, outputDir);
        if (!hasFallback)
        {
            produced = QFileInfo::exists(newImage);
            break;
        }
        if (imageResult.processStarted && imageResult.exitCode == 0
            && recoverImageOutputFile(outputDir, targetName, imageCli, callStart,
                                      imageResult.output, excludedInputCanon))
        {
            produced = true;
            break;
        }
    }

    if (!produced && hasFallback && !m_cancelled)
    {
        emit progress(tr("⚠ %1 failed image regeneration %2 time(s) — switching automatically to %3 fallback!")
            .arg(imageCli->getName()).arg(primaryAttempts).arg(policyFallbackImageCli->getName()));
        const QString fbPrompt = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER)
            + QLatin1Char('\n') + imagePrompt;
        const QDateTime fbStart = QDateTime::currentDateTime();
        CliRunResult fbRes;
        fbRes = co_await policyFallbackImageCli->runPrompt(fbPrompt, outputDir);
        if (fbRes.processStarted && fbRes.exitCode == 0
            && recoverImageOutputFile(outputDir, targetName, policyFallbackImageCli, fbStart,
                                      fbRes.output, excludedInputCanon))
        {
            produced = true;
            emit progress(tr("Image regeneration succeeded via %1 fallback.")
                .arg(policyFallbackImageCli->getName()));
        }
    }

    if (!backupPath.isEmpty())
    {
        if (!produced && !QFileInfo::exists(newImage) && QFileInfo::exists(backupPath))
        {
            QFile::rename(backupPath, newImage);
        }
        else
        {
            QFile::remove(backupPath);
        }
    }
    co_return produced && QFileInfo::exists(newImage) ? newImage : QString{};
}

QCoro::Task<QStringList> VideoGenerationWorkflow::_extractKeyFrames(
    QString videoPath, QString framesDir, QString *errorMessage, int frameCount)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
    {
        *errorMessage = tr("ffmpeg was not found on PATH.");
        co_return QStringList{};
    }

    QDir dir{framesDir};
    dir.mkpath(QStringLiteral("."));
    for (const QString &old : dir.entryList({QStringLiteral("frame_*.jpg")}, QDir::Files))
    {
        dir.remove(old);
    }

    double duration = 0.0;
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (!ffprobe.isEmpty())
    {
        QProcess probeProcess;
        probeProcess.start(ffprobe, {
            QStringLiteral("-v"), QStringLiteral("error"),
            QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
            QStringLiteral("-of"), QStringLiteral("default=noprint_wrappers=1:nokey=1"),
            videoPath
        });
        if (probeProcess.waitForFinished(5000))
        {
            duration = QString::fromUtf8(probeProcess.readAllStandardOutput()).trimmed().toDouble();
        }
    }

    QString selectFilter;
    if (duration > 1.0)
    {
        const double interval = duration / (frameCount + 1);
        selectFilter = QStringLiteral("select=isnan(prev_selected_t)+gte(t-prev_selected_t\\,%1)")
            .arg(QString::number(interval, 'f', 2));
    }
    else
    {
        selectFilter = QStringLiteral("select=isnan(prev_selected_t)+gte(t-prev_selected_t\\,0.5)");
    }

    const QStringList args{
        QStringLiteral("-y"), QStringLiteral("-i"), videoPath,
        QStringLiteral("-vf"), selectFilter,
        QStringLiteral("-frames:v"), QString::number(frameCount),
        QStringLiteral("-vsync"), QStringLiteral("vfr"),
        dir.absoluteFilePath(QStringLiteral("frame_%02d.jpg")),
    };
    QProcess process;
    process.start(ffmpeg, args);
    if (!process.waitForStarted(5000))
    {
        *errorMessage = tr("Could not start ffmpeg (%1).").arg(process.errorString());
        co_return QStringList{};
    }
    // A QCoroProcess finished-signal awaiter resumes inside QProcess's own
    // signal emission. This local QProcess can then be destroyed before the
    // callback unwinds, which crashed just after all five frames were saved.
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning && timer.elapsed() < 120'000)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(100));
    }
    if (process.state() != QProcess::NotRunning)
    {
        *errorMessage = tr("ffmpeg timed out.");
        process.kill();
        process.waitForFinished(2000);
        co_return QStringList{};
    }

    const QStringList frames
        = dir.entryList({QStringLiteral("frame_*.jpg")}, QDir::Files, QDir::Name);
    if (frames.isEmpty())
    {
        *errorMessage = QString::fromUtf8(
            process.readAllStandardError().right(300));
    }
    co_return frames;
}
