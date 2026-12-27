// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1.
#pragma GCC optimize("O1")

#include "CreativeCaptionService.h"

#include "AbstractCli.h"
#include "model/FavoriteHooks.h"
#include "model/PreferredHashtags.h"
#include "model/accounts/AbstractSocialAccount.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

namespace {

const QString HOOK_DESCRIPTION_FILE = QStringLiteral("hook-description.txt");
const QString HOOKS_JSON_FILE = QStringLiteral("hooks.json");

QJsonObject parseJsonObjectFlexible(const QString &raw)
{
    QJsonDocument doc = QJsonDocument::fromJson(raw.trimmed().toUtf8());
    if (doc.isObject())
    {
        return doc.object();
    }

    qsizetype fenceStart = raw.indexOf(QStringLiteral("```"));
    while (fenceStart >= 0)
    {
        const qsizetype nextNewline = raw.indexOf(QLatin1Char('\n'), fenceStart);
        if (nextNewline >= 0)
        {
            const qsizetype fenceEnd = raw.indexOf(QStringLiteral("```"), nextNewline);
            if (fenceEnd > nextNewline)
            {
                const QString fenced = raw.mid(nextNewline + 1, fenceEnd - nextNewline - 1).trimmed();
                doc = QJsonDocument::fromJson(fenced.toUtf8());
                if (doc.isObject())
                {
                    return doc.object();
                }
            }
        }
        fenceStart = raw.indexOf(QStringLiteral("```"), fenceStart + 3);
    }

    const qsizetype first = raw.indexOf(QLatin1Char('{'));
    const qsizetype last = raw.lastIndexOf(QLatin1Char('}'));
    if (first >= 0 && last > first)
    {
        doc = QJsonDocument::fromJson(raw.mid(first, last - first + 1).toUtf8());
        if (doc.isObject())
        {
            return doc.object();
        }
    }
    return QJsonObject{};
}

QString readTopPostsPromptSection(const QString &topPostsJsonPath)
{
    if (topPostsJsonPath.isEmpty())
    {
        return QString{};
    }
    QFile topFile{topPostsJsonPath};
    if (!topFile.open(QIODevice::ReadOnly))
    {
        return QString{};
    }
    const QJsonArray topArr = QJsonDocument::fromJson(topFile.readAll())
        .object().value(QStringLiteral("posts")).toArray();
    if (topArr.isEmpty())
    {
        return QString{};
    }
    QString section = QStringLiteral(
        "\nProven top-performing posts on our account (imitate their hook style & hashtag mix):\n");
    const int limit = qMin<int>(5, topArr.size());
    for (int i = 0; i < limit; ++i)
    {
        const QJsonObject tp = topArr[i].toObject();
        const QString cap = tp.value(QStringLiteral("caption")).toString().simplified().left(180);
        if (cap.isEmpty())
        {
            continue;
        }
        section += QStringLiteral("  - (%1 views, %2 likes) %3\n")
            .arg(tp.value(QStringLiteral("views")).toInteger())
            .arg(tp.value(QStringLiteral("likes")).toInteger())
            .arg(cap);
    }
    return section;
}

QString optimizeHashtagsForContext(const QString &desc,
                                   const CreativeCaptionService::Context &ctx)
{
    if (ctx.story.isWorld3d) return desc;
    const QString seoKeyword = !ctx.keyword.trimmed().isEmpty()
        ? ctx.keyword.trimmed()
        : ctx.productSummary.trimmed();
    if (ctx.hashtagsModel)
    {
        return ctx.hashtagsModel->optimizeDescriptionHashtags(desc, seoKeyword);
    }
    if (!ctx.preferredHashtags.isEmpty())
    {
        return PreferredHashtags::optimizeDescriptionHashtags(desc, seoKeyword, ctx.preferredHashtags);
    }
    return desc;
}

} // namespace

CreativeCaptionService::StoryContext CreativeCaptionService::readStoryContext(const QDir &generationDir)
{
    StoryContext story;
    QFile dnaFile(generationDir.filePath(QStringLiteral("creative_dna.json")));
    if (!dnaFile.open(QIODevice::ReadOnly)) return story;
    const auto dna = QJsonDocument::fromJson(dnaFile.readAll()).object();
    story.isWorld3d = dna.value(QStringLiteral("generationMethod")).toString() == QLatin1String("world_3d");
    if (!story.isWorld3d) return story;

    story.title = dna.value(QStringLiteral("title")).toString().trimmed();
    const QString delivery = dna.value(QStringLiteral("deliveryPart")).toString();
    story.partLabel = storyPartLabel(delivery);
    const int part = story.partLabel.isEmpty() ? 0 : delivery.mid(4).toInt();

    QFile manifest(generationDir.filePath(QStringLiteral("world_3d_production.json")));
    if (!manifest.open(QIODevice::ReadOnly)) return story;
    const auto state = QJsonDocument::fromJson(manifest.readAll()).object();
    const auto variants = state.value(QStringLiteral("beginVariants")).toArray();
    const auto scenes = state.value(QStringLiteral("scenes")).toArray();
    const int opening = dna.value(QStringLiteral("selectedBeginIndex")).toInt(-1);
    const auto variantObj = opening >= 0 && opening < variants.size()
        ? variants.at(opening).toObject() : QJsonObject{};
    const auto alternate = variantObj.value(QStringLiteral("scenes")).toArray();
    const bool isFlashForward = variantObj.value(QStringLiteral("beginKind")).toString()
        == QLatin1String("flash_forward_preview");
    const int prefix = (part <= 1 && !alternate.isEmpty())
        ? qBound(0, state.value(QStringLiteral("openingPrefixSceneCount")).toInt(), int(scenes.size())) : 0;

    QStringList beats;
    const auto addBeat = [&](const QJsonObject &scene) {
        const QString dialogue = scene.value(QStringLiteral("dialogueText")).toString().simplified();
        const QString speaker = scene.value(QStringLiteral("speakerId")).toString();
        if (story.openingLine.isEmpty() && !dialogue.isEmpty()) story.openingLine = dialogue;
        const QString line = dialogue.isEmpty() ? scene.value(QStringLiteral("actionSummary")).toString().simplified()
            : QStringLiteral("%1: %2").arg(speaker, dialogue);
        if (!line.isEmpty()) beats << line.left(200);
    };
    if (prefix > 0)
        for (const auto &scene : alternate) addBeat(scene.toObject());
    for (int i = isFlashForward ? 0 : prefix; i < scenes.size() && beats.size() < 65; ++i)
    {
        const auto scene = scenes.at(i).toObject();
        if (part == 0 || scene.value(QStringLiteral("partNumber")).toInt() == part) addBeat(scene);
    }
    story.beats = beats.join(QLatin1Char('\n'));
    return story;
}

QString CreativeCaptionService::storyPartLabel(const QString &delivery)
{
    const int part = delivery.startsWith(QLatin1String("part")) ? delivery.mid(4).toInt() : 0;
    return part > 0 ? QObject::tr("PART %1").arg(part) : QString{};
}

QString CreativeCaptionService::storyHookForPart(const QString &hook, const StoryContext &story)
{
    if (story.partLabel.isEmpty() || hook.trimmed().isEmpty()) return hook.trimmed();
    QString text = hook.trimmed();
    text.remove(QRegularExpression(QStringLiteral("^part\\s+\\d+\\b[\\s:—–-]*"),
                                   QRegularExpression::CaseInsensitiveOption));
    return text.isEmpty() ? story.partLabel : QStringLiteral("%1 — %2").arg(story.partLabel, text);
}

QString CreativeCaptionService::codeTagFromShortCode(const QString &shortCode)
{
    const QString trimmed = shortCode.trimmed();
    if (trimmed.isEmpty())
    {
        return QString{};
    }
    if (trimmed.startsWith(QStringLiteral("qs"), Qt::CaseInsensitive)
        && !trimmed.contains(QLatin1Char('-')))
    {
        return trimmed.toLower();
    }
    QString digits = trimmed;
    digits.remove(QStringLiteral("QS-"), Qt::CaseInsensitive);
    digits.remove(QLatin1Char('#'));
    return digits.isEmpty() ? QString{} : (QStringLiteral("qs") + digits.toLower());
}

QString CreativeCaptionService::ensureShortCodeTag(const QString &description,
                                                   const QString &shortCodeOrTag)
{
    QString result = description.trimmed();
    const QString tag = codeTagFromShortCode(shortCodeOrTag);
    if (tag.isEmpty())
    {
        return result;
    }
    const QString normalizedTarget = AbstractSocialAccount::extractShortCode(tag);
    const QString existingCode = AbstractSocialAccount::extractShortCode(result);
    if ((!normalizedTarget.isEmpty()
         && existingCode.compare(normalizedTarget, Qt::CaseInsensitive) == 0)
        || result.contains(tag, Qt::CaseInsensitive))
    {
        return result;
    }
    return result.isEmpty() ? tag : (result + QLatin1Char(' ') + tag);
}

bool CreativeCaptionService::hasPublishableDescriptionAndHashtags(const QString &text)
{
    QString stripped = text;
    stripped.remove(QRegularExpression{
        QStringLiteral("(?:#\\s*)?\\bqs[-_]?[0-9a-z]+\\b"),
        QRegularExpression::CaseInsensitiveOption});
    stripped = stripped.trimmed();
    return stripped.size() >= 15 && stripped.contains(QLatin1Char('#'));
}

QString CreativeCaptionService::combineHookAndDescription(const QString &hook,
                                                          const QString &description,
                                                          const QString &shortCode)
{
    const auto normalizePrefix = [](QString s) {
        s = s.trimmed().toLower();
        s.remove(QRegularExpression{QStringLiteral("[^a-z0-9]+")});
        return s;
    };
    const QString cleanHook = hook.trimmed();
    const QString cleanDesc = description.trimmed();
    QString combined;
    if (!cleanHook.isEmpty() && !cleanDesc.isEmpty())
    {
        const QString nh = normalizePrefix(cleanHook);
        const QString nd = normalizePrefix(cleanDesc);
        combined = (!nh.isEmpty() && nd.startsWith(nh))
            ? cleanDesc
            : (cleanHook + QStringLiteral(" — ") + cleanDesc);
    }
    else if (!cleanDesc.isEmpty())
    {
        combined = cleanDesc;
    }
    else
    {
        combined = cleanHook;
    }
    return ensureShortCodeTag(combined, shortCode);
}

bool CreativeCaptionService::readHookDescriptionFile(const QDir &genDir,
                                                     QString *outHook,
                                                     QString *outDescription)
{
    if (outHook) outHook->clear();
    if (outDescription) outDescription->clear();

    QFile file{genDir.absoluteFilePath(HOOK_DESCRIPTION_FILE)};
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const QString content = QString::fromUtf8(file.readAll());
    QString hook;
    QString desc;
    const int splitAtDouble = content.indexOf(QStringLiteral("\n\n"));
    if (splitAtDouble >= 0)
    {
        hook = content.left(splitAtDouble).trimmed();
        desc = content.mid(splitAtDouble + 2).trimmed();
    }
    else
    {
        const int splitAtSingle = content.indexOf(QLatin1Char('\n'));
        if (splitAtSingle >= 0)
        {
            hook = content.left(splitAtSingle).trimmed();
            desc = content.mid(splitAtSingle + 1).trimmed();
        }
        else
        {
            hook = content.trimmed();
        }
    }
    if (outHook) *outHook = hook;
    if (outDescription) *outDescription = desc;
    return !hook.isEmpty() || !desc.isEmpty();
}

bool CreativeCaptionService::writeHookDescriptionFile(const QDir &genDir,
                                                      const QString &shortCode,
                                                      const QString &hook,
                                                      const QString &description)
{
    QDir{}.mkpath(genDir.absolutePath());
    const QString cleanHook = hook.trimmed();
    const QString taggedDesc = ensureShortCodeTag(description, shortCode);
    QSaveFile file{genDir.absoluteFilePath(HOOK_DESCRIPTION_FILE)};
    if (!file.open(QIODevice::WriteOnly))
    {
        return false;
    }
    QString payload;
    if (!cleanHook.isEmpty() && !taggedDesc.isEmpty())
    {
        payload = cleanHook + QStringLiteral("\n\n") + taggedDesc + QLatin1Char('\n');
    }
    else if (!cleanHook.isEmpty())
    {
        payload = cleanHook + QLatin1Char('\n');
    }
    else
    {
        payload = taggedDesc + QLatin1Char('\n');
    }
    file.write(payload.toUtf8());
    return file.commit();
}

QList<QPair<QString, QString>> CreativeCaptionService::loadHooksFile(const QDir &dir,
                                                                     QString *outShortCode,
                                                                     QString *outVideoIdea)
{
    QList<QPair<QString, QString>> hooks;
    QFile file{dir.absoluteFilePath(HOOKS_JSON_FILE)};
    if (!file.open(QIODevice::ReadOnly))
    {
        return hooks;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (outShortCode)
    {
        *outShortCode = root.value(QStringLiteral("code")).toString();
    }
    if (outVideoIdea)
    {
        *outVideoIdea = root.value(QStringLiteral("videoIdea")).toString();
    }
    for (const QJsonValue &val : root.value(QStringLiteral("hooks")).toArray())
    {
        const QJsonObject obj = val.toObject();
        hooks << qMakePair(obj.value(QStringLiteral("hook")).toString(),
                           obj.value(QStringLiteral("description")).toString());
    }
    return hooks;
}

bool CreativeCaptionService::saveHooksFile(const QDir &dir,
                                           const QList<QPair<QString, QString>> &hooks,
                                           const QString &shortCode,
                                           const QString &videoIdea)
{
    QDir{}.mkpath(dir.absolutePath());
    QJsonArray array;
    for (const auto &pair : hooks)
    {
        array << QJsonObject{
            {QStringLiteral("hook"), pair.first},
            {QStringLiteral("description"), pair.second},
        };
    }
    QJsonObject root{
        {QStringLiteral("code"), shortCode},
        {QStringLiteral("hooks"), array},
    };
    if (!videoIdea.isEmpty())
    {
        root.insert(QStringLiteral("videoIdea"), videoIdea);
    }
    QSaveFile file{dir.absoluteFilePath(HOOKS_JSON_FILE)};
    if (!file.open(QIODevice::WriteOnly))
    {
        return false;
    }
    file.write(QJsonDocument{root}.toJson(QJsonDocument::Indented));
    return file.commit();
}

QString CreativeCaptionService::buildHookCandidatesPrompt(const Context &ctx,
                                                          int count,
                                                          const QString &replyFileName)
{
    const int effectiveCount = qMax(1, count);
    const QString fmt = ctx.formatLabel.trimmed().isEmpty()
        ? QStringLiteral("short")
        : ctx.formatLabel.trimmed();
    QString prompt = (effectiveCount == 1)
        ? QStringLiteral("Write ONE high-converting TikTok post hook and SEO description "
                         "(ending with 4-5 relevant #hashtags) for a %1 creative.\nContext:\n").arg(fmt)
        : QStringLiteral("Suggest %1 short, catchy hooks and matching post descriptions "
                         "for a %2 social-media creative.\nContext:\n").arg(effectiveCount).arg(fmt);

    if (ctx.story.isWorld3d)
    {
        prompt += QStringLiteral(
            "This is a fictional serialized drama. Story title: %1. Published part: %2.\n"
            "Use only facts shown in the delivered cut below. Name the protagonist's concrete choice, the immediate "
            "threat or humiliation, and what they stand to lose. Use a short first-person headline when natural. "
            "Start the hook with the published part label when provided. Write one or two short sentences that add "
            "a specific stake the headline leaves out. Leave the outcome open and avoid spoilers beyond this part. "
            "Use 2–4 relevant drama or story hashtags. No product styling questions or fashion keywords.\n"
            "Delivered cut, in scene order:\n%3\n")
            .arg(ctx.story.title, ctx.story.partLabel, ctx.story.beats);
    }
    else
    {
        const QString effectiveKeyword = !ctx.keyword.trimmed().isEmpty()
            ? ctx.keyword.trimmed()
            : ctx.productSummary.trimmed();
        if (!effectiveKeyword.isEmpty())
        {
            prompt += QStringLiteral("- Keyword / Product: %1\n").arg(effectiveKeyword);
        }
        if (!ctx.productSummary.trimmed().isEmpty()
            && ctx.productSummary.trimmed().compare(effectiveKeyword, Qt::CaseInsensitive) != 0)
        {
            prompt += QStringLiteral("- Product summary: %1\n").arg(ctx.productSummary.trimmed());
        }
        if (!ctx.videoIdea.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Current video idea / description: %1\n").arg(ctx.videoIdea.trimmed());
            prompt += QStringLiteral(
                "Orientation requirement: Ensure the suggested hooks and post descriptions specifically "
                "reflect, match, and highlight this video's visual action, details, and concept.\n");
            if (!ctx.hookIdea.trimmed().isEmpty()
                && ctx.hookIdea.trimmed().compare(ctx.videoIdea.trimmed(), Qt::CaseInsensitive) != 0)
            {
                prompt += QStringLiteral("- Overall project hook idea: %1\n").arg(ctx.hookIdea.trimmed());
            }
        }
        else
        {
            if (!ctx.hookIdea.trimmed().isEmpty())
            {
                prompt += QStringLiteral("- Hook idea: %1\n").arg(ctx.hookIdea.trimmed());
            }
            if (!ctx.videoPrompt.trimmed().isEmpty())
            {
                prompt += QStringLiteral("- Rendered video prompt / concept: %1\n").arg(ctx.videoPrompt.trimmed());
            }
        }

        prompt += QStringLiteral(
            "Style guidance: keep everything tasteful, brand-safe fashion-editorial — "
            "NOT overtly sexual or lingerie-styled. Confidence and glamour are fine; explicit sexiness is not.\n");

        if (!ctx.keyword.trimmed().isEmpty())
        {
            const QString kw = ctx.keyword.trimmed();
            const QString keywordHashtag = QStringLiteral("#")
                + QString{kw}.remove(QRegularExpression{QStringLiteral("[^A-Za-z0-9_\\p{L}]"),
                                                        QRegularExpression::UseUnicodePropertiesOption}).toLower();
            prompt += QStringLiteral(
                "SEO — non-negotiable: the target keyword is \"%1\". EVERY description must include \"%1\" "
                "as plain readable text somewhere in the caption AND include %2 as one of its hashtags "
                "(total hashtags must not exceed 5).\n").arg(kw, keywordHashtag);
        }

        const QStringList prefTags = ctx.hashtagsModel
            ? ctx.hashtagsModel->hashtags()
            : ctx.preferredHashtags;
        prompt += PreferredHashtags::viralHashtagPromptSection(prefTags, effectiveKeyword);

        prompt += QStringLiteral(
            "VIRAL HOOK GUIDELINES (Maximize 3-Second Retention):\n"
            "The first 3 seconds decide viral distribution. Write short, punchy hooks (< 8 words each) "
            "covering distinct psychological triggers (Curiosity Gap, Pattern Interrupt, Transformation, "
            "Relatable Social Proof, Direct Styling Value). Do NOT repeat the hook verbatim at the start "
            "of the description.\n");

        if (ctx.favoriteHooksModel)
        {
            prompt += ctx.favoriteHooksModel->asPromptSection();
        }
        else if (!ctx.favoriteHooksPromptSection.isEmpty())
        {
            prompt += ctx.favoriteHooksPromptSection;
        }

        prompt += readTopPostsPromptSection(ctx.topPostsJsonPath);
    }

    if (!ctx.existingHooksToAvoid.isEmpty())
    {
        prompt += QStringLiteral(
            "\nIMPORTANT — The following hooks ALREADY exist. Do NOT duplicate or repeat them; "
            "write fresh, different angles:\n");
        for (const QString &existing : ctx.existingHooksToAvoid)
        {
            if (!existing.trimmed().isEmpty())
            {
                prompt += QStringLiteral("- %1\n").arg(existing.trimmed());
            }
        }
    }

    if (effectiveCount == 1 && replyFileName.isEmpty())
    {
        prompt += QStringLiteral(
            "\nReply with STRICT JSON only (no markdown fences, no commentary):\n"
            "{\"hook\": \"<short engaging hook>\", \"description\": \"<1-2 sentence caption ending with 4-5 #hashtags>\"}");
    }
    else if (!replyFileName.isEmpty())
    {
        prompt += QStringLiteral(
            "\nUsing your file tools, write ONE valid JSON object to '%1' in the current working directory "
            "(no markdown fences, no commentary) with this exact shape:\n"
            "{\"hooks\": [{\"hook\": \"...\", \"description\": \"...\"}]}\n"
            "\"hooks\": %2 short catchy hooks; each \"description\" ends with up to 5 relevant #hashtags.\n"
            "After writing the file, reply with the single word: done. If you cannot write files, "
            "reply with the JSON object itself instead.")
            .arg(replyFileName)
            .arg(effectiveCount);
    }
    else
    {
        prompt += QStringLiteral(
            "\nOutput format: reply ONLY with a single valid JSON object as plain text "
            "(no markdown fences, no commentary). Exactly this shape:\n"
            "{\"hooks\": [{\"hook\": \"...\", \"description\": \"...\"}]}\n"
            "\"hooks\": %1 short catchy hooks; each \"description\" ends with up to 5 relevant #hashtags.\n")
            .arg(effectiveCount);
    }

    return prompt;
}

QList<QPair<QString, QString>> CreativeCaptionService::parseHooksJsonResponse(
    const QString &rawText, const Context &ctx)
{
    QList<QPair<QString, QString>> parsed;
    const QJsonObject obj = parseJsonObjectFlexible(rawText);
    if (obj.isEmpty())
    {
        return parsed;
    }

    QSet<QString> seen;
    for (const QString &existing : ctx.existingHooksToAvoid)
    {
        if (!existing.trimmed().isEmpty())
        {
            seen.insert(existing.trimmed().toLower());
        }
    }

    const auto appendPair = [&](const QString &rawHook, const QString &rawDesc) {
        const QString hook = ctx.story.isWorld3d ? storyHookForPart(rawHook, ctx.story) : rawHook.trimmed();
        QString desc = rawDesc.trimmed();
        if (hook.isEmpty() && desc.isEmpty())
        {
            return;
        }
        if (!hook.isEmpty() && seen.contains(hook.toLower()))
        {
            return;
        }
        if (!hook.isEmpty())
        {
            seen.insert(hook.toLower());
        }
        desc = optimizeHashtagsForContext(desc, ctx);
        if (ctx.story.isWorld3d && !desc.contains(QLatin1Char('#')))
            desc = (desc + QStringLiteral(" #MiniDrama #StorySeries")).trimmed();
        desc = ensureShortCodeTag(desc, ctx.shortCode);
        parsed << qMakePair(hook, desc);
    };

    if (obj.contains(QStringLiteral("hooks")))
    {
        for (const QJsonValue &val : obj.value(QStringLiteral("hooks")).toArray())
        {
            const QJsonObject ho = val.toObject();
            appendPair(ho.value(QStringLiteral("hook")).toString(),
                       ho.value(QStringLiteral("description")).toString());
        }
    }
    else if (obj.contains(QStringLiteral("hook")) || obj.contains(QStringLiteral("description")))
    {
        appendPair(obj.value(QStringLiteral("hook")).toString(),
                   obj.value(QStringLiteral("description")).toString());
    }

    return parsed;
}

QCoro::Task<CreativeCaptionService::SingleCaptionResult>
CreativeCaptionService::ensurePublishCaption(QDir genDir,
                                             Context ctx,
                                             AbstractCli *cli,
                                             std::shared_ptr<bool> cancelToken)
{
    SingleCaptionResult out;
    ctx.story = readStoryContext(genDir);
    QString existingHook;
    QString existingDesc;
    if (readHookDescriptionFile(genDir, &existingHook, &existingDesc)
        && hasPublishableDescriptionAndHashtags(existingDesc))
    {
        out.hook = existingHook;
        out.description = ensureShortCodeTag(existingDesc, ctx.shortCode);
        out.combinedCaption = combineHookAndDescription(out.hook, out.description, ctx.shortCode);
        co_return out;
    }

    const QString seoKeyword = !ctx.keyword.trimmed().isEmpty()
        ? ctx.keyword.trimmed()
        : ctx.productSummary.trimmed();

    QString autoHook;
    QString autoDesc;
    if (cli)
    {
        const QString workDir = (!ctx.workingDir.isEmpty() && QDir{ctx.workingDir}.exists())
            ? ctx.workingDir
            : QDir::tempPath();
        const QString prompt = buildHookCandidatesPrompt(ctx, 1);
        CliRunResult cliRes;
        cliRes = co_await cli->runPrompt(prompt, workDir);
        if (cancelToken && *cancelToken)
        {
            co_return out;
        }
        const auto candidates = parseHooksJsonResponse(cliRes.output, ctx);
        if (!candidates.isEmpty())
        {
            autoHook = candidates.first().first;
            autoDesc = candidates.first().second;
            out.generatedByCli = true;
        }
    }

    if (ctx.story.isWorld3d)
    {
        if (!existingHook.isEmpty()
            && existingHook.compare(codeTagFromShortCode(ctx.shortCode), Qt::CaseInsensitive) != 0)
            autoHook = existingHook;
        if (autoHook.isEmpty())
            autoHook = !ctx.story.openingLine.isEmpty() ? ctx.story.openingLine : ctx.story.title;
        autoHook = storyHookForPart(autoHook, ctx.story);
        if (autoDesc.isEmpty())
            autoDesc = QObject::tr("A scene from %1. #MiniDrama #StorySeries").arg(ctx.story.title);
    }

    if (autoHook.isEmpty())
    {
        autoHook = !existingHook.isEmpty()
            ? existingHook
            : QObject::tr("How would you style this %1 look?")
                  .arg(seoKeyword.isEmpty() ? QStringLiteral("high heels") : seoKeyword.toLower());
    }
    if (autoDesc.isEmpty())
    {
        QString strippedExisting = existingDesc;
        strippedExisting.remove(QRegularExpression{
            QStringLiteral("(?:#\\s*)?\\bqs[-_]?[0-9a-z]+\\b"),
            QRegularExpression::CaseInsensitiveOption});
        strippedExisting = strippedExisting.trimmed();
        autoDesc = !strippedExisting.isEmpty()
            ? strippedExisting
            : QObject::tr("Elevated %1 styling for effortless confidence from day to night.")
                  .arg(ctx.productSummary.trimmed().isEmpty()
                           ? (seoKeyword.isEmpty() ? QStringLiteral("high heels") : seoKeyword)
                           : ctx.productSummary.trimmed());
    }

    autoDesc = optimizeHashtagsForContext(autoDesc, ctx);
    if (!autoDesc.contains(QLatin1Char('#')))
    {
        QString kwTag = QString{seoKeyword.isEmpty() ? QStringLiteral("highheels") : seoKeyword}
            .remove(QRegularExpression{QStringLiteral("[^A-Za-z0-9]")}).toLower();
        if (kwTag.isEmpty())
        {
            kwTag = QStringLiteral("highheels");
        }
        autoDesc = autoDesc.trimmed()
            + QStringLiteral(" #%1 #highheels #heels #fashionshoes #outfitinspo").arg(kwTag);
    }

    autoDesc = ensureShortCodeTag(autoDesc, ctx.shortCode);
    writeHookDescriptionFile(genDir, ctx.shortCode, autoHook, autoDesc);

    out.hook = autoHook;
    out.description = autoDesc;
    out.combinedCaption = combineHookAndDescription(autoHook, autoDesc, ctx.shortCode);
    co_return out;
}

QCoro::Task<QList<QPair<QString, QString>>>
CreativeCaptionService::generateHookCandidates(Context ctx, AbstractCli *cli, int count)
{
    QList<QPair<QString, QString>> results;
    if (!cli)
    {
        co_return results;
    }
    const QString workDir = (!ctx.workingDir.isEmpty() && QDir{ctx.workingDir}.exists())
        ? ctx.workingDir
        : QDir::tempPath();
    const QString replyFileName = QStringLiteral("hooks_reply.json");
    const QString replyFilePath = QDir{workDir}.filePath(replyFileName);
    QFile::remove(replyFilePath);

    const QString prompt = buildHookCandidatesPrompt(ctx, count);
    CliRunResult cliRes;
    cliRes = co_await cli->runPrompt(prompt, workDir);

    QFile replyFile{replyFilePath};
    if (replyFile.open(QIODevice::ReadOnly))
    {
        results = parseHooksJsonResponse(QString::fromUtf8(replyFile.readAll()), ctx);
        replyFile.close();
        QFile::remove(replyFilePath);
    }
    if (results.isEmpty())
    {
        results = parseHooksJsonResponse(cliRes.output, ctx);
    }
    co_return results;
}
