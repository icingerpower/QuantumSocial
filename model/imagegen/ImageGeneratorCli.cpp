// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "ImageGeneratorCli.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include "AbstractCli.h"

namespace {

// Observed live (agy_test scratch reproduction): Antigravity's "replied with
// the filename but never wrote it" failure is plain flakiness, not a
// deterministic reaction to the prompt or to prior files in the working
// directory — an immediate retry with the IDENTICAL prompt succeeded right
// away. So attempts 1-2 are the same prompt; only once that plain retry has
// also failed does attempt 3 escalate to a stronger, more explicit
// imperative (mirrors VideoGenerationWorkflow's perturb-then-ask-CLI
// escalation, scaled down: no decision-CLI round-trip needed here, editing
// the instruction directly is enough to unstick it). Raised from 3 to 5:
// live logs showed a regeneration exhausting all 3 write-retries to pure
// flakiness (every attempt "replied with the filename but never wrote it"),
// losing the whole image — more headroom before giving up costs one extra
// CLI call in the common case but avoids that failure mode.
constexpr int kMaxAttemptsPerImage = 5;
// A second, independent budget for CONTENT problems (file written fine, but
// the picture itself misses the brief — product barely visible, subject
// facing the wrong way...). Kept small: this is a real extra CLI round-trip
// per retry (view the image, judge it, regenerate), unlike the write-retry
// loop above which is nearly free to repeat.
constexpr int kMaxContentCheckRounds = 2;

QString escalatedSuffix(const QString &fileName)
{
    return QStringLiteral(
        "\nThis is a RETRY: your previous reply named %1 but the file was never "
        "actually created. You MUST call your image generation tool THIS TURN — "
        "do not reply with only text or a file name. Generate the image now.")
        .arg(fileName);
}

// CLIs are asked for strict JSON but may wrap it anyway: parse between the
// first '{' and the last '}' (same technique as VideoGenerationWorkflow's
// clip check).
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

bool isFallbackQuotaOrAuthText(const AbstractCli *cli, const QString &text)
{
    if (cli)
    {
        const CliErrorKind kind = cli->classifyError(text);
        if (kind == CliErrorKind::QuotaExceeded || kind == CliErrorKind::AuthRequired)
        {
            return true;
        }
    }
    static const char *const kNeedles[] = {
        "weekly limit", "usage limit", "plan limit", "rate limit",
        "rate limited", "quota", "limit reached", "limit exceeded",
        "too many requests", "RESOURCE_EXHAUSTED", "429"
    };
    for (const char *needle : kNeedles)
    {
        if (text.contains(QLatin1String(needle), Qt::CaseInsensitive))
        {
            return true;
        }
    }
    return false;
}

bool recoverGeneratedImage(const QString &imagePath,
                           const QString &fileName,
                           const AbstractCli *cli,
                           const QDateTime &callStart,
                           const QString &cliStdout,
                           const QSet<QString> &excludedCanonPaths,
                           QString *outRecoveredFrom)
{
    if (QFileInfo::exists(imagePath) && QFileInfo{imagePath}.size() > 0)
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
            if (excludedCanonPaths.contains(fi.canonicalFilePath()))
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
            QFile::remove(imagePath);
            if (QFile::copy(newestMentioned.absoluteFilePath(), imagePath))
            {
                if (outRecoveredFrom)
                {
                    *outRecoveredFrom = newestMentioned.absolutePath();
                }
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
            if (!fallbackInfo.exists() || fallbackInfo.lastModified() < callStart)
            {
                continue;
            }
            QFile::remove(imagePath);
            if (QFile::rename(fallbackPath, imagePath)
                || (QFile::copy(fallbackPath, imagePath) && QFile::remove(fallbackPath)))
            {
                if (outRecoveredFrom)
                {
                    *outRecoveredFrom = fallbackDir;
                }
                return true;
            }
        }
    }
    return false;
}

} // namespace

QString ImageGeneratorCli::getId() const
{
    return QStringLiteral("cli");
}

QString ImageGeneratorCli::getName() const
{
    return QStringLiteral("AI CLI");
}

QCoro::Task<AbstractImageGenerator::Result> ImageGeneratorCli::generate(
    const QString &prompt, const QStringList &referenceImagePaths, int imageCount,
    const QString &outputDir, const QVariantMap &settings, AbstractCli *cli,
    const std::function<void(const QString &)> &logProgress,
    const std::function<void(const QString &)> &recordLesson) const
{
    const QString formatLabel = settings.value(QStringLiteral("formatLabel")).toString();
    const QString knownPitfalls = settings.value(QStringLiteral("knownPitfalls")).toString();
    const QStringList slidePrompts = settings.value(QStringLiteral("slidePrompts")).toStringList();
    const QVariantList perSlideRefVarList = settings.value(QStringLiteral("perSlideReferenceImagePaths")).toList();
    const bool chainFromFirstSlide = settings.value(QStringLiteral("chainFromFirstSlide"), false).toBool();
    const bool enforceSlideDiversity = settings.value(
        QStringLiteral("enforceSlideDiversity"),
        imageCount > 1 && !chainFromFirstSlide).toBool();
    AbstractCli *policyFallbackCli
        = settings.value(QStringLiteral("policyFallbackCli")).value<AbstractCli *>();
    if (!policyFallbackCli)
    {
        const QString fbName = settings.value(QStringLiteral("policyFallbackCliName")).toString().trimmed();
        if (!fbName.isEmpty())
        {
            policyFallbackCli = AbstractCli::findByName(fbName);
        }
    }
    if (policyFallbackCli && (policyFallbackCli == cli || !policyFallbackCli->canGenImages()))
    {
        policyFallbackCli = nullptr;
    }
    const int policyFallbackAfter = qBound(1, settings.value(QStringLiteral("policyFallbackAfter"), 3).toInt(), 10);
    bool policyFallbackExhausted = false;
    Result result;
    if (!cli)
    {
        result.errorMessage = QObject::tr("No CLI selected for image generation.");
        co_return result;
    }
    const auto log = [&logProgress](const QString &message) {
        if (logProgress)
        {
            logProgress(message);
        }
    };
    const auto recordPitfall = [&recordLesson](const QString &lesson) {
        if (recordLesson)
        {
            recordLesson(lesson);
        }
    };

    const QDir dir{outputDir};

    // One CLI call PER IMAGE, even for a slideshow — NOT one call asked to
    // write N files. Antigravity's image tool is scoped to a single file
    // per call ("save it to THE file path... then stop"): a one-shot
    // request for 5 files just made it narrate the filenames as text
    // instead of generating anything (observed live). One call per image
    // matches every CLI's real single-image contract; the cost is
    // imageCount separate invocations instead of one.
    QStringList generatedSlideFileNames;
    for (int i = 1; i <= imageCount; ++i)
    {
        const QString fileName = imageCount == 1
            ? QStringLiteral("image.png")
            : QStringLiteral("image_%1.png").arg(i, 2, 10, QLatin1Char('0'));

        const QString slidePrompt = (i - 1 < slidePrompts.size() && !slidePrompts.at(i - 1).trimmed().isEmpty())
            ? slidePrompts.at(i - 1).trimmed()
            : prompt.trimmed();

        QStringList slideRefPaths = referenceImagePaths;
        if (i - 1 < perSlideRefVarList.size())
        {
            const QStringList customRefs = perSlideRefVarList.at(i - 1).toStringList();
            if (!customRefs.isEmpty())
            {
                slideRefPaths = customRefs;
            }
        }

        const bool hasChainedAnchor = chainFromFirstSlide && i > 1
            && !generatedSlideFileNames.isEmpty()
            && QFileInfo::exists(dir.absoluteFilePath(generatedSlideFileNames.first()));

        // See AbstractCli.h / CliAntigravity.cpp: without this exact
        // marker, Antigravity's preparePrompt() concludes "plain text
        // only, do NOT use tools" for the call. Harmless no-op for CLIs
        // that don't look for it (Claude, Codex).
        QString basePrompt = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER)
            + QStringLiteral("\n") + slidePrompt;
        QStringList referenceFileNames;
        if (!slideRefPaths.isEmpty())
        {
            for (const QString &path : slideRefPaths)
            {
                const QString fn = QFileInfo{path}.fileName();
                if (!fn.isEmpty() && !referenceFileNames.contains(fn))
                {
                    referenceFileNames << fn;
                }
            }
            basePrompt += QStringLiteral(
                "\nReference product image(s) for THIS slide in the current working directory: "
                "%1.\nProduct fidelity — non-negotiable: the reference photo(s) "
                "show the REAL product exactly as it must appear on THIS slide. Reproduce its "
                "exact design — same silhouette (e.g. closed pump vs open sandal "
                "vs platform vs boot), same heel shape and height, same straps/closures, "
                "same material and color, same hardware/decorative details. Do "
                "NOT substitute a different-but-similar item.")
                .arg(referenceFileNames.join(QStringLiteral(", ")));
        }
        if (hasChainedAnchor)
        {
            basePrompt += QStringLiteral(
                "\nLOCKED ANCHOR SLIDE (NON-NEGOTIABLE): '%1' is Slide 1 in the current working directory. "
                "Keep the EXACT SAME woman (face, hair, body), exact same outfit, exact same pose, exact same "
                "camera framing, lighting, and exact same background from '%1' — change ONLY the footwear on "
                "her feet to the NEW product shown in %2 so swiping from Slide 1 to Slide %3 creates an instant "
                "shoe-swap comparison.")
                .arg(generatedSlideFileNames.first(),
                     referenceFileNames.isEmpty() ? QStringLiteral("the target product photo")
                                                  : referenceFileNames.join(QStringLiteral(", ")))
                .arg(i);
        }
        else if (imageCount > 1)
        {
            if (slidePrompts.size() >= imageCount)
            {
                basePrompt += QStringLiteral(
                    "\nThis is slide %1 of %2 in a high-contrast TikTok/editorial photo carousel — follow THIS "
                    "slide's specific outfit, product, scene, and framing strictly.")
                    .arg(i).arg(imageCount);
            }
            else
            {
                basePrompt += QStringLiteral(
                    "\nThis is image %1 of %2 in a coherent slideshow series — keep "
                    "the overall aesthetic consistent while making this slide clearly distinct "
                    "in framing, pose, and outfit/angle from all other slides.")
                    .arg(i).arg(imageCount);
            }
            if (enforceSlideDiversity && !generatedSlideFileNames.isEmpty())
            {
                basePrompt += QStringLiteral(
                    "\nVISUAL DIVERSITY (NON-NEGOTIABLE): Earlier slide(s) already exist in the current working "
                    "directory (%1). Inspect them and make %2 IMMEDIATELY, VISIBLY DIFFERENT (distinct outfit, "
                    "distinct framing/pose, or distinct setting/product) — NEVER output a near-duplicate or "
                    "minor angle shift of an earlier slide.")
                    .arg(generatedSlideFileNames.join(QStringLiteral(", ")), fileName);
            }
        }
        if (!formatLabel.isEmpty())
        {
            // The image CLI has no separate aspect-ratio control the way a
            // video backend can — this text instruction is the only lever,
            // so it must be explicit and unmissable rather than trusting
            // the suggested prompt text to have mentioned it.
            basePrompt += QStringLiteral(
                "\nOutput aspect ratio: exactly %1. Fill the entire canvas in "
                "that ratio — no letterboxing, pillarboxing, or blank bars.")
                .arg(formatLabel);
        }
        if (!knownPitfalls.isEmpty())
        {
            basePrompt += QStringLiteral("\n%1").arg(knownPitfalls);
        }
        basePrompt += QStringLiteral(
            "\nUsing your file tools, save the result in the current working "
            "directory as exactly: %1. Do not modify any other file. Reply with "
            "just the output file name.").arg(fileName);

        const QString imagePath = dir.absoluteFilePath(fileName);
        // A content-round regeneration can itself technically fail to
        // produce a file (observed live: the write-retry budget can run out
        // entirely on a regeneration attempt) — without this backup, that
        // used to hard-fail the WHOLE image, discarding a perfectly real
        // file from the previous round that only had a composition issue.
        // An imperfect-but-real image beats none at all, same principle as
        // the "kept despite failing the content check" fallback below.
        const QString backupPath = imagePath + QStringLiteral(".prevround");
        QString currentPrompt = basePrompt;
        bool accepted = false;
        QString lastContentIssue;

        for (int contentRound = 1;
             contentRound <= kMaxContentCheckRounds && !accepted; ++contentRound)
        {
            if (contentRound > 1)
            {
                // Otherwise the write-verification below would find the
                // PREVIOUS (rejected) round's file still sitting at
                // imagePath and wrongly conclude the regeneration succeeded
                // without the CLI having done anything.
                QFile::remove(backupPath);
                QFile::rename(imagePath, backupPath);
            }
            QString lastErrorMessage;
            bool produced = false;
            QSet<QString> excludedCanonPaths;
            for (const QString &rp : slideRefPaths)
            {
                const QFileInfo rfi{rp};
                if (rfi.exists())
                {
                    excludedCanonPaths.insert(rfi.canonicalFilePath());
                }
            }
            for (const QString &prevSlide : generatedSlideFileNames)
            {
                const QFileInfo pfi{dir.absoluteFilePath(prevSlide)};
                if (pfi.exists())
                {
                    excludedCanonPaths.insert(pfi.canonicalFilePath());
                }
            }
            const bool canUseFallback = (policyFallbackCli != nullptr && !policyFallbackExhausted);
            const int maxAttempts = canUseFallback
                ? qMax(kMaxAttemptsPerImage, policyFallbackAfter + 1)
                : kMaxAttemptsPerImage;
            int primaryFailures = 0;
            bool triedFallbackThisRound = false;
            for (int attempt = 1; attempt <= maxAttempts && !produced; ++attempt)
            {
                // Attempts 1-2 use the identical prompt (a plain retry alone
                // fixed this live, every time it was tried) — only the last
                // attempt escalates to a stronger, more explicit instruction.
                const QString attemptPrompt = attempt < maxAttempts
                    ? currentPrompt : currentPrompt + escalatedSuffix(fileName);

                if (attempt > 1)
                {
                    log(QObject::tr("%1 — image %2/%3: retrying (attempt %4/%5)%6...")
                        .arg(cli->getName()).arg(i).arg(imageCount)
                        .arg(attempt).arg(maxAttempts)
                        .arg(attempt == maxAttempts
                            ? QObject::tr(" with a stronger instruction") : QString()));
                }

                // Named local, assigned (not copy-initialized) from the
                // co_await expression: GCC 13 ICEs on temporaries owned by a
                // co_await call.
                const QDateTime callStart = QDateTime::currentDateTime();
                CliRunResult cliResult;
                cliResult = co_await cli->runPrompt(attemptPrompt, outputDir);

                QString recoveredFrom;
                produced = cliResult.processStarted && cliResult.exitCode == 0
                    && recoverGeneratedImage(imagePath, fileName, cli, callStart,
                                             cliResult.output, excludedCanonPaths, &recoveredFrom);
                if (produced)
                {
                    if (!recoveredFrom.isEmpty())
                    {
                        log(QObject::tr("%1 — image %2/%3: the file landed in %4 "
                            "instead of the requested folder — recovered it from "
                            "there.").arg(cli->getName()).arg(i).arg(imageCount)
                            .arg(recoveredFrom));
                    }
                    else if (attempt > 1)
                    {
                        log(QObject::tr("%1 — image %2/%3: succeeded on retry.")
                            .arg(cli->getName()).arg(i).arg(imageCount));
                    }
                    break;
                }

                // A specific, previously-seen failure mode: the CLI's reply
                // text names exactly the file it was asked for but never
                // actually created it — usually its own preamble or a policy
                // refusal suppressed tool/file-write use for this call.
                const bool describedButNotWritten = cliResult.processStarted
                    && cliResult.exitCode == 0 && cliResult.output.contains(fileName);
                lastErrorMessage = describedButNotWritten
                    ? QObject::tr("%1 replied with the expected file name (%2) but "
                        "never actually wrote it (image %3/%4) — it may have been "
                        "steered into a text-only reply for this prompt (no tool/"
                        "file-write use). Full CLI output: %5")
                        .arg(cli->getName(), fileName).arg(i).arg(imageCount)
                        .arg(cliResult.output.left(500))
                    : QObject::tr("%1 failed on image %2/%3: %4")
                        .arg(cli->getName()).arg(i).arg(imageCount)
                        .arg(cliResult.errorOutput.isEmpty()
                            ? cliResult.output.left(500) : cliResult.errorOutput.left(500));
                log(lastErrorMessage);

                ++primaryFailures;
                if (canUseFallback && !policyFallbackExhausted && !triedFallbackThisRound
                    && primaryFailures >= policyFallbackAfter)
                {
                    triedFallbackThisRound = true;
                    log(QObject::tr("⚠ %1 failed image %2/%3 %4 time(s) — switching automatically to %5 fallback!")
                        .arg(cli->getName()).arg(i).arg(imageCount)
                        .arg(primaryFailures).arg(policyFallbackCli->getName()));
                    const QDateTime fbStart = QDateTime::currentDateTime();
                    CliRunResult fbResult;
                    fbResult = co_await policyFallbackCli->runPrompt(currentPrompt, outputDir);
                    QString fbRecoveredFrom;
                    if (fbResult.processStarted && fbResult.exitCode == 0
                        && recoverGeneratedImage(imagePath, fileName, policyFallbackCli, fbStart,
                                                 fbResult.output, excludedCanonPaths, &fbRecoveredFrom))
                    {
                        produced = true;
                        log(QObject::tr("%1 — image %2/%3: succeeded via %4 fallback!")
                            .arg(cli->getName()).arg(i).arg(imageCount)
                            .arg(policyFallbackCli->getName()));
                        break;
                    }
                    const QString fbCombined = (fbResult.errorOutput + QLatin1Char('\n') + fbResult.output).trimmed();
                    if (isFallbackQuotaOrAuthText(policyFallbackCli, fbCombined))
                    {
                        policyFallbackExhausted = true;
                        log(QObject::tr("⚠ %1 fallback quota/limit reached — returning to %2.")
                            .arg(policyFallbackCli->getName(), cli->getName()));
                    }
                    else
                    {
                        log(QObject::tr("%1 fallback failed on image %2/%3: %4")
                            .arg(policyFallbackCli->getName()).arg(i).arg(imageCount)
                            .arg(fbCombined.left(400)));
                    }
                }
            }

            if (!produced)
            {
                if (QFileInfo::exists(backupPath))
                {
                    QFile::rename(backupPath, imagePath);
                    log(QObject::tr("%1 — image %2/%3: regeneration failed "
                        "technically after %4 attempts — keeping the previous "
                        "round's image despite its content issue (%5).")
                        .arg(cli->getName()).arg(i).arg(imageCount)
                        .arg(maxAttempts).arg(lastContentIssue.left(300)));
                    accepted = true;
                    break;
                }
                result.errorMessage = QObject::tr("%1 (gave up after %2 attempts)")
                    .arg(lastErrorMessage).arg(maxAttempts);
                co_return result;
            }
            // A fresh file exists now — the previous round's backup (if any)
            // is no longer needed as a fallback.
            QFile::remove(backupPath);

            // The file exists — but does it actually satisfy the brief?
            // Writing successfully says nothing about whether the subject
            // matter it was asked for (e.g. a specific product) is actually
            // visible, or whether the pose/orientation makes sense. Ask the
            // same CLI, since it can already view images, to judge before
            // accepting.
            log(QObject::tr("%1 — image %2/%3: checking the result against "
                "the brief...").arg(cli->getName()).arg(i).arg(imageCount));
            QString checkPrompt = QObject::tr(
                "The file %1 in the current working directory is an image just "
                "generated for a short-form social-media post.\nBrief: %2\n\n"
                "Look at the image and judge: does it match the brief's SUBJECT "
                "and composition — is any specific product/detail the brief "
                "calls out (e.g. shoes, an accessory) CLEARLY VISIBLE and a real "
                "focal point, not reduced to a tiny or blurry detail in a wide "
                "shot? Is the pose, and the body/head orientation, natural and "
                "coherent (not facing a nonsensical direction, no anatomical "
                "glitches)?")
                .arg(fileName, slidePrompt);
            if (!referenceFileNames.isEmpty())
            {
                // Root-caused live: a text-only brief check ("is a shoe
                // visible") never catches the model substituting a
                // DIFFERENT shoe — e.g. a plain patent pump instead of the
                // reference's studded platform sandal — because nothing was
                // ever compared against the actual reference photo. This is
                // the check that would have caught that.
                checkPrompt += QObject::tr(
                    "\n\nProduct fidelity — check THIS CAREFULLY: compare the "
                    "product in %1 against the reference product photo(s) also "
                    "in the current working directory (%2), which show the REAL "
                    "product exactly as it must appear. It must be the SAME item "
                    "— same silhouette (closed pump vs open sandal vs "
                    "platform vs boot...), same heel shape and height, same straps/"
                    "closures, same material and color, same hardware/"
                    "decorative details. A different-but-similar item is a FAIL "
                    "even if the rest of the composition is fine.")
                    .arg(fileName, referenceFileNames.join(QStringLiteral(", ")));
            }
            if (hasChainedAnchor)
            {
                checkPrompt += QObject::tr(
                    "\n\nMulti-product same-outfit swap check: compare %1 against Slide 1 (%2). "
                    "The woman, outfit, pose, and setting must remain consistent with %2, AND the "
                    "footwear MUST match the NEW product photo(s) (%3) — if %1 still shows the "
                    "old shoes from %2 unchanged, return ok=false with a concrete fix.")
                    .arg(fileName, generatedSlideFileNames.first(),
                         referenceFileNames.join(QStringLiteral(", ")));
            }
            else if (enforceSlideDiversity && !generatedSlideFileNames.isEmpty())
            {
                checkPrompt += QObject::tr(
                    "\n\nAnti-duplicate slide diversity check: compare %1 against earlier slide(s) "
                    "already in the current working directory (%2). If %1 looks nearly identical or "
                    "like a tiny camera/angle shift of an earlier slide (same pose, same outfit, same "
                    "crop), return ok=false with a specific fix to change the outfit, pose, or scene.")
                    .arg(fileName, generatedSlideFileNames.join(QStringLiteral(", ")));
            }
            checkPrompt += QObject::tr(
                "\nReply with STRICT JSON only:\n"
                "{\"ok\": true|false, \"reason\": \"...\", \"fix\": \"...\"}\n"
                "\"fix\" (only when ok is false): a short, specific instruction "
                "for what to change in a regenerated image.");
            // Named local, assigned (not copy-initialized) from the co_await
            // expression: GCC 13 ICEs on temporaries owned by a co_await call.
            CliRunResult checkResult;
            checkResult = co_await cli->runPrompt(checkPrompt, outputDir);
            const QJsonObject verdict = parseJsonReply(checkResult.output);
            if (!checkResult.processStarted || checkResult.exitCode != 0
                || !verdict.contains(QStringLiteral("ok"))
                || verdict.value(QStringLiteral("ok")).toBool())
            {
                accepted = true;
                break;
            }

            lastContentIssue = verdict.value(QStringLiteral("reason")).toString();
            const QString fix = verdict.value(QStringLiteral("fix")).toString().trimmed();
            // Recorded regardless of whether this round still has budget to
            // retry — a real, concrete pitfall was just found either way,
            // and it should inform every future generation, not just this
            // one's remaining attempts.
            if (!lastContentIssue.isEmpty())
            {
                recordPitfall(lastContentIssue);
            }
            if (contentRound >= kMaxContentCheckRounds || fix.isEmpty())
            {
                // Out of budget (or the CLI gave no actionable fix): a flawed
                // composition is still better than no image at all for a
                // slideshow — keep it, but make the miss visible instead of
                // silently shipping it.
                log(QObject::tr("%1 — image %2/%3: kept despite failing the "
                    "content check (%4).").arg(cli->getName()).arg(i)
                    .arg(imageCount).arg(lastContentIssue.left(300)));
                accepted = true;
                break;
            }
            log(QObject::tr("%1 — image %2/%3: failed the content check (%4) — "
                "regenerating...").arg(cli->getName()).arg(i).arg(imageCount)
                .arg(lastContentIssue.left(300)));
            currentPrompt = basePrompt + QObject::tr(
                "\nIMPORTANT — a previous attempt missed the brief: %1. "
                "Correct this specifically while keeping everything else about "
                "the composition.").arg(fix);
        }

        result.imagePaths << imagePath;
        generatedSlideFileNames << fileName;
    }
    co_return result;
}

DECLARE_IMAGE_GENERATOR(ImageGeneratorCli)
