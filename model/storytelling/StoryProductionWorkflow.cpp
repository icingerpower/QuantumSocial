// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "StoryProductionWorkflow.h"

#include "AbstractCli.h"
#include "model/PromptLessons.h"
#include "model/imagegen/AbstractImageGenerator.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/UpgradeOverlayComposer.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/videogen/VideoGenerationWorkflow.h"

#include <QCoro/QCoroTimer>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

#include <chrono>
#include <cmath>

namespace Storytelling
{

namespace {

QString resolveWorkspaceDirFromStoryPath(const QString &anyStoryPath)
{
    if (anyStoryPath.isEmpty())
    {
        return {};
    }
    const QFileInfo fi(anyStoryPath);
    QDir dir = fi.isDir() ? QDir(fi.absoluteFilePath()) : fi.dir();
    for (int depth = 0; depth < 6; ++depth)
    {
        if (dir.dirName().compare(QLatin1String("projects"), Qt::CaseInsensitive) == 0)
        {
            if (dir.cdUp())
            {
                return dir.absolutePath();
            }
            break;
        }
        if (dir.exists(QStringLiteral("settings.ini")) || dir.exists(QStringLiteral("prompt_lessons.md")))
        {
            return dir.absolutePath();
        }
        if (!dir.cdUp())
        {
            break;
        }
    }
    return fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
}

bool recordHumanStoryLesson(const QString &storyPath, const QString &rawNote)
{
    const QString clean = rawNote.trimmed();
    if (clean.size() < 6)
    {
        return false;
    }
    if (clean.startsWith(QLatin1String("Re-chain smoothly from "), Qt::CaseInsensitive))
    {
        return false;
    }
    const QString workspaceDir = resolveWorkspaceDirFromStoryPath(storyPath);
    if (workspaceDir.isEmpty())
    {
        return false;
    }
    PromptLessons lessons(workspaceDir);
    const int beforeCount = lessons.lessons().size();
    lessons.addLesson(QStringLiteral("[Story review] %1").arg(clean));
    return lessons.lessons().size() > beforeCount;
}

QJsonObject parseFirstJson(const QString &raw)
{
    const qsizetype first = raw.indexOf(QLatin1Char('{'));
    const qsizetype last = raw.lastIndexOf(QLatin1Char('}'));
    if (first < 0 || last <= first)
    {
        return {};
    }
    return QJsonDocument::fromJson(raw.mid(first, last - first + 1).toUtf8()).object();
}

bool stageFileIntoDir(const QString &sourcePath, const QDir &dir, const QString &targetFileName)
{
    if (sourcePath.isEmpty() || !QFileInfo::exists(sourcePath))
    {
        return false;
    }
    const QString dst = dir.absoluteFilePath(targetFileName);
    if (QFileInfo(sourcePath).canonicalFilePath() == QFileInfo(dst).canonicalFilePath())
    {
        return true;
    }
    QFile::remove(dst);
    return QFile::copy(sourcePath, dst);
}

QString rasterMarkerPrefix()
{
    return QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
}

bool isQuotaMessage(const QString &msg)
{
    return msg.contains(QLatin1String("quota"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("resource_exhausted"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("resourceexhausted"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("http 429"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("code 429"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("exhausted your capacity"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("rate limit"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("usage limit"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("limit reached"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("daily limit"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("out of credits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("insufficient credits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("crédits insuffisants"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("authentication required"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("refresh_token_expired"), Qt::CaseInsensitive);
}

QString extractConciseCliError(const CliRunResult &res)
{
    const QString err = res.errorOutput.trimmed();
    const QString out = res.output.trimmed();
    if (!err.isEmpty() && !out.isEmpty())
    {
        return (out + QStringLiteral("\n") + err).left(900);
    }
    if (!err.isEmpty()) return err.left(900);
    if (!out.isEmpty()) return out.left(900);
    if (!res.processStarted) return QObject::tr("Failed to start CLI process.");
    return QObject::tr("CLI exited with code %1 without creating the requested image file.").arg(res.exitCode);
}

} // namespace

StoryProductionWorkflow::StoryProductionWorkflow(QObject *parent)
    : QObject(parent)
{
}

void StoryProductionWorkflow::cancel()
{
    m_cancelled = true;
    emit progress(tr("Cancelling story production after current step..."));
}

void StoryProductionWorkflow::_saveManifest()
{
    if (!m_manifestPath.isEmpty())
    {
        m_state.saveToFile(m_manifestPath);
    }
    emit stateUpdated();
}

void StoryProductionWorkflow::_emitShotSubProgress(int subStep, const QString &label)
{
    if (m_batchProgressTotal > 0 && m_batchProgressBase >= 0)
    {
        const int total = m_batchProgressTotal * 3;
        const int cur = qBound(0, m_batchProgressBase * 3 + qBound(0, subStep, 3), total);
        emit progressChanged(cur, total, label);
    }
    else
    {
        emit progressChanged(qBound(0, subStep, 3), 3, label);
    }
}

void StoryProductionWorkflow::_closeGeneratorBrowserIfConfigured(TableGenerationSettings *generationSettings)
{
    const QString genId = m_state.generatorId.isEmpty() ? QStringLiteral("google-flow-browser") : m_state.generatorId;
    AbstractVideoGenerator *generator = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(genId);
    if (!generator)
    {
        return;
    }
    const QVariantMap settings = generationSettings ? generationSettings->settingsFor(genId) : QVariantMap{};
    if (settings.value(QStringLiteral("closeBrowserOnFinish"), true).toBool())
    {
        const bool wasRunning = generator->isWorkerRunning();
        generator->stopWorker();
        if (wasRunning)
        {
            emit progress(tr("Closed %1 browser session (closeBrowserOnFinish).").arg(generator->getName()));
        }
    }
}

QCoro::Task<bool> StoryProductionWorkflow::_generateImageWithCli(QString prompt,
                                                                 QString workingDir,
                                                                 QString expectedFileName,
                                                                 AbstractCli *imageCli,
                                                                 bool *outQuotaExceeded,
                                                                 QString *outError)
{
    if (outQuotaExceeded) *outQuotaExceeded = false;
    if (outError) outError->clear();
    if (!imageCli)
    {
        if (outError) *outError = tr("No image-capable CLI selected.");
        co_return false;
    }
    const QString targetPath = QDir(workingDir).absoluteFilePath(expectedFileName);
    for (int attempt = 1; attempt <= 2 && !m_cancelled; ++attempt)
    {
        QFile::remove(targetPath);
        const QDateTime callStart = QDateTime::currentDateTime();
        CliRunResult res;
        res = co_await imageCli->runPrompt(rasterMarkerPrefix() + prompt, workingDir);

        bool produced = QFileInfo::exists(targetPath) && QFileInfo(targetPath).size() > 1024;
        // Antigravity can silently write generated files into its scratch fallback dir instead of workingDir:
        // check fallback dirs with an mtime guard before concluding nothing was written.
        if (!produced && res.processStarted && res.exitCode == 0)
        {
            for (const QString &fallbackDir : imageCli->outputFallbackDirs())
            {
                const QString fallbackPath = QDir(fallbackDir).absoluteFilePath(expectedFileName);
                const QFileInfo fi(fallbackPath);
                if (!fi.exists() || fi.size() <= 1024 || fi.lastModified() < callStart)
                {
                    continue;
                }
                QFile::remove(targetPath);
                if (QFile::rename(fallbackPath, targetPath)
                    || (QFile::copy(fallbackPath, targetPath) && QFile::remove(fallbackPath)))
                {
                    produced = true;
                    break;
                }
            }
        }
        if (produced)
        {
            co_return true;
        }

        // Inspect BOTH stderr and stdout regardless of exit code: agentic CLIs like `agy`
        // can exit 0 while reporting HTTP 429 / ResourceExhausted / AuthRequired on stdout!
        const QString combined = (res.errorOutput + QLatin1Char('\n') + res.output).trimmed();
        const CliErrorKind kind = imageCli->classifyError(combined);
        const bool quotaOrAuth = (kind == CliErrorKind::QuotaExceeded || kind == CliErrorKind::AuthRequired)
            || isQuotaMessage(combined);
        const QString errSummary = extractConciseCliError(res);
        if (outError) *outError = errSummary;

        if (quotaOrAuth)
        {
            if (outQuotaExceeded) *outQuotaExceeded = true;
            co_return false;
        }
    }
    co_return false;
}

QCoro::Task<bool> StoryProductionWorkflow::generateAssets(QString projectDir,
                                                          AbstractCli *imageCli,
                                                          AbstractCli *decisionCli,
                                                          bool forceRegenerate,
                                                          int onlyShotIndex)
{
    if (!imageCli)
    {
        emit progress(tr("Cannot generate Production Bible keyframes: no image-capable CLI selected."));
        co_return false;
    }
    m_running = true;
    m_cancelled = false;

    const QDir assetsDir(QDir(projectDir).absoluteFilePath(QStringLiteral("story_assets")));
    assetsDir.mkpath(QStringLiteral("."));

    // Stage ALL real featured product reference photo(s) into assetsDir for reliable local CLI inspection
    struct StagedProductRef
    {
        QString productId;
        QString displayName;
        QString productType;
        QString stagedFile;
    };
    QList<StagedProductRef> stagedProducts;
    const auto realProducts = m_state.bible.effectiveFeaturedProducts();
    for (int i = 0; i < realProducts.size(); ++i)
    {
        const auto &fp = realProducts[i];
        if (fp.isInventedProp || fp.imagePaths.isEmpty()) continue;
        const QString p = fp.imagePaths.first();
        if (!QFileInfo::exists(p)) continue;
        const QString ext = QFileInfo(p).suffix().isEmpty() ? QStringLiteral("png") : QFileInfo(p).suffix().toLower();
        const QString staged = QStringLiteral("product_sku_%1.%2").arg(stagedProducts.size() + 1).arg(ext);
        if (stageFileIntoDir(p, assetsDir, staged))
        {
            stagedProducts.append({fp.productId, fp.displayName, fp.productType, staged});
        }
    }
    if (stagedProducts.isEmpty())
    {
        for (int i = 0; i < m_state.bible.productImagePaths.size(); ++i)
        {
            const QString p = m_state.bible.productImagePaths[i];
            if (!QFileInfo::exists(p)) continue;
            const QString ext = QFileInfo(p).suffix().isEmpty() ? QStringLiteral("png") : QFileInfo(p).suffix().toLower();
            const QString staged = QStringLiteral("product_sku_%1.%2").arg(i + 1).arg(ext);
            if (stageFileIntoDir(p, assetsDir, staged))
            {
                stagedProducts.append({m_state.bible.productId, m_state.bible.productDisplayName, m_state.bible.productType, staged});
            }
        }
    }
    const QString inventedSummary = m_state.bible.formatInventedItemsSummary();

    auto buildProductRefLines = [&](const ShotContract &shot, bool strictEnd) -> QString {
        QString out;
        // Put the shot's spotlighted product first if specified
        QList<StagedProductRef> ordered = stagedProducts;
        const QString targetKey = !shot.featuredProductId.trimmed().isEmpty()
            ? shot.featuredProductId.trimmed()
            : shot.featuredProductName.trimmed();
        if (!targetKey.isEmpty())
        {
            for (int k = 0; k < ordered.size(); ++k)
            {
                if (ordered[k].productId.compare(targetKey, Qt::CaseInsensitive) == 0
                    || ordered[k].displayName.compare(targetKey, Qt::CaseInsensitive) == 0)
                {
                    if (k > 0) ordered.move(k, 0);
                    break;
                }
            }
        }
        for (int k = 0; k < ordered.size(); ++k)
        {
            const auto &sr = ordered[k];
            const bool isSpotlight = !targetKey.isEmpty()
                && (sr.productId.compare(targetKey, Qt::CaseInsensitive) == 0
                    || sr.displayName.compare(targetKey, Qt::CaseInsensitive) == 0);
            const QString typeLabel = sr.productType.isEmpty() ? QStringLiteral("product") : sr.productType;
            const QString emphasis = isSpotlight
                ? QStringLiteral("HERO SPOTLIGHT FOR THIS SHOT — NON-NEGOTIABLE: ")
                : (strictEnd ? QStringLiteral("NON-NEGOTIABLE: ") : QString{});
            out += QStringLiteral(
                "- Exact featured %1 reference file '%2' (%3): %4whenever visible, reproduce ONLY the %1 itself with its EXACT silhouette, shape, color, fabric/material, and design details — IGNORE any supplier/catalog model face, ethnicity, hat, or background in '%2'.\n")
                .arg(typeLabel, sr.stagedFile, sr.displayName, emphasis);
        }
        if (!inventedSummary.isEmpty())
        {
            out += QStringLiteral(
                "- Supporting non-Pradize imagined styling items (keep visually consistent across shots, subordinate to featured products): %1.\n")
                .arg(inventedSummary);
        }
        return out;
    };

    QStringList allStagedNames;
    for (const auto &sr : stagedProducts) allStagedNames << sr.stagedFile;
    const QString primarySkuName = allStagedNames.isEmpty() ? QString{} : allStagedNames.first();

    // Ensure featuredProducts is populated for legacy single-product manifests so styledCardThumbPath persists cleanly
    if (m_state.bible.featuredProducts.isEmpty())
    {
        m_state.bible.featuredProducts = m_state.bible.effectiveFeaturedProducts();
    }

    // Determine which real featured products need a regenerated Upgrade Card thumbnail
    // (matching the video's exact protagonist + film visual style instead of raw vendor photos)
    QList<int> cardThumbIndices;
    if (m_state.upgradeOverlay.enabled)
    {
        QString onlyShotTarget;
        if (onlyShotIndex >= 0 && onlyShotIndex < m_state.shots.size())
        {
            const auto &sh = m_state.shots[onlyShotIndex];
            onlyShotTarget = !sh.featuredProductId.trimmed().isEmpty()
                ? sh.featuredProductId.trimmed()
                : sh.featuredProductName.trimmed();
        }
        for (int pIdx = 0; pIdx < m_state.bible.featuredProducts.size(); ++pIdx)
        {
            const auto &fp = m_state.bible.featuredProducts[pIdx];
            if (fp.isInventedProp) continue;
            const bool matchesSingleShot = (onlyShotIndex < 0)
                || (!onlyShotTarget.isEmpty()
                    && (fp.productId.compare(onlyShotTarget, Qt::CaseInsensitive) == 0
                        || fp.displayName.compare(onlyShotTarget, Qt::CaseInsensitive) == 0));
            if (!matchesSingleShot) continue;
            const bool needThumb = forceRegenerate
                || fp.styledCardThumbPath.isEmpty()
                || !QFileInfo::exists(fp.styledCardThumbPath);
            if (needThumb)
            {
                cardThumbIndices.append(pIdx);
            }
        }
    }

    // Identify the first upgrade shot index so pre-upgrade Act 1/2 drama shots don't accidentally
    // leak the upgraded Pradize pieces before the big transformation reveal!
    int firstUpgradeShotIdx = -1;
    for (int sIdx = 0; sIdx < m_state.shots.size(); ++sIdx)
    {
        const auto &sh = m_state.shots[sIdx];
        if (sh.triggerUpgradeOverlay
            || sh.narrativeFunction == QLatin1String("upgrade_reveal")
            || sh.narrativeFunction == QLatin1String("transformation"))
        {
            firstUpgradeShotIdx = sIdx;
            break;
        }
    }

    auto sanitizeIdForFile = [](const QString &raw) -> QString {
        QString out;
        for (const QChar ch : raw.trimmed().toLower())
        {
            if (ch.isLetterOrNumber() || ch == QLatin1Char('_')) out.append(ch);
        }
        return out.isEmpty() ? QStringLiteral("actor") : out;
    };

    // Determine which supporting cast portraits (beyond the main heroine) need generating
    QList<int> supportingCastIndices;
    if (onlyShotIndex < 0)
    {
        for (int cIdx = 0; cIdx < m_state.bible.cast.size(); ++cIdx)
        {
            const auto &ch = m_state.bible.cast[cIdx];
            const bool isHeroine = (ch.role == QLatin1String("protagonist")
                                    || ch.characterId.compare(QLatin1String("heroine"), Qt::CaseInsensitive) == 0);
            if (isHeroine) continue;
            if (forceRegenerate || ch.referenceImagePath.isEmpty() || !QFileInfo::exists(ch.referenceImagePath))
            {
                supportingCastIndices.append(cIdx);
            }
        }
    }

    // Count exact asset steps upfront so the UI progress bar tracks real % across Bible + Cast + Card Icons + Keyframes
    const int startIdx = (onlyShotIndex >= 0) ? onlyShotIndex : 0;
    const int endIdx = (onlyShotIndex >= 0) ? qMin<int>(onlyShotIndex + 1, m_state.shots.size()) : int(m_state.shots.size());
    const bool needCharStep = (onlyShotIndex < 0)
        && (forceRegenerate || m_state.bible.characterImagePath.isEmpty()
            || !QFileInfo::exists(m_state.bible.characterImagePath));
    int totalAssetSteps = (needCharStep ? 1 : 0) + int(supportingCastIndices.size()) + int(cardThumbIndices.size());
    for (int i = startIdx; i < endIdx; ++i)
    {
        const auto &sh = m_state.shots[i];
        if (sh.generationMode == QLatin1String("website_capture")
            || sh.generationMode == QLatin1String("extend_previous"))
        {
            continue;
        }
        if ((forceRegenerate || sh.startFramePath.isEmpty() || !QFileInfo::exists(sh.startFramePath))
            && !sh.startFramePrompt.trimmed().isEmpty())
        {
            ++totalAssetSteps;
        }
        if (sh.generationMode == QLatin1String("start_end_frames")
            && (forceRegenerate || sh.endFramePath.isEmpty() || !QFileInfo::exists(sh.endFramePath))
            && !sh.endFramePrompt.trimmed().isEmpty())
        {
            ++totalAssetSteps;
        }
    }
    const int safeTotalAssets = qMax(1, totalAssetSteps);
    int doneAssetSteps = 0;
    int generatedAssetCount = 0;
    int failedAssetCount = 0;
    QString lastAssetError;

    // 1. Character reference sheet (shared across all shots for identity continuity)
    if (onlyShotIndex < 0 && !m_cancelled)
    {
        const QString charFile = QStringLiteral("bible_character.png");
        const QString charPath = assetsDir.absoluteFilePath(charFile);
        const bool needChar = forceRegenerate || m_state.bible.characterImagePath.isEmpty()
            || !QFileInfo::exists(m_state.bible.characterImagePath);
        if (needChar)
        {
            emit progressChanged(doneAssetSteps, safeTotalAssets,
                                 tr("Asset %1/%2 — Generating character reference sheet...")
                                     .arg(doneAssetSteps + 1).arg(safeTotalAssets));
            emit progress(tr("Production Bible — Generating consistent protagonist reference sheet..."));
            const QString targetCast = m_state.bible.protagonistCasting.trimmed().isEmpty()
                ? ProductionBible::defaultProtagonistCasting()
                : m_state.bible.protagonistCasting.trimmed();
            const QString charPrompt = QStringLiteral(
                "Generate a crisp high-resolution fashion-editorial reference portrait (full/three-quarter length) of ONE woman "
                "for character continuity across a multi-shot commercial film:\n"
                "- Target casting (NON-NEGOTIABLE): %1\n"
                "- Character description: %2\n"
                "- Outfit: %3\n"
                "- Setting/lighting: %4 (%5)\n"
                "- CRITICAL: Depict ONLY this target protagonist (NEVER copy any unrelated supplier/catalog model's face, ethnicity, or hat).\n"
                "- Format: %6, clean frame, zero text, logos, watermarks, or UI icons.\n"
                "Save the image in the current working directory as exactly '%7'. Reply with just the file name.")
                .arg(targetCast,
                     m_state.bible.characterDescription,
                     m_state.bible.beforeOutfitDescription,
                     m_state.bible.locationDescription,
                     m_state.bible.lightingStyle,
                     m_state.videoFormatLabel,
                     charFile);
            bool quotaHit = false;
            QString imgErr;
            const bool ok = co_await _generateImageWithCli(charPrompt, assetsDir.absolutePath(), charFile, imageCli, &quotaHit, &imgErr);
            if (quotaHit)
            {
                m_running = false;
                const QString reason = tr("Image CLI (%1) quota/limit reached while creating character reference: %2")
                    .arg(imageCli->getName(), imgErr);
                emit paused(reason);
                emit imageCliQuotaReached(imageCli->getName(), imgErr);
                co_return false;
            }
            if (ok)
            {
                m_state.bible.characterImagePath = charPath;
                m_state.bible.characterApproved = true;
                ++generatedAssetCount;
                _saveManifest();
            }
            else
            {
                ++failedAssetCount;
                lastAssetError = imgErr;
                emit progress(tr("Production Bible — Warning: character reference generation failed: %1").arg(imgErr));
            }
            ++doneAssetSteps;
            emit progressChanged(doneAssetSteps, safeTotalAssets,
                                 ok ? tr("Character reference ready (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets)
                                    : tr("Character reference failed (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets));
        }
    }

    const QString charRefFile = (!m_state.bible.characterImagePath.isEmpty()
                                 && QFileInfo::exists(m_state.bible.characterImagePath))
        ? QFileInfo(m_state.bible.characterImagePath).fileName()
        : QString{};

    // Keep protagonist cast entry synced with bible_character.png
    for (auto &ch : m_state.bible.cast)
    {
        const bool isHeroine = (ch.role == QLatin1String("protagonist")
                                || ch.characterId.compare(QLatin1String("heroine"), Qt::CaseInsensitive) == 0);
        if (isHeroine && !m_state.bible.characterImagePath.isEmpty())
        {
            ch.referenceImagePath = m_state.bible.characterImagePath;
            ch.approved = m_state.bible.characterApproved;
        }
    }

    // 1a. Multi-character supporting cast reference portraits (e.g. Rival, VIP/Ally for DramaBox episodes)
    for (int cIdx : supportingCastIndices)
    {
        if (m_cancelled || cIdx < 0 || cIdx >= m_state.bible.cast.size())
        {
            break;
        }
        auto &ch = m_state.bible.cast[cIdx];
        const QString actorLabel = ch.name.isEmpty() ? ch.characterId : ch.name;
        const QString castFile = QStringLiteral("char_%1.png").arg(sanitizeIdForFile(ch.characterId));
        const QString castPath = assetsDir.absoluteFilePath(castFile);

        emit progressChanged(doneAssetSteps, safeTotalAssets,
                             tr("Asset %1/%2 — Generating actor portrait for %3 (%4)...")
                                 .arg(doneAssetSteps + 1).arg(safeTotalAssets).arg(actorLabel, ch.role));
        emit progress(tr("Cast Bible — Generating consistent actor portrait for %1 (%2)...").arg(actorLabel, ch.role));
        const QString castPrompt = QStringLiteral(
            "Generate a crisp high-resolution cinematic TV-drama reference portrait (three-quarter length) of ONE recurring actor "
            "for visual identity continuity across a multi-shot DramaBox story:\n"
            "- Actor name & role: %1 (%2)\n"
            "- Appearance & wardrobe: %3\n"
            "- Matching film setting & lighting: %4 (%5)\n"
            "- Match the exact photographic realism and color grade of this production%6.\n"
            "- Format: %7, clean frame, zero text, logos, watermarks, or UI icons.\n"
            "Save the image in the current working directory as exactly '%8'. Reply with just the file name.")
            .arg(actorLabel,
                 ch.role,
                 ch.appearanceDescription,
                 m_state.bible.locationDescription,
                 m_state.bible.lightingStyle,
                 charRefFile.isEmpty() ? QString{} : QStringLiteral(" (matching the lighting & film grade of '%1', depicting a DIFFERENT person)").arg(charRefFile),
                 m_state.videoFormatLabel,
                 castFile);
        bool quotaHit = false;
        QString imgErr;
        const bool okCast = co_await _generateImageWithCli(castPrompt, assetsDir.absolutePath(), castFile, imageCli, &quotaHit, &imgErr);
        if (quotaHit)
        {
            m_running = false;
            emit paused(tr("Image CLI (%1) quota/limit reached while generating actor portrait for %2: %3")
                            .arg(imageCli->getName(), actorLabel, imgErr));
            emit imageCliQuotaReached(imageCli->getName(), imgErr);
            co_return false;
        }
        if (okCast)
        {
            ch.referenceImagePath = castPath;
            ch.approved = true;
            ++generatedAssetCount;
            _saveManifest();
            emit progress(tr("Cast Bible — ✓ Actor portrait ready for %1 (%2).").arg(actorLabel, castFile));
        }
        else
        {
            ++failedAssetCount;
            lastAssetError = imgErr;
            emit progress(tr("Cast Bible — Warning: actor portrait generation failed for %1: %2").arg(actorLabel, imgErr));
        }
        ++doneAssetSteps;
        emit progressChanged(doneAssetSteps, safeTotalAssets,
                             okCast ? tr("Actor portrait ready (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets)
                                    : tr("Actor portrait failed (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets));
    }

    // 1b. Regenerate styled 1:1 Upgrade Card product thumbnail(s) matching the EXACT video protagonist
    //     and film visual style (never reusing raw vendor/catalog photos featuring a different model or room!)
    for (int pIdx : cardThumbIndices)
    {
        if (m_cancelled || pIdx < 0 || pIdx >= m_state.bible.featuredProducts.size())
        {
            break;
        }
        auto &fp = m_state.bible.featuredProducts[pIdx];
        const QString thumbFile = QStringLiteral("card_thumb_%1.png").arg(pIdx + 1);
        const QString thumbPath = assetsDir.absoluteFilePath(thumbFile);

        QString matchedSkuFile;
        for (const auto &sr : stagedProducts)
        {
            if ((!fp.productId.isEmpty() && sr.productId.compare(fp.productId, Qt::CaseInsensitive) == 0)
                || (!fp.displayName.isEmpty() && sr.displayName.compare(fp.displayName, Qt::CaseInsensitive) == 0))
            {
                matchedSkuFile = sr.stagedFile;
                break;
            }
        }
        if (matchedSkuFile.isEmpty() && pIdx < stagedProducts.size())
        {
            matchedSkuFile = stagedProducts[pIdx].stagedFile;
        }

        const QString prodLabel = fp.displayName.isEmpty() ? m_state.bible.productDisplayName : fp.displayName;
        const QString prodType = fp.productType.isEmpty() ? QStringLiteral("fashion item") : fp.productType;
        const bool isFootwear = prodType.contains(QLatin1String("heel"), Qt::CaseInsensitive)
            || prodType.contains(QLatin1String("boot"), Qt::CaseInsensitive)
            || prodType.contains(QLatin1String("shoe"), Qt::CaseInsensitive)
            || prodType.contains(QLatin1String("pump"), Qt::CaseInsensitive)
            || prodType.contains(QLatin1String("sandal"), Qt::CaseInsensitive)
            || prodLabel.contains(QLatin1String("heel"), Qt::CaseInsensitive)
            || prodLabel.contains(QLatin1String("boot"), Qt::CaseInsensitive)
            || prodLabel.contains(QLatin1String("pump"), Qt::CaseInsensitive);

        const QString framingGuidance = isFootwear
            ? QStringLiteral(
                  "Tight 1:1 square luxury fashion-game item icon: crisp close-up of THIS EXACT footwear worn by this exact protagonist "
                  "(lower legs/feet posed cleanly) OR styled as a dramatic hero close-up bathed in the exact same lighting, floor tone, and color grade as the video.")
            : QStringLiteral(
                  "Tight 1:1 square luxury fashion-game item icon: waist-up/three-quarter fashion portrait of THIS EXACT protagonist from '%1' "
                  "wearing THIS EXACT %2 — NEVER copy any other model's face, hair, hat, or café/store background from the raw catalog photo!")
                  .arg(charRefFile.isEmpty() ? QStringLiteral("the Production Bible") : charRefFile, prodType);

        QString refBlock;
        if (!charRefFile.isEmpty())
        {
            refBlock += QStringLiteral(
                "- Protagonist identity & film style reference in working directory: '%1' (%2) — "
                "NON-NEGOTIABLE: use THIS EXACT SAME WOMAN (same face, hair, skin tone, expression) and match the exact photographic aesthetic of this reference!\n")
                .arg(charRefFile, m_state.bible.characterDescription);
        }
        else
        {
            refBlock += QStringLiteral("- Protagonist description: %1\n").arg(m_state.bible.characterDescription);
        }
        if (!matchedSkuFile.isEmpty())
        {
            refBlock += QStringLiteral(
                "- Exact product reference in working directory: '%1' (%2, %3) — "
                "NON-NEGOTIABLE: reproduce ONLY the product itself with 100% faithful silhouette, color, fabric/texture, trim, and details. "
                "IGNORE any unrelated model, hat, props, or background visible in '%1'.\n")
                .arg(matchedSkuFile, prodLabel, prodType);
        }

        emit progressChanged(doneAssetSteps, safeTotalAssets,
                             tr("Asset %1/%2 — Generating styled Upgrade Card icon for %3...")
                                 .arg(doneAssetSteps + 1).arg(safeTotalAssets).arg(prodLabel));
        emit progress(tr("Upgrade Card — Generating styled product icon for %1 (matching video protagonist & style)...")
                          .arg(prodLabel));

        const QString thumbPrompt = QStringLiteral(
            "Generate a crisp high-resolution 1:1 square luxury fashion-game Upgrade Card item thumbnail for '%1' (%2):\n"
            "%3"
            "- Framing: %4\n"
            "- Video lighting & visual style: %5 (mood/environment palette: %6)\n"
            "- Upgraded outfit context: %7\n"
            "- Composition: centered clean square icon with softly blurred atmospheric backdrop matching the film's exact color grade. "
            "ZERO text, ZERO price tags, ZERO watermarks, ZERO borders, ZERO UI overlays.\n"
            "Save the image in the current working directory as exactly '%8'. Reply with just the file name.")
            .arg(prodLabel,
                 prodType,
                 refBlock,
                 framingGuidance,
                 m_state.bible.lightingStyle,
                 m_state.bible.locationDescription,
                 m_state.bible.afterOutfitDescription,
                 thumbFile);

        bool quotaHit = false;
        QString imgErr;
        const bool okThumb = co_await _generateImageWithCli(thumbPrompt, assetsDir.absolutePath(), thumbFile, imageCli, &quotaHit, &imgErr);
        if (quotaHit)
        {
            m_running = false;
            emit paused(tr("Image CLI (%1) quota/limit reached while generating styled Upgrade Card icon for %2: %3")
                            .arg(imageCli->getName(), prodLabel, imgErr));
            emit imageCliQuotaReached(imageCli->getName(), imgErr);
            co_return false;
        }
        if (okThumb)
        {
            fp.styledCardThumbPath = thumbPath;
            if (pIdx == 0)
            {
                m_state.upgradeOverlay.thumbnailPath = thumbPath;
            }
            ++generatedAssetCount;
            _saveManifest();
            emit progress(tr("Upgrade Card — ✓ Styled product icon ready for %1 (%2).").arg(prodLabel, thumbFile));
        }
        else
        {
            ++failedAssetCount;
            lastAssetError = imgErr;
            emit progress(tr("Upgrade Card — Warning: could not regenerate styled icon for %1: %2").arg(prodLabel, imgErr));
        }
        ++doneAssetSteps;
        emit progressChanged(doneAssetSteps, safeTotalAssets,
                             okThumb ? tr("Styled card icon ready (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets)
                                     : tr("Styled card icon failed (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets));
    }

    // 2. Per-shot Start (and End for start_end_frames) keyframes
    for (int i = startIdx; i < endIdx && !m_cancelled; ++i)
    {
        ShotContract &shot = m_state.shots[i];
        if (shot.generationMode == QLatin1String("website_capture")
            || shot.generationMode == QLatin1String("extend_previous"))
        {
            if (shot.state == QLatin1String("PLANNED"))
            {
                shot.state = QStringLiteral("ASSETS_APPROVED");
            }
            _saveManifest();
            emit shotUpdated(i);
            continue;
        }

        const QString startFile = QStringLiteral("%1_start.png").arg(shot.shotId);
        const QString startPath = assetsDir.absoluteFilePath(startFile);
        const bool needStart = forceRegenerate || shot.startFramePath.isEmpty() || !QFileInfo::exists(shot.startFramePath);

        if (needStart && !shot.startFramePrompt.trimmed().isEmpty())
        {
            emit progressChanged(doneAssetSteps, safeTotalAssets,
                                 tr("Asset %1/%2 — [%3] Generating start keyframe...")
                                     .arg(doneAssetSteps + 1).arg(safeTotalAssets).arg(shot.shotId));
            emit progress(tr("[%1] Generating starting keyframe (%2)...").arg(shot.shotId, shot.narrativeFunction));
            QString refClause;
            const bool hasMultiCastShot = !m_state.bible.cast.isEmpty() && !shot.characterIds.isEmpty();
            if (hasMultiCastShot)
            {
                for (const QString &cid : shot.characterIds)
                {
                    const StoryCharacter actor = m_state.bible.findCharacterById(cid);
                    if (actor.characterId.isEmpty() && actor.name.isEmpty()) continue;
                    const QString aName = actor.name.isEmpty() ? actor.characterId : actor.name;
                    QString refFile;
                    if (!actor.referenceImagePath.isEmpty() && QFileInfo::exists(actor.referenceImagePath))
                    {
                        refFile = QFileInfo(actor.referenceImagePath).fileName();
                    }
                    else if ((actor.role == QLatin1String("protagonist")
                              || actor.characterId.compare(QLatin1String("heroine"), Qt::CaseInsensitive) == 0)
                             && !charRefFile.isEmpty())
                    {
                        refFile = charRefFile;
                    }
                    if (!refFile.isEmpty())
                    {
                        refClause += QStringLiteral(
                            "- Actor %1 (%2) reference file '%3' — NON-NEGOTIABLE: preserve this EXACT actor's face, hair, and build (%4).\n")
                            .arg(aName, actor.role, refFile, actor.appearanceDescription);
                    }
                }
            }
            if (refClause.isEmpty() && !charRefFile.isEmpty())
            {
                refClause += QStringLiteral("- Character reference file in working directory: '%1' — preserve this EXACT same woman (face, hair, build).\n").arg(charRefFile);
            }
            const bool isPreUpgradeScene = (firstUpgradeShotIdx > 0 && i < firstUpgradeShotIdx
                                            && shot.featuredProductId.trimmed().isEmpty()
                                            && shot.narrativeFunction != QLatin1String("discovery"));
            if (isPreUpgradeScene)
            {
                refClause += QStringLiteral(
                    "- PRE-UPGRADE STORY SCENE: The protagonist is still wearing her plain everyday BEFORE outfit (%1) — "
                    "do NOT show the upgraded Pradize pieces yet!\n")
                    .arg(m_state.bible.beforeOutfitDescription);
            }
            else
            {
                refClause += buildProductRefLines(shot, false);
            }

            QString fixNote;
            for (int qaRound = 1; qaRound <= 2 && !m_cancelled; ++qaRound)
            {
                const QString kfPrompt = QStringLiteral(
                    "Generate a high-resolution %1 starting keyframe for shot %2 (%3) of a luxury fashion story:\n"
                    "%4"
                    "- Scene description: %5\n"
                    "- Lighting & style: %6\n"
                    "- Continuity constraints: %7\n"
                    "%8"
                    "- Clean cinematic frame: full %1 canvas, zero watermarks, social icons, UI, or text.\n"
                    "Save the image in the current working directory as exactly '%9'. Reply with just the file name.")
                    .arg(m_state.videoFormatLabel,
                         shot.shotId,
                         shot.narrativeFunction,
                         refClause,
                         shot.startFramePrompt,
                         m_state.bible.lightingStyle,
                         shot.mustPreserve.isEmpty() ? m_state.bible.continuityRules : shot.mustPreserve,
                         fixNote.isEmpty() ? QString{} : QStringLiteral("- QA refinement fix: %1\n").arg(fixNote),
                         startFile);
                bool quotaHit = false;
                QString imgErr;
                const bool ok = co_await _generateImageWithCli(kfPrompt, assetsDir.absolutePath(), startFile, imageCli, &quotaHit, &imgErr);
                if (quotaHit)
                {
                    m_running = false;
                    emit paused(tr("Image CLI (%1) quota/limit reached at %2 starting frame: %3")
                                    .arg(imageCli->getName(), shot.shotId, imgErr));
                    emit imageCliQuotaReached(imageCli->getName(), imgErr);
                    co_return false;
                }
                if (!ok)
                {
                    ++failedAssetCount;
                    lastAssetError = imgErr;
                    emit progress(tr("[%1] Warning: starting frame generation failed: %2").arg(shot.shotId, imgErr));
                    break;
                }
                ++generatedAssetCount;
                shot.startFramePath = startPath;

                // Validate starting keyframe via Vision QA before spending video credits
                if (decisionCli && qaRound == 1)
                {
                    const QString prodQaRef = allStagedNames.isEmpty()
                        ? QString{}
                        : QStringLiteral(" against exact featured product reference(s): %1").arg(allStagedNames.join(QStringLiteral(", ")));
                    const QString invQaNote = inventedSummary.isEmpty()
                        ? QString{}
                        : QStringLiteral("\nIntentional non-Pradize supporting props (verify consistent styling, do NOT reject for appearing): %1").arg(inventedSummary);
                    const QString qaPrompt = QStringLiteral(
                        "Inspect generated keyframe '%1'%2%3.\n"
                        "Brief: %4%5\n"
                        "Check: (1) exact featured product accuracy for every selected item shown, (2) character & room continuity, "
                        "(3) clean frame without text/watermarks/garbled anatomy.\n"
                        "Reply STRICT JSON: {\"ok\": true|false, \"fix\": \"concise fix if false\"}")
                        .arg(startFile,
                             prodQaRef,
                             charRefFile.isEmpty() ? QString{} : QStringLiteral(" and character bible '%1'").arg(charRefFile),
                             shot.startFramePrompt,
                             invQaNote);
                    CliRunResult qaRes;
                    qaRes = co_await decisionCli->runPrompt(qaPrompt, assetsDir.absolutePath());
                    const QJsonObject qaObj = parseFirstJson(qaRes.output);
                    if (qaObj.isEmpty() || qaObj.value(QStringLiteral("ok")).toBool(true))
                    {
                        shot.startFrameApproved = true;
                        break;
                    }
                    fixNote = qaObj.value(QStringLiteral("fix")).toString().trimmed();
                    emit progress(tr("[%1] Keyframe QA requested fix: %2").arg(shot.shotId, fixNote));
                }
                else
                {
                    shot.startFrameApproved = true;
                    break;
                }
            }
            ++doneAssetSteps;
            emit progressChanged(doneAssetSteps, safeTotalAssets,
                                 tr("[%1] Start keyframe ready (%2/%3)").arg(shot.shotId).arg(doneAssetSteps).arg(safeTotalAssets));
        }

        // End keyframe for start_end_frames controlled transformation shots
        if (shot.generationMode == QLatin1String("start_end_frames") && !m_cancelled)
        {
            const QString endFile = QStringLiteral("%1_end.png").arg(shot.shotId);
            const QString endPath = assetsDir.absoluteFilePath(endFile);
            const bool needEnd = forceRegenerate || shot.endFramePath.isEmpty() || !QFileInfo::exists(shot.endFramePath);
            if (needEnd && !shot.endFramePrompt.trimmed().isEmpty())
            {
                emit progressChanged(doneAssetSteps, safeTotalAssets,
                                     tr("Asset %1/%2 — [%3] Generating end keyframe...")
                                         .arg(doneAssetSteps + 1).arg(safeTotalAssets).arg(shot.shotId));
                emit progress(tr("[%1] Generating ending keyframe (chained from %2 + exact product)...").arg(shot.shotId, startFile));
                QString endRefs;
                if (QFileInfo::exists(startPath))
                {
                    endRefs += QStringLiteral("- Starting frame file '%1' — KEEP the exact same woman, camera angle, framing, and room!\n").arg(startFile);
                }
                else if (!charRefFile.isEmpty())
                {
                    endRefs += QStringLiteral("- Character reference '%1' — keep the exact same woman.\n").arg(charRefFile);
                }
                endRefs += buildProductRefLines(shot, true);
                const QString endPrompt = QStringLiteral(
                    "Generate the %1 ENDING keyframe for controlled transformation shot %2:\n"
                    "%3"
                    "- Target end state: %4\n"
                    "- Lighting & style: %5\n"
                    "- Clean frame: full %1 canvas, zero watermarks, UI icons, or text.\n"
                    "Save in the current working directory as exactly '%6'. Reply with just the file name.")
                    .arg(m_state.videoFormatLabel, shot.shotId, endRefs,
                         shot.endFramePrompt, m_state.bible.lightingStyle, endFile);
                bool quotaHit = false;
                QString imgErr;
                const bool okEnd = co_await _generateImageWithCli(endPrompt, assetsDir.absolutePath(), endFile, imageCli, &quotaHit, &imgErr);
                if (quotaHit)
                {
                    m_running = false;
                    emit paused(tr("Image CLI (%1) quota/limit reached at %2 ending frame: %3")
                                    .arg(imageCli->getName(), shot.shotId, imgErr));
                    emit imageCliQuotaReached(imageCli->getName(), imgErr);
                    co_return false;
                }
                if (okEnd)
                {
                    ++generatedAssetCount;
                    shot.endFramePath = endPath;
                    shot.endFrameApproved = true;
                }
                else
                {
                    ++failedAssetCount;
                    lastAssetError = imgErr;
                    emit progress(tr("[%1] Warning: ending frame generation failed: %2").arg(shot.shotId, imgErr));
                }
                ++doneAssetSteps;
                emit progressChanged(doneAssetSteps, safeTotalAssets,
                                     okEnd ? tr("[%1] End keyframe ready (%2/%3)").arg(shot.shotId).arg(doneAssetSteps).arg(safeTotalAssets)
                                           : tr("[%1] End keyframe failed (%2/%3)").arg(shot.shotId).arg(doneAssetSteps).arg(safeTotalAssets));
            }
        }

        if (shot.state == QLatin1String("PLANNED")
            && (!shot.startFramePath.isEmpty() || shot.generationMode == QLatin1String("ingredients_to_video")))
        {
            shot.state = QStringLiteral("ASSETS_APPROVED");
        }
        _saveManifest();
        emit shotUpdated(i);
    }

    m_running = false;
    if (m_cancelled)
    {
        co_return false;
    }
    if (failedAssetCount > 0 && generatedAssetCount == 0 && totalAssetSteps > 0)
    {
        const QString errMsg = lastAssetError.isEmpty()
            ? tr("All %1 image asset generation(s) failed using %2.").arg(failedAssetCount).arg(imageCli->getName())
            : tr("All %1 image asset generation(s) failed (%2): %3").arg(failedAssetCount).arg(imageCli->getName(), lastAssetError);
        emit paused(errMsg);
        co_return false;
    }
    if (failedAssetCount > 0)
    {
        emit paused(tr("Generated %1 asset(s), but %2 failed (%3) — check Studio Log or switch Keyframe CLI and click Generate Missing.")
                        .arg(generatedAssetCount).arg(failedAssetCount).arg(imageCli->getName()));
        co_return false;
    }
    emit progressChanged(safeTotalAssets, safeTotalAssets, tr("Production Bible & keyframes ready!"));
    co_return true;
}

QCoro::Task<QStringList> StoryProductionWorkflow::_extractReviewFrames(QString videoPath,
                                                                       QString framesDir,
                                                                       int maxFrames,
                                                                       QString *outError)
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
    {
        if (outError) *outError = tr("ffmpeg was not found on PATH.");
        co_return QStringList{};
    }
    QDir dir(framesDir);
    dir.mkpath(QStringLiteral("."));
    for (const QString &old : dir.entryList({QStringLiteral("frame_*.jpg")}, QDir::Files))
    {
        dir.remove(old);
    }

    // Extract at ~2 FPS (capped to maxFrames, e.g. 10-12) for thorough temporal inspection
    const auto motion = co_await VideoClipProcessing::gradeClipMotion(videoPath, false);
    const double dur = motion.durationSec > 0.2 ? motion.durationSec : 4.0;
    const int targetCount = qBound(4, qMin(maxFrames, qRound(dur * 2.0)), 14);
    const double fps = qBound(0.5, double(targetCount) / dur, 4.0);

    QProcess proc;
    proc.start(ffmpeg, {
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), videoPath,
        QStringLiteral("-vf"), QStringLiteral("fps=%1").arg(QString::number(fps, 'f', 2)),
        QStringLiteral("-frames:v"), QString::number(targetCount),
        dir.absoluteFilePath(QStringLiteral("frame_%02d.jpg"))
    });
    if (!proc.waitForStarted(5000))
    {
        if (outError) *outError = proc.errorString();
        co_return QStringList{};
    }
    QElapsedTimer timer;
    timer.start();
    while (proc.state() != QProcess::NotRunning && timer.elapsed() < 60000)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(100));
    }
    if (proc.state() != QProcess::NotRunning)
    {
        proc.kill();
        proc.waitForFinished(2000);
        if (outError) *outError = tr("Frame extraction timed out.");
        co_return QStringList{};
    }
    co_return dir.entryList({QStringLiteral("frame_%02d.jpg").isEmpty() ? QStringLiteral("frame_*.jpg") : QStringLiteral("frame_*.jpg")},
                            QDir::Files, QDir::Name);
}

QCoro::Task<ShotReview> StoryProductionWorkflow::_reviewShot(const ShotContract &shot,
                                                             int attemptNum,
                                                             QString clipPath,
                                                             QString shotDir,
                                                             AbstractCli *decisionCli)
{
    ShotReview rev;
    rev.attempt = attemptNum;
    rev.status = QStringLiteral("APPROVED");
    rev.productAccuracy = 88;
    rev.characterConsistency = 88;
    rev.motionQuality = 88;
    rev.narrativeExecution = 88;
    rev.repairAction = QStringLiteral("APPROVE");

    // 1. Deterministic technical integrity check (FFprobe / FFmpeg freeze & duration)
    const auto motion = co_await VideoClipProcessing::gradeClipMotion(clipPath, false);
    if (!motion.error.isEmpty() || motion.durationSec < 0.8)
    {
        rev.status = QStringLiteral("REJECTED");
        rev.motionQuality = 15;
        rev.defects.append(ShotDefect{
            QStringLiteral("OTHER"), QStringLiteral("CRITICAL"), 0.0, motion.durationSec,
            motion.error.isEmpty() ? tr("Clip too short or unreadable.") : motion.error, 0.99
        });
        rev.repairAction = QStringLiteral("RETRY_SAME");
        rev.summary = tr("Technical integrity check failed.");
        co_return rev;
    }

    if (motion.openingFreezeSec >= 1.5 && shot.generationMode != QLatin1String("still_beat"))
    {
        rev.defects.append(ShotDefect{
            QStringLiteral("FREEZE_FRAME"), QStringLiteral("MAJOR"), 0.0, motion.openingFreezeSec,
            tr("Clip freezes on static opening frame for %1s.").arg(QString::number(motion.openingFreezeSec, 'f', 1)),
            0.95
        });
    }

    if (!decisionCli)
    {
        rev.summary = tr("Technical checks passed (duration %1s; no review CLI configured).")
            .arg(QString::number(motion.durationSec, 'f', 1));
        co_return rev;
    }

    // 2. Sample temporal frames (~2 FPS) and run structured Vision QA against SKU + Production Bible
    const QDir sDir(shotDir);
    const QString framesDir = sDir.absoluteFilePath(QStringLiteral("review_attempt_%1").arg(attemptNum));
    QString extractErr;
    const QStringList frames = co_await _extractReviewFrames(clipPath, framesDir, 12, &extractErr);
    if (frames.isEmpty())
    {
        rev.summary = tr("Frame extraction skipped (%1) — accepting clip.").arg(extractErr);
        co_return rev;
    }

    QStringList frameRefs;
    for (const QString &f : frames)
    {
        frameRefs << QStringLiteral("review_attempt_%1/%2").arg(attemptNum).arg(f);
    }

    QStringList refFilesNote;
    const auto realProducts = m_state.bible.effectiveFeaturedProducts();
    QList<FeaturedProduct> orderedReviewProds = realProducts;
    const QString spotKey = !shot.featuredProductId.trimmed().isEmpty()
        ? shot.featuredProductId.trimmed()
        : shot.featuredProductName.trimmed();
    if (!spotKey.isEmpty())
    {
        for (int k = 0; k < orderedReviewProds.size(); ++k)
        {
            if (orderedReviewProds[k].productId.compare(spotKey, Qt::CaseInsensitive) == 0
                || orderedReviewProds[k].displayName.compare(spotKey, Qt::CaseInsensitive) == 0)
            {
                if (k > 0) orderedReviewProds.move(k, 0);
                break;
            }
        }
    }
    int stagedRefIdx = 0;
    for (const auto &fp : orderedReviewProds)
    {
        if (fp.isInventedProp || fp.imagePaths.isEmpty()) continue;
        const QString img = fp.imagePaths.first();
        if (!QFileInfo::exists(img)) continue;
        ++stagedRefIdx;
        const QString refName = (stagedRefIdx == 1)
            ? QStringLiteral("ref_product_sku.png")
            : QStringLiteral("ref_product_%1.png").arg(stagedRefIdx);
        if (stageFileIntoDir(img, sDir, refName))
        {
            const bool isSpot = !spotKey.isEmpty()
                && (fp.productId.compare(spotKey, Qt::CaseInsensitive) == 0
                    || fp.displayName.compare(spotKey, Qt::CaseInsensitive) == 0);
            refFilesNote << QStringLiteral("- Exact featured %1 reference photo: '%2' (%3)%4")
                .arg(fp.productType.isEmpty() ? QStringLiteral("product") : fp.productType,
                     refName,
                     fp.displayName,
                     isSpot ? QStringLiteral(" [SPOTLIGHT PRODUCT FOR THIS SHOT]") : QString{});
        }
    }
    if (!m_state.bible.characterImagePath.isEmpty()
        && stageFileIntoDir(m_state.bible.characterImagePath, sDir, QStringLiteral("ref_character_bible.png")))
    {
        refFilesNote << QStringLiteral("- Character continuity bible: 'ref_character_bible.png'");
    }
    for (const QString &cid : shot.characterIds)
    {
        const StoryCharacter actor = m_state.bible.findCharacterById(cid);
        if (actor.characterId.isEmpty() || actor.role == QLatin1String("protagonist")
            || actor.characterId.compare(QLatin1String("heroine"), Qt::CaseInsensitive) == 0)
        {
            continue;
        }
        if (!actor.referenceImagePath.isEmpty() && QFileInfo::exists(actor.referenceImagePath))
        {
            QString safeId;
            for (const QChar ch : actor.characterId.toLower())
            {
                if (ch.isLetterOrNumber() || ch == QLatin1Char('_')) safeId.append(ch);
            }
            const QString refName = QStringLiteral("ref_cast_%1.png").arg(safeId.isEmpty() ? QStringLiteral("actor") : safeId);
            if (stageFileIntoDir(actor.referenceImagePath, sDir, refName))
            {
                refFilesNote << QStringLiteral("- Supporting actor %1 (%2) reference: '%3'")
                    .arg(actor.name.isEmpty() ? actor.characterId : actor.name, actor.role, refName);
            }
        }
    }
    if (!shot.spokenDialogue.trimmed().isEmpty())
    {
        refFilesNote << QStringLiteral(
            "- SPOKEN DIALOGUE BEAT: Do NOT suggest aggressive TRIM_END below 3.8s unless severe visual warping occurs, "
            "so the actor's spoken line (\"%1\") finishes cleanly.")
            .arg(shot.spokenDialogue.trimmed());
    }
    if (!shot.startFramePath.isEmpty()
        && stageFileIntoDir(shot.startFramePath, sDir, QStringLiteral("ref_start_frame.png")))
    {
        refFilesNote << QStringLiteral("- Approved starting frame: 'ref_start_frame.png'");
    }
    const QString inventedReviewNote = m_state.bible.formatInventedItemsSummary();
    if (!inventedReviewNote.isEmpty())
    {
        refFilesNote << QStringLiteral(
            "- INTENTIONAL IMAGINED SUPPORTING PROPS (non-Pradize, created by the creative team for styling): %1 — "
            "verify visual consistency across frames, and DO NOT reject this clip for showing these supporting props!")
            .arg(inventedReviewNote);
    }
    {
        const QString workspaceDir = resolveWorkspaceDirFromStoryPath(shotDir);
        const QString pastLessons = PromptLessons(workspaceDir).asPromptSection().trimmed();
        if (!pastLessons.isEmpty())
        {
            refFilesNote << QStringLiteral(
                "- PAST HUMAN REVIEW & GENERATION LESSONS FOR THIS WORKSPACE (CHECK STRICTLY — FLAG/REJECT IF REPEATED):\n%1")
                .arg(pastLessons);
        }
    }

    const QString reviewFile = sDir.absoluteFilePath(QStringLiteral("review_attempt_%1.json").arg(attemptNum));
    QFile::remove(reviewFile);

    const QString reviewPrompt = QStringLiteral(
        "You are an independent QA & Continuity Reviewer inspecting attempt #%1 of shot %2 (%3).\n"
        "Extracted frames (~2 FPS, total duration %4s, openingFreeze=%5s): %6\n"
        "%7\n"
        "Shot contract:\n"
        "- Narrative function: %3\n"
        "- Scene: %8\n"
        "- Video prompt: %9\n"
        "- Must preserve: %10\n\n"
        "Evaluate strictly:\n"
        "1. Featured product critical attributes (for every real featured product shown): exact silhouette, color, material, proportions, and signature details.\n"
        "2. Character, room, and supporting-prop consistency against references.\n"
        "3. Motion naturalness (unnatural walking, morphing, end-of-clip deformation, frozen frames).\n"
        "4. Narrative execution (does this clip fulfill its narrative function?).\n"
        "CRITICAL RULE: Any CRITICAL defect (wrong featured product, geometry morphing, wrong character, severe anatomy warp) MUST set status=\"REJECTED\" even if average score is high.\n"
        "If ONLY the end of the clip deforms (e.g. after 2.8s of a 4-6s clip) and the story beat is already complete before it, set repairAction=\"TRIM_END\" and trimToSec=<safe timestamp>.\n"
        "Write ONE strict JSON object to '%11' (or reply directly):\n"
        "{\n"
        "  \"status\": \"APPROVED|REJECTED\",\n"
        "  \"productAccuracy\": 0-100,\n"
        "  \"characterConsistency\": 0-100,\n"
        "  \"motionQuality\": 0-100,\n"
        "  \"narrativeExecution\": 0-100,\n"
        "  \"defects\": [{\"code\": \"PRODUCT_GEOMETRY_DRIFT|CHARACTER_DRIFT|END_DEFORMATION|UNNATURAL_WALKING|BACKGROUND_DRIFT|FREEZE_FRAME|INCOMPLETE_ACTION|OTHER\", "
        "\"severity\": \"CRITICAL|MAJOR|MINOR\", \"startSec\": 0.0, \"endSec\": 0.0, \"description\": \"...\", \"confidence\": 0.9}],\n"
        "  \"repairAction\": \"APPROVE|TRIM_END|REBUILD_START_FRAME|SIMPLIFY_SHOT|RETRY_SAME|REDESIGN_SHOT|ESCALATE\",\n"
        "  \"trimToSec\": 0.0,\n"
        "  \"repairInstruction\": \"Specific prompt or frame fix if rejected\",\n"
        "  \"summary\": \"One concise sentence\"\n"
        "}")
        .arg(attemptNum)
        .arg(shot.shotId, shot.narrativeFunction,
             QString::number(motion.durationSec, 'f', 1),
             QString::number(motion.openingFreezeSec, 'f', 2),
             frameRefs.join(QStringLiteral(", ")),
             refFilesNote.join(QLatin1Char('\n')),
             shot.sceneSummary,
             shot.videoPrompt,
             shot.mustPreserve,
             QFileInfo(reviewFile).fileName());

    CliRunResult cliRes;
    cliRes = co_await decisionCli->runPrompt(reviewPrompt, sDir.absolutePath());
    QJsonObject obj;
    {
        QFile rf(reviewFile);
        if (rf.open(QIODevice::ReadOnly))
        {
            obj = QJsonDocument::fromJson(rf.readAll()).object();
        }
    }
    if (obj.isEmpty())
    {
        obj = parseFirstJson(cliRes.output);
    }
    if (obj.isEmpty())
    {
        rev.summary = tr("Unparseable reviewer response — accepting clip based on technical pass.");
        co_return rev;
    }

    ShotReview parsed = ShotReview::fromJson(obj);
    parsed.attempt = attemptNum;
    // Enforce PDF rule: Critical defects ALWAYS override average score!
    if (parsed.hasCriticalDefect())
    {
        parsed.status = QStringLiteral("REJECTED");
        if (parsed.repairAction == QLatin1String("APPROVE") || parsed.repairAction.isEmpty())
        {
            parsed.repairAction = QStringLiteral("SIMPLIFY_SHOT");
        }
    }
    else if (parsed.averageScore() < 68)
    {
        parsed.status = QStringLiteral("REJECTED");
        if (parsed.repairAction == QLatin1String("APPROVE") || parsed.repairAction.isEmpty())
        {
            parsed.repairAction = QStringLiteral("SIMPLIFY_SHOT");
        }
    }
    co_return parsed;
}

QCoro::Task<bool> StoryProductionWorkflow::produceSingleShot(int shotIndex,
                                                             QString projectDir,
                                                             TableGenerationSettings *generationSettings,
                                                             AbstractCli *decisionCli,
                                                             AbstractCli *imageCli,
                                                             bool resetExisting)
{
    if (shotIndex < 0 || shotIndex >= m_state.shots.size())
    {
        co_return false;
    }
    struct VideoSessionGuard
    {
        StoryProductionWorkflow *wf;
        TableGenerationSettings *settings;
        explicit VideoSessionGuard(StoryProductionWorkflow *w, TableGenerationSettings *s)
            : wf(w), settings(s) { ++wf->m_videoSessionDepth; }
        ~VideoSessionGuard()
        {
            if (--wf->m_videoSessionDepth <= 0)
            {
                wf->m_videoSessionDepth = 0;
                if (wf->m_usedVideoGeneratorInSession)
                {
                    wf->m_usedVideoGeneratorInSession = false;
                    wf->_closeGeneratorBrowserIfConfigured(settings);
                }
            }
        }
    } sessionGuard(this, generationSettings);

    m_running = true;
    m_cancelled = false;
    m_lastShotQuotaPaused = false;

    ShotContract &shot = m_state.shots[shotIndex];
    if (resetExisting)
    {
        shot.state = (!shot.startFramePath.isEmpty() || !shot.isExecutableVideoMode())
            ? QStringLiteral("ASSETS_APPROVED")
            : QStringLiteral("PLANNED");
        shot.attemptsUsed = 0;
        shot.videoPath.clear();
        shot.trimmedVideoPath.clear();
        shot.lastError.clear();
        shot.reviews.clear();
        _saveManifest();
    }

    const QDir shotDir(QDir(projectDir).absoluteFilePath(QStringLiteral("story_shots/%1").arg(shot.shotId)));
    shotDir.mkpath(QStringLiteral("."));

    // Resolve shot-specific real product reference photo(s) & URL (prioritizing shot.featuredProductId)
    QStringList shotRealProductImages;
    QString shotProductUrl = m_state.bible.productUrl;
    {
        const FeaturedProduct spot = !shot.featuredProductId.isEmpty()
            ? m_state.bible.findProductById(shot.featuredProductId)
            : (!shot.featuredProductName.isEmpty() ? m_state.bible.findProductById(shot.featuredProductName) : FeaturedProduct{});
        if (!spot.isInventedProp)
        {
            for (const QString &p : spot.imagePaths)
            {
                if (QFileInfo::exists(p) && !shotRealProductImages.contains(p))
                    shotRealProductImages << p;
            }
            if (!spot.productUrl.trimmed().isEmpty())
            {
                shotProductUrl = spot.productUrl.trimmed();
            }
        }
        for (const QString &p : m_state.bible.allRealProductImagePaths())
        {
            if (QFileInfo::exists(p) && !shotRealProductImages.contains(p))
                shotRealProductImages << p;
        }
    }

    // Non-video-backend modes: still_beat & website_capture (0 video credits!)
    if (shot.generationMode == QLatin1String("still_beat"))
    {
        shot.state = QStringLiteral("GENERATING");
        _saveManifest();
        emit shotUpdated(shotIndex);

        const QString imgSrc = (!shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
            ? shot.startFramePath
            : (!shotRealProductImages.isEmpty() ? shotRealProductImages.first() : QString{});
        const QString destMp4 = shotDir.absoluteFilePath(QStringLiteral("%1_still_beat.mp4").arg(shot.shotId));
        emit progress(tr("[%1] Rendering still-beat clip (%2s, 0 credits)...")
                          .arg(shot.shotId, QString::number(shot.targetEditDurationSec, 'f', 1)));
        const auto beatRes = co_await VideoClipProcessing::createStillBeatClip(imgSrc, destMp4, shot.targetEditDurationSec);
        m_running = false;
        if (!beatRes.error.isEmpty() || !QFileInfo::exists(beatRes.path))
        {
            shot.state = QStringLiteral("ESCALATED");
            shot.lastError = beatRes.error;
            _saveManifest();
            emit shotUpdated(shotIndex);
            co_return false;
        }
        shot.videoPath = beatRes.path;
        shot.trimmedVideoPath = beatRes.path;
        shot.attemptsUsed = qMax(1, shot.attemptsUsed + 1);
        shot.state = QStringLiteral("APPROVED");
        _saveManifest();
        emit shotUpdated(shotIndex);
        co_return true;
    }

    if (shot.generationMode == QLatin1String("website_capture"))
    {
        shot.state = QStringLiteral("GENERATING");
        _saveManifest();
        emit shotUpdated(shotIndex);

        const QString destMp4 = shotDir.absoluteFilePath(QStringLiteral("%1_website.mp4").arg(shot.shotId));
        emit progress(tr("[%1] Recording real website beat (%2)...").arg(shot.shotId, shotProductUrl));
        const auto capRes = co_await UpgradeOverlayComposer::captureWebsiteClip(
            shotProductUrl, destMp4, shot.targetEditDurationSec);
        m_running = false;
        if (!capRes.error.isEmpty() || !QFileInfo::exists(capRes.outputPath))
        {
            shot.state = QStringLiteral("ESCALATED");
            shot.lastError = capRes.error;
            _saveManifest();
            emit shotUpdated(shotIndex);
            co_return false;
        }
        shot.videoPath = capRes.outputPath;
        shot.trimmedVideoPath = capRes.outputPath;
        shot.attemptsUsed = qMax(1, shot.attemptsUsed + 1);
        shot.state = QStringLiteral("APPROVED");
        _saveManifest();
        emit shotUpdated(shotIndex);
        co_return true;
    }

    // Video backend generation (default: Google Flow) with retry budget & structured QA repair
    const QString genId = m_state.generatorId.isEmpty() ? QStringLiteral("google-flow-browser") : m_state.generatorId;
    AbstractVideoGenerator *generator = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(genId);
    if (!generator)
    {
        shot.state = QStringLiteral("ESCALATED");
        shot.lastError = tr("Video generator '%1' is not available.").arg(genId);
        m_running = false;
        _saveManifest();
        emit shotUpdated(shotIndex);
        co_return false;
    }

    // Start directly in frames_to_video on Attempt 1 whenever an approved start keyframe already exists!
    // Sending raw ingredients_to_video when a composed startFramePath is ready ignores Frame 0 and pulls
    // vendor-photo backgrounds / wrong faces, wasting Attempt 1 credits and time before switching to frames_to_video.
    if (shot.generationMode == QLatin1String("ingredients_to_video")
        && !shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
    {
        shot.generationMode = QStringLiteral("frames_to_video");
        emit progress(tr("[%1] Using frames_to_video from Attempt 1 to lock Frame 1 onto approved start keyframe (prevents vendor-photo background bleed).")
                          .arg(shot.shotId));
        _saveManifest();
        emit shotUpdated(shotIndex);
    }

    while (shot.attemptsUsed < shot.maxAttempts && !m_cancelled)
    {
        const int attemptNum = shot.attemptsUsed + 1;
        shot.state = QStringLiteral("GENERATING");
        shot.lastError.clear();
        _saveManifest();
        emit shotUpdated(shotIndex);

        QVariantMap settings = generationSettings ? generationSettings->settingsFor(genId) : QVariantMap{};
        settings.insert(QStringLiteral("videoFormatLabel"), m_state.videoFormatLabel);
        settings.insert(QStringLiteral("durationSec"), qBound(3, shot.generationDurationSec, 15));
        if (!m_state.flowModel.trimmed().isEmpty())
        {
            settings.insert(QStringLiteral("veoModel"), m_state.flowModel.trimmed());
        }
        if (!m_state.flowResolution.trimmed().isEmpty())
        {
            settings.insert(QStringLiteral("resolution"), m_state.flowResolution.trimmed());
        }

        QStringList inputImages;
        if (shot.generationMode == QLatin1String("start_end_frames"))
        {
            settings.insert(QStringLiteral("imageInputMode"), QStringLiteral("start_end_frames"));
            if (!shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
                inputImages << shot.startFramePath;
            if (!shot.endFramePath.isEmpty() && QFileInfo::exists(shot.endFramePath))
                inputImages << shot.endFramePath;
        }
        else if (shot.generationMode == QLatin1String("ingredients_to_video"))
        {
            settings.insert(QStringLiteral("imageInputMode"), QStringLiteral("ingredients"));
            if (!m_state.bible.characterImagePath.isEmpty() && QFileInfo::exists(m_state.bible.characterImagePath))
                inputImages << m_state.bible.characterImagePath;
            for (const QString &p : shotRealProductImages)
            {
                if (QFileInfo::exists(p) && !inputImages.contains(p) && inputImages.size() < 3)
                    inputImages << p;
            }
            if (inputImages.isEmpty() && !shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
                inputImages << shot.startFramePath;
        }
        else if (shot.generationMode == QLatin1String("extend_previous") && shotIndex > 0)
        {
            const auto &prevShot = m_state.shots[shotIndex - 1];
            if (!prevShot.conversationUrl.isEmpty())
            {
                settings.insert(QStringLiteral("chatMode"), QStringLiteral("conversation"));
                settings.insert(QStringLiteral("conversationUrl"), prevShot.conversationUrl);
                settings.insert(QStringLiteral("extensionDurationSec"), qBound(3, shot.generationDurationSec, 8));
            }
            else if (!shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
            {
                settings.insert(QStringLiteral("imageInputMode"), QStringLiteral("frames"));
                inputImages << shot.startFramePath;
            }
        }
        else
        {
            settings.insert(QStringLiteral("imageInputMode"), QStringLiteral("frames"));
            if (!shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
                inputImages << shot.startFramePath;
            else if (!shotRealProductImages.isEmpty() && QFileInfo::exists(shotRealProductImages.first()))
            {
                settings.insert(QStringLiteral("imageInputMode"), QStringLiteral("ingredients"));
                inputImages << shotRealProductImages.first();
            }
        }

        const QDir attemptDir(shotDir.absoluteFilePath(QStringLiteral("attempt_%1").arg(attemptNum)));
        attemptDir.mkpath(QStringLiteral("."));

        emit progress(tr("[%1] Attempt %2/%3 — Generating %4s clip (%5) via %6...")
                          .arg(shot.shotId)
                          .arg(attemptNum)
                          .arg(shot.maxAttempts)
                          .arg(shot.generationDurationSec)
                          .arg(shot.generationMode, generator->getName()));
        _emitShotSubProgress(1, tr("[%1] Generating %2s clip (attempt %3/%4) via %5...")
                                    .arg(shot.shotId).arg(shot.generationDurationSec)
                                    .arg(attemptNum).arg(shot.maxAttempts).arg(generator->getName()));

        QString composedVideoPrompt = shot.videoPrompt.trimmed();
        if (m_state.enableSpokenDialogue)
        {
            const QString spoken = shot.spokenDialogue.trimmed();
            const QString lang = m_state.dialogueLanguage.isEmpty()
                ? QStringLiteral("English (US)")
                : m_state.dialogueLanguage;
            if (!spoken.isEmpty())
            {
                const StoryCharacter speaker = m_state.bible.findCharacterById(shot.speakerId);
                const QString speakerLabel = !speaker.name.isEmpty()
                    ? speaker.name
                    : (!shot.speakerId.trimmed().isEmpty() ? shot.speakerId.trimmed() : QStringLiteral("The protagonist"));
                const QString voiceClause = !speaker.voiceProfile.isEmpty()
                    ? QStringLiteral(" (%1)").arg(speaker.voiceProfile)
                    : QString{};
                const QString dirClause = !shot.voiceDirection.trimmed().isEmpty()
                    ? QStringLiteral(", delivery: %1").arg(shot.voiceDirection.trimmed())
                    : QString{};
                composedVideoPrompt += QStringLiteral(
                    " Spoken dialogue & natural synchronized lip-sync (%1): %2%3 speaks clearly on camera%4, "
                    "saying verbatim: \"%5\" Clean prestige TV-drama dialogue audio; keep background ambiance subtle so every word is crisp and intelligible.")
                    .arg(lang, speakerLabel, voiceClause, dirClause, spoken);
            }
            else
            {
                composedVideoPrompt += QStringLiteral(
                    " Ambient cinematic sound only (soft room acoustics, footsteps, subtle dramatic atmosphere) — zero spoken dialogue or voice murmur.");
            }
        }
        const QString promptToSend = ensureVideoPrompt(composedVideoPrompt, m_state.videoFormatLabel);
        m_usedVideoGeneratorInSession = true;
        AbstractVideoGenerator::Result genRes;
        genRes = co_await generator->generate(promptToSend, inputImages, attemptDir.absolutePath(), settings);

        shot.attemptsUsed = attemptNum;
        ++m_state.totalGenerationAttempts;
        if (genRes.creditsUsed >= 0)
        {
            shot.creditsUsed += genRes.creditsUsed;
            m_state.totalCreditsUsed += genRes.creditsUsed;
        }
        if (!genRes.conversationUrl.isEmpty())
        {
            shot.conversationUrl = genRes.conversationUrl;
        }

        if (m_cancelled)
        {
            shot.state = QStringLiteral("ASSETS_APPROVED");
            _saveManifest();
            m_running = false;
            co_return false;
        }

        if (genRes.quotaExceeded || isQuotaMessage(genRes.errorMessage))
        {
            m_lastShotQuotaPaused = true;
            shot.lastError = genRes.errorMessage;
            shot.state = QStringLiteral("ASSETS_APPROVED");
            _saveManifest();
            emit shotUpdated(shotIndex);
            m_running = false;
            emit paused(tr("Paused at %1: %2").arg(shot.shotId, genRes.errorMessage));
            co_return false;
        }

        if (genRes.videoPath.isEmpty() || !QFileInfo::exists(genRes.videoPath))
        {
            shot.lastError = genRes.errorMessage.isEmpty() ? tr("Video backend produced no file.") : genRes.errorMessage;
            emit progress(tr("[%1] Generation attempt %2 failed: %3").arg(shot.shotId).arg(attemptNum).arg(shot.lastError));
            if (!genRes.retryable)
            {
                shot.state = QStringLiteral("ESCALATED");
                _saveManifest();
                emit shotUpdated(shotIndex);
                m_running = false;
                co_return false;
            }
            if (genRes.rejected)
            {
                shot.videoPrompt += QStringLiteral(" Tasteful luxury fashion editorial, smooth natural movement.");
            }
            _saveManifest();
            continue;
        }

        // If native Flow Extend returned a combined timeline, isolate the new segment cleanly
        QString candidateClip = genRes.videoPath;
        if (shot.generationMode == QLatin1String("extend_previous") && shotIndex > 0)
        {
            const QString prevClip = m_state.shots[shotIndex - 1].effectiveClipPath();
            if (!prevClip.isEmpty() && QFileInfo::exists(prevClip))
            {
                const auto cont = co_await VideoClipProcessing::prepareContinuation(
                    candidateClip, prevClip, double(shot.generationDurationSec));
                if (cont.error.isEmpty() && !cont.path.isEmpty() && QFileInfo::exists(cont.path))
                {
                    candidateClip = cont.path;
                }
            }
        }

        shot.videoPath = candidateClip;
        shot.state = QStringLiteral("UNDER_REVIEW");
        _saveManifest();
        emit shotUpdated(shotIndex);

        emit progress(tr("[%1] Running structured Vision QA & continuity review (attempt %2/%3)...")
                          .arg(shot.shotId).arg(attemptNum).arg(shot.maxAttempts));
        _emitShotSubProgress(2, tr("[%1] Vision QA reviewing clip (attempt %2/%3)...")
                                    .arg(shot.shotId).arg(attemptNum).arg(shot.maxAttempts));

        const ShotReview review = co_await _reviewShot(shot, attemptNum, candidateClip, shotDir.absolutePath(), decisionCli);
        shot.reviews.append(review);
        for (const auto &d : review.defects)
        {
            m_state.defectCounts[d.code] = m_state.defectCounts.value(d.code, 0) + 1;
        }

        if (review.status == QLatin1String("APPROVED"))
        {
            shot.state = QStringLiteral("APPROVED");
            if (attemptNum == 1)
            {
                ++m_state.firstAttemptApprovedShots;
            }
            emit progress(tr("[%1] APPROVED (product=%2, character=%3, motion=%4, narrative=%5) — %6")
                              .arg(shot.shotId)
                              .arg(review.productAccuracy)
                              .arg(review.characterConsistency)
                              .arg(review.motionQuality)
                              .arg(review.narrativeExecution)
                              .arg(review.summary));
            shot.humanApproved = false;
            const QString lfPath = shotDir.absoluteFilePath(QStringLiteral("last_frame.png"));
            const QString extracted = co_await extractLastFrame(candidateClip, lfPath);
            if (!extracted.isEmpty())
            {
                shot.lastFrameImagePath = extracted;
            }
            _saveManifest();
            emit shotUpdated(shotIndex);
            _emitShotSubProgress(3, tr("[%1] Clip approved!").arg(shot.shotId));
            m_running = false;
            co_return true;
        }

        // Deterministic Repair: TRIM_END before spending another generation!
        if (review.repairAction == QLatin1String("TRIM_END") && review.trimToSec >= 1.8)
        {
            const QString trimmedCopy = shotDir.absoluteFilePath(QStringLiteral("%1_trimmed_a%2.mp4").arg(shot.shotId).arg(attemptNum));
            QFile::remove(trimmedCopy);
            if (QFile::copy(candidateClip, trimmedCopy))
            {
                const auto trimRes = co_await VideoClipProcessing::trimHead(trimmedCopy, review.trimToSec);
                if (trimRes.error.isEmpty() && QFileInfo::exists(trimRes.path))
                {
                    shot.trimmedVideoPath = trimRes.path;
                    shot.targetEditDurationSec = qMin(shot.targetEditDurationSec, review.trimToSec);
                    shot.state = QStringLiteral("APPROVED");
                    shot.humanApproved = false;
                    const QString lfPath = shotDir.absoluteFilePath(QStringLiteral("last_frame.png"));
                    const QString extracted = co_await extractLastFrame(trimRes.path, lfPath);
                    if (!extracted.isEmpty())
                    {
                        shot.lastFrameImagePath = extracted;
                    }
                    emit progress(tr("[%1] Repaired deterministically via TRIM_END to %2s (saved a retry!).")
                                      .arg(shot.shotId, QString::number(review.trimToSec, 'f', 1)));
                    _saveManifest();
                    emit shotUpdated(shotIndex);
                    m_running = false;
                    co_return true;
                }
            }
        }

        // Otherwise repair according to contract if attempts remain
        shot.lastError = review.summary.isEmpty() ? review.repairInstruction : review.summary;
        emit progress(tr("[%1] REJECTED (%2) — repair=%3: %4")
                          .arg(shot.shotId,
                               review.summary,
                               review.repairAction,
                               review.repairInstruction));

        if (attemptNum >= shot.maxAttempts || review.repairAction == QLatin1String("ESCALATE"))
        {
            shot.state = QStringLiteral("ESCALATED");
            if (!candidateClip.isEmpty() && QFileInfo::exists(candidateClip))
            {
                const QString lfPath = shotDir.absoluteFilePath(QStringLiteral("last_frame.png"));
                const QString extracted = co_await extractLastFrame(candidateClip, lfPath);
                if (!extracted.isEmpty())
                {
                    shot.lastFrameImagePath = extracted;
                }
            }
            _saveManifest();
            emit shotUpdated(shotIndex);
            m_running = false;
            if (m_batchProgressTotal == 0)
            {
                emit paused(tr("%1 escalated after %2 attempt(s): %3. Approve manually, trim, or edit & retry.")
                                .arg(shot.shotId).arg(attemptNum).arg(shot.lastError));
            }
            co_return false;
        }

        shot.state = QStringLiteral("REPAIRING");

        // Auto-anchor upgrade: if an ingredients_to_video shot drifted or failed to lock Frame 1
        // and an approved startFramePath exists, automatically promote to frames_to_video for the retry!
        if (shot.generationMode == QLatin1String("ingredients_to_video")
            && !shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
        {
            bool wantsAnchoredStart = review.repairInstruction.contains(QLatin1String("anchor"), Qt::CaseInsensitive)
                || review.repairInstruction.contains(QLatin1String("ref_start_frame"), Qt::CaseInsensitive)
                || review.summary.contains(QLatin1String("unanchored"), Qt::CaseInsensitive)
                || review.summary.contains(QLatin1String("ref_start_frame"), Qt::CaseInsensitive);
            for (const auto &d : review.defects)
            {
                if (d.code == QLatin1String("CHARACTER_DRIFT")
                    || d.code == QLatin1String("BACKGROUND_DRIFT")
                    || d.code == QLatin1String("PRODUCT_GEOMETRY_DRIFT"))
                {
                    wantsAnchoredStart = true;
                    break;
                }
            }
            if (wantsAnchoredStart)
            {
                shot.generationMode = QStringLiteral("frames_to_video");
                emit progress(tr("[%1] Auto-switched mode from ingredients_to_video → frames_to_video to strictly anchor Frame 1 onto approved start frame.")
                                  .arg(shot.shotId));
            }
        }

        _saveManifest();
        emit shotUpdated(shotIndex);

        if (review.repairAction == QLatin1String("REBUILD_START_FRAME") && imageCli)
        {
            if (!review.repairInstruction.isEmpty())
            {
                shot.startFramePrompt = shot.startFramePrompt.trimmed()
                    + QStringLiteral(" Repair requirement: %1").arg(review.repairInstruction);
            }
            emit progress(tr("[%1] Rebuilding starting frame from exact SKU & Production Bible...").arg(shot.shotId));
            // Temporarily clear m_running for nested asset rebuild
            m_running = false;
            const bool rebuilt = co_await generateAssets(projectDir, imageCli, decisionCli, true, shotIndex);
            m_running = true;
            if (!rebuilt)
            {
                shot.state = QStringLiteral("ESCALATED");
                _saveManifest();
                emit shotUpdated(shotIndex);
                m_running = false;
                co_return false;
            }
        }
        else if (review.repairAction == QLatin1String("SIMPLIFY_SHOT")
                 || review.repairAction == QLatin1String("REDESIGN_SHOT"))
        {
            const QString fix = review.repairInstruction.isEmpty()
                ? QStringLiteral("Use a calmer, poised stationary/slow-step pose with gentle slow camera glide while preserving the exact catalog shoes and emotional beat.")
                : review.repairInstruction;
            shot.videoPrompt = QStringLiteral("%1 Simplified motion guidance: %2").arg(shot.videoPrompt.trimmed(), fix);
        }
        // RETRY_SAME leaves prompt & frames untouched
        _saveManifest();
    }

    shot.state = QStringLiteral("ESCALATED");
    _saveManifest();
    emit shotUpdated(shotIndex);
    m_running = false;
    co_return false;
}

QCoro::Task<bool> StoryProductionWorkflow::runProduction(QString projectDir,
                                                         TableGenerationSettings *generationSettings,
                                                         AbstractCli *decisionCli,
                                                         AbstractCli *imageCli,
                                                         bool teaserOnly,
                                                         bool respectHumanGate,
                                                         bool continueOnEscalation)
{
    if (m_state.shots.isEmpty())
    {
        emit progress(tr("No shots planned yet."));
        co_return false;
    }
    const int limit = teaserOnly
        ? qMin<int>(m_state.effectiveTeaserLastShotIndex() + 1, m_state.shots.size())
        : int(m_state.shots.size());
    const bool hitlActive = respectHumanGate
        && (m_state.humanInTheLoop || m_state.humanReviewMode == QLatin1String("per_clip"));
    int generatedCount = 0;
    int escalatedCount = 0;

    struct BatchGuard
    {
        StoryProductionWorkflow *wf;
        TableGenerationSettings *settings;
        explicit BatchGuard(StoryProductionWorkflow *w, TableGenerationSettings *s)
            : wf(w), settings(s) { ++wf->m_videoSessionDepth; }
        ~BatchGuard()
        {
            wf->m_batchProgressBase = -1;
            wf->m_batchProgressTotal = 0;
            if (--wf->m_videoSessionDepth <= 0)
            {
                wf->m_videoSessionDepth = 0;
                if (wf->m_usedVideoGeneratorInSession)
                {
                    wf->m_usedVideoGeneratorInSession = false;
                    wf->_closeGeneratorBrowserIfConfigured(settings);
                }
            }
        }
    } batchGuard(this, generationSettings);
    m_batchProgressTotal = qMax(1, limit);

    for (int i = 0; i < limit; ++i)
    {
        m_batchProgressBase = i;
        if (m_cancelled)
        {
            co_return false;
        }
        const auto &cur = m_state.shots[i];
        const bool hasValidClip = !cur.effectiveClipPath().isEmpty()
            && QFileInfo::exists(cur.effectiveClipPath());
        if (cur.state == QLatin1String("APPROVED") && hasValidClip)
        {
            _emitShotSubProgress(3, tr("[%1] Already approved (%2/%3)").arg(cur.shotId).arg(i + 1).arg(limit));
            if (hitlActive && !cur.humanApproved)
            {
                // Already generated by AI QA, waiting for human visual confirmation before proceeding
                if (cur.lastFrameImagePath.isEmpty() || !QFileInfo::exists(cur.lastFrameImagePath))
                {
                    const QString lfPath = QFileInfo(cur.effectiveClipPath()).absolutePath()
                        + QStringLiteral("/last_frame.png");
                    const QString extracted = co_await extractLastFrame(cur.effectiveClipPath(), lfPath);
                    if (!extracted.isEmpty())
                    {
                        m_state.shots[i].lastFrameImagePath = extracted;
                        _saveManifest();
                    }
                }
                emit shotReadyForHumanReview(i);
                emit paused(tr("Human review required for %1: check visual style continuity & upgrade effect, then click Confirm & Continue.")
                                .arg(cur.shotId));
                co_return false;
            }
            continue;
        }
        if (continueOnEscalation && cur.state == QLatin1String("ESCALATED") && hasValidClip)
        {
            // Already has its best attempt playable on disk — keep moving in continuous mode unless user resets/queues a fix
            ++escalatedCount;
            _emitShotSubProgress(3, tr("[%1] Flagged for your feedback (%2/%3)").arg(cur.shotId).arg(i + 1).arg(limit));
            continue;
        }
        const bool ok = co_await produceSingleShot(i, projectDir, generationSettings, decisionCli, imageCli, false);
        if (!ok)
        {
            if (m_cancelled || m_lastShotQuotaPaused || !continueOnEscalation)
            {
                if (!m_cancelled && !m_lastShotQuotaPaused)
                {
                    emit paused(tr("%1 escalated after %2 attempt(s): %3. Approve manually, trim, or edit & retry.")
                                    .arg(m_state.shots[i].shotId)
                                    .arg(m_state.shots[i].attemptsUsed)
                                    .arg(m_state.shots[i].lastError));
                }
                co_return false;
            }
            // Continuous mode: keep the best clip on disk, flag this shot for human batch feedback,
            // and continue generating the remaining clips uninterrupted!
            ++escalatedCount;
            emit progress(tr("⚠ [%1] Flagged for your feedback (%2) — continuing remaining clips so you can review everything at once!")
                              .arg(m_state.shots[i].shotId, m_state.shots[i].lastError));
            _emitShotSubProgress(3, tr("[%1] Flagged for feedback — moving to next clip...").arg(m_state.shots[i].shotId));
            continue;
        }
        ++generatedCount;
        // Extract ending frame for side-by-side continuity inspection with the next shot
        const QString effClip = m_state.shots[i].effectiveClipPath();
        if (!effClip.isEmpty() && QFileInfo::exists(effClip))
        {
            const QString lfPath = QFileInfo(effClip).absolutePath() + QStringLiteral("/last_frame.png");
            const QString extracted = co_await extractLastFrame(effClip, lfPath);
            if (!extracted.isEmpty())
            {
                m_state.shots[i].lastFrameImagePath = extracted;
                _saveManifest();
                emit shotUpdated(i);
            }
        }
        if (hitlActive)
        {
            m_state.shots[i].humanApproved = false;
            _saveManifest();
            emit shotUpdated(i);
            emit shotReadyForHumanReview(i);
            emit paused(tr("Paused after %1 for Human-in-the-Loop check: verify clip-to-clip style continuity and optional upgrade effect, then click Confirm & Continue.")
                            .arg(m_state.shots[i].shotId));
            co_return false;
        }
    }
    if (teaserOnly)
    {
        m_state.teaserCompleted = true;
        _saveManifest();
    }
    if (respectHumanGate && !hitlActive && m_state.humanReviewMode == QLatin1String("batch"))
    {
        emit batchReviewReady(generatedCount + escalatedCount);
    }
    co_return true;
}

QCoro::Task<bool> StoryProductionWorkflow::runPart2Production(QString projectDir,
                                                              TableGenerationSettings *generationSettings,
                                                              AbstractCli *decisionCli,
                                                              AbstractCli *imageCli,
                                                              bool respectHumanGate,
                                                              bool continueOnEscalation)
{
    if (m_state.shots.isEmpty())
    {
        emit progress(tr("No shots planned yet."));
        co_return false;
    }
    const int part1End = m_state.part1LastShotIndex();
    const int startIdx = part1End + 1;
    if (startIdx >= m_state.shots.size())
    {
        emit progress(tr("No Part 2 shots exist after Part 1 (adjust 'Part 1 ends after shot #' or add shots)."));
        co_return false;
    }

    // Seamlessly anchor Part 2's opening shot to Part 1's last ending frame if it has no custom frame yet!
    if (part1End >= 0 && part1End < m_state.shots.size())
    {
        auto &lastPart1 = m_state.shots[part1End];
        if ((lastPart1.lastFrameImagePath.isEmpty() || !QFileInfo::exists(lastPart1.lastFrameImagePath))
            && !lastPart1.effectiveClipPath().isEmpty() && QFileInfo::exists(lastPart1.effectiveClipPath()))
        {
            const QString lf = QFileInfo(lastPart1.effectiveClipPath()).absolutePath() + QStringLiteral("/last_frame.png");
            const QString ext = co_await extractLastFrame(lastPart1.effectiveClipPath(), lf);
            if (!ext.isEmpty())
            {
                lastPart1.lastFrameImagePath = ext;
            }
        }
        auto &firstPart2 = m_state.shots[startIdx];
        if ((firstPart2.startFramePath.isEmpty() || !QFileInfo::exists(firstPart2.startFramePath))
            && !lastPart1.lastFrameImagePath.isEmpty() && QFileInfo::exists(lastPart1.lastFrameImagePath))
        {
            firstPart2.startFramePath = lastPart1.lastFrameImagePath;
            firstPart2.startFrameApproved = true;
            if (firstPart2.state == QLatin1String("PLANNED"))
            {
                firstPart2.state = QStringLiteral("ASSETS_APPROVED");
            }
            emit progress(tr("[%1] Anchored Part 2 opening frame directly to Part 1 ending frame (%2) for seamless continuity.")
                              .arg(firstPart2.shotId, lastPart1.shotId));
            _saveManifest();
            emit shotUpdated(startIdx);
        }
    }

    const bool hitlActive = respectHumanGate
        && (m_state.humanInTheLoop || m_state.humanReviewMode == QLatin1String("per_clip"));
    int generatedCount = 0;
    int escalatedCount = 0;
    struct BatchGuard2
    {
        StoryProductionWorkflow *wf;
        TableGenerationSettings *settings;
        explicit BatchGuard2(StoryProductionWorkflow *w, TableGenerationSettings *s)
            : wf(w), settings(s) { ++wf->m_videoSessionDepth; }
        ~BatchGuard2()
        {
            wf->m_batchProgressBase = -1;
            wf->m_batchProgressTotal = 0;
            if (--wf->m_videoSessionDepth <= 0)
            {
                wf->m_videoSessionDepth = 0;
                if (wf->m_usedVideoGeneratorInSession)
                {
                    wf->m_usedVideoGeneratorInSession = false;
                    wf->_closeGeneratorBrowserIfConfigured(settings);
                }
            }
        }
    } batchGuard2(this, generationSettings);
    const int part2Count = qMax(1, int(m_state.shots.size()) - startIdx);
    m_batchProgressTotal = part2Count;

    for (int i = startIdx; i < m_state.shots.size(); ++i)
    {
        m_batchProgressBase = i - startIdx;
        if (m_cancelled)
        {
            co_return false;
        }
        const auto &cur = m_state.shots[i];
        const bool hasValidClip = !cur.effectiveClipPath().isEmpty()
            && QFileInfo::exists(cur.effectiveClipPath());
        if (cur.state == QLatin1String("APPROVED") && hasValidClip)
        {
            _emitShotSubProgress(3, tr("[%1] Already approved").arg(cur.shotId));
            if (hitlActive && !cur.humanApproved)
            {
                emit shotReadyForHumanReview(i);
                emit paused(tr("Human review required for Part 2 shot %1.").arg(cur.shotId));
                co_return false;
            }
            continue;
        }
        if (continueOnEscalation && cur.state == QLatin1String("ESCALATED") && hasValidClip)
        {
            ++escalatedCount;
            _emitShotSubProgress(3, tr("[%1] Flagged for your feedback").arg(cur.shotId));
            continue;
        }
        const bool ok = co_await produceSingleShot(i, projectDir, generationSettings, decisionCli, imageCli, false);
        if (!ok)
        {
            if (m_cancelled || m_lastShotQuotaPaused || !continueOnEscalation)
            {
                if (!m_cancelled && !m_lastShotQuotaPaused)
                {
                    emit paused(tr("%1 escalated after %2 attempt(s): %3. Approve manually, trim, or edit & retry.")
                                    .arg(m_state.shots[i].shotId)
                                    .arg(m_state.shots[i].attemptsUsed)
                                    .arg(m_state.shots[i].lastError));
                }
                co_return false;
            }
            ++escalatedCount;
            emit progress(tr("⚠ [%1] Flagged for your feedback (%2) — continuing remaining Part 2 clips!")
                              .arg(m_state.shots[i].shotId, m_state.shots[i].lastError));
            _emitShotSubProgress(3, tr("[%1] Flagged for feedback — moving to next clip...").arg(m_state.shots[i].shotId));
            continue;
        }
        ++generatedCount;
        const QString effClip = m_state.shots[i].effectiveClipPath();
        if (!effClip.isEmpty() && QFileInfo::exists(effClip))
        {
            const QString lfPath = QFileInfo(effClip).absolutePath() + QStringLiteral("/last_frame.png");
            const QString extracted = co_await extractLastFrame(effClip, lfPath);
            if (!extracted.isEmpty())
            {
                m_state.shots[i].lastFrameImagePath = extracted;
                _saveManifest();
                emit shotUpdated(i);
            }
        }
        if (hitlActive)
        {
            m_state.shots[i].humanApproved = false;
            _saveManifest();
            emit shotUpdated(i);
            emit shotReadyForHumanReview(i);
            emit paused(tr("Paused after Part 2 shot %1 for Dev/Practice continuity review.").arg(m_state.shots[i].shotId));
            co_return false;
        }
    }
    if (respectHumanGate && !hitlActive && m_state.humanReviewMode == QLatin1String("batch"))
    {
        emit batchReviewReady(generatedCount + escalatedCount);
    }
    co_return true;
}

QCoro::Task<bool> StoryProductionWorkflow::patchFailedShot(int shotIndex,
                                                           QString projectDir,
                                                           TableGenerationSettings *generationSettings,
                                                           AbstractCli *decisionCli,
                                                           AbstractCli *imageCli,
                                                           QString fixInstruction,
                                                           bool rebuildStartFrame)
{
    if (shotIndex < 0 || shotIndex >= m_state.shots.size())
    {
        co_return false;
    }
    struct PatchSessionGuard
    {
        StoryProductionWorkflow *wf;
        TableGenerationSettings *settings;
        explicit PatchSessionGuard(StoryProductionWorkflow *w, TableGenerationSettings *s)
            : wf(w), settings(s) { ++wf->m_videoSessionDepth; }
        ~PatchSessionGuard()
        {
            if (--wf->m_videoSessionDepth <= 0)
            {
                wf->m_videoSessionDepth = 0;
                if (wf->m_usedVideoGeneratorInSession)
                {
                    wf->m_usedVideoGeneratorInSession = false;
                    wf->_closeGeneratorBrowserIfConfigured(settings);
                }
            }
        }
    } patchGuard(this, generationSettings);

    auto &shot = m_state.shots[shotIndex];
    const QString cleanFix = fixInstruction.trimmed();
    shot.humanApproved = false;
    shot.humanNote = cleanFix;
    if (!cleanFix.isEmpty())
    {
        shot.videoPrompt = shot.videoPrompt.trimmed()
            + QStringLiteral(" Human surgical fix instruction: %1").arg(cleanFix);
        if (rebuildStartFrame)
        {
            shot.startFramePrompt = shot.startFramePrompt.trimmed()
                + QStringLiteral(" Human fix requirement: %1").arg(cleanFix);
        }
        if (recordHumanStoryLesson(projectDir.isEmpty() ? m_manifestPath : projectDir, cleanFix))
        {
            emit progress(tr("📚 Saved human feedback into workspace prompt_lessons.md for future Story Videos & Vision QA."));
        }
    }
    shot.attemptsUsed = 0;
    shot.videoPath.clear();
    shot.trimmedVideoPath.clear();
    shot.previewWithOverlayPath.clear();
    shot.lastFrameImagePath.clear();
    shot.lastError.clear();
    _saveManifest();
    emit shotUpdated(shotIndex);

    if (rebuildStartFrame && imageCli)
    {
        emit progress(tr("[%1] Rebuilding start keyframe with human fix before regenerating ONLY this shot...").arg(shot.shotId));
        const bool okKf = co_await generateAssets(projectDir, imageCli, decisionCli, true, shotIndex);
        if (!okKf)
        {
            co_return false;
        }
    }
    emit progress(tr("[%1] Regenerating ONLY this failed shot (all other shots untouched)...").arg(shot.shotId));
    const bool ok = co_await produceSingleShot(shotIndex, projectDir, generationSettings, decisionCli, imageCli, true);
    if (ok && shotIndex >= 0 && shotIndex < m_state.shots.size())
    {
        const QString effClip = m_state.shots[shotIndex].effectiveClipPath();
        if (!effClip.isEmpty() && QFileInfo::exists(effClip))
        {
            const QString lfPath = QFileInfo(effClip).absolutePath() + QStringLiteral("/last_frame.png");
            const QString extracted = co_await extractLastFrame(effClip, lfPath);
            if (!extracted.isEmpty())
            {
                m_state.shots[shotIndex].lastFrameImagePath = extracted;
            }
        }
        m_state.shots[shotIndex].humanFeedbackAction.clear();
        m_state.shots[shotIndex].humanRebuildStartFrame = false;
        m_state.shots[shotIndex].humanRechainNextClip = false;
        _saveManifest();
        emit shotUpdated(shotIndex);
    }
    co_return ok;
}

QCoro::Task<QString> StoryProductionWorkflow::assembleVideo(QString projectDir,
                                                            QString outputVideoPath,
                                                            bool teaserOnly)
{
    co_return co_await assembleVideoScope(
        projectDir, outputVideoPath,
        teaserOnly ? AssemblyScope::Part1Only : AssemblyScope::FullCombined);
}

QCoro::Task<QString> StoryProductionWorkflow::assembleVideoScope(QString projectDir,
                                                                 QString outputVideoPath,
                                                                 AssemblyScope scope)
{
    m_running = true;
    emit progressChanged(0, 4, tr("Step 1/4 — Preparing & trimming approved shots..."));
    const QDir asmDir(QDir(projectDir).absoluteFilePath(QStringLiteral("story_assembly")));
    asmDir.mkpath(QStringLiteral("."));

    const int part1End = m_state.part1LastShotIndex();
    int startIdx = 0;
    int endIdxExclusive = int(m_state.shots.size());
    if (scope == AssemblyScope::Part1Only)
    {
        startIdx = 0;
        endIdxExclusive = qMin<int>(part1End + 1, m_state.shots.size());
    }
    else if (scope == AssemblyScope::Part2Only)
    {
        startIdx = qMin<int>(part1End + 1, m_state.shots.size());
        endIdxExclusive = int(m_state.shots.size());
    }

    QStringList clipPaths;
    QList<UpgradeOverlayComposer::UpgradeOverlaySpec> upgradeCards;
    QList<UpgradeOverlayComposer::TextCue> textCues;
    QList<UpgradeOverlayComposer::MoodSegment> moodSegments;
    QStringList voLines;
    double timelineCursor = 0.0;

    for (int i = startIdx; i < endIdxExclusive; ++i)
    {
        const ShotContract &shot = m_state.shots[i];
        const QString src = shot.effectiveClipPath();
        if (src.isEmpty() || !QFileInfo::exists(src))
        {
            continue;
        }
        const bool hasSpokenDialogue = !shot.spokenDialogue.trimmed().isEmpty();
        const bool alreadyExplicitlyTrimmed = !shot.trimmedVideoPath.isEmpty() && QFileInfo::exists(shot.trimmedVideoPath);
        QString editClip = asmDir.absoluteFilePath(QStringLiteral("%1_edit.mp4").arg(shot.shotId));
        QFile::remove(editClip);
        if (!QFile::copy(src, editClip))
        {
            editClip = src;
        }
        else if (!hasSpokenDialogue && !alreadyExplicitlyTrimmed && shot.targetEditDurationSec >= 0.8)
        {
            // Silent / visual-only beats may be tightened to targetEditDurationSec.
            // Spoken-dialogue clips MUST keep their full natural 6s audio ending so
            // the final word is never cut off (explicit human/QA trims already live
            // in shot.trimmedVideoPath via effectiveClipPath()).
            const auto trimRes = co_await VideoClipProcessing::trimHead(editClip, shot.targetEditDurationSec);
            if (trimRes.error.isEmpty() && QFileInfo::exists(trimRes.path))
            {
                editClip = trimRes.path;
            }
        }
        const auto clipInfo = co_await VideoClipProcessing::gradeClipMotion(editClip, false);
        const double clipDur = clipInfo.durationSec > 0.2 ? clipInfo.durationSec : shot.targetEditDurationSec;

        if (m_state.upgradeOverlay.enabled && shot.triggerUpgradeOverlay)
        {
            bool isInventedProp = false;
            UpgradeOverlayComposer::UpgradeOverlaySpec card = buildUpgradeOverlayForShot(m_state, shot, &isInventedProp);
            if (!isInventedProp && card.enabled)
            {
                card.triggerTimeSec = timelineCursor + 0.25;
                upgradeCards.append(card);
            }
        }
        const QString captionText = !shot.subtitleText.trimmed().isEmpty()
            ? shot.subtitleText.trimmed()
            : (m_state.enableSpokenDialogue ? shot.spokenDialogue.trimmed() : QString{});
        if (m_state.enableSubtitles && !captionText.isEmpty())
        {
            UpgradeOverlayComposer::TextCue cue;
            cue.text = captionText;
            cue.startSec = timelineCursor + 0.15;
            cue.endSec = qMax(cue.startSec + 0.6, timelineCursor + clipDur - 0.15);
            cue.placement = (i == startIdx && !m_state.enableSpokenDialogue) ? QStringLiteral("hook") : QStringLiteral("subtitle");
            textCues.append(cue);
        }
        if (!shot.voiceOverLine.trimmed().isEmpty())
        {
            voLines << shot.voiceOverLine.trimmed();
        }
        {
            UpgradeOverlayComposer::MoodSegment ms;
            ms.startSec = timelineCursor;
            ms.endSec = timelineCursor + clipDur;
            if (!shot.audioMood.trimmed().isEmpty())
            {
                ms.mood = shot.audioMood.trimmed().toLower();
            }
            else if (shot.triggerUpgradeOverlay || shot.narrativeFunction == QLatin1String("upgrade_reveal"))
            {
                ms.mood = QStringLiteral("upgrade");
            }
            else if (shot.narrativeFunction == QLatin1String("status_reversal") || shot.narrativeFunction == QLatin1String("payoff"))
            {
                ms.mood = QStringLiteral("triumph");
            }
            else if (shot.narrativeFunction == QLatin1String("discovery"))
            {
                ms.mood = QStringLiteral("resolve");
            }
            else
            {
                ms.mood = QStringLiteral("tension");
            }
            moodSegments.append(ms);
        }

        clipPaths << editClip;
        timelineCursor += clipDur;
    }

    if (clipPaths.isEmpty())
    {
        emit progress(tr("Cannot assemble: no approved shot clips found for this part."));
        m_running = false;
        co_return QString{};
    }

    // If upgrade overlay is enabled globally and no shot in this scope explicitly checked triggerUpgradeOverlay,
    // place it cleanly at the midpoint of the assembled video (except Part1Only if a Part 2 shot owns the reveal!).
    bool anyPart2OwnsReveal = false;
    if (scope == AssemblyScope::Part1Only)
    {
        for (int j = part1End + 1; j < m_state.shots.size(); ++j)
        {
            if (m_state.shots[j].triggerUpgradeOverlay)
            {
                anyPart2OwnsReveal = true;
                break;
            }
        }
    }
    if (m_state.upgradeOverlay.enabled && upgradeCards.isEmpty() && !anyPart2OwnsReveal)
    {
        UpgradeOverlayComposer::UpgradeOverlaySpec card = m_state.upgradeOverlay;
        card.triggerTimeSec = qMax(0.4, timelineCursor * 0.48);
        upgradeCards.append(card);
    }

    const QString mergedRaw = asmDir.absoluteFilePath(QStringLiteral("merged_raw.mp4"));
    emit progressChanged(1, 4, tr("Step 2/4 — Merging %1 clip(s) via FFmpeg...").arg(clipPaths.size()));
    emit progress(tr("Merging %1 approved shot(s) via FFmpeg...").arg(clipPaths.size()));
    const auto mergeRes = co_await VideoClipProcessing::merge(clipPaths, mergedRaw);
    if (!mergeRes.error.isEmpty() || !QFileInfo::exists(mergeRes.path))
    {
        emit progress(tr("Merge failed: %1").arg(mergeRes.error));
        m_running = false;
        co_return QString{};
    }

    // Optional local TTS voice-over if enabled and no pre-recorded VO audio provided
    QString effectiveVoPath = m_state.voiceOverAudioPath;
    if (m_state.enableVoiceOver && effectiveVoPath.isEmpty() && !voLines.isEmpty())
    {
        const QString synthVo = asmDir.absoluteFilePath(QStringLiteral("voiceover.wav"));
        const auto voRes = co_await UpgradeOverlayComposer::synthesizeVoiceOver(voLines.join(QStringLiteral(". ")), synthVo);
        if (voRes.error.isEmpty() && QFileInfo::exists(voRes.outputPath))
        {
            effectiveVoPath = voRes.outputPath;
            emit progress(tr("Synthesized voice-over narration track."));
        }
        else
        {
            emit progress(tr("Voice-over note: %1").arg(voRes.error));
        }
    }

    // Resolve background drama music: custom MP3/WAV file if provided, or built-in synthesized dynamic drama score
    QString effectiveMusicPath;
    if (m_state.musicPreset == QLatin1String("custom") || (!m_state.musicAudioPath.isEmpty() && QFileInfo::exists(m_state.musicAudioPath)))
    {
        if (!m_state.musicAudioPath.isEmpty() && QFileInfo::exists(m_state.musicAudioPath))
        {
            effectiveMusicPath = m_state.musicAudioPath;
        }
    }
    if (effectiveMusicPath.isEmpty()
        && !m_state.musicPreset.isEmpty()
        && m_state.musicPreset != QLatin1String("none")
        && m_state.musicPreset != QLatin1String("custom"))
    {
        const QString synthScore = asmDir.absoluteFilePath(QStringLiteral("drama_score.wav"));
        QString scoreErr;
        if (UpgradeOverlayComposer::synthesizeDramaScore(m_state.musicPreset, timelineCursor, moodSegments, synthScore, &scoreErr))
        {
            effectiveMusicPath = synthScore;
            emit progress(tr("Synthesized auto-ducked dramatic background score (%1, %2s).")
                              .arg(m_state.musicPreset, QString::number(timelineCursor, 'f', 1)));
        }
        else if (!scoreErr.isEmpty())
        {
            emit progress(tr("Music score note: %1").arg(scoreErr));
        }
    }

    UpgradeOverlayComposer::ComposeRequest compReq;
    compReq.inputVideoPath = mergedRaw;
    compReq.outputVideoPath = outputVideoPath;
    compReq.upgradeOverlays = upgradeCards;
    compReq.textCues = textCues;
    compReq.voiceOverAudioPath = effectiveVoPath;
    compReq.musicAudioPath = effectiveMusicPath;
    compReq.musicVolume = m_state.enableSpokenDialogue ? 0.16 : 0.22;
    compReq.duckMusicUnderDialogue = true;

    emit progressChanged(2, 4, tr("Step 3/4 — Compositing %1 upgrade card(s) & audio...")
                                   .arg(upgradeCards.size()));
    emit progress(tr("Compositing overlays & audio (%1 upgrade card(s), %2 text cue(s))...")
                      .arg(upgradeCards.size()).arg(textCues.size()));
    const auto compRes = co_await UpgradeOverlayComposer::compose(compReq);
    m_running = false;
    if (!compRes.error.isEmpty() || !QFileInfo::exists(compRes.outputPath))
    {
        emit progress(tr("Overlay/audio composition failed: %1").arg(compRes.error));
        co_return QString{};
    }

    if (scope == AssemblyScope::Part1Only)
    {
        m_state.part1VideoPath = compRes.outputPath;
        m_state.teaserVideoPath = compRes.outputPath;
        m_state.assembledVideoPath = compRes.outputPath;
    }
    else if (scope == AssemblyScope::Part2Only)
    {
        m_state.part2VideoPath = compRes.outputPath;
    }
    else
    {
        m_state.assembledVideoPath = compRes.outputPath;
    }
    _saveManifest();
    emit progressChanged(4, 4, tr("Assembled story video ready!"));
    emit progress(tr("Assembled story video: %1").arg(compRes.outputPath));
    co_return compRes.outputPath;
}

QCoro::Task<ColdAudienceReview> StoryProductionWorkflow::runColdAudienceReview(QString projectDir,
                                                                               AbstractCli *decisionCli,
                                                                               bool teaserOnly)
{
    ColdAudienceReview review;
    const QString videoPath = teaserOnly && !m_state.teaserVideoPath.isEmpty()
        ? m_state.teaserVideoPath
        : m_state.assembledVideoPath;
    if (!decisionCli || videoPath.isEmpty() || !QFileInfo::exists(videoPath))
    {
        review.summary = tr("Cannot run Cold-Audience Review: assemble the video and select a CLI first.");
        co_return review;
    }

    m_running = true;
    emit progressChanged(0, 3, tr("Step 1/3 — Extracting frames for Cold-Audience Jury..."));
    emit progress(tr("Extracting frames from assembled film for blind Cold-Audience Jury..."));
    const QDir reviewDir(QDir(projectDir).absoluteFilePath(QStringLiteral("cold_audience_review")));
    reviewDir.mkpath(QStringLiteral("."));
    const QString framesDir = reviewDir.absoluteFilePath(QStringLiteral("frames"));
    QString err;
    const QStringList frames = co_await _extractReviewFrames(videoPath, framesDir, 10, &err);
    if (frames.isEmpty())
    {
        m_running = false;
        review.summary = tr("Could not extract frames for cold-audience review (%1).").arg(err);
        co_return review;
    }

    QStringList refs;
    for (const QString &f : frames)
    {
        refs << QStringLiteral("frames/%1").arg(f);
    }

    // Step 1: BLIND reconstruction — reviewer does NOT see script, brief, or intended emotion!
    emit progressChanged(1, 3, tr("Step 2/3 — Cold-Audience Jury blind viewing pass..."));
    const QString blindFile = reviewDir.absoluteFilePath(QStringLiteral("blind_pass.json"));
    QFile::remove(blindFile);
    const QString blindPrompt = QStringLiteral(
        "You are a COLD AUDIENCE viewer scrolling social media. You have NOT seen any script or brief.\n"
        "Inspect these chronological frames from a finished video: %1\n"
        "Reconstruct honestly ONLY what is visually clear to a first-time viewer.\n"
        "Write STRICT JSON to '%2' (or output directly):\n"
        "{\"perceivedStory\": \"...\", \"perceivedDesire\": \"...\", \"perceivedTransformation\": \"...\", "
        "\"perceivedProduct\": \"...\", \"perceivedBrand\": \"...\", \"weakPoints\": [\"...\"]}")
        .arg(refs.join(QStringLiteral(", ")), QFileInfo(blindFile).fileName());

    CliRunResult blindRes;
    blindRes = co_await decisionCli->runPrompt(blindPrompt, reviewDir.absolutePath());
    QJsonObject blindObj;
    {
        QFile bf(blindFile);
        if (bf.open(QIODevice::ReadOnly)) blindObj = QJsonDocument::fromJson(bf.readAll()).object();
    }
    if (blindObj.isEmpty()) blindObj = parseFirstJson(blindRes.output);

    review.perceivedStory = blindObj.value(QStringLiteral("perceivedStory")).toString();
    review.perceivedDesire = blindObj.value(QStringLiteral("perceivedDesire")).toString();
    review.perceivedTransformation = blindObj.value(QStringLiteral("perceivedTransformation")).toString();
    review.perceivedProduct = blindObj.value(QStringLiteral("perceivedProduct")).toString();
    review.perceivedBrand = blindObj.value(QStringLiteral("perceivedBrand")).toString();

    // Step 2: Compare cold perception against intended brief & suggest targeted edits
    emit progressChanged(2, 3, tr("Step 3/3 — Comparing cold perception against brief..."));
    const QString cmpFile = reviewDir.absoluteFilePath(QStringLiteral("comparison.json"));
    QFile::remove(cmpFile);
    const QString cmpPrompt = QStringLiteral(
        "Compare a Cold Audience viewer's blind perception against the intended Pradize commercial story:\n"
        "INTENDED:\n- Territory: %1 (%2)\n- Product: %3\n- Brand: Pradize\n- Hook: %4\n\n"
        "COLD VIEWER PERCEIVED:\n%5\n\n"
        "Write STRICT JSON to '%6' (or output directly):\n"
        "{\"alignmentScore\": 0-100, \"productClarityScore\": 0-100, \"brandRecallScore\": 0-100, "
        "\"emotionalImpactScore\": 0-100, \"passed\": true|false, "
        "\"suggestedEdits\": [\"Targeted edit before regenerating\"], \"summary\": \"One concise verdict\"}")
        .arg(m_state.emotionalTerritory,
             m_state.primaryTransformation,
             m_state.bible.summaryRealProducts().isEmpty() ? m_state.bible.productDisplayName : m_state.bible.summaryRealProducts(),
             m_state.hookText,
             QString::fromUtf8(QJsonDocument(blindObj).toJson(QJsonDocument::Compact)),
             QFileInfo(cmpFile).fileName());

    CliRunResult cmpRes;
    cmpRes = co_await decisionCli->runPrompt(cmpPrompt, reviewDir.absolutePath());
    QJsonObject cmpObj;
    {
        QFile cf(cmpFile);
        if (cf.open(QIODevice::ReadOnly)) cmpObj = QJsonDocument::fromJson(cf.readAll()).object();
    }
    if (cmpObj.isEmpty()) cmpObj = parseFirstJson(cmpRes.output);

    review.completed = true;
    review.alignmentScore = cmpObj.value(QStringLiteral("alignmentScore")).toInt(75);
    review.productClarityScore = cmpObj.value(QStringLiteral("productClarityScore")).toInt(75);
    review.brandRecallScore = cmpObj.value(QStringLiteral("brandRecallScore")).toInt(75);
    review.emotionalImpactScore = cmpObj.value(QStringLiteral("emotionalImpactScore")).toInt(75);
    review.passed = cmpObj.value(QStringLiteral("passed")).toBool(review.alignmentScore >= 70);
    review.summary = cmpObj.value(QStringLiteral("summary")).toString();
    for (const QJsonValue &ev : cmpObj.value(QStringLiteral("suggestedEdits")).toArray())
    {
        const QString s = ev.toString().trimmed();
        if (!s.isEmpty()) review.suggestedEdits.append(s);
    }

    m_state.finalReview = review;
    _saveManifest();
    m_running = false;
    emit progressChanged(3, 3, tr("Cold-Audience Review complete (%1)")
                                   .arg(review.passed ? tr("PASSED") : tr("NEEDS EDITS")));
    emit progress(tr("Cold-Audience Review complete: alignment=%1, product=%2, brand=%3 (%4)")
                      .arg(review.alignmentScore)
                      .arg(review.productClarityScore)
                      .arg(review.brandRecallScore)
                      .arg(review.passed ? tr("PASSED") : tr("NEEDS EDITS")));
    co_return review;
}

bool StoryProductionWorkflow::confirmShotByHuman(int shotIndex, const QString &note)
{
    if (shotIndex < 0 || shotIndex >= m_state.shots.size())
    {
        return false;
    }
    ShotContract &shot = m_state.shots[shotIndex];
    if (shot.effectiveClipPath().isEmpty() || !QFileInfo::exists(shot.effectiveClipPath()))
    {
        return false;
    }
    shot.state = QStringLiteral("APPROVED");
    shot.humanApproved = true;
    shot.humanFeedbackAction.clear();
    if (!note.trimmed().isEmpty())
    {
        shot.humanNote = note.trimmed();
    }
    shot.lastError.clear();
    _saveManifest();
    emit shotUpdated(shotIndex);
    emit progress(tr("[%1] ✓ Human confirmed style, continuity & quality.").arg(shot.shotId));
    return true;
}

bool StoryProductionWorkflow::requestShotRegenerationWithNote(int shotIndex, const QString &humanStyleNote)
{
    if (shotIndex < 0 || shotIndex >= m_state.shots.size())
    {
        return false;
    }
    ShotContract &shot = m_state.shots[shotIndex];
    const QString cleanNote = humanStyleNote.trimmed();
    shot.humanApproved = false;
    shot.humanNote = cleanNote;
    if (!cleanNote.isEmpty())
    {
        shot.videoPrompt = shot.videoPrompt.trimmed()
            + QStringLiteral(" Human continuity & style direction: %1").arg(cleanNote);
        if (recordHumanStoryLesson(m_manifestPath, cleanNote))
        {
            emit progress(tr("📚 Saved human feedback into workspace prompt_lessons.md for future Story Videos & Vision QA."));
        }
    }
    shot.state = shot.startFrameApproved ? QStringLiteral("ASSETS_APPROVED") : QStringLiteral("PLANNED");
    shot.attemptsUsed = 0;
    shot.videoPath.clear();
    shot.trimmedVideoPath.clear();
    shot.previewWithOverlayPath.clear();
    shot.lastFrameImagePath.clear();
    shot.lastError.clear();
    _saveManifest();
    emit shotUpdated(shotIndex);
    emit progress(tr("[%1] Queued for regeneration%2.")
                      .arg(shot.shotId,
                           cleanNote.isEmpty() ? QString{} : tr(" with human style note: %1").arg(cleanNote)));
    return true;
}

QCoro::Task<QString> StoryProductionWorkflow::extractLastFrame(QString videoPath, QString outputPngPath)
{
    if (videoPath.isEmpty() || !QFileInfo::exists(videoPath) || outputPngPath.isEmpty())
    {
        co_return QString{};
    }
    QDir().mkpath(QFileInfo(outputPngPath).absolutePath());
    QFile::remove(outputPngPath);

    QProcess proc;
    const QStringList args{
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-sseof"), QStringLiteral("-0.15"),
        QStringLiteral("-i"), videoPath,
        QStringLiteral("-vframes"), QStringLiteral("1"),
        outputPngPath
    };
    proc.start(QStringLiteral("ffmpeg"), args);
    if (!proc.waitForStarted(5000))
    {
        co_return QString{};
    }
    QElapsedTimer t;
    t.start();
    while (proc.state() != QProcess::NotRunning && t.elapsed() < 20000)
    {
        co_await QCoro::sleepFor(std::chrono::milliseconds(50));
    }
    if (proc.state() != QProcess::NotRunning)
    {
        proc.kill();
        proc.waitForFinished(1000);
        co_return QString{};
    }
    if (proc.exitCode() == 0 && QFileInfo::exists(outputPngPath))
    {
        co_return outputPngPath;
    }
    co_return QString{};
}

QCoro::Task<QString> StoryProductionWorkflow::previewShotWithUpgradeEffect(int shotIndex, QString projectDir)
{
    Q_UNUSED(projectDir);
    if (shotIndex < 0 || shotIndex >= m_state.shots.size())
    {
        co_return QString{};
    }
    ShotContract &shot = m_state.shots[shotIndex];
    const QString clip = shot.effectiveClipPath();
    if (clip.isEmpty() || !QFileInfo::exists(clip))
    {
        co_return QString{};
    }
    const QString previewOut = QFileInfo(clip).absolutePath() + QStringLiteral("/preview_upgrade_effect.mp4");
    QFile::remove(previewOut);

    UpgradeOverlayComposer::ComposeRequest req;
    req.inputVideoPath = clip;
    req.outputVideoPath = previewOut;
    bool isInventedProp = false;
    UpgradeOverlayComposer::UpgradeOverlaySpec ov = buildUpgradeOverlayForShot(m_state, shot, &isInventedProp);
    if (isInventedProp)
    {
        emit progress(tr("[%1] Note: this shot targets an invented non-Pradize supporting prop — Pradize upgrade card skipped.").arg(shot.shotId));
        co_return QString{};
    }
    if (!ov.enabled || ov.visualStyle == QLatin1String("none"))
    {
        ov.enabled = true;
        ov.visualStyle = QStringLiteral("luxury_gaming");
    }
    ov.triggerTimeSec = qBound(0.2, ov.triggerTimeSec > 0.0 ? ov.triggerTimeSec : 0.6, 4.0);
    req.upgradeOverlays << ov;

    emit progressChanged(0, 0, tr("[%1] Rendering upgrade-effect + SFX preview...").arg(shot.shotId));
    emit progress(tr("[%1] Rendering upgrade-effect preview (%2, SFX=%3)...")
                      .arg(shot.shotId, ov.visualStyle, ov.soundEffectId));
    const auto res = co_await UpgradeOverlayComposer::compose(req);
    if (!res.error.isEmpty() || !QFileInfo::exists(res.outputPath))
    {
        emit progress(tr("[%1] Upgrade-effect preview failed: %2").arg(shot.shotId, res.error));
        co_return QString{};
    }
    shot.previewWithOverlayPath = res.outputPath;
    _saveManifest();
    emit shotUpdated(shotIndex);
    emit progressChanged(1, 1, tr("[%1] Upgrade-effect preview ready!").arg(shot.shotId));
    emit progress(tr("[%1] ✓ Upgrade-effect preview ready — watch & listen in the player to verify.").arg(shot.shotId));
    co_return res.outputPath;
}

QCoro::Task<bool> StoryProductionWorkflow::trimAndApproveShot(int shotIndex, double targetDurationSec)
{
    if (shotIndex < 0 || shotIndex >= m_state.shots.size() || targetDurationSec < 0.8)
    {
        co_return false;
    }
    ShotContract &shot = m_state.shots[shotIndex];
    const QString src = shot.videoPath;
    if (src.isEmpty() || !QFileInfo::exists(src))
    {
        co_return false;
    }
    const QString trimmed = QFileInfo(src).absolutePath() + QLatin1Char('/')
        + QFileInfo(src).completeBaseName() + QStringLiteral("_manual_trim.mp4");
    QFile::remove(trimmed);
    if (!QFile::copy(src, trimmed))
    {
        co_return false;
    }
    const auto res = co_await VideoClipProcessing::trimHead(trimmed, targetDurationSec);
    if (!res.error.isEmpty() || !QFileInfo::exists(res.path))
    {
        co_return false;
    }
    shot.trimmedVideoPath = res.path;
    shot.targetEditDurationSec = targetDurationSec;
    shot.state = QStringLiteral("APPROVED");
    shot.humanApproved = true;
    shot.humanFeedbackAction.clear();
    const QString lfPath = QFileInfo(res.path).absolutePath() + QStringLiteral("/last_frame.png");
    const QString extracted = co_await extractLastFrame(res.path, lfPath);
    if (!extracted.isEmpty())
    {
        shot.lastFrameImagePath = extracted;
    }
    _saveManifest();
    emit shotUpdated(shotIndex);
    co_return true;
}

bool StoryProductionWorkflow::setClipHumanFeedback(int shotIndex,
                                                   const QString &action,
                                                   const QString &feedbackNote,
                                                   double trimToSec,
                                                   bool rebuildStartFrame,
                                                   bool rechainNextClip)
{
    if (shotIndex < 0 || shotIndex >= m_state.shots.size())
    {
        return false;
    }
    const QString cleanAction = action.trimmed().toLower();
    if (!cleanAction.isEmpty()
        && cleanAction != QLatin1String("approve")
        && cleanAction != QLatin1String("trim")
        && cleanAction != QLatin1String("regenerate"))
    {
        return false;
    }
    auto &shot = m_state.shots[shotIndex];
    shot.humanFeedbackAction = cleanAction;
    shot.humanNote = feedbackNote.trimmed();
    if (cleanAction == QLatin1String("approve"))
    {
        shot.humanApproved = true;
        shot.humanTrimToSec = 0.0;
        shot.humanRebuildStartFrame = false;
        shot.humanRechainNextClip = false;
    }
    else if (cleanAction == QLatin1String("trim"))
    {
        shot.humanApproved = false;
        shot.humanTrimToSec = qBound(0.8, trimToSec > 0.0 ? trimToSec : shot.targetEditDurationSec, 15.0);
        shot.humanRebuildStartFrame = false;
        shot.humanRechainNextClip = rechainNextClip;
    }
    else if (cleanAction == QLatin1String("regenerate"))
    {
        shot.humanApproved = false;
        shot.humanTrimToSec = 0.0;
        shot.humanRebuildStartFrame = rebuildStartFrame;
        shot.humanRechainNextClip = rechainNextClip;
    }
    else
    {
        shot.humanApproved = false;
        shot.humanTrimToSec = 0.0;
        shot.humanRebuildStartFrame = false;
        shot.humanRechainNextClip = false;
    }
    _saveManifest();
    emit shotUpdated(shotIndex);
    return true;
}

int StoryProductionWorkflow::approveAllUnreviewedShots(int startIdx, int endIdxExclusive)
{
    const int from = qMax(0, startIdx);
    const int to = (endIdxExclusive < 0 || endIdxExclusive > m_state.shots.size())
        ? int(m_state.shots.size())
        : endIdxExclusive;
    int approved = 0;
    for (int i = from; i < to; ++i)
    {
        auto &s = m_state.shots[i];
        const bool hasClip = !s.effectiveClipPath().isEmpty() && QFileInfo::exists(s.effectiveClipPath());
        if (hasClip && !s.humanApproved && s.humanFeedbackAction.isEmpty())
        {
            s.humanApproved = true;
            s.humanFeedbackAction = QStringLiteral("approve");
            ++approved;
        }
    }
    if (approved > 0)
    {
        _saveManifest();
        emit stateUpdated();
        emit progress(tr("✓ Marked %1 unreviewed clip(s) as Approved / Keep.").arg(approved));
    }
    return approved;
}

QCoro::Task<StoryProductionWorkflow::BatchFeedbackResult> StoryProductionWorkflow::applyAllClipFeedback(
    QString projectDir,
    TableGenerationSettings *generationSettings,
    AbstractCli *decisionCli,
    AbstractCli *imageCli,
    int startIdx,
    int endIdxExclusive)
{
    BatchFeedbackResult res;
    if (m_state.shots.isEmpty())
    {
        co_return res;
    }
    const int from = qMax(0, startIdx);
    const int to = (endIdxExclusive < 0 || endIdxExclusive > m_state.shots.size())
        ? int(m_state.shots.size())
        : endIdxExclusive;

    m_cancelled = false;
    struct FeedbackSessionGuard
    {
        StoryProductionWorkflow *wf;
        TableGenerationSettings *settings;
        explicit FeedbackSessionGuard(StoryProductionWorkflow *w, TableGenerationSettings *s)
            : wf(w), settings(s) { ++wf->m_videoSessionDepth; }
        ~FeedbackSessionGuard()
        {
            if (--wf->m_videoSessionDepth <= 0)
            {
                wf->m_videoSessionDepth = 0;
                if (wf->m_usedVideoGeneratorInSession)
                {
                    wf->m_usedVideoGeneratorInSession = false;
                    wf->_closeGeneratorBrowserIfConfigured(settings);
                }
            }
        }
    } feedbackGuard(this, generationSettings);

    int queuedActions = 0;
    for (int i = from; i < to; ++i)
    {
        if (!m_state.shots[i].humanFeedbackAction.trimmed().isEmpty()) ++queuedActions;
    }
    const int safeTotalActions = qMax(1, queuedActions);
    int doneActions = 0;
    emit progressChanged(0, safeTotalActions, tr("Applying queued per-clip human feedback (0/%1)...").arg(safeTotalActions));
    emit progress(tr("⚡ Applying queued per-clip human feedback across shots %1–%2...")
                      .arg(from + 1).arg(to));

    for (int i = from; i < to; ++i)
    {
        if (m_cancelled)
        {
            res.ok = false;
            res.errors << tr("Cancelled by user.");
            break;
        }

        const QString action = m_state.shots[i].humanFeedbackAction.trimmed().toLower();
        if (action.isEmpty())
        {
            continue;
        }

        emit progressChanged(doneActions, safeTotalActions,
                             tr("Feedback %1/%2 — [%3] %4...")
                                 .arg(doneActions + 1).arg(safeTotalActions)
                                 .arg(m_state.shots[i].shotId, action));

        if (action == QLatin1String("approve"))
        {
            m_state.shots[i].humanApproved = true;
            m_state.shots[i].humanFeedbackAction.clear();
            ++res.approvedCount;
            ++doneActions;
            emit progressChanged(doneActions, safeTotalActions,
                                 tr("Feedback %1/%2 complete").arg(doneActions).arg(safeTotalActions));
            _saveManifest();
            emit shotUpdated(i);
            continue;
        }

        if (action == QLatin1String("trim"))
        {
            const double targetSec = m_state.shots[i].humanTrimToSec > 0.8
                ? m_state.shots[i].humanTrimToSec
                : m_state.shots[i].targetEditDurationSec;
            const bool rechainNext = m_state.shots[i].humanRechainNextClip;
            const QString shotId = m_state.shots[i].shotId;
            emit progress(tr("[%1] Batch feedback → Trimming clip to %2s (0 credits)...")
                              .arg(shotId, QString::number(targetSec, 'f', 1)));
            const bool trimOk = co_await trimAndApproveShot(i, targetSec);
            if (!trimOk)
            {
                ++res.failedCount;
                res.errors << tr("%1: FFmpeg trim to %2s failed.").arg(shotId, QString::number(targetSec, 'f', 1));
                continue;
            }
            m_state.shots[i].humanRechainNextClip = false;
            ++res.trimmedCount;
            ++doneActions;
            emit progressChanged(doneActions, safeTotalActions,
                                 tr("[%1] Trim complete (%2/%3)").arg(shotId).arg(doneActions).arg(safeTotalActions));

            if (rechainNext && i + 1 < to)
            {
                const QString newLastFrame = m_state.shots[i].lastFrameImagePath;
                if (!newLastFrame.isEmpty() && QFileInfo::exists(newLastFrame))
                {
                    auto &nextShot = m_state.shots[i + 1];
                    nextShot.startFramePath = newLastFrame;
                    nextShot.startFrameApproved = true;
                    if (nextShot.humanFeedbackAction != QLatin1String("regenerate"))
                    {
                        nextShot.humanFeedbackAction = QStringLiteral("regenerate");
                        nextShot.humanApproved = false;
                        nextShot.humanRebuildStartFrame = false;
                        if (nextShot.humanNote.isEmpty())
                        {
                            nextShot.humanNote = tr("Re-chain smoothly from trimmed ending frame of %1.").arg(shotId);
                        }
                        ++res.rechainedCount;
                    }
                }
            }
            if (!m_state.shots[i].humanNote.trimmed().isEmpty()
                && recordHumanStoryLesson(projectDir.isEmpty() ? m_manifestPath : projectDir,
                                          m_state.shots[i].humanNote))
            {
                emit progress(tr("📚 Saved trim feedback into workspace prompt_lessons.md for future Story Videos & Vision QA."));
            }
            _saveManifest();
            emit shotUpdated(i);
            continue;
        }

        if (action == QLatin1String("regenerate"))
        {
            const QString note = m_state.shots[i].humanNote;
            const bool rebuildKf = m_state.shots[i].humanRebuildStartFrame;
            const bool rechainNext = m_state.shots[i].humanRechainNextClip;
            const QString shotId = m_state.shots[i].shotId;
            emit progress(tr("[%1] Batch feedback → Regenerating with note: \"%2\"%3")
                              .arg(shotId,
                                   note.isEmpty() ? tr("(retry clean)") : note,
                                   rebuildKf ? tr(" (+ rebuild start keyframe)") : QString{}));
            const bool patchOk = co_await patchFailedShot(
                i, projectDir, generationSettings, decisionCli, imageCli, note, rebuildKf);
            if (!patchOk)
            {
                ++res.failedCount;
                res.errors << tr("%1: Regeneration failed (%2).").arg(shotId, m_state.shots[i].lastError);
                continue;
            }
            ++res.regeneratedCount;
            ++doneActions;
            emit progressChanged(doneActions, safeTotalActions,
                                 tr("[%1] Regeneration complete (%2/%3)").arg(shotId).arg(doneActions).arg(safeTotalActions));

            if (rechainNext && i + 1 < to)
            {
                const QString newLastFrame = m_state.shots[i].lastFrameImagePath;
                if (!newLastFrame.isEmpty() && QFileInfo::exists(newLastFrame))
                {
                    auto &nextShot = m_state.shots[i + 1];
                    nextShot.startFramePath = newLastFrame;
                    nextShot.startFrameApproved = true;
                    if (nextShot.humanFeedbackAction != QLatin1String("regenerate"))
                    {
                        nextShot.humanFeedbackAction = QStringLiteral("regenerate");
                        nextShot.humanApproved = false;
                        nextShot.humanRebuildStartFrame = false;
                        if (nextShot.humanNote.isEmpty())
                        {
                            nextShot.humanNote = tr("Re-chain smoothly from updated ending frame of %1.").arg(shotId);
                        }
                        ++res.rechainedCount;
                    }
                    _saveManifest();
                    emit shotUpdated(i + 1);
                }
            }
        }
    }

    res.ok = (res.failedCount == 0 && !m_cancelled);
    _saveManifest();
    emit stateUpdated();
    emit progressChanged(safeTotalActions, safeTotalActions,
                         tr("Batch clip feedback complete (%1 kept · %2 trimmed · %3 fixed)")
                             .arg(res.approvedCount).arg(res.trimmedCount).arg(res.regeneratedCount));
    emit progress(tr("✓ Batch clip feedback complete: %1 kept · %2 trimmed · %3 regenerated%4%5")
                      .arg(res.approvedCount)
                      .arg(res.trimmedCount)
                      .arg(res.regeneratedCount)
                      .arg(res.rechainedCount > 0 ? tr(" (%1 auto-rechained)").arg(res.rechainedCount) : QString{})
                      .arg(res.failedCount > 0 ? tr(" · %1 failed").arg(res.failedCount) : QString{}));
    co_return res;
}

} // namespace Storytelling
