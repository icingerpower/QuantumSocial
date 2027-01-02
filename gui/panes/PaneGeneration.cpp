// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code
// (this file hosts _runImageGenerationJob, a coroutine).
#pragma GCC optimize("O1")

#include "PaneGeneration.h"
#include "model/research/InspirationAdaptationMethod.h"
#include "model/research/ProductVideoIndex.h"
#include "model/research/McpCatalogClient.h"
#include "model/research/StrategyEvolution.h"
#include "model/research/ResearchProject.h"
#include "model/research/WinnerVideoSelector.h"
#include "model/storytemplates/VideoStoryTemplateStore.h"
#include "model/videogen/StrategySlotExecutor.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/videos/SocialStatistics.h"
#include "model/world3d/World3dSchemas.h"
#include "gui/WidgetWorld3dStudio.h"
#include "ui_PaneGeneration.h"

#include <algorithm>
#include <limits>
#include <chrono>

#include <QCoro/QCoroTimer>
#include <QAudioOutput>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QDataWidgetMapper>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSettings>
#include <QShortcut>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTextEdit>
#include <QTextStream>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QVideoFrame>
#include <QVideoSink>
#include <QVideoWidget>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "AbstractCli.h"

#include "../../../common/workingdirectory/WorkingDirectoryManager.h"

#include "../DialogEditProductDetails.h"
#include "../DialogGenerateAgain.h"
#include "../DialogGenerationOptions.h"
#include "../DialogGenerationPlan.h"
#include "../DialogHooks.h"
#include "../DialogReviewNewProperties.h"
#include "../WidgetStoryStudio.h"
#include "../generation/AbstractGenerationMethodUi.h"
#include "../generation/StoryVideoGenerationMethodUi.h"
#include "model/research/ResearchStore.h"
#include "model/storytelling/StoryPlanner.h"
#include "model/storytelling/StoryDevelopment.h"
#include "model/storytelling/StoryProductionWorkflow.h"
#include "model/storytelling/StorySchemas.h"
#include "model/CreatorSearchKeywords.h"
#include "model/FavoriteHooks.h"
#include "model/FavoriteVideoPrompts.h"
#include "model/PreferredHashtags.h"
#include "model/accounts/AbstractSocialAccount.h"
#include "model/PromptLessons.h"
#include "model/SavedPrompts.h"
#include "model/TableProjects.h"
#include "model/imagegen/AbstractImageGenerator.h"
#include "model/properties/TreeProperties.h"
#include "model/properties/VideoPlanProxy.h"
#include "model/videogen/AbstractGenerationMethod.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/VideoGeneratorGrok.h"
#include "model/videogen/VideoGeneratorRouter.h"
#include "model/videogen/VideoGenerationWorkflow.h"
#include "model/videogen/VideoGenerationRecipe.h"
#include "model/videos/CreativeCaptionService.h"
#include "model/videos/TableVideos.h"

namespace {

bool isFallbackQuotaErrorText(const AbstractCli *cli, const QString &text)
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

const QString SETTING_PROMPT_CLI = QStringLiteral("generation/promptCli");
// Copied once, at first-run working-directory setup (see main.cpp), from a
// folder of style-reference images the user picked — reused here to ground
// the very first A/B property catalog in real visual diversity instead of
// the CLI inventing values from nothing.
const QString REFERENCE_IMAGES_SUBDIR = QStringLiteral("reference_images");
// The CLI is always asked to suggest exactly 3 prompts per option kind (see
// _suggestPlan's metaPrompt) — kept as one named constant since the A/B
// sampling loop must draw exactly this many independent recipes to match.
constexpr int PROMPT_VARIANT_COUNT = 3;
// The exact file name the image-step prompts require the CLI to produce, in
// the run's staging folder (see TableProjects::stagingDir).
const QString GENERATED_IMAGE_NAME = QStringLiteral("generation_source.png");
const QString GENERATED_IMAGE_NAME_2 = QStringLiteral("generation_source2.png");
// The suggestion reply is written by the CLI to a FILE in the staging folder
// (WebsiteEmpire2's ClaudeRunner pattern): Claude's -p stdout is known to be
// tail-truncated on long replies, which kept corrupting the JSON. Stdout
// stays as a fallback for CLIs without file tools.
const QString SUGGESTIONS_FILE_NAME = QStringLiteral("suggestions.json");
// The suggested hooks/descriptions persist here (staging, then moved into
// the generation's temp/ folder) so they can be reopened, re-picked and
// copied at any time later ("Hooks..." button).
const QString HOOKS_FILE_NAME = QStringLiteral("hooks.json");
const QString HOOK_DESCRIPTION_FILE_NAME = QStringLiteral("hook-description.txt");

// "QS-0001" -> "qs0001": the tag appended to descriptions (without '#' so platforms
// like TikTok with a 5-hashtag limit don't count it as a hashtag); tolerant lookup
// (TableVideos::recordFromShortCode) maps it back to the property recipe.
QString codeTagFromShortCode(const QString &shortCode)
{
    if (shortCode.isEmpty())
    {
        return QString{};
    }
    QString digits = shortCode;
    digits.remove(QStringLiteral("QS-"));
    return QStringLiteral("qs") + digits.toLower();
}

void saveHooksFile(const QDir &dir, const QList<QPair<QString, QString>> &hooks,
                   const QString &shortCode, const QString &videoIdea = QString{})
{
    QJsonArray array;
    for (const auto &hook : hooks)
    {
        array << QJsonObject{{QStringLiteral("hook"), hook.first},
                             {QStringLiteral("description"), hook.second}};
    }
    QJsonObject root{
        {QStringLiteral("code"), shortCode},
        {QStringLiteral("hooks"), array},
    };
    if (!videoIdea.isEmpty())
    {
        root[QStringLiteral("videoIdea")] = videoIdea;
    }
    QFile file{dir.absoluteFilePath(HOOKS_FILE_NAME)};
    if (!file.open(QFile::WriteOnly))
    {
        return;
    }
    file.write(QJsonDocument{root}.toJson(QJsonDocument::Indented));
}

QList<QPair<QString, QString>> loadHooksFile(const QDir &dir, QString *shortCode = nullptr,
                                             QString *videoIdea = nullptr)
{
    QList<QPair<QString, QString>> hooks;
    QFile file{dir.absoluteFilePath(HOOKS_FILE_NAME)};
    if (!file.open(QFile::ReadOnly))
    {
        return hooks;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (shortCode)
    {
        *shortCode = root.value(QStringLiteral("code")).toString();
    }
    if (videoIdea)
    {
        *videoIdea = root.value(QStringLiteral("videoIdea")).toString();
    }
    for (const QJsonValue &value : root.value(QStringLiteral("hooks")).toArray())
    {
        const QJsonObject obj = value.toObject();
        hooks << qMakePair(obj.value(QStringLiteral("hook")).toString(),
                           obj.value(QStringLiteral("description")).toString());
    }
    return hooks;
}

// hook-description.txt is "hook\ndescription\n" (previously "hook\n\ndescription\n").
// Splitting on the first double newline (if present) or first single newline separates
// the title from the description.
void readHookDescriptionFile(const QDir &dir, QString *hook, QString *description)
{
    QFile file{dir.absoluteFilePath(HOOK_DESCRIPTION_FILE_NAME)};
    if (!file.open(QFile::ReadOnly))
    {
        return;
    }
    const QString content = QString::fromUtf8(file.readAll());
    const int splitAtDouble = content.indexOf(QStringLiteral("\n\n"));
    if (splitAtDouble >= 0)
    {
        *hook = content.left(splitAtDouble).trimmed();
        *description = content.mid(splitAtDouble + 2).trimmed();
    }
    else
    {
        const int splitAtSingle = content.indexOf(QLatin1Char('\n'));
        if (splitAtSingle >= 0)
        {
            *hook = content.left(splitAtSingle).trimmed();
            *description = content.mid(splitAtSingle + 1).trimmed();
        }
        else
        {
            *hook = content.trimmed();
            *description = QString{};
        }
    }
}

// Turns a failed CLI run into something actionable: expired logins and hit
// quotas (classified per CLI by classifyError) get a clear instruction
// instead of a raw stderr dump.
QString friendlyCliError(const AbstractCli *cli, const CliRunResult &result)
{
    switch (cli->classifyError(result.errorOutput))
    {
    case CliErrorKind::AuthRequired:
        return QObject::tr("%1's login has expired — run `%2 login` in a "
                           "terminal, then retry.")
            .arg(cli->getName(), cli->getExecutable());
    case CliErrorKind::QuotaExceeded:
        return QObject::tr("%1 hit its usage quota — wait for the reset or "
                           "switch to another CLI.").arg(cli->getName());
    case CliErrorKind::Other:
        break;
    }
    return result.errorOutput.isEmpty()
        ? result.output.left(500) : result.errorOutput.left(500);
}

QString imageStepPrompt(DialogGenerationOptions::ImageMode mode, const QString &imageRef,
                        const QString &videoFormatLabel, bool whiteBackgroundProduct,
                        const QString &outputFileName = GENERATED_IMAGE_NAME,
                        const QString &referenceSceneFile = QString{},
                        const QString &productSummary = QString{},
                        const QString &adaptationNotes = QString{},
                        const QString &swapInstruction = QString{})
{
    // Without this exact marker, Antigravity's preparePrompt() concludes
    // "plain text only, do NOT use tools" for the call (see
    // CliAntigravity::preparePrompt()) — which is exactly the failure
    // observed live: it dutifully replied with just the expected file name
    // as TEXT and never actually invoked its image tool, every single
    // attempt (deterministic, not flaky — retrying alone can never fix a
    // prompt that tells the CLI not to use tools). Harmless no-op for CLIs
    // that don't look for it (Claude, Codex) — same fix already applied to
    // ImageGeneratorCli::generate()'s per-image prompt.
    const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
    if (mode == DialogGenerationOptions::ImageMode::ReplaceReferenceProduct
        && !referenceSceneFile.isEmpty())
    {
        QString prompt = marker + QStringLiteral(
            "You are given TWO image files in the current working directory:\n"
            "1. '%1' — the REFERENCE SCENE (captured from a social-media reference video/pin). "
            "Use this ONLY for the scene composition, environment/background, lighting, camera "
            "angle, framing, model pose, and outfit styling.\n"
            "2. '%2' — OUR REAL PRODUCT%3. This is the EXACT product that must appear in the "
            "generated image.\n\n"
            "Generate a NEW high-quality starting frame for a %4 social-media video by "
            "REPLACING the featured shoes/product in '%1' with OUR REAL PRODUCT from '%2':\n"
            "- Scene & composition: preserve the setting, camera angle, framing, lighting, mood, "
            "model pose, and outfit styling from '%1', adapted cleanly to a full %4 canvas "
            "(no letterboxing, pillarboxing, or blank bars).\n"
            "- Product replacement (NON-NEGOTIABLE): completely remove the original shoes/product "
            "shown in '%1' and replace them with the EXACT product from '%2' — matching its exact "
            "silhouette, heel shape and height, straps/closures, print/pattern, color, material, "
            "and hardware details. Do NOT blend features of the reference product with our product.\n"
            "- Clean starting frame for video animation: remove all social network icons, UI "
            "overlays, watermarks, captions, logos, and text.\n")
            .arg(referenceSceneFile,
                 imageRef,
                 productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(productSummary),
                 videoFormatLabel);
        if (!adaptationNotes.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Adaptation notes: %1\n").arg(adaptationNotes.trimmed());
        }
        if (!swapInstruction.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Specific user adjustment: %1\n").arg(swapInstruction.trimmed());
        }
        prompt += QStringLiteral(
            "Save the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(outputFileName);
        return prompt;
    }
    if (mode == DialogGenerationOptions::ImageMode::RegenerateInput
        && whiteBackgroundProduct)
    {
        // A dedicated base shot: the product ALONE, no model/human, on a
        // pure white studio background — asked for explicitly rather than
        // inferred, since the default RegenerateInput branch below
        // deliberately keeps the subject/framing identical (it must NOT
        // drop the model on its own).
        return marker + QStringLiteral(
            "You are given the image file '%1' in the current working directory.\n"
            "Extract ONLY the product itself (e.g. the shoes/accessory — not any "
            "model, body part or person) and generate a clean e-commerce-style "
            "product shot:\n"
            "- the product alone, isolated, no model/human, no body parts\n"
            "- plain pure white background, studio product-photography lighting\n"
            "- keep the product's exact real design — same silhouette, heel "
            "shape/height, straps/closures, material, color and hardware/"
            "decorative details as in the source photo\n"
            "- sharp, high quality, no watermarks/text/UI overlays\n"
            "Save the result in the current working directory as exactly '%2'.\n"
            "Do not modify the original file. Reply with just the output file name.")
            .arg(imageRef, outputFileName);
    }
    if (mode == DialogGenerationOptions::ImageMode::RegenerateInput)
    {
        return marker + QStringLiteral(
            "You are given the image file '%1' in the current working directory.\n"
            "Create a cleaned-up, high-quality version of it:\n"
            "- remove any social network icons, UI overlays, watermarks, captions and text\n"
            "- improve sharpness and overall quality\n"
            "- keep the subject, framing, colors and style otherwise identical\n"
            "Save the result in the current working directory as exactly '%2'.\n"
            "Do not modify the original file. Reply with just the output file name.")
            .arg(imageRef, outputFileName);
    }
    return marker + QStringLiteral(
        "You are given the image file '%1' in the current working directory as "
        "inspiration.\n"
        "Generate a NEW image that is close to it but clearly different: same "
        "subject, theme, mood and overall style, but a different scene, angle or "
        "composition, and with no social network icons, watermarks or text. "
        "Use a %3 format suited for a social-media video.\n"
        "Save the result in the current working directory as exactly '%2'.\n"
        "Do not modify the original file. Reply with just the output file name.")
        .arg(imageRef, outputFileName, videoFormatLabel);
}

QString referenceVariantStepPrompt(const QString &imageRef,
                                   const QString &videoFormatLabel,
                                   const QString &outputFileName,
                                   const QString &referenceSceneFile,
                                   const QString &productSummary,
                                   const QString &adaptationNotes,
                                   const QString &variantDirection,
                                   const QString &swapInstruction = QString{})
{
    const QString marker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER) + QStringLiteral("\n");
    if (!referenceSceneFile.isEmpty())
    {
        QString prompt = marker + QStringLiteral(
            "You are given TWO image files in the current working directory:\n"
            "1. '%1' — the REFERENCE SCENE (captured from a winning social-media video/pin).\n"
            "2. '%2' — OUR REAL PRODUCT%3. This is the EXACT product that must appear in the generated image.\n\n"
            "Generate a NEW high-quality starting frame for a %4 social-media video by keeping the core "
            "winning visual hook of '%1' while introducing a tasteful sibling variation:\n"
            "- Keep from '%1': the flattering camera angle, body/leg framing, pose energy, and prominent "
            "visual focus on the featured product.\n"
            "- Controlled variation (change 'a little more' than just the product): introduce a fresh "
            "complementary backdrop/setting, lighting mood, or outfit color palette so this feels like a "
            "distinct sibling creative rather than a duplicate of '%1'%5.\n"
            "- Product accuracy (NON-NEGOTIABLE): completely replace the reference shoes/product with "
            "OUR EXACT REAL PRODUCT from '%2' — matching its exact silhouette, heel shape/height, straps, "
            "print/pattern, color, material, and hardware.\n"
            "- Clean starting frame for video animation: full %4 canvas, zero social UI icons, watermarks, "
            "logos, or overlaid text.\n")
            .arg(referenceSceneFile,
                 imageRef,
                 productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(productSummary),
                 videoFormatLabel,
                 variantDirection.trimmed().isEmpty()
                     ? QString{}
                     : QStringLiteral(" (%1)").arg(variantDirection.trimmed()));
        if (!adaptationNotes.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Adaptation notes: %1\n").arg(adaptationNotes.trimmed());
        }
        if (!swapInstruction.trimmed().isEmpty())
        {
            prompt += QStringLiteral("- Refinement adjustment: %1\n").arg(swapInstruction.trimmed());
        }
        prompt += QStringLiteral(
            "Save the result in the current working directory as exactly '%1'.\n"
            "Do not modify the input files. Reply with just the output file name.")
            .arg(outputFileName);
        return prompt;
    }

    QString prompt = marker + QStringLiteral(
        "You are given '%1' — OUR REAL PRODUCT%2 — in the current working directory.\n"
        "Generate a scroll-stopping %3 fashion-editorial starting frame for a social-media video "
        "showcasing our exact product in a realistic lifestyle scene%4:\n"
        "- Product accuracy (NON-NEGOTIABLE): match '%1' exactly (silhouette, heel shape/height, "
        "straps, print/pattern, color, material).\n"
        "- Clean starting frame: full %3 canvas, zero watermarks, social icons, or text.\n")
        .arg(imageRef,
             productSummary.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(productSummary),
             videoFormatLabel,
             variantDirection.trimmed().isEmpty()
                 ? QString{}
                 : QStringLiteral(" (%1)").arg(variantDirection.trimmed()));
    if (!swapInstruction.trimmed().isEmpty())
    {
        prompt += QStringLiteral("- Refinement adjustment: %1\n").arg(swapInstruction.trimmed());
    }
    prompt += QStringLiteral(
        "Save the result in the current working directory as exactly '%1'.\n"
        "Do not modify the original file. Reply with just the output file name.")
        .arg(outputFileName);
    return prompt;
}

QString seoKeywordForAutoProduct(const QJsonObject &product)
{
    const QString directCat = product.value(QStringLiteral("category")).toString().trimmed();
    if (!directCat.isEmpty())
    {
        return directCat.toLower();
    }
    const QString title = product.value(QStringLiteral("title")).toString();
    static const QStringList kFootwearAndFashionTerms{
        QStringLiteral("slingback"), QStringLiteral("stiletto"), QStringLiteral("pumps"),
        QStringLiteral("heels"), QStringLiteral("sandals"), QStringLiteral("mules"),
        QStringLiteral("boots"), QStringLiteral("platform"), QStringLiteral("ankle strap"),
        QStringLiteral("pointed toe"), QStringLiteral("loafers"), QStringLiteral("sneakers")
    };
    QStringList matched;
    for (const QString &term : kFootwearAndFashionTerms)
    {
        if (title.contains(term, Qt::CaseInsensitive) && matched.size() < 2)
        {
            matched << term;
        }
    }
    if (!matched.isEmpty())
    {
        return matched.join(QLatin1Char(' '));
    }
    const QJsonArray cats = product.value(QStringLiteral("categories")).toArray();
    if (!cats.isEmpty() && !cats.first().toString().trimmed().isEmpty())
    {
        return cats.first().toString().trimmed().toLower();
    }
    return QString{};
}

QString buildMeasuredWinnersPromptSection(const TableProjects *projects, const TableVideos *videos)
{
    struct MeasuredEntry
    {
        qint64 views = 0;
        qint64 likes = 0;
        qint64 shares = 0;
        qint64 saves = -1;
        qint64 follows = -1;
        double femalePercent = -1.0;
        double avgWatchSeconds = -1.0;
        double avgWatchPercent = -1.0;
        double forYouPercent = -1.0;
        double score = 0.0;
        QString caption;
        QString extraMeta;
    };
    QList<MeasuredEntry> entries;
    QSet<QString> seenCaptions;

    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    QFile topFile{wd.filePath(QStringLiteral("account_top_posts.json"))};
    if (topFile.open(QIODevice::ReadOnly))
    {
        const QJsonArray arr = QJsonDocument::fromJson(topFile.readAll())
            .object().value(QStringLiteral("posts")).toArray();
        for (const QJsonValue &v : arr)
        {
            const QJsonObject o = v.toObject();
            const qint64 views = o.value(QStringLiteral("views")).toInteger(-1);
            const QString cap = o.value(QStringLiteral("caption")).toString().simplified();
            if (views < 0 || cap.isEmpty() || seenCaptions.contains(cap.toLower()))
            {
                continue;
            }
            seenCaptions.insert(cap.toLower());
            QString extra;
            const QString sc = o.value(QStringLiteral("shortCode")).toString();
            if (!sc.isEmpty() && projects && videos)
            {
                if (const auto *rec = videos->recordFromShortCode(sc))
                {
                    const int pRow = projects->rowOfId(rec->projectId);
                    if (pRow >= 0)
                    {
                        QFile df{projects->generationDir(pRow, rec->shortCode, false).filePath(QStringLiteral("creative_dna.json"))};
                        if (df.open(QIODevice::ReadOnly))
                        {
                            const QJsonObject dna = QJsonDocument::fromJson(df.readAll()).object();
                            const QString fmt = dna.value(QStringLiteral("format")).toString();
                            const QString snd = dna.value(QStringLiteral("tiktokSound")).toString();
                            if (!fmt.isEmpty()) extra += QStringLiteral("format=%1").arg(fmt);
                            if (!snd.isEmpty()) extra += (extra.isEmpty() ? QString{} : QStringLiteral(", ")) + QStringLiteral("sound=\"%1\"").arg(snd);
                        }
                    }
                }
            }
            AbstractSocialAccount::VideoStatistics vs;
            vs.views = views;
            vs.likes = o.value(QStringLiteral("likes")).toInteger(0);
            vs.comments = o.value(QStringLiteral("comments")).toInteger(0);
            vs.shares = o.value(QStringLiteral("shares")).toInteger(0);
            vs.saves = o.value(QStringLiteral("saves")).toInteger(-1);
            vs.followsFromVideo = o.value(QStringLiteral("follows")).toInteger(-1);
            vs.femalePercent = o.value(QStringLiteral("femalePercent")).toDouble(-1.0);
            vs.avgWatchSeconds = o.value(QStringLiteral("avgWatchSeconds")).toDouble(-1.0);
            vs.avgWatchPercent = o.value(QStringLiteral("avgWatchPercent")).toDouble(-1.0);
            vs.forYouPercent = o.value(QStringLiteral("forYouPercent")).toDouble(-1.0);
            const qint64 followers = o.value(QStringLiteral("followers")).toInteger(-1);
            const double score = SocialStatistics::computeFemaleIntentScore(vs, followers);

            entries.append(MeasuredEntry{
                views,
                vs.likes,
                vs.shares,
                vs.saves,
                vs.followsFromVideo,
                vs.femalePercent,
                vs.avgWatchSeconds,
                vs.avgWatchPercent,
                vs.forYouPercent,
                score > 0.0 ? score : double(views),
                cap,
                extra
            });
        }
    }

    if (entries.isEmpty())
    {
        return QString{};
    }
    std::sort(entries.begin(), entries.end(),
              [](const MeasuredEntry &a, const MeasuredEntry &b) {
                  if (a.score != b.score) return a.score > b.score;
                  return a.views > b.views;
              });

    QString section = QStringLiteral(
        "\nPROVEN MEASURED PERFORMANCE ON OUR ACCOUNT (use real data — including Women % & +Follows — to improve over time):\n"
        "Top-performing published posts (replicate their hook rhythm, female-audience appeal, engagement question style, and hashtag mix):\n");
    const int topCount = qMin<int>(5, entries.size());
    for (int i = 0; i < topCount; ++i)
    {
        const auto &e = entries[i];
        QStringList statsParts;
        statsParts << QStringLiteral("%1 views").arg(e.views)
                   << QStringLiteral("%1 likes").arg(e.likes)
                   << QStringLiteral("%1 shares").arg(e.shares);
        if (e.saves >= 0) statsParts << QStringLiteral("%1 saves").arg(e.saves);
        if (e.follows >= 0) statsParts << QStringLiteral("+%1 follows").arg(e.follows);
        if (e.femalePercent >= 0.0) statsParts << QStringLiteral("%1% women").arg(QString::number(e.femalePercent, 'f', 0));
        if (e.avgWatchSeconds >= 0.0) statsParts << QStringLiteral("%1s avg watch").arg(QString::number(e.avgWatchSeconds, 'f', 1));
        if (e.avgWatchPercent >= 0.0) statsParts << QStringLiteral("%1% full watch").arg(QString::number(e.avgWatchPercent, 'f', 1));
        if (e.forYouPercent >= 0.0) statsParts << QStringLiteral("%1% FYP").arg(QString::number(e.forYouPercent, 'f', 0));
        section += QStringLiteral("  - %1%2: \"%3\"\n")
            .arg(statsParts.join(QStringLiteral(", ")),
                 e.extraMeta.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(e.extraMeta),
                 e.caption.left(220));
    }
    int maleSkewWarned = 0;
    for (const auto &e : entries)
    {
        if (e.femalePercent >= 0.0 && e.femalePercent < 40.0 && e.views >= 200 && maleSkewWarned < 2)
        {
            ++maleSkewWarned;
            section += QStringLiteral(
                "Male-skewed audience TRAP to AVOID (%1% women, %2 views, +%3 follows): \"%4\" — do NOT imitate this framing/hook angle even if views look decent.\n")
                .arg(QString::number(e.femalePercent, 'f', 0))
                .arg(e.views)
                .arg(qMax<qint64>(0, e.follows))
                .arg(e.caption.left(140));
        }
    }
    if (entries.size() >= 4 && entries.last().views < entries.first().views / 5)
    {
        const auto &low = entries.last();
        section += QStringLiteral(
            "Underperforming post to AVOID repeating (%1 views): \"%2\" — never output bare codes or vague captions without a strong hook and niche #hashtags.\n")
            .arg(low.views)
            .arg(low.caption.left(140));
    }
    return section;
}

} // namespace

PaneGeneration::PaneGeneration(TreeProperties *properties, TreeProperties *archive,
                               TableVideos *videos,
                               TableGenerationSettings *generationSettings,
                               PreferredHashtags *hashtags,
                               PromptLessons *promptLessons,
                               FavoriteHooks *favoriteHooks,
                               FavoriteVideoPrompts *favoriteVideoPrompts,
                               SavedPrompts *savedPrompts,
                               QWidget *parent,
                               CreatorSearchKeywords *creatorSearchKeywords,
                               ResearchStore *researchStore)
    : QWidget(parent)
    , ui(new Ui::PaneGeneration)
    , m_properties(properties)
    , m_archive(archive)
    , m_videos(videos)
    , m_planProxy(nullptr)
    , m_projects(nullptr)
    , m_projectsProxy(nullptr)
    , m_projectMapper(nullptr)
    , m_generationSettings(generationSettings)
    , m_hashtags(hashtags)
    , m_promptLessons(promptLessons)
    , m_favoriteHooks(favoriteHooks)
    , m_favoriteVideoPrompts(favoriteVideoPrompts)
    , m_creatorSearchKeywords(creatorSearchKeywords)
    , m_researchStore(researchStore)
    , m_savedPrompts(savedPrompts)
    , m_filesModel(new QFileSystemModel(this))
    , m_hooksModel(new QStandardItemModel(this))
{
    ui->setupUi(this);

    // Resumable paused Auto-Batch banner (hidden unless a batch paused on a quota/limit)
    m_pausedBatchBanner = new QWidget(this);
    m_pausedBatchBanner->setObjectName(QStringLiteral("widgetGenerationPausedBanner"));
    m_pausedBatchBanner->setStyleSheet(QStringLiteral(
        "QWidget#widgetGenerationPausedBanner { background: rgba(217, 119, 6, 0.18); "
        "border: 1px solid rgba(251, 191, 36, 0.55); border-radius: 6px; }"));
    auto *pausedLay = new QHBoxLayout(m_pausedBatchBanner);
    pausedLay->setContentsMargins(10, 6, 10, 6);
    pausedLay->setSpacing(8);
    m_pausedBatchLabel = new QLabel(m_pausedBatchBanner);
    m_pausedBatchLabel->setObjectName(QStringLiteral("labelGenerationPausedInfo"));
    m_pausedBatchLabel->setWordWrap(true);
    m_pausedBatchLabel->setStyleSheet(QStringLiteral("color: #fde68a; font-weight: 600;"));
    m_btnResumePausedBatch = new QPushButton(tr("▶ Resume Paused Batch"), m_pausedBatchBanner);
    m_btnResumePausedBatch->setObjectName(QStringLiteral("buttonGenerationResumePausedBatch"));
    m_btnResumePausedBatch->setStyleSheet(QStringLiteral(
        "QPushButton { background: #16a34a; color: white; font-weight: 700; padding: 5px 12px; border-radius: 5px; }"));
    m_btnDiscardPausedBatch = new QPushButton(tr("⏹ Discard"), m_pausedBatchBanner);
    m_btnDiscardPausedBatch->setObjectName(QStringLiteral("buttonGenerationDiscardPausedBatch"));
    pausedLay->addWidget(m_pausedBatchLabel, 1);
    pausedLay->addWidget(m_btnResumePausedBatch);
    pausedLay->addWidget(m_btnDiscardPausedBatch);
    m_pausedBatchBanner->setVisible(false);
    ui->verticalLayout_3->insertWidget(0, m_pausedBatchBanner);
    connect(m_btnResumePausedBatch, &QPushButton::clicked, this, [this]() {
        resumePausedAutoBatch();
    });
    connect(m_btnDiscardPausedBatch, &QPushButton::clicked, this, [this]() {
        discardPausedAutoBatch();
    });
    _loadPausedAutoBatch();
    _loadPendingVideoRegenerations();

    // Default split: 1/4 for the project list, 3/4 for the source/generation
    // or any method-specific embedded Studio workspace.
    m_rightPanelContainer = new QWidget(ui->splitter_3);
    m_rightPanelContainer->setMinimumWidth(420);
    auto *rightContainerLay = new QVBoxLayout(m_rightPanelContainer);
    rightContainerLay->setContentsMargins(0, 0, 0, 0);
    rightContainerLay->setSpacing(4);

    m_workspaceModeBar = new QWidget(m_rightPanelContainer);
    m_workspaceModeBar->setObjectName(QStringLiteral("widgetGenerationStoryModeBar"));
    m_workspaceModeBar->setStyleSheet(QStringLiteral(
        "QWidget#widgetGenerationStoryModeBar { background: rgba(37, 99, 235, 0.14); "
        "border: 1px solid rgba(59, 130, 246, 0.40); border-radius: 6px; }"));
    auto *modeLay = new QHBoxLayout(m_workspaceModeBar);
    modeLay->setContentsMargins(8, 4, 8, 4);
    modeLay->setSpacing(6);
    m_btnModeWorkspace = new QPushButton(tr("🎬 Studio"), m_workspaceModeBar);
    m_btnModeWorkspace->setObjectName(QStringLiteral("buttonGenerationModeStoryStudio"));
    m_btnModeWorkspace->setCheckable(true);
    m_btnModeWorkspace->setChecked(true);
    m_btnModeSavedGens = new QPushButton(tr("📁 Saved Generations && Publish Status"), m_workspaceModeBar);
    m_btnModeSavedGens->setObjectName(QStringLiteral("buttonGenerationModeSavedGens"));
    m_btnModeSavedGens->setCheckable(true);
    m_btnPopOutWorkspace = new QPushButton(tr("↗ Pop Out Window"), m_workspaceModeBar);
    modeLay->addWidget(m_btnModeWorkspace);
    modeLay->addWidget(m_btnModeSavedGens);
    modeLay->addStretch();
    modeLay->addWidget(m_btnPopOutWorkspace);
    m_workspaceModeBar->hide();
    rightContainerLay->addWidget(m_workspaceModeBar);

    m_rightModeStack = new QStackedWidget(m_rightPanelContainer);
    m_rightModeStack->setObjectName(QStringLiteral("stackedGenerationRightMode"));
    // Reparent ui->toolBox into Page 0 of m_rightModeStack so all existing widgets/findChild keep working.
    m_rightModeStack->addWidget(ui->toolBox);
    m_rightModeStack->setCurrentWidget(ui->toolBox);
    rightContainerLay->addWidget(m_rightModeStack, 1);

    ui->splitter_3->addWidget(m_rightPanelContainer);
    ui->splitter_3->setStretchFactor(0, 1);
    ui->splitter_3->setStretchFactor(1, 3);
    ui->splitter_3->setSizes({340, 1020});

    connect(m_btnModeWorkspace, &QPushButton::clicked, this, [this]() {
        setWorkspaceViewActive(true);
    });
    connect(m_btnModeSavedGens, &QPushButton::clicked, this, [this]() {
        setWorkspaceViewActive(false);
    });
    connect(m_btnPopOutWorkspace, &QPushButton::clicked, this, [this]() {
        const int r = currentProjectRow();
        if (AbstractGenerationMethodUi *uiMethod = _uiMethodForRow(r))
        {
            uiMethod->onPopOutWorkspace(*this, r, m_workspaceWidgets.value(uiMethod->methodId()));
        }
    });

    // Also add a Catalog Product Selector bar on the standard Source page for regular projects!
    m_sourceProductBar = new QWidget(ui->page);
    m_sourceProductBar->setObjectName(QStringLiteral("widgetSourceCatalogProductBar"));
    auto *srcProdLay = new QHBoxLayout(m_sourceProductBar);
    srcProdLay->setContentsMargins(0, 0, 0, 4);
    srcProdLay->setSpacing(6);
    srcProdLay->addWidget(new QLabel(tr("Catalog Product:"), m_sourceProductBar));
    m_comboSourceProduct = new QComboBox(m_sourceProductBar);
    m_comboSourceProduct->setObjectName(QStringLiteral("comboGenerationSourceProduct"));
    m_comboSourceProduct->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_comboSourceProduct->setMinimumContentsLength(14);
    m_comboSourceProduct->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_btnApplySourceProduct = new QPushButton(tr("Apply Product to Project"), m_sourceProductBar);
    m_btnEditSourceProduct = new QPushButton(tr("Edit name / price…"), m_sourceProductBar);
    srcProdLay->addWidget(m_comboSourceProduct, 1);
    srcProdLay->addWidget(m_btnApplySourceProduct);
    srcProdLay->addWidget(m_btnEditSourceProduct);
    ui->verticalLayout_4->insertWidget(0, m_sourceProductBar);
    connect(m_btnApplySourceProduct, &QPushButton::clicked, this, &PaneGeneration::_applySelectedSourceCatalogProduct);
    connect(m_btnEditSourceProduct, &QPushButton::clicked, this, &PaneGeneration::_editSelectedSourceCatalogProduct);
    _refreshSourceCatalogProducts();

    // Dynamic project-creation bar populated from AbstractGenerationMethodUi::orderedMethods()
    m_addButtonsLayout = new QHBoxLayout;
    m_addButtonsLayout->setContentsMargins(0, 0, 0, 0);
    m_addButtonsLayout->setSpacing(4);
    ui->horizontalLayout->insertLayout(0, m_addButtonsLayout);

    // Move Remove + Auto-publish onto a clean second toolbar row above the project table
    // so the left pane stays compact and never pushes right-hand studios off-screen.
    ui->horizontalLayout->removeWidget(ui->buttonProjectRemove);
    auto *projRow2 = new QHBoxLayout;
    projRow2->setSpacing(4);
    projRow2->addWidget(ui->buttonProjectRemove);
    auto *buttonAutoPublish = new QPushButton{tr("Auto-publish…"), this};
    buttonAutoPublish->setObjectName(QStringLiteral("buttonAutoPublish"));
    buttonAutoPublish->setStyleSheet(QStringLiteral("font-weight: 600;"));
    buttonAutoPublish->setToolTip(
        tr("Schedule and auto-publish mature creatives (videos & carousels) to social accounts with live browser logs."));
    projRow2->addWidget(buttonAutoPublish);
    projRow2->addStretch(1);
    ui->verticalLayout->insertLayout(1, projRow2);
    connect(buttonAutoPublish, &QPushButton::clicked, this, &PaneGeneration::autoPublishRequested);

    auto *projRow3 = new QHBoxLayout;
    projRow3->setSpacing(6);
    m_buttonProjectArchive = new QPushButton{tr("Archive"), this};
    m_buttonProjectArchive->setObjectName(QStringLiteral("buttonProjectArchive"));
    m_buttonProjectArchive->setToolTip(
        tr("Archive the selected project(s) to hide them from the list (keeps files and statistics intact)."));
    m_checkShowArchived = new QCheckBox{tr("Show archived"), this};
    m_checkShowArchived->setObjectName(QStringLiteral("checkBoxShowArchived"));
    m_checkShowArchived->setChecked(false);
    m_checkShowArchived->setToolTip(
        tr("Show archived projects in the project list."));
    projRow3->addWidget(m_buttonProjectArchive);
    projRow3->addWidget(m_checkShowArchived);
    projRow3->addStretch(1);
    ui->verticalLayout->insertLayout(2, projRow3);
    connect(m_buttonProjectArchive, &QPushButton::clicked,
            this, &PaneGeneration::_archiveProject);
    connect(m_checkShowArchived, &QCheckBox::toggled, this, [this](bool checked) {
        if (!m_projectsProxy || !m_projects)
        {
            return;
        }
        const int prevSourceRow = currentProjectRow();
        m_projectsProxy->setShowArchived(checked);
        if (prevSourceRow >= 0)
        {
            const QModelIndex proxyIdx = m_projectsProxy->mapFromSource(
                m_projects->index(prevSourceRow, TableProjects::IND_NAME));
            if (proxyIdx.isValid())
            {
                ui->tableViewProjects->setCurrentIndex(proxyIdx);
            }
            else if (m_projectsProxy->rowCount() > 0)
            {
                ui->tableViewProjects->setCurrentIndex(
                    m_projectsProxy->index(0, TableProjects::IND_NAME));
            }
            else
            {
                ui->tableViewProjects->setCurrentIndex(QModelIndex{});
                _currentProjectChanged(QModelIndex{});
            }
        }
        else if (m_projectsProxy->rowCount() > 0)
        {
            ui->tableViewProjects->setCurrentIndex(
                m_projectsProxy->index(0, TableProjects::IND_NAME));
        }
        _updateArchiveButtonState();
    });

    // Dynamic method-specific project toolbar slot right next to ui->buttonGenerate
    m_methodToolbarStack = new QStackedWidget(ui->page_2);
    m_methodToolbarStack->setObjectName(QStringLiteral("stackedGenerationMethodToolbar"));
    m_methodToolbarStack->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_emptyToolbarPage = new QWidget(m_methodToolbarStack);
    m_emptyToolbarPage->setMaximumWidth(0);
    m_methodToolbarStack->addWidget(m_emptyToolbarPage);
    ui->horizontalLayout_2->insertWidget(3, m_methodToolbarStack);

    // Split Generation page toolbar into 2 compact rows + dynamic creative-actions slot
    auto *genToolbarRow2 = new QHBoxLayout;
    genToolbarRow2->setSpacing(4);
    for (QWidget *w : {static_cast<QWidget *>(ui->buttonViewSource),
                       static_cast<QWidget *>(ui->buttonDeleteGenerated),
                       static_cast<QWidget *>(ui->buttonOpenFolder),
                       static_cast<QWidget *>(ui->buttonHooks),
                       static_cast<QWidget *>(ui->buttonPublish)})
    {
        ui->horizontalLayout_2->removeWidget(w);
        genToolbarRow2->addWidget(w);
    }
    m_methodCreativeActionsStack = new QStackedWidget(ui->page_2);
    m_methodCreativeActionsStack->setObjectName(QStringLiteral("stackedGenerationCreativeActions"));
    m_methodCreativeActionsStack->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_emptyCreativeActionsPage = new QWidget(m_methodCreativeActionsStack);
    m_emptyCreativeActionsPage->setMaximumWidth(0);
    m_methodCreativeActionsStack->addWidget(m_emptyCreativeActionsPage);
    genToolbarRow2->addWidget(m_methodCreativeActionsStack);
    genToolbarRow2->addStretch(1);
    ui->verticalLayout_2->insertLayout(1, genToolbarRow2);

    ui->lineEditExtraPrompt->setMinimumWidth(110);

    m_planProxy = new VideoPlanProxy(this);
    m_planProxy->setSourceModel(m_properties);

    m_projects = new TableProjects(
        WorkingDirectoryManager::instance()->workingDir().absolutePath(), this);
    m_projects->setVideosModel(m_videos);
    m_projectsProxy = new ProjectsFilterProxyModel(this);
    m_projectsProxy->setSourceModel(m_projects);
    m_projectsProxy->sort(TableProjects::IND_CREATED, Qt::DescendingOrder);
    ui->tableViewProjects->setModel(m_projectsProxy);
    ui->tableViewProjects->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int column : {TableProjects::IND_CREATED, TableProjects::IND_KEYWORD,
                       TableProjects::IND_HOOK, TableProjects::IND_IMAGE,
                       TableProjects::IND_GEN_PROMPT, TableProjects::IND_GEN_HOOK,
                       TableProjects::IND_GEN_DESC, TableProjects::IND_IMAGE2,
                       TableProjects::IND_ARCHIVED, TableProjects::IND_ID})
    {
        ui->tableViewProjects->setColumnHidden(column, true);
    }
    ui->tableViewProjects->verticalHeader()->setVisible(false);
    ui->tableViewProjects->horizontalHeader()->setStretchLastSection(false);
    ui->tableViewProjects->horizontalHeader()->setSectionResizeMode(
        TableProjects::IND_NAME, QHeaderView::Stretch);
    ui->tableViewProjects->horizontalHeader()->setSectionResizeMode(
        TableProjects::IND_TYPE, QHeaderView::Interactive);
    ui->tableViewProjects->horizontalHeader()->resizeSection(TableProjects::IND_TYPE, 100);
    ui->tableViewProjects->horizontalHeader()->setSectionResizeMode(
        TableProjects::IND_LAST_UPDATE, QHeaderView::Interactive);
    ui->tableViewProjects->horizontalHeader()->resizeSection(TableProjects::IND_LAST_UPDATE, 130);

    // The Source page edits the selected row directly: focus-out submits.
    m_projectMapper = new QDataWidgetMapper(this);
    m_projectMapper->setModel(m_projects);
    m_projectMapper->addMapping(ui->lineEditKeyword, TableProjects::IND_KEYWORD);
    m_projectMapper->addMapping(ui->lineEditHookIdea, TableProjects::IND_HOOK);
    m_projectMapper->setSubmitPolicy(QDataWidgetMapper::AutoSubmit);

    ui->treeViewProperties->setModel(m_properties);
    // Plan-progress columns are per-video: only meaningful through m_planProxy.
    ui->treeViewProperties->setColumnHidden(TreeProperties::IND_GENERATED, true);
    ui->treeViewProperties->setColumnHidden(TreeProperties::IND_STATS, true);
    // The catalog is managed from the tree itself (right click).
    ui->treeViewProperties->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->treeViewProperties, &QWidget::customContextMenuRequested,
            this, &PaneGeneration::_propertiesContextMenu);

    // One row per past generation of the selected project; expanding shows
    // its A/B property values.
    ui->treeViewGenerations->setColumnCount(3);
    ui->treeViewGenerations->setHeaderLabels({tr("Generation"), tr("Type"), tr("Created")});
    ui->treeViewGenerations->setColumnWidth(0, 90);
    ui->treeViewGenerations->setColumnWidth(1, 100);
    ui->treeViewGenerations->header()->setStretchLastSection(true);
    ui->treeViewGenerations->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->treeViewGenerations, &QWidget::customContextMenuRequested,
            this, &PaneGeneration::_generationsContextMenu);

    auto *copyShortcut = new QShortcut(QKeySequence::Copy, ui->treeViewGenerations);
    connect(copyShortcut, &QShortcut::activated,
            this, &PaneGeneration::_copySelectedGenerationPrompt);

    connect(ui->treeViewGenerations, &QTreeWidget::currentItemChanged,
            this, &PaneGeneration::_onGenerationSelected);
    connect(ui->treeViewGenerations, &QTreeWidget::itemDoubleClicked,
            this, [this](QTreeWidgetItem *item, int) {
        if (item && item->data(0, RoleIsPromptItem).toBool())
        {
            const QString promptText = item->data(0, RolePromptText).toString();
            if (!promptText.isEmpty())
            {
                QGuiApplication::clipboard()->setText(promptText);
                _logProgress(tr("Copied prompt to clipboard."));
                return;
            }
        }
        _openHooksDialog();
    });

    // Generated content of the selected project: its folder (live — files
    // appear as soon as generation writes them). The 10 suggestions
    // themselves are NOT shown here persistently: DialogHooks (the
    // post-generation step, and the "Hooks..." button any time after) is
    // the one place to look at/pick/copy them — once a pick is made, the
    // chosen hook/description is what matters day to day (shown below,
    // selectable). The model is still populated for whenever it might be
    // needed again, just not displayed.
    ui->treeViewFiles->setModel(m_filesModel);
    ui->treeViewFiles->setColumnWidth(0, 260);
    m_hooksModel->setHorizontalHeaderLabels({tr("Hook"), tr("Description")});
    ui->tableViewHooks->setModel(m_hooksModel);
    ui->tableViewHooks->horizontalHeader()->setStretchLastSection(true);
    ui->tableViewHooks->hide();

    // In-app preview panel, built into the empty widgetPreview placeholder:
    // the picked hook/description as SELECTABLE text (QLabel is view-only
    // by default — TextSelectableByMouse/Keyboard turns on selection and
    // the standard copy context menu), and a stacked image label /
    // embedded video player for whichever content the selected generation
    // has produced.
    auto *previewLayout = ui->layoutPreview;
    m_labelGenerationHook = ui->labelGenerationHook;
    m_labelGenerationDescription = ui->labelGenerationDescription;
    m_buttonFavoriteHook = ui->buttonFavoriteHook;
    m_buttonFavoriteVideoPrompt = ui->buttonFavoriteVideoPrompt;
    m_buttonCopyHook = new QPushButton{tr("Copy hook"), ui->widgetPreview};
    m_buttonCopyHook->setObjectName(QStringLiteral("buttonCopyHook"));
    m_buttonCopyHook->setEnabled(false);
    m_buttonCopyHook->setToolTip(tr("Copy the suggested hook text to clipboard."));
    m_buttonCopyDescription = new QPushButton{tr("Copy caption + #tags"), ui->widgetPreview};
    m_buttonCopyDescription->setObjectName(QStringLiteral("buttonCopyDescription"));
    m_buttonCopyDescription->setEnabled(false);
    m_buttonCopyDescription->setToolTip(tr("Copy the post description, hashtags, and tracking code to clipboard."));
    ui->layoutHook->insertWidget(1, m_buttonCopyHook);
    ui->layoutHook->insertWidget(2, m_buttonCopyDescription);
    connect(m_buttonCopyHook, &QPushButton::clicked, this, [this]() {
        if (!m_currentPreviewHook.isEmpty())
        {
            QGuiApplication::clipboard()->setText(m_currentPreviewHook);
            _logProgress(tr("Copied hook to clipboard."));
        }
    });
    connect(m_buttonCopyDescription, &QPushButton::clicked, this, [this]() {
        const QString desc = m_labelGenerationDescription->text().trimmed();
        if (!desc.isEmpty())
        {
            QGuiApplication::clipboard()->setText(desc);
            _logProgress(tr("Copied caption + hashtags to clipboard."));
        }
    });
    connect(m_buttonFavoriteHook, &QPushButton::clicked,
            this, &PaneGeneration::_favoriteCurrentHook);
    connect(m_buttonFavoriteVideoPrompt, &QPushButton::clicked,
            this, &PaneGeneration::_favoriteCurrentVideoPrompt);
    connect(ui->buttonGenerateAgain, &QPushButton::clicked,
            this, &PaneGeneration::_generateAgain);
    connect(ui->lineEditExtraPrompt, &QLineEdit::returnPressed, this, [this]() {
        if (ui->buttonGenerateAgain->isEnabled())
        {
            ui->buttonGenerateAgain->click();
        }
    });

    m_stackedPreview = new QStackedWidget{ui->widgetPreview};
    m_labelPreviewEmpty = new QLabel{tr("Select a generation to preview its content."),
                                     m_stackedPreview};
    m_labelPreviewEmpty->setAlignment(Qt::AlignCenter);
    m_labelPreviewImage = new QLabel{m_stackedPreview};
    m_labelPreviewImage->setAlignment(Qt::AlignCenter);
    m_videoPreview = new QVideoWidget{m_stackedPreview};
    m_stackedPreview->addWidget(m_labelPreviewEmpty);
    m_stackedPreview->addWidget(m_labelPreviewImage);
    m_stackedPreview->addWidget(m_videoPreview);
    previewLayout->addWidget(m_stackedPreview, 1);

    // Slideshow browsing: hidden whenever the current generation has zero
    // or one image (a plain video, or a single-image generation).
    auto *imageNavLayout = new QHBoxLayout{};
    m_buttonPrevImage = new QPushButton{tr("< Previous"), ui->widgetPreview};
    m_labelImageNav = new QLabel{ui->widgetPreview};
    m_labelImageNav->setAlignment(Qt::AlignCenter);
    m_buttonNextImage = new QPushButton{tr("Next >"), ui->widgetPreview};
    connect(m_buttonPrevImage, &QPushButton::clicked,
            this, &PaneGeneration::_previewPrevImage);
    connect(m_buttonNextImage, &QPushButton::clicked,
            this, &PaneGeneration::_previewNextImage);
    imageNavLayout->addWidget(m_buttonPrevImage);
    imageNavLayout->addWidget(m_labelImageNav, 1);
    imageNavLayout->addWidget(m_buttonNextImage);
    previewLayout->addLayout(imageNavLayout);
    m_buttonPrevImage->hide();
    m_buttonNextImage->hide();
    m_labelImageNav->hide();

    auto *buttonPlayPause = new QPushButton{tr("Play/Pause"), ui->widgetPreview};
    connect(buttonPlayPause, &QPushButton::clicked,
            this, &PaneGeneration::_togglePreviewPlayback);
    previewLayout->addWidget(buttonPlayPause);

    m_mediaPlayer = new QMediaPlayer(this);
    auto *audioOutput = new QAudioOutput(this);
    m_mediaPlayer->setAudioOutput(audioOutput);
    m_mediaPlayer->setVideoOutput(m_videoPreview);

    connect(ui->buttonProjectRemove, &QPushButton::clicked,
            this, &PaneGeneration::_removeProject);
    connect(ui->tableViewProjects->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, &PaneGeneration::_currentProjectChanged);
    connect(ui->tableViewProjects->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, [this]() { _updateArchiveButtonState(); });
    connect(ui->buttonGenerate, &QPushButton::clicked,
            this, &PaneGeneration::_generate);
    connect(ui->buttonViewSource, &QPushButton::clicked,
            this, &PaneGeneration::_viewSourceImage);
    connect(ui->buttonDeleteGenerated, &QPushButton::clicked,
            this, &PaneGeneration::_deleteGenerated);
    connect(ui->buttonHooks, &QPushButton::clicked,
            this, &PaneGeneration::_openHooksDialog);
    connect(ui->buttonPublish, &QPushButton::clicked,
            this, &PaneGeneration::_togglePublishSelectedVideo);
    // Quick access to the generated files (videos, images, prompts) in the
    // system file manager.
    connect(ui->buttonOpenFolder, &QPushButton::clicked, this, [this]() {
        const int row = currentProjectRow();
        if (row < 0)
        {
            QMessageBox::information(this, tr("No project selected"),
                tr("Select a project in the table first."));
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(
            m_filesModel->rootPath()));
    });
    connect(ui->comboBoxCli, &QComboBox::currentIndexChanged, this, [this]() {
        if (AbstractCli *cli = _promptCli())
        {
            QSettings().setValue(SETTING_PROMPT_CLI, cli->getName());
        }
    });

    // Keep treeViewGenerations and buttonPublish in live sync whenever a creative
    // is marked published externally (e.g. via Auto-Publish or Statistics -> Retrieve).
    if (m_videos)
    {
        connect(m_videos, &QAbstractItemModel::dataChanged, this, [this]() {
            const int count = ui->treeViewGenerations->topLevelItemCount();
            for (int i = 0; i < count; ++i)
            {
                QTreeWidgetItem *topItem = ui->treeViewGenerations->topLevelItem(i);
                const QUuid vid = topItem->data(0, Qt::UserRole).toUuid();
                if (!vid.isNull())
                {
                    _applyGenerationPublishedStyle(topItem, m_videos->isPublished(vid));
                }
            }
            if (QTreeWidgetItem *cur = ui->treeViewGenerations->currentItem())
            {
                QTreeWidgetItem *topCur = cur->parent() ? cur->parent() : cur;
                const QUuid curVid = topCur->data(0, Qt::UserRole).toUuid();
                if (!curVid.isNull() && ui->buttonPublish->isEnabled())
                {
                    const bool pub = m_videos->isPublished(curVid);
                    ui->buttonPublish->setText(pub ? tr("Unpublish") : tr("Mark published"));
                    ui->buttonPublish->setToolTip(pub
                        ? tr("Unmark this video as published")
                        : tr("Mark this video as published"));
                }
            }
        });
    }

    rebuildGenerationMethodUi();

    if (m_projectsProxy->rowCount() > 0)
    {
        ui->tableViewProjects->setCurrentIndex(m_projectsProxy->index(0, TableProjects::IND_NAME));
    }
    _updateArchiveButtonState();
}

PaneGeneration::~PaneGeneration()
{
    m_videoRegenCancelled = true;
    if (m_activeRegenWorkflow)
    {
        m_activeRegenWorkflow->cancel();
    }
    _releaseMediaPlayer();
    AbstractVideoGenerator::stopAllWorkers();
    delete ui;
}

void PaneGeneration::rebuildGenerationMethodUi()
{
    if (m_addButtonsLayout)
    {
        while (QLayoutItem *item = m_addButtonsLayout->takeAt(0))
        {
            if (QWidget *w = item->widget())
            {
                delete w;
            }
            delete item;
        }
    }

    const QList<AbstractGenerationMethodUi *> ordered = AbstractGenerationMethodUi::orderedMethods();
    QSet<QString> activeIds;

    // Show up to 4 direct creation buttons; if >4 methods are registered, show
    // the first 3 directly plus an adaptive "More ▾" overflow QToolButton menu.
    const bool useOverflowMenu = ordered.size() > 4;
    const int directLimit = useOverflowMenu ? 3 : ordered.size();
    QMenu *overflowMenu = nullptr;
    if (useOverflowMenu && m_addButtonsLayout)
    {
        auto *moreBtn = new QToolButton{this};
        moreBtn->setObjectName(QStringLiteral("buttonProjectAddMoreMenu"));
        moreBtn->setText(tr("Add more ▾"));
        moreBtn->setPopupMode(QToolButton::InstantPopup);
        overflowMenu = new QMenu{moreBtn};
        moreBtn->setMenu(overflowMenu);
        for (int i = 0; i < directLimit; ++i)
        {
            AbstractGenerationMethodUi *uiMethod = ordered[i];
            auto *btn = new QPushButton{uiMethod->addButtonLabel(), this};
            btn->setObjectName(uiMethod->addButtonObjectName());
            if (!uiMethod->addButtonToolTip().isEmpty())
            {
                btn->setToolTip(uiMethod->addButtonToolTip());
            }
            if (!uiMethod->addButtonStyleSheet().isEmpty())
            {
                btn->setStyleSheet(uiMethod->addButtonStyleSheet());
            }
            connect(btn, &QPushButton::clicked, this, [this, uiMethod]() {
                uiMethod->onAddProjectClicked(*this);
            });
            m_addButtonsLayout->addWidget(btn);
        }
        for (int i = directLimit; i < ordered.size(); ++i)
        {
            AbstractGenerationMethodUi *uiMethod = ordered[i];
            QAction *act = overflowMenu->addAction(uiMethod->addButtonLabel());
            act->setObjectName(uiMethod->addButtonObjectName());
            if (!uiMethod->addButtonToolTip().isEmpty())
            {
                act->setToolTip(uiMethod->addButtonToolTip());
            }
            connect(act, &QAction::triggered, this, [this, uiMethod]() {
                uiMethod->onAddProjectClicked(*this);
            });
        }
        m_addButtonsLayout->addWidget(moreBtn);
    }
    else if (m_addButtonsLayout)
    {
        for (AbstractGenerationMethodUi *uiMethod : ordered)
        {
            auto *btn = new QPushButton{uiMethod->addButtonLabel(), this};
            btn->setObjectName(uiMethod->addButtonObjectName());
            if (!uiMethod->addButtonToolTip().isEmpty())
            {
                btn->setToolTip(uiMethod->addButtonToolTip());
            }
            if (!uiMethod->addButtonStyleSheet().isEmpty())
            {
                btn->setStyleSheet(uiMethod->addButtonStyleSheet());
            }
            connect(btn, &QPushButton::clicked, this, [this, uiMethod]() {
                uiMethod->onAddProjectClicked(*this);
            });
            m_addButtonsLayout->addWidget(btn);
        }
    }

    for (AbstractGenerationMethodUi *uiMethod : ordered)
    {
        const QString id = uiMethod->methodId();
        activeIds.insert(id);

        if (uiMethod->hasCustomWorkspace() && !m_workspaceWidgets.contains(id) && m_rightModeStack)
        {
            if (QWidget *ws = uiMethod->createWorkspaceWidget(*this, m_rightModeStack))
            {
                m_rightModeStack->addWidget(ws);
                m_workspaceWidgets.insert(id, ws);
                if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(ws))
                {
                    connect(studio, &WidgetWorld3dStudio::publishingTabOpened, this,
                            [this]() { _showWorld3dParts(); });
                }
                uiMethod->onAvailableClisChanged(m_availableClis, ws);
            }
        }
        if (!m_toolbarWidgets.contains(id) && m_methodToolbarStack)
        {
            if (QWidget *tb = uiMethod->createProjectToolbarWidget(*this, m_methodToolbarStack))
            {
                m_methodToolbarStack->addWidget(tb);
                m_toolbarWidgets.insert(id, tb);
            }
        }
        if (!m_creativeActionsWidgets.contains(id) && m_methodCreativeActionsStack)
        {
            if (QWidget *ca = uiMethod->createCreativeActionsWidget(*this, m_methodCreativeActionsStack))
            {
                m_methodCreativeActionsStack->addWidget(ca);
                m_creativeActionsWidgets.insert(id, ca);
            }
        }
    }

    // Prune widgets belonging to methods that were unregistered
    const auto pruneStaleMap = [&activeIds](QHash<QString, QWidget *> &map, QStackedWidget *stack) {
        const QStringList keys = map.keys();
        for (const QString &k : keys)
        {
            if (!activeIds.contains(k))
            {
                if (QWidget *w = map.take(k))
                {
                    if (stack)
                    {
                        stack->removeWidget(w);
                    }
                    delete w;
                }
            }
        }
    };
    pruneStaleMap(m_workspaceWidgets, m_rightModeStack);
    pruneStaleMap(m_toolbarWidgets, m_methodToolbarStack);
    pruneStaleMap(m_creativeActionsWidgets, m_methodCreativeActionsStack);

    _syncMethodUiForRow(currentProjectRow(), /*notifyProjectSelected=*/false);
}

void PaneGeneration::hideEvent(QHideEvent *event)
{
    _releaseMediaPlayer();
    for (AbstractGenerationMethodUi *uiMethod : AbstractGenerationMethodUi::orderedMethods())
    {
        uiMethod->onPaneHidden(m_workspaceWidgets.value(uiMethod->methodId()));
    }
    QWidget::hideEvent(event);
}

void PaneGeneration::_releaseMediaPlayer()
{
    if (m_mediaPlayer)
    {
        m_mediaPlayer->stop();
        m_mediaPlayer->setSource(QUrl{});
    }
    if (m_videoPreview && m_videoPreview->videoSink())
    {
        m_videoPreview->videoSink()->setVideoFrame(QVideoFrame{});
    }
}

void PaneGeneration::setAvailableClis(const QList<AbstractCli *> &clis)
{
    m_availableClis = clis;

    const QString prevSelected = ui->comboBoxCli->currentText().trimmed();
    QSignalBlocker blocker{ui->comboBoxCli};
    ui->comboBoxCli->clear();
    for (AbstractCli *cli : clis)
    {
        ui->comboBoxCli->addItem(cli->getName(), QVariant::fromValue(cli));
    }

    const QString saved = QSettings().value(SETTING_PROMPT_CLI).toString();
    int restoredPrev = -1;
    int restored = -1;
    // Default to a text-oriented CLI: prompt writing does not need image
    // generation, and image/agentic CLIs are slower.
    int fallback = 0;
    for (int i = 0; i < clis.size(); ++i)
    {
        if (!prevSelected.isEmpty() && clis[i]->getName() == prevSelected)
        {
            restoredPrev = i;
        }
        if (clis[i]->getName() == saved)
        {
            restored = i;
        }
        if (fallback == 0 && !clis[i]->canGenImages())
        {
            fallback = i;
        }
    }
    const int targetIdx = (restoredPrev >= 0) ? restoredPrev : (restored >= 0 ? restored : fallback);
    if (targetIdx >= 0 && targetIdx < ui->comboBoxCli->count())
    {
        ui->comboBoxCli->setCurrentIndex(targetIdx);
    }
    for (AbstractGenerationMethodUi *uiMethod : AbstractGenerationMethodUi::orderedMethods())
    {
        uiMethod->onAvailableClisChanged(clis, m_workspaceWidgets.value(uiMethod->methodId()));
    }
}

void PaneGeneration::setSelectedPromptCli(const QString &cliName)
{
    if (cliName.trimmed().isEmpty())
    {
        return;
    }
    const int idx = ui->comboBoxCli->findText(cliName.trimmed());
    if (idx >= 0 && ui->comboBoxCli->currentIndex() != idx)
    {
        QSignalBlocker blocker{ui->comboBoxCli};
        ui->comboBoxCli->setCurrentIndex(idx);
    }
    for (AbstractGenerationMethodUi *uiMethod : AbstractGenerationMethodUi::orderedMethods())
    {
        uiMethod->onSelectedPromptCliChanged(cliName, m_workspaceWidgets.value(uiMethod->methodId()));
    }
    QSettings().setValue(SETTING_PROMPT_CLI, cliName.trimmed());
}

int PaneGeneration::currentProjectRow() const
{
    if (!ui->tableViewProjects)
    {
        return -1;
    }
    const QModelIndex idx = ui->tableViewProjects->currentIndex();
    if (!idx.isValid())
    {
        return -1;
    }
    return m_projectsProxy ? m_projectsProxy->mapToSource(idx).row() : idx.row();
}

void PaneGeneration::selectProjectRow(int row)
{
    if (!m_projects || row < 0 || row >= m_projects->rowCount())
    {
        return;
    }
    const QModelIndex srcIdx = m_projects->index(row, TableProjects::IND_NAME);
    if (m_projectsProxy)
    {
        QModelIndex proxyIdx = m_projectsProxy->mapFromSource(srcIdx);
        if (!proxyIdx.isValid() && m_projects->isArchived(row) && m_checkShowArchived)
        {
            m_checkShowArchived->setChecked(true);
            proxyIdx = m_projectsProxy->mapFromSource(srcIdx);
        }
        if (proxyIdx.isValid())
        {
            ui->tableViewProjects->setCurrentIndex(proxyIdx);
        }
    }
    else
    {
        ui->tableViewProjects->setCurrentIndex(srcIdx);
    }
}

const TableVideos::VideoRecord *PaneGeneration::selectedVideoRecord() const
{
    if (!ui->treeViewGenerations || !m_videos)
    {
        return nullptr;
    }
    QTreeWidgetItem *cur = ui->treeViewGenerations->currentItem();
    if (!cur)
    {
        return nullptr;
    }
    QTreeWidgetItem *top = cur->parent() ? cur->parent() : cur;
    return m_videos->recordFromId(top->data(0, Qt::UserRole).toUuid());
}

void PaneGeneration::selectGenerationByShortCode(const QString &shortCode)
{
    if (!ui->treeViewGenerations || shortCode.trimmed().isEmpty())
    {
        return;
    }
    for (int i = 0; i < ui->treeViewGenerations->topLevelItemCount(); ++i)
    {
        QTreeWidgetItem *item = ui->treeViewGenerations->topLevelItem(i);
        if (item->text(0).compare(shortCode.trimmed(), Qt::CaseInsensitive) == 0)
        {
            ui->treeViewGenerations->setCurrentItem(item);
            return;
        }
    }
}

void PaneGeneration::recordRunGeneration(const QDir &generationDir, const QString &shortCode)
{
    const auto pair = qMakePair(generationDir, shortCode);
    if (!m_runGenerations.contains(pair))
    {
        m_runGenerations << pair;
    }
}

AbstractGenerationMethod *PaneGeneration::_methodForRow(int row) const
{
    if (!m_projects || row < 0 || row >= m_projects->rowCount())
    {
        return nullptr;
    }
    return m_projects->generationMethod(row);
}

AbstractGenerationMethodUi *PaneGeneration::_uiMethodForRow(int row) const
{
    if (!m_projects || row < 0 || row >= m_projects->rowCount())
    {
        return nullptr;
    }
    return AbstractGenerationMethodUi::uiForMethodId(m_projects->projectType(row));
}

void PaneGeneration::setWorkspaceViewActive(bool showWorkspace)
{
    if (!m_rightModeStack)
    {
        return;
    }
    const int row = currentProjectRow();
    AbstractGenerationMethodUi *uiMethod = _uiMethodForRow(row);
    QWidget *workspaceWidget = uiMethod
        ? m_workspaceWidgets.value(uiMethod->methodId(), nullptr)
        : nullptr;

    if (showWorkspace && uiMethod && uiMethod->hasCustomWorkspace() && workspaceWidget)
    {
        _releaseMediaPlayer();
        m_rightModeStack->setCurrentWidget(workspaceWidget);
        if (m_btnModeWorkspace) m_btnModeWorkspace->setChecked(true);
        if (m_btnModeSavedGens) m_btnModeSavedGens->setChecked(false);
    }
    else
    {
        for (AbstractGenerationMethodUi *m : AbstractGenerationMethodUi::orderedMethods())
        {
            m->onPaneHidden(m_workspaceWidgets.value(m->methodId()));
        }
        m_rightModeStack->setCurrentWidget(ui->toolBox);
        ui->toolBox->setCurrentIndex(1);
        if (m_btnModeWorkspace) m_btnModeWorkspace->setChecked(false);
        if (m_btnModeSavedGens) m_btnModeSavedGens->setChecked(true);
    }
}

void PaneGeneration::refreshMethodToolbar()
{
    _syncMethodUiForRow(currentProjectRow(), /*notifyProjectSelected=*/false);
}

void PaneGeneration::_syncMethodUiForRow(int row, bool notifyProjectSelected)
{
    AbstractGenerationMethodUi *uiMethod = _uiMethodForRow(row);
    const QString id = uiMethod ? uiMethod->methodId() : QString{};

    QWidget *tbWidget = (!id.isEmpty() && m_toolbarWidgets.contains(id))
        ? m_toolbarWidgets.value(id)
        : m_emptyToolbarPage;
    if (m_methodToolbarStack && tbWidget)
    {
        m_methodToolbarStack->setCurrentWidget(tbWidget);
        m_methodToolbarStack->setVisible(tbWidget != m_emptyToolbarPage);
    }

    QWidget *caWidget = (!id.isEmpty() && m_creativeActionsWidgets.contains(id))
        ? m_creativeActionsWidgets.value(id)
        : m_emptyCreativeActionsPage;
    if (m_methodCreativeActionsStack && caWidget)
    {
        m_methodCreativeActionsStack->setCurrentWidget(caWidget);
        m_methodCreativeActionsStack->setVisible(caWidget != m_emptyCreativeActionsPage);
    }

    QWidget *wsWidget = (!id.isEmpty() && m_workspaceWidgets.contains(id))
        ? m_workspaceWidgets.value(id)
        : nullptr;
    const bool hasWorkspace = (uiMethod && uiMethod->hasCustomWorkspace() && wsWidget != nullptr);
    if (m_workspaceModeBar)
    {
        if (hasWorkspace)
        {
            if (m_btnModeWorkspace)
            {
                m_btnModeWorkspace->setText(uiMethod->workspaceButtonLabel().isEmpty()
                                                ? tr("🎬 Studio")
                                                : uiMethod->workspaceButtonLabel());
            }
            if (m_btnPopOutWorkspace)
            {
                m_btnPopOutWorkspace->setVisible(uiMethod->supportsWorkspacePopOut());
            }
            m_workspaceModeBar->show();
        }
        else
        {
            m_workspaceModeBar->hide();
            if (m_rightModeStack && m_rightModeStack->currentWidget() != ui->toolBox)
            {
                for (AbstractGenerationMethodUi *m : AbstractGenerationMethodUi::orderedMethods())
                {
                    m->onPaneHidden(m_workspaceWidgets.value(m->methodId()));
                }
                m_rightModeStack->setCurrentWidget(ui->toolBox);
            }
        }
    }

    if (uiMethod)
    {
        if (notifyProjectSelected)
        {
            uiMethod->onProjectSelected(*this, row, wsWidget,
                                        m_toolbarWidgets.value(id, nullptr),
                                        m_creativeActionsWidgets.value(id, nullptr));
        }
        else
        {
            uiMethod->refreshToolbarState(*this, row, selectedVideoRecord(),
                                          m_toolbarWidgets.value(id, nullptr),
                                          m_creativeActionsWidgets.value(id, nullptr));
        }
    }
}

bool PaneGeneration::createResearchProject(const QJsonObject &context, const QString &imagePath)
{
    QString error;
    const int row = ResearchProject::create(*m_projects, context, imagePath, &error);
    if (row < 0)
    {
        QMessageBox::warning(this, tr("Could not create project"), error);
        return false;
    }
    selectProjectRow(row);
    // Open the Generation page directly so the "Generate" button is immediately visible.
    ui->toolBox->setCurrentIndex(1);
    return true;
}

void PaneGeneration::setStoryTemplateStore(StoryTemplates::VideoStoryTemplateStore *store)
{
    m_storyTemplateStore = store;
    if (QWidget *ws = m_workspaceWidgets.value(QStringLiteral("world_3d"), nullptr))
    {
        if (auto *studio = qobject_cast<WidgetWorld3dStudio *>(ws))
        {
            studio->setStoryTemplateStore(store);
        }
    }
}

bool PaneGeneration::createWorld3dProjectFromStoryTemplate(const QString &templateId)
{
    if (!m_storyTemplateStore || !m_projects || templateId.trimmed().isEmpty())
    {
        return false;
    }
    StoryTemplates::VideoStoryTemplate tpl;
    QString err;
    if (!m_storyTemplateStore->loadTemplate(templateId, &tpl, &err))
    {
        QMessageBox::warning(this, tr("Could not load Story DNA template"), err);
        return false;
    }

    const QString projectName = tpl.name.trimmed().isEmpty()
        ? tr("3D World from Subtitles")
        : tr("%1 (3D Story)").arg(tpl.name.trimmed());
    const int row = m_projects->addProjectForMethod(QStringLiteral("world_3d"), projectName);
    if (row < 0)
    {
        return false;
    }

    const QDir projDir = m_projects->projectDir(row);
    QDir().mkpath(projDir.absolutePath());
    World3d::World3dProductionState st;
    st.config.sourceStoryTemplateId = tpl.id;
    st.config.sourceStoryTemplateName = tpl.name;
    st.config.sourceTemplateDurationSec = qMax(15, int(std::lround(tpl.durationSec)));
    st.config.targetDurationSec = st.config.sourceTemplateDurationSec;
    st.config.socialNeedId = tpl.socialNeedId.isEmpty() ? QStringLiteral("significance") : tpl.socialNeedId;
    st.config.narrativeMechanismId = tpl.narrativeMechanismId.isEmpty()
        ? QStringLiteral("status_reversal")
        : tpl.narrativeMechanismId;
    st.config.totalParts = tpl.effectiveSuggestedPartCount();
    const auto props = tpl.computeWorld3dProportions();
    st.config.dialoguePct = props.dialoguePct;
    st.config.silentEmotionPct = props.silentEmotionPct;
    st.config.environmentDetailPct = props.environmentDetailPct;
    st.config.otherActionPct = props.otherActionPct;
    st.config.storyTemplateDnaBrief = tpl.buildWorld3dStoryDnaBrief(st.config.totalParts);
    st.config.humanValidate3dFirst = true;
    st.saveToFile(projDir.absoluteFilePath(QStringLiteral("world_3d_production.json")));

    selectProjectRow(row);
    setWorkspaceViewActive(true);
    return true;
}

void PaneGeneration::refreshCatalogProducts()
{
    _refreshSourceCatalogProducts();
    for (AbstractGenerationMethodUi *uiMethod : AbstractGenerationMethodUi::orderedMethods())
    {
        uiMethod->onCatalogProductsRefreshed(m_workspaceWidgets.value(uiMethod->methodId()));
    }
}

void PaneGeneration::_refreshSourceCatalogProducts()
{
    if (!m_comboSourceProduct || !m_sourceProductBar)
    {
        return;
    }
    const QString prevId = m_comboSourceProduct->currentData().toString();
    const QSignalBlocker block(m_comboSourceProduct);
    m_comboSourceProduct->clear();
    m_comboSourceProduct->addItem(tr("(Choose a curated product…)"), QString{});
    if (m_researchStore)
    {
        for (const QJsonValue &v : m_researchStore->curatedProducts())
        {
            const QJsonObject p = v.toObject();
            const QString pid = p.value(QStringLiteral("id")).toString();
            const QString disp = ResearchStore::productDisplayName(p);
            const QString price = ResearchStore::productFormattedPrice(p);
            const QString type = ResearchStore::productEffectiveType(p);
            const bool isManual = p.value(QStringLiteral("isManual")).toBool(false);
            QString label = isManual ? (QStringLiteral("★ ") + disp) : disp;
            if (!type.isEmpty())
            {
                label += QStringLiteral(" · ") + type;
            }
            if (!price.isEmpty())
            {
                label += QStringLiteral(" [%1]").arg(price);
            }
            m_comboSourceProduct->addItem(label.left(95), pid);
        }
    }
    const int idx = m_comboSourceProduct->findData(prevId);
    m_comboSourceProduct->setCurrentIndex(idx >= 0 ? idx : 0);
    m_sourceProductBar->setVisible(m_researchStore != nullptr);
}

void PaneGeneration::_applySelectedSourceCatalogProduct()
{
    if (!m_researchStore || !m_comboSourceProduct)
    {
        return;
    }
    const int row = currentProjectRow();
    const QString pid = m_comboSourceProduct->currentData().toString();
    if (row < 0 || pid.isEmpty())
    {
        return;
    }
    const QJsonObject prod = m_researchStore->product(pid);
    if (prod.isEmpty())
    {
        return;
    }
    const QString disp = ResearchStore::productDisplayName(prod);
    const QString img = prod.value(QStringLiteral("localImage")).toString();
    if (!disp.isEmpty())
    {
        m_projects->setData(m_projects->index(row, TableProjects::IND_NAME), disp);
        if (ui->lineEditKeyword->text().trimmed().isEmpty())
        {
            m_projects->setData(m_projects->index(row, TableProjects::IND_KEYWORD),
                                ResearchStore::productEffectiveType(prod));
        }
    }
    if (!img.isEmpty() && QFileInfo::exists(img))
    {
        const QString ext = QFileInfo(img).suffix().isEmpty() ? QStringLiteral("jpg") : QFileInfo(img).suffix();
        const QString dest = m_projects->projectDir(row).absoluteFilePath(QStringLiteral("source.") + ext);
        QFile::remove(dest);
        if (QFile::copy(img, dest))
        {
            const QString rel = m_projects->workingDir().relativeFilePath(dest);
            m_projects->setData(m_projects->index(row, TableProjects::IND_IMAGE), rel);
            const QPixmap pm(dest);
            if (!pm.isNull())
            {
                ui->labelImage->setPixmap(pm.scaled(
                    ui->labelImage->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            }
        }
    }
}

void PaneGeneration::_editSelectedSourceCatalogProduct()
{
    if (!m_researchStore || !m_comboSourceProduct)
    {
        return;
    }
    const QString pid = m_comboSourceProduct->currentData().toString();
    if (pid.isEmpty())
    {
        QMessageBox::information(this, tr("Select a Product"), tr("Choose a catalog product from the dropdown first."));
        return;
    }
    const QJsonObject prod = m_researchStore->product(pid);
    if (prod.isEmpty())
    {
        return;
    }
    DialogEditProductDetails dlg(prod, this);
    if (dlg.exec() != QDialog::Accepted)
    {
        return;
    }
    if (!m_researchStore->updateProductCustomization(pid, dlg.customizationFields()))
    {
        QMessageBox::warning(this, tr("Could not save product details"), m_researchStore->lastError());
        return;
    }
    _refreshSourceCatalogProducts();
    for (AbstractGenerationMethodUi *uiMethod : AbstractGenerationMethodUi::orderedMethods())
    {
        uiMethod->onCatalogProductsRefreshed(m_workspaceWidgets.value(uiMethod->methodId()));
    }
}

bool PaneGeneration::openStoryContinuationForShortCode(const QString &shortCode)
{
    if (!m_videos || !m_projects || shortCode.trimmed().isEmpty())
    {
        return false;
    }
    const auto *rec = m_videos->recordFromShortCode(shortCode);
    if (!rec)
    {
        return false;
    }
    const int row = m_projects->rowOfId(rec->projectId);
    if (row < 0)
    {
        return false;
    }
    if (AbstractGenerationMethodUi *uiMethod = _uiMethodForRow(row))
    {
        if (uiMethod->openContinuationForShortCode(
                *this, row, rec, m_workspaceWidgets.value(uiMethod->methodId())))
        {
            return true;
        }
    }
    // Also probe any other registered method supporting continuation (e.g. a
    // story creative saved inside a general project folder).
    for (AbstractGenerationMethodUi *candidate : AbstractGenerationMethodUi::orderedMethods())
    {
        if (candidate->openContinuationForShortCode(
                *this, row, rec, m_workspaceWidgets.value(candidate->methodId())))
        {
            return true;
        }
    }
    return false;
}

void PaneGeneration::_removeProject()
{
    const auto &selRows = ui->tableViewProjects->selectionModel()->selectedRows();
    if (selRows.isEmpty())
    {
        QMessageBox::information(this, tr("No selection"),
            tr("Select the project(s) to remove in the table first."));
        return;
    }

    QStringList names;
    QList<int> rows;
    for (const auto &index : selRows)
    {
        const QModelIndex srcIdx = m_projectsProxy ? m_projectsProxy->mapToSource(index) : index;
        if (srcIdx.isValid() && !rows.contains(srcIdx.row()))
        {
            rows << srcIdx.row();
            names << m_projects->data(
                m_projects->index(srcIdx.row(), TableProjects::IND_NAME)).toString();
        }
    }
    if (rows.isEmpty())
    {
        return;
    }
    if (QMessageBox::question(this, tr("Remove project(s)?"),
            tr("Remove %1?\nThe project folder(s) and all their files "
               "will be deleted from disk.").arg(names.join(QStringLiteral(", "))))
        != QMessageBox::Yes)
    {
        return;
    }

    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int row : rows)
    {
        m_projects->removeProject(row);
    }
    _updateArchiveButtonState();
}

void PaneGeneration::_updateArchiveButtonState()
{
    if (!m_buttonProjectArchive || !ui->tableViewProjects || !m_projects)
    {
        return;
    }
    QList<int> rows;
    if (ui->tableViewProjects->selectionModel())
    {
        const auto selRows = ui->tableViewProjects->selectionModel()->selectedRows();
        for (const QModelIndex &proxyIdx : selRows)
        {
            const QModelIndex srcIdx = m_projectsProxy ? m_projectsProxy->mapToSource(proxyIdx) : proxyIdx;
            if (srcIdx.isValid() && !rows.contains(srcIdx.row()))
            {
                rows << srcIdx.row();
            }
        }
    }
    if (rows.isEmpty())
    {
        const int cur = currentProjectRow();
        if (cur >= 0)
        {
            rows << cur;
        }
    }
    const bool allArchived = !rows.isEmpty()
        && std::all_of(rows.cbegin(), rows.cend(),
                       [this](int r) { return m_projects->isArchived(r); });
    m_buttonProjectArchive->setText(allArchived ? tr("Unarchive") : tr("Archive"));
    m_buttonProjectArchive->setToolTip(allArchived
        ? tr("Restore the selected archived project(s) to the active list.")
        : tr("Archive the selected project(s) to hide them from the list (keeps files and statistics intact)."));
}

void PaneGeneration::_archiveProject()
{
    if (!ui->tableViewProjects || !m_projects)
    {
        return;
    }
    QList<int> rows;
    int firstProxyRow = -1;
    if (ui->tableViewProjects->selectionModel())
    {
        const auto selRows = ui->tableViewProjects->selectionModel()->selectedRows();
        for (const QModelIndex &proxyIdx : selRows)
        {
            if (firstProxyRow < 0 || proxyIdx.row() < firstProxyRow)
            {
                firstProxyRow = proxyIdx.row();
            }
            const QModelIndex srcIdx = m_projectsProxy ? m_projectsProxy->mapToSource(proxyIdx) : proxyIdx;
            if (srcIdx.isValid() && !rows.contains(srcIdx.row()))
            {
                rows << srcIdx.row();
            }
        }
    }
    if (rows.isEmpty())
    {
        const QModelIndex curProxy = ui->tableViewProjects->currentIndex();
        if (curProxy.isValid())
        {
            firstProxyRow = curProxy.row();
            const int cur = currentProjectRow();
            if (cur >= 0)
            {
                rows << cur;
            }
        }
    }
    if (rows.isEmpty())
    {
        QMessageBox::information(this, tr("No selection"),
            tr("Select the project(s) to archive in the table first."));
        return;
    }

    const bool allArchived = std::all_of(rows.cbegin(), rows.cend(),
        [this](int r) { return m_projects->isArchived(r); });
    const bool targetArchived = !allArchived;

    for (int row : rows)
    {
        m_projects->setArchived(row, targetArchived);
    }

    if (m_projectsProxy)
    {
        if (m_projectsProxy->rowCount() == 0)
        {
            ui->tableViewProjects->setCurrentIndex(QModelIndex{});
            _currentProjectChanged(QModelIndex{});
        }
        else if (!ui->tableViewProjects->currentIndex().isValid())
        {
            const int nextRow = qBound(0, firstProxyRow, m_projectsProxy->rowCount() - 1);
            ui->tableViewProjects->setCurrentIndex(
                m_projectsProxy->index(nextRow, TableProjects::IND_NAME));
        }
    }
    _updateArchiveButtonState();
}

void PaneGeneration::_currentProjectChanged(const QModelIndex &current)
{
    const QModelIndex sourceIndex = (current.isValid() && m_projectsProxy)
        ? m_projectsProxy->mapToSource(current)
        : current;
    if (!sourceIndex.isValid())
    {
        for (AbstractGenerationMethodUi *m : AbstractGenerationMethodUi::orderedMethods())
        {
            m->onPaneHidden(m_workspaceWidgets.value(m->methodId()));
        }
        if (m_workspaceModeBar) m_workspaceModeBar->hide();
        if (m_rightModeStack) m_rightModeStack->setCurrentWidget(ui->toolBox);
        m_projectMapper->setCurrentIndex(-1);
        ui->lineEditKeyword->clear();
        ui->lineEditHookIdea->clear();
        ui->labelImage->clear();
        ui->labelImage2->clear();
        m_hooksModel->removeRows(0, m_hooksModel->rowCount());
        ui->treeViewGenerations->clear();
        m_currentVideoPreviewPath.clear();
        _releaseMediaPlayer();
        m_previewImageFiles.clear();
        m_buttonPrevImage->hide();
        m_buttonNextImage->hide();
        m_labelImageNav->hide();
        m_stackedPreview->setCurrentWidget(m_labelPreviewEmpty);
        m_labelGenerationHook->clear();
        m_labelGenerationDescription->clear();
        m_currentPreviewHook.clear();
        m_buttonFavoriteHook->setEnabled(false);
        if (m_buttonCopyHook) m_buttonCopyHook->setEnabled(false);
        if (m_buttonCopyDescription) m_buttonCopyDescription->setEnabled(false);
        m_currentPreviewVideoPrompt.clear();
        m_buttonFavoriteVideoPrompt->setEnabled(false);
        ui->buttonGenerateAgain->setEnabled(false);
        ui->lineEditExtraPrompt->setEnabled(false);
        ui->buttonPublish->setEnabled(false);
        ui->buttonPublish->setText(tr("Mark published"));
        ui->buttonPublish->setToolTip(tr("Mark this video as published"));
        _syncMethodUiForRow(-1, /*notifyProjectSelected=*/false);
        _updateArchiveButtonState();
        return;
    }
    m_projectMapper->setCurrentModelIndex(sourceIndex);
    const int row = sourceIndex.row();

    // The Generation page follows the selection: project folder, past
    // generations and the suggestions of the latest one.
    const QString projectPath = m_projects->projectGenerationsDir(row).absolutePath();
    m_filesModel->setRootPath(projectPath);
    ui->treeViewFiles->setRootIndex(m_filesModel->index(projectPath));
    _refreshGenerationsView(row);

    m_hooksModel->removeRows(0, m_hooksModel->rowCount());
    const auto records = m_videos->recordsForProject(m_projects->projectId(row));
    if (!records.isEmpty())
    {
        _refreshHooksView(m_projects->generationTempDir(row, records.first()->shortCode));
    }

    const QPixmap pixmap{m_projects->absoluteImagePath(row)};
    if (pixmap.isNull())
    {
        ui->labelImage->clear();
    }
    else
    {
        ui->labelImage->setPixmap(pixmap.scaled(
            ui->labelImage->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    QPixmap pixmap2{m_projects->absoluteImagePath2(row)};
    if (pixmap2.isNull())
    {
        const QString refPreview = _ensureResearchReferencePreview(row);
        if (!refPreview.isEmpty())
        {
            pixmap2 = QPixmap{refPreview};
            ui->labelImage2->setToolTip(
                tr("Research reference scene / video (its product will be replaced by your product during image regeneration)"));
        }
    }
    if (pixmap2.isNull())
    {
        ui->labelImage2->clear();
    }
    else
    {
        ui->labelImage2->setPixmap(pixmap2.scaled(
            ui->labelImage2->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    _refreshSourceCatalogProducts();
    _syncMethodUiForRow(row, /*notifyProjectSelected=*/true);
    _updateArchiveButtonState();
}

AbstractCli *PaneGeneration::_promptCli() const
{
    return ui->comboBoxCli->currentData().value<AbstractCli *>();
}

void PaneGeneration::_generate()
{
    const int row = currentProjectRow();
    if (row < 0)
    {
        QMessageBox::information(this, tr("No project selected"),
            tr("Select the project to generate in the table first."));
        return;
    }
    if (AbstractGenerationMethodUi *uiMethod = _uiMethodForRow(row))
    {
        uiMethod->onGenerateClicked(*this, row);
        return;
    }
    runStandardSingleGeneration(row);
}

void PaneGeneration::resumeCurrentProjectGeneration()
{
    const int row = currentProjectRow();
    if (row < 0)
    {
        return;
    }
    if (AbstractGenerationMethodUi *uiMethod = _uiMethodForRow(row))
    {
        uiMethod->onResumeOrReviewClicked(*this, row);
    }
}

void PaneGeneration::runStandardSingleGeneration(int row)
{
    if (row < 0 || !m_projects || row >= m_projects->rowCount())
    {
        return;
    }
    const QUuid projectId = m_projects->projectId(row);

    const QString imagePath = m_projects->absoluteImagePath(row);
    const bool hasImage = !imagePath.isEmpty() && QFileInfo::exists(imagePath);
    // When not regenerated, rides along unchanged into every job (see
    // _resolveSecondaryImage). When regenerated ("apply this on 2 images"),
    // m_runImagePath2 will be updated to point at its regenerated output.
    m_runImagePath2 = m_projects->absoluteImagePath2(row);
    const bool hasSecondaryImage = !m_runImagePath2.isEmpty() && QFileInfo::exists(m_runImagePath2);
    const QString previousGenerated = _latestGeneratedImage(row);
    const bool hasPreviousGenerated = !previousGenerated.isEmpty();
    const QString researchRefMedia = _researchReferenceMediaPath(row);
    const bool hasResearchReference = !researchRefMedia.isEmpty();
    const QString researchRefPreview = hasResearchReference
        ? _ensureResearchReferencePreview(row)
        : QString{};

    // Always shown: the video format is picked here even without an input
    // image (the image choices are then hidden).
    DialogGenerationOptions dialog{m_availableClis, hasImage,
                                   hasPreviousGenerated, previousGenerated,
                                   hasSecondaryImage, this,
                                   hasResearchReference, researchRefPreview};
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    const auto mode = dialog.imageMode();
    AbstractCli *imageCli = dialog.imageCli();
    const bool whiteBackgroundProduct = dialog.whiteBackgroundProduct();
    const bool applyBothImages = dialog.applyToBothImages() && hasSecondaryImage;
    const QString videoFormatLabel
        = DialogGenerationOptions::formatLabel(dialog.videoFormat());
    m_runSwapInstruction = dialog.swapInstruction();
    m_runReferenceSceneFile.clear();
    m_runReferenceMotionFrames.clear();
    m_runPreferVideoAnimation = (mode == DialogGenerationOptions::ImageMode::ReplaceReferenceProduct)
        || (mode == DialogGenerationOptions::ImageMode::ReusePrevious && hasResearchReference);

    _openProgress();

    // Every artifact of this run (image variant, prompts, suggestions,
    // frames, rejected takes, the final video) lands in one scratch folder
    // until the generation succeeds — then _finalizeGeneration sorts it into
    // its own generations/<shortCode>/ home. Reset now: a previous
    // cancelled/failed run's leftovers must never leak into this one.
    m_projects->resetStagingDir(row);
    const QDir staging = m_projects->stagingDir(row);
    QString researchError;
    if (!ResearchProject::snapshot(m_projects->projectDir(row), staging, &researchError))
    {
        _finishProgress(researchError);
        return;
    }
    if (hasResearchReference)
    {
        m_runReferenceMotionFrames = _stageResearchReferenceFrames(
            row, staging, &m_runReferenceSceneFile);
    }
    m_runGenerations.clear();

    // A/B test: sample one value per property, weighted by the accumulated
    // statistics (the randomness lives here, deterministic to inspect — the
    // CLI downstream may only drop mismatches, never swap values). One
    // recipe PER SUGGESTED PROMPT SLOT (see PROMPT_VARIANT_COUNT below and
    // _suggestPlan) so the 3 prompts the user picks between in
    // DialogGenerationPlan carry genuinely different recipes to compare —
    // sampleVariants coordinates the 3 draws (weighted shuffle instead of 3
    // independent i.i.d. picks), so a property with >= 3 candidate values
    // is GUARANTEED to show 3 distinct ones instead of the same value
    // showing up 2-3 times by chance, which independent draws frequently did.
    m_runShortCode.clear();
    m_runSampledVariants = PropertySampler::sampleVariants(
        *m_properties, *m_videos, PROMPT_VARIANT_COUNT);
    for (int variant = 0; variant < m_runSampledVariants.size(); ++variant)
    {
        QStringList picks;
        for (const auto &sampled : m_runSampledVariants[variant])
        {
            picks << QStringLiteral("%1=%2").arg(sampled.propertyName, sampled.valueName);
        }
        _logProgress(tr("A/B recipe %1/%2: %3").arg(variant + 1)
            .arg(m_runSampledVariants.size()).arg(picks.join(QStringLiteral(", "))));
    }

    if (mode == DialogGenerationOptions::ImageMode::ReusePrevious
        && hasPreviousGenerated)
    {
        // Copied into this run's own staging folder rather than referenced
        // in place: staging is self-contained and gets swept as a whole.
        const QString target = staging.absoluteFilePath(GENERATED_IMAGE_NAME);
        QFile::copy(previousGenerated, target);
        m_runImagePath = target;
        _logProgress(tr("Reusing the previously regenerated image (%1).")
            .arg(GENERATED_IMAGE_NAME));

        const QFileInfo prevInfo{previousGenerated};
        const QString candidate2 = prevInfo.dir().absoluteFilePath(GENERATED_IMAGE_NAME_2);
        if (QFileInfo::exists(candidate2))
        {
            const QString target2 = staging.absoluteFilePath(GENERATED_IMAGE_NAME_2);
            QFile::remove(target2);
            QFile::copy(candidate2, target2);
            m_runImagePath2 = target2;
            _logProgress(tr("Reusing the previously regenerated secondary image (%1).")
                .arg(GENERATED_IMAGE_NAME_2));
        }

        _openGenerationPlanDialog(projectId, videoFormatLabel);
        return;
    }
    if (mode == DialogGenerationOptions::ImageMode::KeepInput || !imageCli)
    {
        m_runImagePath = imagePath;
        _openGenerationPlanDialog(projectId, videoFormatLabel);
        return;
    }

    // Image step first; the prompt suggestion runs once it produced its file.
    // The CLI runs with staging as its working directory — copy the source
    // image there first so "the file '<name>' in the current working
    // directory" is actually true (staging is otherwise empty at this point).
    QString imageRef = QFileInfo{imagePath}.fileName();
    if (mode == DialogGenerationOptions::ImageMode::ReplaceReferenceProduct)
    {
        if (m_runReferenceSceneFile.isEmpty())
        {
            _finishProgress(tr("Could not extract a reference frame from the Research media."));
            return;
        }
        const QString suffix = QFileInfo{imagePath}.suffix().isEmpty()
            ? QStringLiteral("jpg")
            : QFileInfo{imagePath}.suffix().toLower();
        imageRef = QStringLiteral("my_product.%1").arg(suffix);
    }
    const QString stagedSourceImage = staging.absoluteFilePath(imageRef);
    QFile::remove(stagedSourceImage);
    QFile::copy(imagePath, stagedSourceImage);

    if (mode == DialogGenerationOptions::ImageMode::ReplaceReferenceProduct)
    {
        _logProgress(tr("Step 1/2 — Replacing reference product with your product using %1...")
            .arg(imageCli->getName()));
        _runImageStep(projectId, mode, imageCli, imageRef, videoFormatLabel,
                      false, GENERATED_IMAGE_NAME, QString{});
        return;
    }

    QString imageRef2;
    if (applyBothImages && !m_runImagePath2.isEmpty() && QFileInfo::exists(m_runImagePath2))
    {
        imageRef2 = QFileInfo{m_runImagePath2}.fileName();
        if (imageRef2 == imageRef)
        {
            imageRef2 = QStringLiteral("input_secondary_%1").arg(imageRef2);
        }
        const QString stagedSourceImage2 = staging.absoluteFilePath(imageRef2);
        QFile::remove(stagedSourceImage2);
        QFile::copy(m_runImagePath2, stagedSourceImage2);
    }

    if (applyBothImages && !imageRef2.isEmpty())
    {
        _logProgress(mode == DialogGenerationOptions::ImageMode::RegenerateInput
            ? (whiteBackgroundProduct
                ? tr("Isolating product on white (image 1/2) with %1...").arg(imageCli->getName())
                : tr("Regenerating input image 1/2 with %1...").arg(imageCli->getName()))
            : tr("Bootstrapping image 1/2 with %1...").arg(imageCli->getName()));
        _runImageStep(projectId, mode, imageCli, imageRef, videoFormatLabel,
                      whiteBackgroundProduct, GENERATED_IMAGE_NAME, imageRef2);
    }
    else
    {
        _logProgress(mode == DialogGenerationOptions::ImageMode::RegenerateInput
            ? (whiteBackgroundProduct
                ? tr("Isolating the product on white with %1...").arg(imageCli->getName())
                : tr("Regenerating the input image with %1...").arg(imageCli->getName()))
            : tr("Bootstrapping a new image with %1...").arg(imageCli->getName()));
        _runImageStep(projectId, mode, imageCli, imageRef, videoFormatLabel,
                      whiteBackgroundProduct, GENERATED_IMAGE_NAME, QString{});
    }
}

void PaneGeneration::_runImageStep(const QUuid &projectId,
                                   DialogGenerationOptions::ImageMode mode,
                                   AbstractCli *imageCli, const QString &imageRef,
                                   const QString &videoFormatLabel,
                                   bool whiteBackgroundProduct,
                                   const QString &outputFileName,
                                   const QString &nextImageRef,
                                   int attempt)
{
    // The loop keeps going on ordinary failures (an image CLI can be
    // flaky) — it only stops for login/quota errors, which need a human to
    // fix before anything can succeed, and as a safety net if the exact
    // same failure repeats many times in a row (a persistent bug will not
    // fix itself by retrying forever).
    constexpr int MAX_SAME_ERROR_REPEATS = 10;
    const int row = m_projects->rowOfId(projectId);
    if (row < 0)
    {
        return;
    }
    const QDir staging = m_projects->stagingDir(row);

    QString productSummary;
    QString adaptationNotes;
    if (mode == DialogGenerationOptions::ImageMode::ReplaceReferenceProduct)
    {
        QJsonObject researchCtx;
        _researchReferenceMediaPath(row, &researchCtx);
        const QJsonObject prod = researchCtx.value(QStringLiteral("product")).toObject();
        const QJsonObject ref = researchCtx.value(QStringLiteral("reference")).toObject();
        QStringList prodParts;
        if (!prod.value(QStringLiteral("brand")).toString().trimmed().isEmpty())
            prodParts << prod.value(QStringLiteral("brand")).toString().trimmed();
        if (!prod.value(QStringLiteral("color")).toString().trimmed().isEmpty())
            prodParts << prod.value(QStringLiteral("color")).toString().trimmed();
        if (!prod.value(QStringLiteral("title")).toString().trimmed().isEmpty())
            prodParts << prod.value(QStringLiteral("title")).toString().trimmed();
        productSummary = prodParts.join(QStringLiteral(" · "));
        adaptationNotes = ref.value(QStringLiteral("notes")).toString().trimmed();
    }

    setEnabled(false);
    const int policyFallbackAfter = _policyFallbackAfter();
    const QString policyFallbackCliName = _policyFallbackCliName();
    AbstractCli *policyFallbackCli = _policyFallbackImageCli(policyFallbackCliName);
    const bool useFallbackThisAttempt = (attempt == policyFallbackAfter + 1)
        && policyFallbackCli && policyFallbackCli != imageCli && policyFallbackCli->canGenImages();
    AbstractCli *activeCli = useFallbackThisAttempt ? policyFallbackCli : imageCli;
    if (useFallbackThisAttempt)
    {
        _logProgress(tr("⚠ %1 failed image step %2 time(s) — switching automatically to %3 fallback!")
            .arg(imageCli->getName()).arg(policyFallbackAfter).arg(activeCli->getName()));
    }
    const QDateTime callStart = QDateTime::currentDateTime();
    activeCli->runPromptAsync(
        imageStepPrompt(mode, imageRef, videoFormatLabel, whiteBackgroundProduct,
                        outputFileName, m_runReferenceSceneFile, productSummary,
                        adaptationNotes, m_runSwapInstruction),
        staging.absolutePath(),
        this,
        [this, projectId, mode, imageCli, activeCli, imageRef, videoFormatLabel,
         whiteBackgroundProduct, outputFileName, nextImageRef, attempt, callStart](CliRunResult result) {
        setEnabled(true);
        const int row = m_projects->rowOfId(projectId);
        if (row < 0)
        {
            return;
        }
        const QDir staging = m_projects->stagingDir(row);
        const QString targetPath = staging.absoluteFilePath(outputFileName);

        bool producedFile = result.processStarted && result.exitCode == 0
            && QFileInfo::exists(targetPath);

        // Same Antigravity/Grok quirk already worked around in
        // ImageGeneratorCli::generate(): check explicit stdout image path or
        // CLI fallback scratch dirs before concluding nothing was produced.
        QString recoveredFrom;
        if (!producedFile && result.processStarted && result.exitCode == 0 && !result.output.isEmpty())
        {
            static const QRegularExpression reAbsImg(
                QStringLiteral(R"((/[A-Za-z0-9_./+\-@% ]+?\.(?:png|jpg|jpeg|webp)))"),
                QRegularExpression::CaseInsensitiveOption);
            QRegularExpressionMatchIterator it = reAbsImg.globalMatch(result.output);
            QFileInfo newestMentioned;
            while (it.hasNext())
            {
                const QFileInfo fi(it.next().captured(1).trimmed());
                if (fi.exists() && fi.isFile() && fi.size() > 64
                    && fi.lastModified().addSecs(3) >= callStart)
                {
                    if (!newestMentioned.exists() || fi.lastModified() > newestMentioned.lastModified())
                    {
                        newestMentioned = fi;
                    }
                }
            }
            if (newestMentioned.exists())
            {
                QFile::remove(targetPath);
                if (QFile::copy(newestMentioned.absoluteFilePath(), targetPath))
                {
                    producedFile = true;
                    recoveredFrom = newestMentioned.absolutePath();
                }
            }
        }
        if (!producedFile && result.processStarted && result.exitCode == 0)
        {
            for (const QString &fallbackDir : activeCli->outputFallbackDirs())
            {
                const QString fallbackPath
                    = QDir{fallbackDir}.absoluteFilePath(outputFileName);
                const QFileInfo fallbackInfo{fallbackPath};
                if (!fallbackInfo.exists() || fallbackInfo.lastModified() < callStart)
                {
                    continue;
                }
                QFile::remove(targetPath);
                if (QFile::rename(fallbackPath, targetPath)
                    || (QFile::copy(fallbackPath, targetPath) && QFile::remove(fallbackPath)))
                {
                    producedFile = true;
                    recoveredFrom = fallbackDir;
                    break;
                }
            }
        }

        if (producedFile)
        {
            if (outputFileName == GENERATED_IMAGE_NAME_2)
            {
                m_runImagePath2 = targetPath;
            }
            else
            {
                m_runImagePath = targetPath;
            }
            if (!recoveredFrom.isEmpty())
            {
                _logProgress(tr("Image step: the file landed in %1 instead of "
                    "the requested folder — recovered it from there.")
                    .arg(recoveredFrom));
            }
            _logProgress(tr("Image step done (%1).").arg(outputFileName));

            if (mode == DialogGenerationOptions::ImageMode::ReplaceReferenceProduct)
            {
                // Persist the product-swapped starting image onto the project immediately
                // so the user never loses it even if they cancel video animation or rerun later.
                const QString savedInProject
                    = m_projects->projectDir(row).absoluteFilePath(GENERATED_IMAGE_NAME);
                QFile::remove(savedInProject);
                QFile::copy(targetPath, savedInProject);

                const int decision = _reviewSwappedImageDialog(
                    staging.absoluteFilePath(m_runReferenceSceneFile),
                    staging.absoluteFilePath(imageRef),
                    targetPath,
                    &m_runSwapInstruction);
                if (decision == 2)
                {
                    QFile::remove(targetPath);
                    _logProgress(tr("Regenerating product-swapped starting image with %1...")
                        .arg(imageCli->getName()));
                    _runImageStep(projectId, mode, imageCli, imageRef, videoFormatLabel,
                                  false, outputFileName, QString{}, 1);
                    return;
                }
                if (decision == 0)
                {
                    _finishProgress(tr("Saved regenerated starting image (%1). Click Generate anytime to animate it.")
                        .arg(GENERATED_IMAGE_NAME));
                    return;
                }
                _logProgress(tr("Step 2/2 — Preparing video animation from the approved starting image..."));
            }

            if (!nextImageRef.isEmpty())
            {
                _logProgress(mode == DialogGenerationOptions::ImageMode::RegenerateInput
                    ? (whiteBackgroundProduct
                        ? tr("Isolating product on white (image 2/2) with %1...").arg(imageCli->getName())
                        : tr("Regenerating input image 2/2 with %1...").arg(imageCli->getName()))
                    : tr("Bootstrapping image 2/2 with %1...").arg(imageCli->getName()));
                _runImageStep(projectId, mode, imageCli, nextImageRef, videoFormatLabel,
                              whiteBackgroundProduct, GENERATED_IMAGE_NAME_2, QString{}, 1);
                return;
            }

            _openGenerationPlanDialog(projectId, videoFormatLabel);
            return;
        }

        const QString reason = !result.processStarted || result.exitCode != 0
            ? friendlyCliError(activeCli, result)
            : tr("the CLI finished but did not produce %1. CLI output: %2")
                .arg(outputFileName, result.output.left(500));

        // Login/quota problems on the primary CLI will not fix themselves — pause here
        // (if it was the fallback CLI hitting its own quota, return cleanly to primary).
        if (activeCli == imageCli
            && result.processStarted
            && imageCli->classifyError(result.errorOutput) != CliErrorKind::Other)
        {
            _finishProgress(tr("Image step paused: %1").arg(reason));
            return;
        }
        if (attempt >= MAX_SAME_ERROR_REPEATS)
        {
            _finishProgress(tr("Image step failed after %1 attempts: %2")
                .arg(MAX_SAME_ERROR_REPEATS).arg(reason));
            return;
        }
        _logProgress(tr("Image step failed (%1) — trying again (attempt %2)...")
            .arg(reason.left(200)).arg(attempt + 1));
        _runImageStep(projectId, mode, imageCli, imageRef, videoFormatLabel,
                     whiteBackgroundProduct, outputFileName, nextImageRef, attempt + 1);
    });
}

QString PaneGeneration::_latestGeneratedImage(int row) const
{
    const QString projectRootSaved
        = m_projects->projectDir(row).absoluteFilePath(GENERATED_IMAGE_NAME);
    const QFileInfo projectRootInfo{projectRootSaved};

    const QUuid projectId = m_projects->projectId(row);
    const QString idString = projectId.toString(QUuid::WithoutBraces);
    const QDir genBaseDir = m_projects->projectGenerationsDir(row);
    for (const auto *record : m_videos->recordsForProject(projectId))
    {
        // Constructed directly (not via generationTempDir()) so probing
        // never creates folders for old/deleted generations as a side effect.
        const QStringList candidates{
            genBaseDir.absoluteFilePath(
                QStringLiteral("%1/%2/%3").arg(record->shortCode, idString, GENERATED_IMAGE_NAME)),
            genBaseDir.absoluteFilePath(
                QStringLiteral("%1/temp/%2").arg(record->shortCode, GENERATED_IMAGE_NAME)),
            m_projects->projectDir(row).absoluteFilePath(
                QStringLiteral("generations/%1/temp/%2").arg(record->shortCode, GENERATED_IMAGE_NAME))
        };
        for (const QString &cand : candidates)
        {
            const QFileInfo candInfo{cand};
            if (candInfo.exists())
            {
                if (projectRootInfo.exists() && projectRootInfo.lastModified() > candInfo.lastModified())
                {
                    return projectRootSaved;
                }
                return cand;
            }
        }
    }
    return projectRootInfo.exists() ? projectRootSaved : QString{};
}

QString PaneGeneration::_latestGeneratedImage2(int row) const
{
    const QUuid projectId = m_projects->projectId(row);
    const QString idString = projectId.toString(QUuid::WithoutBraces);
    const QDir genBaseDir = m_projects->projectGenerationsDir(row);
    for (const auto *record : m_videos->recordsForProject(projectId))
    {
        const QString candidateNew = genBaseDir.absoluteFilePath(
            QStringLiteral("%1/%2/%3").arg(record->shortCode, idString, GENERATED_IMAGE_NAME_2));
        if (QFileInfo::exists(candidateNew))
        {
            return candidateNew;
        }
        const QString candidateNewTemp = genBaseDir.absoluteFilePath(
            QStringLiteral("%1/temp/%2").arg(record->shortCode, GENERATED_IMAGE_NAME_2));
        if (QFileInfo::exists(candidateNewTemp))
        {
            return candidateNewTemp;
        }
        const QString candidateLegacy = m_projects->projectDir(row).absoluteFilePath(
            QStringLiteral("generations/%1/temp/%2")
                .arg(record->shortCode, GENERATED_IMAGE_NAME_2));
        if (QFileInfo::exists(candidateLegacy))
        {
            return candidateLegacy;
        }
    }
    const QString legacy
        = m_projects->projectDir(row).absoluteFilePath(GENERATED_IMAGE_NAME_2);
    return QFileInfo::exists(legacy) ? legacy : QString{};
}

QString PaneGeneration::_researchReferenceMediaPath(int row, QJsonObject *outContext) const
{
    if (row < 0)
    {
        return QString{};
    }
    const QDir projDir = m_projects->projectDir(row);
    QFile file{projDir.filePath(QStringLiteral("research_context.json"))};
    if (!file.open(QIODevice::ReadOnly))
    {
        return QString{};
    }
    const QJsonObject ctx = QJsonDocument::fromJson(file.readAll()).object();
    if (outContext)
    {
        *outContext = ctx;
    }
    const QString relMedia = ctx.value(QStringLiteral("referenceLocalMedia")).toString().trimmed();
    if (relMedia.isEmpty())
    {
        return QString{};
    }
    const QString fullPath = projDir.filePath(relMedia);
    return QFileInfo::exists(fullPath) ? fullPath : QString{};
}

QString PaneGeneration::_ensureResearchReferencePreview(int row) const
{
    const QString mediaPath = _researchReferenceMediaPath(row);
    if (mediaPath.isEmpty())
    {
        return QString{};
    }
    if (!QPixmap{mediaPath}.isNull())
    {
        return mediaPath;
    }
    const QString previewCache = mediaPath + QStringLiteral(".preview.png");
    if (QFileInfo::exists(previewCache) && !QPixmap{previewCache}.isNull())
    {
        return previewCache;
    }
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!ffmpeg.isEmpty())
    {
        const QString suffix = QFileInfo{mediaPath}.suffix().toLower();
        const bool isVid = (suffix == QLatin1String("mp4")
                            || suffix == QLatin1String("mov")
                            || suffix == QLatin1String("webm"));
        QProcess proc;
        QStringList args{QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error")};
        if (isVid)
        {
            args << QStringLiteral("-ss") << QStringLiteral("0.15");
        }
        args << QStringLiteral("-i") << mediaPath
             << QStringLiteral("-frames:v") << QStringLiteral("1")
             << previewCache;
        proc.start(ffmpeg, args);
        proc.waitForFinished(8'000);
        if ((!QFileInfo::exists(previewCache) || QPixmap{previewCache}.isNull()) && isVid)
        {
            QProcess fallbackProc;
            fallbackProc.start(ffmpeg, {
                QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                QStringLiteral("-i"), mediaPath,
                QStringLiteral("-frames:v"), QStringLiteral("1"),
                previewCache
            });
            fallbackProc.waitForFinished(8'000);
        }
        if (QFileInfo::exists(previewCache) && !QPixmap{previewCache}.isNull())
        {
            return previewCache;
        }
    }
    return QString{};
}

QStringList PaneGeneration::_stageResearchReferenceFrames(int row, const QDir &staging,
                                                          QString *outSceneFileName) const
{
    if (outSceneFileName)
    {
        outSceneFileName->clear();
    }
    const QString mediaPath = _researchReferenceMediaPath(row);
    if (mediaPath.isEmpty())
    {
        return {};
    }

    const QString suffix = QFileInfo{mediaPath}.suffix().toLower();
    const bool isVid = (suffix == QLatin1String("mp4")
                        || suffix == QLatin1String("mov")
                        || suffix == QLatin1String("webm"));
    const QString sceneName = QStringLiteral("reference_scene.png");
    const QString sceneDest = staging.absoluteFilePath(sceneName);
    QFile::remove(sceneDest);

    if (!isVid)
    {
        QImage img{mediaPath};
        if (!img.isNull() && img.save(sceneDest, "PNG"))
        {
            if (outSceneFileName) *outSceneFileName = sceneName;
            return {sceneName};
        }
        const QString previewPath = _ensureResearchReferencePreview(row);
        if (!previewPath.isEmpty() && QFile::copy(previewPath, sceneDest))
        {
            if (outSceneFileName) *outSceneFileName = sceneName;
            return {sceneName};
        }
        return {};
    }

    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
    {
        return {};
    }

    double durationSec = 0.0;
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (!ffprobe.isEmpty())
    {
        QProcess probe;
        probe.start(ffprobe, {
            QStringLiteral("-v"), QStringLiteral("error"),
            QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
            QStringLiteral("-of"), QStringLiteral("default=noprint_wrappers=1:nokey=1"),
            mediaPath
        });
        if (probe.waitForFinished(5'000) && probe.exitCode() == 0)
        {
            durationSec = QString::fromUtf8(probe.readAllStandardOutput()).trimmed().toDouble();
        }
    }

    const auto extractAt = [&](double sec, const QString &destPath) -> bool {
        QFile::remove(destPath);
        QProcess proc;
        QStringList args{QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error")};
        if (sec > 0.02)
        {
            args << QStringLiteral("-ss") << QString::number(sec, 'f', 2);
        }
        args << QStringLiteral("-i") << mediaPath
             << QStringLiteral("-frames:v") << QStringLiteral("1")
             << destPath;
        proc.start(ffmpeg, args);
        return proc.waitForFinished(8'000) && QFileInfo::exists(destPath) && !QPixmap{destPath}.isNull();
    };

    const double openingSec = durationSec > 0.4 ? qMin(0.20, durationSec * 0.10) : 0.0;
    if (!extractAt(openingSec, sceneDest))
    {
        extractAt(0.0, sceneDest);
    }
    if (!QFileInfo::exists(sceneDest))
    {
        return {};
    }
    if (outSceneFileName)
    {
        *outSceneFileName = sceneName;
    }

    QStringList stagedFrames;
    if (durationSec >= 0.8)
    {
        const QList<double> ratios{0.08, 0.36, 0.64, 0.90};
        for (int i = 0; i < ratios.size(); ++i)
        {
            const QString fname = QStringLiteral("reference_frame_%1.png").arg(i + 1);
            const QString fdest = staging.absoluteFilePath(fname);
            if (extractAt(durationSec * ratios[i], fdest))
            {
                stagedFrames << fname;
            }
        }
    }
    if (stagedFrames.isEmpty())
    {
        const QString fname = QStringLiteral("reference_frame_1.png");
        const QString fdest = staging.absoluteFilePath(fname);
        QFile::remove(fdest);
        if (QFile::copy(sceneDest, fdest))
        {
            stagedFrames << fname;
        }
        else
        {
            stagedFrames << sceneName;
        }
    }
    return stagedFrames;
}

int PaneGeneration::_reviewSwappedImageDialog(const QString &referenceScenePath,
                                              const QString &myProductPath,
                                              const QString &generatedImagePath,
                                              QString *inOutTweakInstruction)
{
    QDialog dlg{this};
    dlg.setObjectName(QStringLiteral("dialogReviewSwappedImage"));
    dlg.setWindowTitle(tr("Step 1/2 — Check regenerated starting image before video animation"));
    dlg.resize(940, 540);

    auto *rootLayout = new QVBoxLayout{&dlg};
    auto *intro = new QLabel{
        tr("Verify that your product cleanly replaced the reference product. "
           "When it looks right, click \"Animate this image →\" to generate the video.")};
    intro->setWordWrap(true);
    rootLayout->addWidget(intro);

    auto *cardsRow = new QHBoxLayout;
    const auto addCard = [&](const QString &caption, const QString &imgPath,
                             const QSize &targetSize, bool highlight) {
        auto *box = new QFrame;
        box->setFrameShape(QFrame::StyledPanel);
        if (highlight)
        {
            box->setStyleSheet(QStringLiteral(
                "QFrame { border: 2px solid #58a6ff; border-radius: 6px; padding: 6px; }"));
        }
        auto *col = new QVBoxLayout{box};
        auto *title = new QLabel{caption};
        title->setAlignment(Qt::AlignCenter);
        if (highlight)
        {
            title->setStyleSheet(QStringLiteral("font-weight: 600; color: #58a6ff;"));
        }
        col->addWidget(title);
        auto *imgLabel = new QLabel;
        imgLabel->setAlignment(Qt::AlignCenter);
        imgLabel->setMinimumSize(targetSize);
        const QPixmap px{imgPath};
        if (!px.isNull())
        {
            imgLabel->setPixmap(px.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
        else
        {
            imgLabel->setText(tr("(preview unavailable)"));
        }
        col->addWidget(imgLabel, 1);
        cardsRow->addWidget(box, highlight ? 2 : 1);
    };

    addCard(tr("1. Reference scene"), referenceScenePath, QSize(220, 320), false);
    addCard(tr("2. Your product"), myProductPath, QSize(220, 320), false);
    addCard(tr("3. Regenerated image (to animate)"), generatedImagePath, QSize(320, 360), true);
    rootLayout->addLayout(cardsRow, 1);

    auto *tweakRow = new QHBoxLayout;
    tweakRow->addWidget(new QLabel{tr("Optional tweak if regenerating:")});
    auto *tweakEdit = new QLineEdit{inOutTweakInstruction ? *inOutTweakInstruction : QString{}};
    tweakEdit->setObjectName(QStringLiteral("editRegenerateTweak"));
    tweakEdit->setPlaceholderText(
        tr("e.g. \"make the heel strap thinner\", \"zoom slightly closer on the shoes\"…"));
    tweakEdit->setClearButtonEnabled(true);
    tweakRow->addWidget(tweakEdit, 1);
    rootLayout->addLayout(tweakRow);

    int decision = 0;
    auto *btnRow = new QHBoxLayout;
    auto *regenBtn = new QPushButton{tr("Regenerate image")};
    regenBtn->setObjectName(QStringLiteral("buttonRegenerateSwappedImage"));
    auto *cancelBtn = new QPushButton{tr("Cancel")};
    cancelBtn->setObjectName(QStringLiteral("buttonCancelSwappedImage"));
    auto *acceptBtn = new QPushButton{tr("✓ Animate this image →")};
    acceptBtn->setObjectName(QStringLiteral("buttonAcceptSwappedImage"));
    acceptBtn->setDefault(true);
    acceptBtn->setMinimumHeight(32);
    acceptBtn->setStyleSheet(QStringLiteral("font-weight: 600; padding: 4px 14px;"));

    btnRow->addWidget(regenBtn);
    btnRow->addStretch();
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(acceptBtn);
    rootLayout->addLayout(btnRow);

    connect(regenBtn, &QPushButton::clicked, &dlg, [&]() {
        if (inOutTweakInstruction) *inOutTweakInstruction = tweakEdit->text().trimmed();
        decision = 2;
        dlg.accept();
    });
    connect(acceptBtn, &QPushButton::clicked, &dlg, [&]() {
        decision = 1;
        dlg.accept();
    });
    connect(cancelBtn, &QPushButton::clicked, &dlg, [&]() {
        decision = 0;
        dlg.reject();
    });

    dlg.exec();
    return decision;
}

void PaneGeneration::_openGenerationPlanDialog(const QUuid &projectId,
                                               const QString &videoFormatLabel)
{
    const int initialRow = m_projects->rowOfId(projectId);
    if (initialRow < 0)
    {
        _finishProgress(tr("The project no longer exists."));
        return;
    }
    const QDir staging = m_projects->stagingDir(initialRow);
    const QString keyword = m_projects->data(
        m_projects->index(initialRow, TableProjects::IND_KEYWORD)).toString().trimmed();

    QList<QList<DialogGenerationPlan::PlanProperty>> variantProperties;
    variantProperties.resize(m_runSampledVariants.size());
    for (int variant = 0; variant < m_runSampledVariants.size(); ++variant)
    {
        for (const auto &sampled : m_runSampledVariants[variant])
        {
            DialogGenerationPlan::PlanProperty planProperty;
            planProperty.propertyId = sampled.propertyId;
            planProperty.propertyName = sampled.propertyName;
            for (const auto &sibling : sampled.siblings)
            {
                planProperty.options << DialogGenerationPlan::PlanPropertyOption{
                    sibling.id, sibling.name, sibling.promptFragment};
            }
            planProperty.selectedOptionId = sampled.id;
            planProperty.checked = true;
            variantProperties[variant] << planProperty;
        }
    }

    QStringList initialStrategyPrompts;
    DialogGenerationPlan::MotionPromptSuggestionContext motionCtx;
    QFile researchFile(m_projects->projectDir(initialRow).filePath(QStringLiteral("research_context.json")));
    if (researchFile.open(QIODevice::ReadOnly))
    {
        const QJsonObject research = QJsonDocument::fromJson(researchFile.readAll()).object();
        const QJsonObject reference = research.value(QStringLiteral("reference")).toObject();
        const QJsonObject product = research.value(QStringLiteral("product")).toObject();
        const QString prodLabel = !product.value(QStringLiteral("title")).toString().trimmed().isEmpty()
            ? product.value(QStringLiteral("title")).toString().trimmed()
            : keyword;
        const QString refNotes = reference.value(QStringLiteral("notes")).toString().trimmed();
        const QString fallbackMotionPrompt = QStringLiteral(
            "Generate a video: Smoothly animate the starting image with natural human movement "
            "and steady editorial camera tracking that keeps %1 clearly visible and in sharp focus%2.")
            .arg(prodLabel.isEmpty() ? QStringLiteral("the featured product") : prodLabel,
                 refNotes.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(refNotes));
        initialStrategyPrompts << fallbackMotionPrompt;

        motionCtx.cli = _promptCli();
        motionCtx.workingDir = staging.absolutePath();
        motionCtx.videoFormatLabel = videoFormatLabel;
        motionCtx.productSummary = prodLabel;
        motionCtx.referenceTitle = reference.value(QStringLiteral("title")).toString().trimmed();
        motionCtx.adaptationNotes = refNotes;
        if (!m_runImagePath.isEmpty() && QFileInfo::exists(m_runImagePath))
        {
            motionCtx.startingImageFile = m_runImagePath.startsWith(staging.absolutePath())
                ? QFileInfo{m_runImagePath}.fileName()
                : m_runImagePath;
        }
        motionCtx.referenceMotionFrames = m_runReferenceMotionFrames;
    }

    // Hook/description/hashtag generation is deliberately deferred until the
    // user decides to publish a generated creative (via "Mark published",
    // "Hooks...", or Auto-Publish), so DialogGenerationPlan opens with zero wait.
    _logProgress(tr("Opening generation plan (captions & #hashtags will be generated only when publishing)..."));
    DialogGenerationPlan dialog{variantProperties, m_availableClis,
                                m_savedPrompts, videoFormatLabel, this,
                                initialStrategyPrompts, m_runPreferVideoAnimation};
    if (motionCtx.cli)
    {
        dialog.setMotionPromptSuggestionContext(motionCtx);
    }
    if (dialog.exec() != QDialog::Accepted)
    {
        _finishProgress(tr("Cancelled."));
        return;
    }
    const int row = m_projects->rowOfId(projectId);
    if (row < 0)
    {
        _finishProgress(tr("The project no longer exists."));
        return;
    }
    const auto plan = dialog.plan();
    QSet<QUuid> allKeptValueIds{plan.imagePropertyValueIds.begin(),
                                plan.imagePropertyValueIds.end()};
    allKeptValueIds.unite(QSet<QUuid>{plan.slideshowPropertyValueIds.begin(),
                                      plan.slideshowPropertyValueIds.end()});
    for (const auto &video : plan.videos)
    {
        allKeptValueIds.unite(
            QSet<QUuid>{video.propertyValueIds.begin(), video.propertyValueIds.end()});
    }
    _logProgress(tr("%1 A/B propertie(s) confirmed across the plan.")
        .arg(allKeptValueIds.size()));
    const QString mainPrompt = !plan.videos.isEmpty() ? plan.videos.first().prompt
        : plan.slideshow ? plan.slideshowPrompt
        : plan.imagePrompt;
    m_projects->setData(m_projects->index(row, TableProjects::IND_GEN_PROMPT),
                        mainPrompt);
    _logProgress(tr("Plan saved on the project."));

    QList<GenerationJob> jobs;
    if (plan.oneImage && !plan.imagePrompt.isEmpty())
    {
        for (int take = 0; take < plan.imageCount; ++take)
        {
            jobs << GenerationJob{GenerationJob::Image, plan.imagePrompt, QString{},
                                  dialog.imageCli(), plan.imagePropertyValueIds};
        }
    }
    if (plan.slideshow && !plan.slideshowPrompt.isEmpty())
    {
        for (int take = 0; take < plan.slideshowCount; ++take)
        {
            jobs << GenerationJob{GenerationJob::Slideshow, plan.slideshowPrompt,
                                  QString{}, dialog.slideshowCli(),
                                  plan.slideshowPropertyValueIds};
        }
    }
    for (const auto &video : plan.videos)
    {
        for (int take = 0; take < video.count; ++take)
        {
            jobs << GenerationJob{GenerationJob::Video, video.prompt,
                                  video.generatorId, nullptr, video.propertyValueIds};
        }
    }
    m_runVideoFormatLabel = videoFormatLabel;
    _queueJobs(row, projectId, jobs);
}

void PaneGeneration::_queueJobs(int row, const QUuid &projectId,
                                 const QList<GenerationJob> &jobs)
{
    if (jobs.isEmpty())
    {
        _finishProgress(tr("Nothing ticked to generate."));
        return;
    }

    m_jobGroups.clear();
    m_jobCounter = 0;
    for (GenerationJob job : jobs)
    {
        if (job.kind == GenerationJob::Video && !job.repeatUnchanged)
        {
            job.settings = m_generationSettings->settingsFor(job.generatorId);
        }
        m_jobGroups[_jobGroupKey(job)] << job;
    }
    // Snapshotted ONCE, before any job folder exists, so concurrent
    // jobs never see each other's in-progress files (see
    // _prepareJobStaging).
    m_baseStagingEntries = m_projects->stagingDir(row).entryInfoList(
        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);

    _logProgress(tr("%1 job(s) in %2 group(s) queued — different groups "
        "run in parallel.").arg(jobs.size()).arg(m_jobGroups.size()));
    if (m_progress.cancelBtn)
    {
        m_progress.cancelBtn->show();
    }
    setEnabled(false);
    // Deferred to the next event-loop turn: a job that finishes
    // SYNCHRONOUSLY (e.g. "no CLI chosen" skip) could otherwise empty
    // m_jobGroups and trigger the all-done wrap-up (hooks dialog)
    // before every OTHER group even got a chance to start.
    const auto groupKeys = m_jobGroups.keys();
    for (const QString &groupKey : groupKeys)
    {
        QTimer::singleShot(0, this, [this, row, projectId, groupKey]() {
            _runNextInGroup(row, projectId, groupKey);
        });
    }
}

QString PaneGeneration::_jobGroupKey(const GenerationJob &job)
{
    if (job.kind == GenerationJob::Video)
    {
        // Two browser backends sharing the user's default Chrome profile must
        // run sequentially so they never collide on ~/.config/google-chrome.
        if (job.settings.value(QStringLiteral("useSystemChromeProfile"), false).toBool())
        {
            return QStringLiteral("video:system-chrome-profile");
        }
        return QStringLiteral("video:") + job.generatorId;
    }
    return QStringLiteral("cli:")
        + (job.cli ? job.cli->getExecutable() : QStringLiteral("none"));
}

QString PaneGeneration::_jobLabel(const GenerationJob &job)
{
    if (job.kind == GenerationJob::Video)
    {
        AbstractVideoGenerator *generator
            = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(job.generatorId);
        return tr("Video — %1").arg(generator ? generator->getName() : job.generatorId);
    }
    const QString kind
        = job.kind == GenerationJob::Slideshow ? tr("Slideshow") : tr("Image");
    return QStringLiteral("%1 — %2").arg(kind, job.cli ? job.cli->getName() : tr("no CLI"));
}

QDir PaneGeneration::_prepareJobStaging(int row, const QString &jobTag)
{
    const QDir jobDir{m_projects->stagingDir(row).absoluteFilePath(jobTag)};
    QDir{}.mkpath(jobDir.absolutePath());
    for (const QFileInfo &entry : m_baseStagingEntries)
    {
        const QString target = jobDir.absoluteFilePath(entry.fileName());
        if (entry.isDir())
        {
            _copyDirRecursively(entry.absoluteFilePath(), target);
        }
        else
        {
            QFile::copy(entry.absoluteFilePath(), target);
        }
    }
    return jobDir;
}

QString PaneGeneration::_resolveJobImage(const QDir &jobStaging) const
{
    if (m_runImagePath.isEmpty() || !QFileInfo::exists(m_runImagePath))
    {
        return QString{};
    }
    // m_runImagePath already points inside the SHARED base staging (image
    // step / reuse-previous) or at the original source in the project root
    // ("keep input") — either way, this job's isolated folder needs its own
    // copy; the base snapshot already put one there for the former case.
    const QString target = jobStaging.absoluteFilePath(
        QFileInfo{m_runImagePath}.fileName());
    if (!QFileInfo::exists(target))
    {
        QFile::copy(m_runImagePath, target);
    }
    return target;
}

QString PaneGeneration::_resolveSecondaryImage(const QDir &jobStaging) const
{
    if (m_runImagePath2.isEmpty() || !QFileInfo::exists(m_runImagePath2))
    {
        return QString{};
    }
    const QString target = jobStaging.absoluteFilePath(
        QFileInfo{m_runImagePath2}.fileName());
    if (!QFileInfo::exists(target))
    {
        QFile::copy(m_runImagePath2, target);
    }
    return target;
}

void PaneGeneration::_runNextInGroup(int row, const QUuid &projectId, QString groupKey)
{
    QList<GenerationJob> &queue = m_jobGroups[groupKey];
    if (m_batchCancelled)
    {
        queue.clear();
    }
    if (queue.isEmpty())
    {
        m_jobGroups.remove(groupKey);
        if (m_jobGroups.isEmpty())
        {
            // Every group is done (finished, or aborted after its own
            // failure) — the shared staging scratch, and every per-job
            // subfolder under it, is no longer needed by anything.
            setEnabled(true);
            m_projects->stagingDir(row).removeRecursively();
            _stopVideoGeneratorsIfConfigured();
            if (m_batchCancelled)
            {
                _finishProgress(tr("Cancelled. %1 completed generation(s) saved.")
                    .arg(m_runGenerations.size()));
            }
            else if (!m_runGenerations.isEmpty())
            {
                // The last generation to finish is already selected/previewed
                // (see _runImageGenerationJob / _startVideoGeneration) — pick
                // a hook only once the result has actually been seen, via the
                // "Hooks..." button (or double-click), not blindly right now.
                _finishProgress(tr("Done. Review the result, then use "
                    "\"Hooks...\" to pick a hook/description for it."));
            }
            else
            {
                _finishProgress(tr("All jobs failed."));
            }
        }
        return;
    }
    const GenerationJob job = queue.takeFirst();
    const QDir jobStaging = _prepareJobStaging(
        row, QStringLiteral("job_%1").arg(++m_jobCounter));
    if (job.kind == GenerationJob::Video)
    {
        _startVideoGeneration(row, projectId, groupKey, job, jobStaging);
    }
    else
    {
        // insert_or_assign (not operator[]/assignment), which would require
        // QCoro::Task to be default-constructible before it can move-assign.
        m_imageJobTasks.insert_or_assign(groupKey.toStdString(),
            _runImageGenerationJob(row, projectId, groupKey, job, jobStaging));
    }
}

QCoro::Task<void> PaneGeneration::_runImageGenerationJob(int row, QUuid projectId,
                                                         QString groupKey,
                                                         GenerationJob job,
                                                         QDir jobStaging)
{
    AbstractImageGenerator *generator
        = AbstractImageGenerator::ALL_IMAGE_GENERATORS().value(QStringLiteral("cli"));
    const QString label = _jobLabel(job);
    if (!generator || !job.cli)
    {
        _logProgress(tr("[%1] Skipped: no image-capable CLI was chosen.").arg(label));
        QTimer::singleShot(0, this, [this, row, projectId, groupKey]() {
            _runNextInGroup(row, projectId, groupKey);
        });
        co_return;
    }

    QStringList referenceImages;
    const QString referenceImage = _resolveJobImage(jobStaging);
    if (!referenceImage.isEmpty())
    {
        referenceImages << referenceImage;
    }
    // The project's optional second image (a different angle of the same
    // product) — extra reference material for the design-fidelity check
    // (see ImageGeneratorCli::generate()), never itself regenerated.
    const QString secondaryImage = _resolveSecondaryImage(jobStaging);
    if (!secondaryImage.isEmpty())
    {
        referenceImages << secondaryImage;
    }
    const int imageCount = job.kind == GenerationJob::Slideshow ? 5 : 1;

    // The image CLI has no separate aspect-ratio control (unlike a video
    // backend, which can enforce it outside the prompt too) — the only way
    // to make it respect the chosen format is to state it explicitly in
    // every per-image prompt, the same way the video prompts already do.
    QVariantMap settings;
    if (!m_runVideoFormatLabel.isEmpty())
    {
        settings.insert(QStringLiteral("formatLabel"), m_runVideoFormatLabel);
    }
    const QString lessonsSection = m_promptLessons->asPromptSection();
    if (!lessonsSection.isEmpty())
    {
        settings.insert(QStringLiteral("knownPitfalls"), lessonsSection);
    }
    const QString fbCliName = _policyFallbackCliName();
    AbstractCli *fbImgCli = _policyFallbackImageCli(fbCliName);
    if (fbImgCli && fbImgCli != job.cli && fbImgCli->canGenImages())
    {
        settings.insert(QStringLiteral("policyFallbackCli"), QVariant::fromValue(fbImgCli));
        settings.insert(QStringLiteral("policyFallbackAfter"), _policyFallbackAfter());
    }

    _logProgress(tr("[%1] Generating...").arg(label));
    // Named local, assigned (not copy-initialized) from the co_await
    // expression: GCC 13 ICEs on temporaries owned by a co_await call.
    AbstractImageGenerator::Result result;
    result = co_await generator->generate(job.prompt, referenceImages, imageCount,
        jobStaging.absolutePath(), settings, job.cli,
        [this, label](const QString &message) {
            _logProgress(tr("[%1] %2").arg(label, message));
        },
        [this](const QString &lesson) {
            m_promptLessons->addLesson(lesson);
        });

    if (!result.errorMessage.isEmpty())
    {
        // A slideshow can fail partway (e.g. image 3/5) with some real
        // images already produced — errorMessage is the failure signal so
        // a partial set is never silently treated as a success. Only THIS
        // job's group is aborted; independent groups keep going.
        _logProgress(tr("[%1] Failed: %2").arg(label, result.errorMessage));
        m_jobGroups[groupKey].clear();
        QTimer::singleShot(0, this, [this, row, projectId, groupKey]() {
            _runNextInGroup(row, projectId, groupKey);
        });
        co_return;
    }

    QString shortCode;
    const QDir genDir = _finalizeGeneration(row, projectId, result.imagePaths,
                                            jobStaging, job.keptValueIds, &shortCode);
    m_runGenerations << qMakePair(genDir, shortCode);
    _logProgress(tr("[%1] Record %2 created (%3 A/B propertie(s)) — filed in %4.")
        .arg(label, shortCode).arg(job.keptValueIds.size())
        .arg(genDir.absolutePath()));

    _refreshGenerationsView(row);
    for (int i = 0; i < ui->treeViewGenerations->topLevelItemCount(); ++i)
    {
        QTreeWidgetItem *item = ui->treeViewGenerations->topLevelItem(i);
        if (item->text(0) == shortCode)
        {
            ui->treeViewGenerations->setCurrentItem(item);
            break;
        }
    }
    QTimer::singleShot(0, this, [this, row, projectId, groupKey]() {
        _runNextInGroup(row, projectId, groupKey);
    });
}

AbstractCli *PaneGeneration::_imageCli() const
{
    const QString savedName
        = QSettings().value(QStringLiteral("generation/imageCli")).toString();
    AbstractCli *fallback = nullptr;
    for (AbstractCli *cli : m_availableClis)
    {
        if (!cli->canGenImages())
        {
            continue;
        }
        if (cli->getName() == savedName)
        {
            return cli;
        }
        if (!fallback)
        {
            fallback = cli;
        }
    }
    return fallback;
}

QString PaneGeneration::_policyFallbackCliName(const QJsonObject &batchSpec) const
{
    if (batchSpec.contains(QStringLiteral("policyFallbackCli")))
    {
        return batchSpec.value(QStringLiteral("policyFallbackCli")).toString().trimmed();
    }
    if (m_researchStore)
    {
        const QSettings uiSettings(
            m_researchStore->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat);
        if (uiSettings.contains(QStringLiteral("autoBatch/policyFallbackCli")))
        {
            return uiSettings.value(QStringLiteral("autoBatch/policyFallbackCli")).toString().trimmed();
        }
    }
    const QSettings appSettings;
    if (appSettings.contains(QStringLiteral("generation/policyFallbackCli")))
    {
        return appSettings.value(QStringLiteral("generation/policyFallbackCli")).toString().trimmed();
    }
    return QStringLiteral("Grok");
}

int PaneGeneration::_policyFallbackAfter(const QJsonObject &batchSpec) const
{
    if (batchSpec.contains(QStringLiteral("policyFallbackAfter")))
    {
        return qBound(1, batchSpec.value(QStringLiteral("policyFallbackAfter")).toInt(3), 10);
    }
    if (m_researchStore)
    {
        const QSettings uiSettings(
            m_researchStore->directory().filePath(QStringLiteral("ui.ini")), QSettings::IniFormat);
        if (uiSettings.contains(QStringLiteral("autoBatch/policyFallbackAfter")))
        {
            return qBound(1, uiSettings.value(QStringLiteral("autoBatch/policyFallbackAfter"), 3).toInt(), 10);
        }
    }
    return qBound(1, QSettings().value(QStringLiteral("generation/policyFallbackAfter"), 3).toInt(), 10);
}

AbstractCli *PaneGeneration::_policyFallbackImageCli(const QString &fallbackCliName) const
{
    const QString trimmed = fallbackCliName.trimmed();
    if (trimmed.isEmpty())
    {
        return nullptr;
    }
    // Search m_availableClis first so offline tests with injected stub CLIs stay
    // 100% isolated from real installed CLIs on the host machine.
    for (AbstractCli *cli : m_availableClis)
    {
        if (cli && cli->canGenImages() && cli->getName() == trimmed)
        {
            return cli;
        }
    }
    if (trimmed.compare(QLatin1String("Grok"), Qt::CaseInsensitive) == 0)
    {
        for (AbstractCli *cli : m_availableClis)
        {
            if (cli && cli->canGenImages()
                && (cli->getName().startsWith(QLatin1String("Grok"), Qt::CaseInsensitive)
                    || cli->getExecutable().compare(QLatin1String("grok"), Qt::CaseInsensitive) == 0))
            {
                return cli;
            }
        }
    }
    return nullptr;
}

void PaneGeneration::_configurePolicyFallback(VideoGenerationWorkflow::Request &req,
                                              const QString &fallbackCliName,
                                              int fallbackAfter,
                                              AbstractCli *fallbackImageCli) const
{
    const QString trimmedName = fallbackCliName.trimmed();
    const int threshold = qBound(1, fallbackAfter, 10);
    req.policyFallbackAfterRejections = threshold;
    req.policyFallbackCliName.clear();
    req.policyFallbackGeneratorId.clear();
    req.policyFallbackImageCli = nullptr;

    if (trimmedName.isEmpty())
    {
        return;
    }

    if (fallbackImageCli && req.imageCli && fallbackImageCli != req.imageCli
        && fallbackImageCli->canGenImages())
    {
        req.policyFallbackImageCli = fallbackImageCli;
    }

    if (req.generatorId != QLatin1String("google-flow-browser")
        && req.generatorId != QLatin1String("gemini-browser"))
    {
        return;
    }

    AbstractCli *resolvedCli = fallbackImageCli;
    if (!resolvedCli)
    {
        for (AbstractCli *cli : m_availableClis)
        {
            if (cli && cli->getName() == trimmedName)
            {
                resolvedCli = cli;
                break;
            }
        }
    }
    if (!resolvedCli && m_availableClis.isEmpty())
    {
        resolvedCli = AbstractCli::findByName(trimmedName);
    }
    const bool isGrokSelection = trimmedName.startsWith(QLatin1String("Grok"), Qt::CaseInsensitive)
        || (resolvedCli && resolvedCli->getExecutable().compare(QLatin1String("grok"), Qt::CaseInsensitive) == 0);
    if (isGrokSelection && resolvedCli && resolvedCli->isInstalled()
        && AbstractVideoGenerator::ALL_VIDEO_GENERATORS().contains(VideoGeneratorGrok::GENERATOR_ID))
    {
        req.policyFallbackGeneratorId = VideoGeneratorGrok::GENERATOR_ID;
        req.policyFallbackCliName = resolvedCli->getName();
        req.policyFallbackAfterRejections = threshold;
    }
}

void PaneGeneration::_startVideoGeneration(int row, const QUuid &projectId,
                                           const QString &groupKey,
                                           const GenerationJob &job,
                                           const QDir &jobStaging)
{
    const QString label = _jobLabel(job);
    // Each job owns its workflow and signal connections. Its finished handler
    // runs queued, after the coroutine has returned, before starting the next.
    auto *workflow = new VideoGenerationWorkflow(this);

    VideoGenerationWorkflow::Request request;
    request.generatorId = job.generatorId;
    request.repeatUnchanged = job.repeatUnchanged;
    request.prompt = job.prompt;
    request.imagePath = job.repeatUnchanged ? QString{} : _resolveJobImage(jobStaging);
    if (!request.imagePath.isEmpty())
    {
        const QString baseName = QFileInfo{request.imagePath}.fileName();
        request.imageInputMode = (baseName == GENERATED_IMAGE_NAME)
            ? AbstractVideoGenerator::ImageInputMode::ComposedStartFrame
            : AbstractVideoGenerator::ImageInputMode::SubjectReference;
    }
    // The project's optional second image — extra static reference material
    // (see VideoGenerationWorkflow::Request::extraImagePaths), never subject
    // to the self-correction loop that regenerates imagePath.
    const QString secondaryImage = job.repeatUnchanged ? QString{} : _resolveSecondaryImage(jobStaging);
    if (!secondaryImage.isEmpty())
    {
        request.extraImagePaths << secondaryImage;
    }
    if (job.repeatUnchanged)
    {
        for (const QString &fileName : job.sourceImageFiles)
        {
            request.extraImagePaths << jobStaging.absoluteFilePath(fileName);
        }
    }
    // Everything the workflow produces (video, prompt file, rejected takes,
    // extracted frames) lands in this job's OWN isolated staging folder —
    // _finalizeGeneration sorts it all out on success.
    request.outputDir = jobStaging.absolutePath();
    request.contextSummary = QStringLiteral("%1 — %2").arg(
        m_projects->data(m_projects->index(row, TableProjects::IND_KEYWORD)).toString(),
        m_projects->data(m_projects->index(row, TableProjects::IND_HOOK)).toString());
    request.videoFormatLabel = m_runVideoFormatLabel;
    request.settings = job.settings;
    request.decisionCli = _promptCli();
    request.imageCli = _imageCli();
    const QString fbName = _policyFallbackCliName();
    _configurePolicyFallback(request, fbName, _policyFallbackAfter(), _policyFallbackImageCli(fbName));
    request.knownPitfalls = m_promptLessons->asPromptSection();
    request.recordLesson = [this](const QString &lesson) {
        m_promptLessons->addLesson(lesson);
    };

    // The workflow logs into the shared progress dialog; connections have
    // the dialog as receiver, so they die with it and the next run starts
    // clean.
    if (!m_progressDlg)
    {
        _openProgress();
    }
    if (m_progress.cancelBtn)
    {
        m_progress.cancelBtn->show();
        connect(m_progress.cancelBtn, &QPushButton::clicked,
                workflow, &VideoGenerationWorkflow::cancel);
    }
    connect(workflow, &VideoGenerationWorkflow::progress,
            m_progressDlg, [this, label](const QString &message) {
        _logProgress(QStringLiteral("[%1] %2").arg(label, message));
    });
    connect(workflow, &VideoGenerationWorkflow::finished, m_progressDlg,
            [this, row, projectId, groupKey, label, job, jobStaging, workflow]
            (const QString &videoPath, const QString &error) {
        workflow->deleteLater();
        if (!videoPath.isEmpty())
        {
            // Close the statistics loop: the generated video becomes a
            // VideoRecord referencing the confirmed A/B values, filed into
            // its own generations/<shortCode>/ folder — its short code
            // identifies the recipe from any published copy, and the
            // snapshots fetched later feed the next sampling round.
            QString shortCode;
            const QDir genDir = _finalizeGeneration(row, projectId, {videoPath},
                                                    jobStaging, job.keptValueIds,
                                                    &shortCode);
            m_runGenerations << qMakePair(genDir, shortCode);

            const QString newVideoPath
                = genDir.absoluteFilePath(QFileInfo{videoPath}.fileName());
            _logProgress(tr("[%1] Video generated and saved: %2")
                .arg(label, newVideoPath));

            _refreshGenerationsView(row);
            for (int i = 0; i < ui->treeViewGenerations->topLevelItemCount(); ++i)
            {
                QTreeWidgetItem *item = ui->treeViewGenerations->topLevelItem(i);
                if (item->text(0) == shortCode)
                {
                    ui->treeViewGenerations->setCurrentItem(item);
                    break;
                }
            }
            _runNextInGroup(row, projectId, groupKey);
        }
        else
        {
            // A failure needs attention — abort only THIS group's
            // remaining jobs; independent groups already running keep going.
            _logProgress(tr("[%1] %2").arg(label,
                error.isEmpty() ? tr("Video generation stopped.") : error));
            m_jobGroups[groupKey].clear();
            _runNextInGroup(row, projectId, groupKey);
        }
    }, Qt::QueuedConnection);
    _logProgress(tr("[%1] Starting...").arg(label));
    VideoGeneratorRouter::releaseOtherWorkersIfNeeded(job.generatorId, m_generationSettings);
    workflow->start(request);
}

QDir PaneGeneration::_finalizeGeneration(int row, const QUuid &projectId,
                                         const QStringList &outputPaths,
                                         const QDir &jobStaging,
                                         const QList<QUuid> &keptValueIds,
                                         QString *outShortCode,
                                         const QList<QUuid> &sourceVideoIds,
                                         const QString &derivation)
{
    const QString effDerivation = derivation.trimmed().isEmpty()
        ? QStringLiteral("original")
        : derivation.trimmed();
    const QUuid recordId
        = m_videos->addVideo(keptValueIds, sourceVideoIds, effDerivation, projectId);
    for (const QUuid &valueId : keptValueIds)
    {
        m_videos->setValueChecked(recordId, valueId,
                                  TableVideos::ValueCheck::Generated, true);
    }
    QString shortCode;
    if (const auto *record = m_videos->recordFromId(recordId))
    {
        shortCode = record->shortCode;
    }
    m_runShortCode = shortCode; // convenience for any remaining single-job reader
    if (outShortCode)
    {
        *outShortCode = shortCode;
    }

    const QDir genDir = m_projects->generationDir(row, shortCode);
    const QDir tempDir = m_projects->generationTempDir(row, shortCode);

    // This job's own output(s) are the "important" artifact — MOVED to the
    // top level of the generation folder.
    for (const QString &outputPath : outputPaths)
    {
        const QString name = QFileInfo{outputPath}.fileName();
        const QString target = genDir.absoluteFilePath(name);
        if (QFile::exists(outputPath) && outputPath != target)
        {
            QFile::remove(target);
            QDir{}.rename(outputPath, target);
        }
    }
    // Everything else in THIS JOB'S OWN isolated staging folder (its copy
    // of the shared source-image/prompts/suggestions context, plus
    // whatever else it produced) is working material — MOVED into this
    // generation's temp/. Safe to move (not copy): jobStaging is exclusive
    // to this one job, no sibling job reads it.
    for (const QFileInfo &entry
         : jobStaging.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
    {
        const QString target = tempDir.absoluteFilePath(entry.fileName());
        if (entry.isDir())
        {
            QDir{target}.removeRecursively();
        }
        else
        {
            QFile::remove(target);
        }
        QDir{}.rename(entry.absoluteFilePath(), target);
    }

    // Write top-level product.json and refresh working-dir product_videos.json
    // so external apps can locate generated videos directly by SKU / ASIN.
    {
        QJsonObject resCtx;
        for (const QString &ctxPath : {tempDir.filePath(QStringLiteral("research_context.json")),
                                       m_projects->projectDir(row).filePath(QStringLiteral("research_context.json"))})
        {
            QFile f{ctxPath};
            if (f.open(QIODevice::ReadOnly))
            {
                resCtx = QJsonDocument::fromJson(f.readAll()).object();
                if (!resCtx.isEmpty())
                {
                    break;
                }
            }
        }
        const QJsonObject prodObj = resCtx.value(QStringLiteral("product")).toObject();
        if (!prodObj.isEmpty())
        {
            const QString projIdStr = projectId.isNull()
                ? QString{}
                : projectId.toString(QUuid::WithoutBraces);
            ProductVideoIndex::writeGenerationMetadata(genDir, prodObj, shortCode, projIdStr);
            ProductVideoIndex::syncWorkingDirectory(m_projects->workingDir().absolutePath());
        }
    }
    return genDir;
}

void PaneGeneration::_copyDirRecursively(const QString &sourcePath, const QString &targetPath)
{
    const QDir sourceDir{sourcePath};
    QDir{}.mkpath(targetPath);
    for (const QFileInfo &entry
         : sourceDir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
    {
        const QString target = QDir{targetPath}.absoluteFilePath(entry.fileName());
        if (entry.isDir())
        {
            _copyDirRecursively(entry.absoluteFilePath(), target);
        }
        else
        {
            QFile::copy(entry.absoluteFilePath(), target);
        }
    }
}

void PaneGeneration::_saveChosenHookDescription(
    int row, const QList<QPair<QDir, QString>> &generations,
    const QString &hook, const QString &description)
{
    // Recorded on the project: a convenient "most recent pick" default for
    // the Hooks... button and the plan dialog's preselect.
    m_projects->setData(m_projects->index(row, TableProjects::IND_GEN_HOOK), hook);
    m_projects->setData(m_projects->index(row, TableProjects::IND_GEN_DESC),
                        description);

    // Also next to the content in each generation's own folder — tagged
    // with THAT generation's OWN recipe code, not a shared one, since
    // several independent generations (with different property recipes in
    // principle) can share one hook idea — so browsing the Dropbox folder
    // alone is enough to view AND publish.
    for (const auto &generation : generations)
    {
        QString taggedDescription = description;
        const QString tag = codeTagFromShortCode(generation.second);
        const QString existingCode = AbstractSocialAccount::extractShortCode(taggedDescription);
        if (!tag.isEmpty()
            && existingCode.compare(generation.second, Qt::CaseInsensitive) != 0
            && !taggedDescription.contains(tag, Qt::CaseInsensitive))
        {
            taggedDescription += QLatin1Char(' ') + tag;
        }
        QFile file{generation.first.absoluteFilePath(HOOK_DESCRIPTION_FILE_NAME)};
        if (file.open(QFile::WriteOnly))
        {
            QTextStream stream{&file};
            if (!hook.isEmpty() && !taggedDescription.isEmpty())
            {
                stream << hook << "\n" << taggedDescription << "\n";
            }
            else if (!hook.isEmpty())
            {
                stream << hook << "\n";
            }
            else
            {
                stream << taggedDescription << "\n";
            }
        }
    }

    if (auto *current = ui->treeViewGenerations->currentItem())
    {
        _onGenerationSelected(current, nullptr);
    }
}

void PaneGeneration::_refreshHooksView(const QDir &hooksDir)
{
    m_hooksModel->removeRows(0, m_hooksModel->rowCount());
    QString shortCode;
    const auto hooks = loadHooksFile(hooksDir, &shortCode);
    const QString tag = codeTagFromShortCode(shortCode);
    for (const auto &hook : hooks)
    {
        QString description = hook.second.trimmed();
        const QString existingCode = AbstractSocialAccount::extractShortCode(description);
        if (!tag.isEmpty()
            && existingCode.compare(shortCode, Qt::CaseInsensitive) != 0
            && !description.contains(tag, Qt::CaseInsensitive))
        {
            description += QLatin1Char(' ') + tag;
        }
        m_hooksModel->appendRow({new QStandardItem{hook.first},
                                 new QStandardItem{description}});
    }
}

void PaneGeneration::_refreshGenerationsView(int row)
{
    if (m_projects)
    {
        m_projects->refreshLastUpdate(row);
    }
    const auto *current = ui->treeViewGenerations->currentItem();
    const QUuid selectedId = current
        ? (current->parent() ? current->parent() : current)->data(0, Qt::UserRole).toUuid()
        : QUuid{};
    ui->treeViewGenerations->clear();
    if (row < 0)
    {
        return;
    }
    const auto resolveLabel = [this](const QUuid &valueId) {
        TreeProperties::PropertyNode *node = m_properties->nodeFromId(valueId);
        if (!node)
        {
            node = m_archive->nodeFromId(valueId);
        }
        if (!node)
        {
            return valueId.toString(QUuid::WithoutBraces).left(8);
        }
        return node->parent
            ? QStringLiteral("%1 — %2").arg(node->parent->name, node->name)
            : node->name;
    };

    AbstractGenerationMethod *method = _methodForRow(row);
    const QDir projDir = m_projects->projectDir(row);
    const QDir projGenDir = m_projects->projectGenerationsDir(row);
    const QString workflowCode = method
        ? method->activeWorkflowShortCode(projDir, projGenDir)
        : QString{};
    const auto *workflowRecord = !workflowCode.isEmpty()
        ? m_videos->recordFromShortCode(workflowCode)
        : nullptr;
    const bool hasWorkflowRecord = workflowRecord
        && workflowRecord->projectId == m_projects->projectId(row);
    QTreeWidgetItem *selectedItem = nullptr;
    QTreeWidgetItem *workflowItem = nullptr;
    const auto records = m_videos->recordsForProject(m_projects->projectId(row));
    for (const auto *record : records)
    {
        const QDir generationDir = m_projects->generationDir(row, record->shortCode, false);
        const QString type = method
            ? method->generationTypeLabel(generationDir)
            : _generationTypeLabel(generationDir);
        if (hasWorkflowRecord && record->shortCode != workflowCode
            && !record->published && record->publications.isEmpty()
            && !m_videos->hasRetrievedStatistics(record->id)
            && method && method->isSupersededDraftGeneration(generationDir, workflowCode))
        {
            continue;
        }
        auto *topItem = new QTreeWidgetItem{ui->treeViewGenerations};
        topItem->setText(0, record->shortCode);
        topItem->setText(1, type);
        topItem->setText(2, record->generatedDate.toLocalTime()
            .toString(QStringLiteral("yyyy-MM-dd hh:mm")));
        topItem->setData(0, Qt::UserRole, record->id);
        if (record->id == selectedId) selectedItem = topItem;
        if (record->shortCode == workflowCode) workflowItem = topItem;
        if (m_videos->isPublished(record->id))
        {
            _applyGenerationPublishedStyle(topItem, true);
        }
        const auto promptEntries = generationPromptEntries(row, record);
        for (const auto &entry : promptEntries)
        {
            auto *promptItem = new QTreeWidgetItem{topItem};
            const QString displayText = QStringLiteral("%1: %2").arg(entry.label, entry.prompt);
            promptItem->setText(0, displayText);
            promptItem->setToolTip(0, displayText);
            promptItem->setData(0, RoleIsPromptItem, true);
            promptItem->setData(0, RolePromptText, entry.prompt);
            promptItem->setData(0, RolePromptLabel, entry.label);
            promptItem->setFirstColumnSpanned(true);
        }
        for (const QUuid &valueId : record->propertyValueIds)
        {
            const QString propLabel = resolveLabel(valueId);
            auto *propItem = new QTreeWidgetItem{topItem, {propLabel}};
            propItem->setToolTip(0, propLabel);
            propItem->setFirstColumnSpanned(true);
        }
    }
    ui->treeViewGenerations->expandAll();
    if (selectedItem || workflowItem)
    {
        ui->treeViewGenerations->setCurrentItem(selectedItem ? selectedItem : workflowItem);
    }
}

void PaneGeneration::_onGenerationSelected(QTreeWidgetItem *current, QTreeWidgetItem *)
{
    const int row = currentProjectRow();
    const TableVideos::VideoRecord *record = nullptr;
    if (current && row >= 0)
    {
        QTreeWidgetItem *topItem = current->parent() ? current->parent() : current;
        record = m_videos->recordFromId(topItem->data(0, Qt::UserRole).toUuid());
    }
    if (!record)
    {
        m_labelGenerationHook->clear();
        m_labelGenerationDescription->clear();
        m_currentPreviewHook.clear();
        m_buttonFavoriteHook->setEnabled(false);
        if (m_buttonCopyHook) m_buttonCopyHook->setEnabled(false);
        if (m_buttonCopyDescription) m_buttonCopyDescription->setEnabled(false);
        m_currentPreviewVideoPrompt.clear();
        m_buttonFavoriteVideoPrompt->setEnabled(false);
        ui->buttonGenerateAgain->setEnabled(false);
        ui->lineEditExtraPrompt->setEnabled(false);
        ui->buttonPublish->setEnabled(false);
        ui->buttonPublish->setText(tr("Mark published"));
        ui->buttonPublish->setToolTip(tr("Mark this video as published"));
        m_currentVideoPreviewPath.clear();
        _releaseMediaPlayer();
        m_previewImageFiles.clear();
        m_buttonPrevImage->hide();
        m_buttonNextImage->hide();
        m_labelImageNav->hide();
        m_stackedPreview->setCurrentWidget(m_labelPreviewEmpty);
        return;
    }

    const QDir genDir = m_projects->generationDir(row, record->shortCode);
    if (const AbstractGenerationMethodUi *uiMethod = _uiMethodForRow(row))
    {
        if (uiMethod->scopesFileTreeToSelectedGeneration())
        {
            m_filesModel->setRootPath(genDir.absolutePath());
            ui->treeViewFiles->setRootIndex(m_filesModel->index(genDir.absolutePath()));
        }
    }
    QString hook, description;
    readHookDescriptionFile(genDir, &hook, &description);
    m_currentPreviewVideoPrompt.clear();
    if (current && current->parent() && current->data(0, RoleIsPromptItem).toBool())
    {
        m_currentPreviewVideoPrompt = current->data(0, RolePromptText).toString();
    }
    if (m_currentPreviewVideoPrompt.isEmpty())
    {
        const auto promptEntries = generationPromptEntries(row, record);
        if (!promptEntries.isEmpty())
        {
            m_currentPreviewVideoPrompt = promptEntries.first().prompt;
        }
    }
    if (m_currentPreviewVideoPrompt.isEmpty())
    {
        const QString promptPath = m_projects->generationTempDir(row, record->shortCode)
            .absoluteFilePath(QStringLiteral("generation_prompt.txt"));
        QFile promptFile{promptPath};
        if (promptFile.open(QFile::ReadOnly))
        {
            m_currentPreviewVideoPrompt = QString::fromUtf8(promptFile.readAll()).trimmed();
        }
    }
    const bool canGenerateAgain = !m_currentPreviewVideoPrompt.isEmpty();
    m_buttonFavoriteVideoPrompt->setEnabled(canGenerateAgain);
    ui->buttonGenerateAgain->setEnabled(canGenerateAgain);
    ui->lineEditExtraPrompt->setEnabled(canGenerateAgain);
    const bool published = m_videos->isPublished(record->id);
    ui->buttonPublish->setEnabled(true);
    ui->buttonPublish->setText(published ? tr("Unpublish") : tr("Mark published"));
    ui->buttonPublish->setToolTip(published
        ? tr("Unmark this video as published")
        : tr("Mark this video as published"));
    m_labelGenerationHook->setText(
        hook.isEmpty() ? tr("(no hook chosen yet — use Hooks...)") : hook);
    m_labelGenerationDescription->setText(description);
    m_currentPreviewHook = hook;
    m_buttonFavoriteHook->setEnabled(!hook.isEmpty());
    if (m_buttonCopyHook) m_buttonCopyHook->setEnabled(!hook.isEmpty());
    if (m_buttonCopyDescription) m_buttonCopyDescription->setEnabled(!description.trimmed().isEmpty());
    _showPreview(genDir);
    refreshMethodToolbar();
}

QString PaneGeneration::_generationTypeLabel(const QDir &generationDir)
{
    if (const AbstractGenerationMethod *single = AbstractGenerationMethod::methodById(QStringLiteral("single")))
    {
        return single->generationTypeLabel(generationDir);
    }
    return tr("Video");
}

void PaneGeneration::_togglePublishSelectedVideo()
{
    QTreeWidgetItem *current = ui->treeViewGenerations->currentItem();
    if (!current)
    {
        return;
    }
    QTreeWidgetItem *topItem = current->parent() ? current->parent() : current;
    const QUuid videoId = topItem->data(0, Qt::UserRole).toUuid();
    const auto *record = m_videos->recordFromId(videoId);
    if (!record)
    {
        return;
    }

    const bool currentlyPublished = m_videos->isPublished(videoId);
    if (!currentlyPublished)
    {
        const int row = m_projects ? m_projects->rowOfId(record->projectId) : currentProjectRow();
        if (row >= 0)
        {
            const QDir genDir = m_projects->generationDir(row, record->shortCode);
            QString existingHook;
            QString existingDesc;
            readHookDescriptionFile(genDir, &existingHook, &existingDesc);
            if (existingHook.trimmed().isEmpty()
                && !CreativeCaptionService::hasPublishableDescriptionAndHashtags(existingDesc))
            {
                // Lazy publish-time caption generation: open DialogHooks with 10
                // generated options so the user picks their hook & description first.
                if (!_openHooksDialogForGeneration(row, record->shortCode, /*autoGenerateIfEmpty=*/true))
                {
                    return;
                }
            }
        }
    }

    const bool nowPublished = !currentlyPublished;
    m_videos->setPublished(videoId, nowPublished);
    _applyGenerationPublishedStyle(topItem, nowPublished);
    ui->buttonPublish->setText(nowPublished ? tr("Unpublish") : tr("Mark published"));
    ui->buttonPublish->setToolTip(nowPublished
        ? tr("Unmark this video as published")
        : tr("Mark this video as published"));
}

void PaneGeneration::_applyGenerationPublishedStyle(QTreeWidgetItem *topItem, bool published)
{
    if (!topItem)
    {
        return;
    }
    const QColor darkGreen(34, 100, 48);
    const QColor darkGreenText(230, 255, 230);
    const int cols = ui->treeViewGenerations->columnCount();
    for (int col = 0; col < cols; ++col)
    {
        if (published)
        {
            topItem->setBackground(col, darkGreen);
            topItem->setForeground(col, darkGreenText);
        }
        else
        {
            topItem->setBackground(col, QBrush{});
            topItem->setForeground(col, QBrush{});
        }
    }
}

void PaneGeneration::_showPreview(const QDir &generationDir)
{
    m_previewImageFiles.clear();
    m_previewImageIndex = 0;
    m_buttonPrevImage->hide();
    m_buttonNextImage->hide();
    m_labelImageNav->hide();

    const QStringList videoFiles = generationDir.entryList(
        {QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm"),
         QStringLiteral("*.mkv")}, QDir::Files);
    if (!videoFiles.isEmpty())
    {
        const QString preferred = QFileInfo::exists(generationDir.absoluteFilePath(QStringLiteral("final_video.mp4")))
            ? QStringLiteral("final_video.mp4") : videoFiles.first();
        m_currentVideoPreviewPath = generationDir.absoluteFilePath(preferred);
        m_stackedPreview->setCurrentWidget(m_videoPreview);
        m_mediaPlayer->stop();
        m_mediaPlayer->setSource(QUrl::fromLocalFile(m_currentVideoPreviewPath));
        // Never auto-play automatically after generation finishes; play only when the user clicks Play/Pause.
        return;
    }
    m_currentVideoPreviewPath.clear();
    _releaseMediaPlayer();
    // A slideshow produces several images at the generation folder's top
    // level (image_01.png...) — load all of them and let prev/next browse
    // the set, instead of only ever showing the first one.
    const QStringList imageFiles = generationDir.entryList(
        {QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"),
         QStringLiteral("*.webp")}, QDir::Files, QDir::Name);
    if (!imageFiles.isEmpty())
    {
        for (const QString &fileName : imageFiles)
        {
            m_previewImageFiles << generationDir.absoluteFilePath(fileName);
        }
        const bool multipleImages = m_previewImageFiles.size() > 1;
        m_buttonPrevImage->setVisible(multipleImages);
        m_buttonNextImage->setVisible(multipleImages);
        m_labelImageNav->setVisible(multipleImages);
        _showPreviewImage(0);
        m_stackedPreview->setCurrentWidget(m_labelPreviewImage);
        return;
    }
    m_stackedPreview->setCurrentWidget(m_labelPreviewEmpty);
}

void PaneGeneration::_showPreviewImage(int index)
{
    if (m_previewImageFiles.isEmpty())
    {
        return;
    }
    m_previewImageIndex = qBound(0, index, m_previewImageFiles.size() - 1);
    const QPixmap pixmap{m_previewImageFiles.at(m_previewImageIndex)};
    m_labelPreviewImage->setPixmap(pixmap.scaled(m_labelPreviewImage->size(),
        Qt::KeepAspectRatio, Qt::SmoothTransformation));
    m_labelImageNav->setText(
        tr("%1 / %2").arg(m_previewImageIndex + 1).arg(m_previewImageFiles.size()));
}

void PaneGeneration::_previewPrevImage()
{
    _showPreviewImage(m_previewImageIndex - 1);
}

void PaneGeneration::_previewNextImage()
{
    _showPreviewImage(m_previewImageIndex + 1);
}

void PaneGeneration::_favoriteCurrentHook()
{
    if (m_currentPreviewHook.isEmpty())
    {
        return;
    }
    m_favoriteHooks->addHook(m_currentPreviewHook);
    _logProgress(tr("Saved as a favorite hook: %1").arg(m_currentPreviewHook));
}

void PaneGeneration::_favoriteCurrentVideoPrompt()
{
    if (m_currentPreviewVideoPrompt.isEmpty())
    {
        return;
    }
    m_favoriteVideoPrompts->addPrompt(m_currentPreviewVideoPrompt);
    _logProgress(tr("Saved as a favorite video prompt: %1")
        .arg(m_currentPreviewVideoPrompt.left(150)));
}

void PaneGeneration::_generateAgain()
{
    const int row = currentProjectRow();
    QTreeWidgetItem *item = ui->treeViewGenerations->currentItem();
    if (row < 0 || !item || !m_jobGroups.isEmpty() || m_currentPreviewVideoPrompt.isEmpty())
    {
        return;
    }
    if (item->parent())
    {
        item = item->parent();
    }
    const auto *record = m_videos->recordFromId(item->data(0, Qt::UserRole).toUuid());
    if (!record)
    {
        return;
    }
    const QUuid projectId = m_projects->projectId(row);
    const auto propertyIds = record->propertyValueIds;
    const QString shortCode = record->shortCode;
    const QDir sourceDir = m_projects->generationTempDir(row, shortCode);
    VideoGenerationRecipe recipe;
    QString error;
    QString note;
    const auto &generators = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    bool isLegacyRecipe = false;
    if (sourceDir.exists(QStringLiteral("generation_config.json")))
    {
        if (!VideoGenerationRecipe::load(sourceDir, &recipe, &error))
        {
            QMessageBox::warning(this, tr("Cannot generate again"), error);
            return;
        }
        note = tr("Saved backend settings and source images will be reused (or current settings if you switch video generator).");
    }
    else
    {
        // Legacy generations saved the prompt and source files but no backend
        // snapshot. Default to the highest-priority registered backend and let
        // the user choose any registered generator in the dialog.
        isLegacyRecipe = true;
        if (generators.isEmpty())
        {
            QMessageBox::warning(this, tr("Cannot generate again"),
                tr("No video generator backend is registered."));
            return;
        }
        const QStringList orderedIds = m_generationSettings
            ? m_generationSettings->registeredGeneratorIds()
            : generators.keys();
        recipe.generatorId = orderedIds.isEmpty() ? generators.constBegin().key() : orderedIds.first();
        recipe.settings = m_generationSettings->settingsFor(recipe.generatorId);
        recipe.prompt = PromptLessons::stripPromptSection(m_currentPreviewVideoPrompt);
        if (sourceDir.exists(QStringLiteral("generation_source.png")))
        {
            recipe.imagePaths << sourceDir.absoluteFilePath(QStringLiteral("generation_source.png"));
        }
        else
        {
            const auto images = sourceDir.entryList({QStringLiteral("source.*")}, QDir::Files);
            if (!images.isEmpty())
            {
                recipe.imagePaths << sourceDir.absoluteFilePath(images.first());
            }
        }
        const auto secondary = sourceDir.entryList({QStringLiteral("source2.*")}, QDir::Files);
        if (!secondary.isEmpty())
        {
            recipe.imagePaths << sourceDir.absoluteFilePath(secondary.first());
        }
        if ((recipe.imagePaths.isEmpty() && !m_projects->absoluteImagePath(row).isEmpty())
            || (secondary.isEmpty() && !m_projects->absoluteImagePath2(row).isEmpty()))
        {
            QMessageBox::warning(this, tr("Cannot generate again"),
                tr("This older video's source images are missing. Use Generate "
                   "to select the images again."));
            return;
        }
        note = tr("Older video: the saved prompt and recovered source images will be used "
                  "with the chosen backend's current settings.");
    }
    AbstractVideoGenerator *savedGenerator = generators.value(recipe.generatorId);
    const QString defaultGenId = savedGenerator
        ? recipe.generatorId
        : (m_generationSettings && !m_generationSettings->registeredGeneratorIds().isEmpty()
               ? m_generationSettings->registeredGeneratorIds().first()
               : (generators.isEmpty() ? QString{} : generators.constBegin().key()));
    if (defaultGenId.isEmpty())
    {
        QMessageBox::warning(this, tr("Cannot generate again"),
            tr("The saved backend is not available: %1").arg(recipe.generatorId));
        return;
    }
    const QString savedName = savedGenerator ? savedGenerator->getName() : recipe.generatorId;
    DialogGenerateAgain dialog{tr("%1 — originally %2\n%3 source image(s).\n%4")
        .arg(shortCode, savedName).arg(recipe.imagePaths.size()).arg(note),
        defaultGenId, this};
    if (ui->lineEditExtraPrompt)
    {
        dialog.setExtraPrompt(ui->lineEditExtraPrompt->text().trimmed());
    }
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    const QString chosenGenId = dialog.videoGeneratorId().trimmed();
    if (!chosenGenId.isEmpty() && (isLegacyRecipe || chosenGenId != recipe.generatorId))
    {
        recipe.generatorId = chosenGenId;
        recipe.settings = m_generationSettings->settingsFor(chosenGenId);
    }
    if (!generators.contains(recipe.generatorId))
    {
        QMessageBox::warning(this, tr("Cannot generate again"),
            tr("The selected backend is not available: %1").arg(recipe.generatorId));
        return;
    }

    const QString extraPhrase = dialog.extraPrompt().trimmed();
    if (ui->lineEditExtraPrompt)
    {
        ui->lineEditExtraPrompt->setText(extraPhrase);
    }
    if (!extraPhrase.isEmpty())
    {
        recipe.prompt = appendExtraPromptPhrase(recipe.prompt, extraPhrase);
    }

    _openProgress();
    m_projects->resetStagingDir(row);
    const QDir staging = m_projects->stagingDir(row);
    m_runGenerations.clear();
    m_runImagePath.clear();
    m_runImagePath2.clear();
    m_runVideoFormatLabel.clear(); // the saved prompt already contains the format
    GenerationJob job{GenerationJob::Video, recipe.prompt, recipe.generatorId,
                      nullptr, propertyIds};
    job.repeatUnchanged = true;
    job.settings = recipe.settings;
    for (int i = 0; i < recipe.imagePaths.size(); ++i)
    {
        const QString name = QStringLiteral("repeat_source_%1.%2")
            .arg(i + 1).arg(QFileInfo(recipe.imagePaths[i]).suffix());
        if (!QFile::copy(recipe.imagePaths[i], staging.absoluteFilePath(name)))
        {
            _finishProgress(tr("Could not copy a source image: %1").arg(recipe.imagePaths[i]));
            return;
        }
        job.sourceImageFiles << name;
    }
    // Keep hook suggestions available on the new takes as well.
    for (const QString &name : {QStringLiteral("hooks.json"), QStringLiteral("suggestions.json")})
    {
        if (sourceDir.exists(name))
        {
            QFile::copy(sourceDir.absoluteFilePath(name), staging.absoluteFilePath(name));
        }
    }
    QList<GenerationJob> jobs;
    for (int take = 0; take < dialog.generationCount(); ++take)
    {
        jobs << job;
    }
    _logProgress(tr("Generating %1 additional video(s) from %2.")
        .arg(jobs.size()).arg(shortCode));
    _queueJobs(row, projectId, jobs);
}

void PaneGeneration::_togglePreviewPlayback()
{
    if (m_mediaPlayer->playbackState() == QMediaPlayer::PlayingState)
    {
        m_mediaPlayer->pause();
    }
    else
    {
        if (m_mediaPlayer->source().isEmpty()
            && !m_currentVideoPreviewPath.isEmpty()
            && QFileInfo::exists(m_currentVideoPreviewPath))
        {
            m_stackedPreview->setCurrentWidget(m_videoPreview);
            m_mediaPlayer->setSource(QUrl::fromLocalFile(m_currentVideoPreviewPath));
        }
        if (!m_mediaPlayer->source().isEmpty())
        {
            m_stackedPreview->setCurrentWidget(m_videoPreview);
            m_mediaPlayer->play();
        }
    }
}

void PaneGeneration::_viewSourceImage()
{
    const int row = currentProjectRow();
    if (row < 0)
    {
        QMessageBox::information(this, tr("No project selected"),
            tr("Select a project in the table first."));
        return;
    }
    const QString imagePath = m_projects->absoluteImagePath(row);
    const QPixmap pixmap{imagePath};
    if (imagePath.isEmpty() || pixmap.isNull())
    {
        QMessageBox::information(this, tr("No source image"),
            tr("This project has no source image."));
        return;
    }
    const QString imagePath2 = m_projects->absoluteImagePath2(row);
    const QPixmap pixmap2{imagePath2};
    const bool hasSecond = !imagePath2.isEmpty() && !pixmap2.isNull();
    const QString researchRefPreview = hasSecond ? QString{} : _ensureResearchReferencePreview(row);
    const QPixmap researchRefPixmap{researchRefPreview};
    const bool hasResearchRef = !researchRefPreview.isEmpty() && !researchRefPixmap.isNull();
    // The image step's output (RegenerateInput/BootstrapImage, including the
    // white-background variant) from the most recent generation that has
    // one — "" when the project's source was always used as-is (KeepInput).
    const QString regeneratedPath = _latestGeneratedImage(row);
    const QPixmap regeneratedPixmap{regeneratedPath};
    const bool hasRegenerated = !regeneratedPath.isEmpty() && !regeneratedPixmap.isNull();
    const QString regeneratedPath2 = _latestGeneratedImage2(row);
    const QPixmap regeneratedPixmap2{regeneratedPath2};
    const bool hasRegenerated2 = !regeneratedPath2.isEmpty() && !regeneratedPixmap2.isNull();

    const int columnCount = 1 + (hasResearchRef ? 1 : 0) + (hasRegenerated ? 1 : 0) + (hasSecond ? 1 : 0) + (hasRegenerated2 ? 1 : 0);
    const QSize maxEach = columnCount >= 4 ? QSize(350, 900)
        : columnCount == 3 ? QSize(430, 900)
        : columnCount == 2 ? QSize(650, 900) : QSize(900, 900);

    // One titled column: a caption (source file name / "Regenerated") above
    // its image, so the left-vs-right meaning is unambiguous at a glance.
    const auto addColumn = [&](QBoxLayout *layout, const QString &caption,
                               const QPixmap &columnPixmap) {
        auto *columnLayout = new QVBoxLayout{};
        auto *captionLabel = new QLabel{caption};
        captionLabel->setAlignment(Qt::AlignCenter);
        columnLayout->addWidget(captionLabel);
        auto *imageLabel = new QLabel{};
        imageLabel->setAlignment(Qt::AlignCenter);
        const QSize size = columnPixmap.size().boundedTo(maxEach);
        imageLabel->setPixmap(columnPixmap.scaled(size, Qt::KeepAspectRatio,
                                                  Qt::SmoothTransformation));
        columnLayout->addWidget(imageLabel);
        layout->addLayout(columnLayout);
        return size;
    };

    auto *dialog = new QDialog{this};
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle((hasRegenerated || hasRegenerated2)
        ? tr("Source vs. regenerated image — %1").arg(QFileInfo{imagePath}.fileName())
        : tr("Source image(s) — %1").arg(QFileInfo{imagePath}.fileName()));
    auto *layout = new QHBoxLayout{dialog};

    QSize totalSize = addColumn(layout, tr("Source — %1").arg(QFileInfo{imagePath}.fileName()),
                                pixmap);
    if (hasResearchRef)
    {
        const QSize sizeRef = addColumn(layout, tr("Reference scene"), researchRefPixmap);
        totalSize = QSize(totalSize.width() + sizeRef.width(),
                          std::max(totalSize.height(), sizeRef.height()));
    }
    if (hasRegenerated)
    {
        const QSize sizeRegen = addColumn(layout,
            hasRegenerated2 ? tr("Regenerated 1") : tr("Regenerated"), regeneratedPixmap);
        totalSize = QSize(totalSize.width() + sizeRegen.width(),
                          std::max(totalSize.height(), sizeRegen.height()));
    }
    if (hasSecond)
    {
        const QSize size2 = addColumn(layout,
            tr("Source 2 — %1").arg(QFileInfo{imagePath2}.fileName()), pixmap2);
        totalSize = QSize(totalSize.width() + size2.width(),
                          std::max(totalSize.height(), size2.height()));
    }
    if (hasRegenerated2)
    {
        const QSize sizeRegen2 = addColumn(layout, tr("Regenerated 2"), regeneratedPixmap2);
        totalSize = QSize(totalSize.width() + sizeRegen2.width(),
                          std::max(totalSize.height(), sizeRegen2.height()));
    }
    if (!hasRegenerated && !hasRegenerated2)
    {
        auto *notRegeneratedLabel = new QLabel{
            tr("Not regenerated yet\n(image mode: keep input as-is,\nor no "
               "generation has run)")};
        notRegeneratedLabel->setAlignment(Qt::AlignCenter);
        notRegeneratedLabel->setWordWrap(true);
        layout->addWidget(notRegeneratedLabel, 1);
    }
    dialog->resize(totalSize + QSize(60, 60));
    dialog->show();
}

void PaneGeneration::_deleteGenerated()
{
    const int row = currentProjectRow();
    if (row < 0)
    {
        QMessageBox::information(this, tr("No project selected"),
            tr("Select a project in the table first."));
        return;
    }

    // Scoped to whichever ONE generation is selected in the Generations
    // list — not every generation of the project. A property-value child
    // row may be selected instead of its generation's own top-level row;
    // resolve up to that.
    QTreeWidgetItem *item = ui->treeViewGenerations->currentItem();
    QTreeWidgetItem *topItem = item && item->parent() ? item->parent() : item;
    const TableVideos::VideoRecord *record = topItem
        ? m_videos->recordFromId(topItem->data(0, Qt::UserRole).toUuid()) : nullptr;
    if (!record)
    {
        QMessageBox::information(this, tr("No generation selected"),
            tr("Select a generation in the Generations list first."));
        return;
    }

    // A generation is protected once it has retrieved statistics (published
    // AND actually measured) — real training data TableVideos otherwise
    // never lets go of.
    if (m_videos->hasRetrievedStatistics(record->id))
    {
        QMessageBox::information(this, tr("Cannot delete"),
            tr("%1 has retrieved statistics (published and measured) and is "
               "kept — deleting it would lose real training data.")
                .arg(record->shortCode));
        return;
    }

    if (QMessageBox::question(this, tr("Delete this generation?"),
            tr("Delete %1 and its files (folder, prompts, hooks)? This "
               "cannot be undone.").arg(record->shortCode))
        != QMessageBox::Yes)
    {
        return;
    }

    const QString shortCode = record->shortCode;
    const QUuid videoId = record->id;
    const QDir genDir = m_projects->generationDir(row, shortCode);
    if (genDir.exists())
    {
        QDir{genDir.absolutePath()}.removeRecursively();
    }
    // removeVideo() is the one way a record can be deleted at all — it
    // re-checks hasRetrievedStatistics() itself, so this stays safe even if
    // something changed between the check above and here.
    m_videos->removeVideo(videoId);
    ProductVideoIndex::syncWorkingDirectory(m_projects->workingDir().absolutePath());

    m_currentVideoPreviewPath.clear();
    _releaseMediaPlayer();
    m_previewImageFiles.clear();
    m_buttonPrevImage->hide();
    m_buttonNextImage->hide();
    m_labelImageNav->hide();
    m_stackedPreview->setCurrentWidget(m_labelPreviewEmpty);
    m_labelGenerationHook->clear();
    m_labelGenerationDescription->clear();
    m_currentPreviewHook.clear();
    m_buttonFavoriteHook->setEnabled(false);
    m_currentPreviewVideoPrompt.clear();
    m_buttonFavoriteVideoPrompt->setEnabled(false);
    ui->buttonGenerateAgain->setEnabled(false);
    ui->lineEditExtraPrompt->setEnabled(false);

    _refreshGenerationsView(row);
    _logProgress(tr("Deleted generation %1.").arg(shortCode));
}

void PaneGeneration::_propertiesContextMenu(const QPoint &position)
{
    const QModelIndex index = ui->treeViewProperties->indexAt(position);
    QMenu menu{this};
    QAction *actionBootstrap = menu.addAction(
        tr("Bootstrap from reference images..."));
    menu.addSeparator();
    QAction *actionAddProperty = menu.addAction(tr("Add property..."));
    QAction *actionAddValue = index.isValid() ? menu.addAction(tr("Add value..."))
                                              : nullptr;
    QAction *actionArchive = index.isValid() ? menu.addAction(tr("Archive"))
                                             : nullptr;
    QAction *actionDelete = index.isValid() ? menu.addAction(tr("Delete"))
                                            : nullptr;
    QAction *chosen = menu.exec(
        ui->treeViewProperties->viewport()->mapToGlobal(position));
    if (!chosen)
    {
        return;
    }

    if (chosen == actionBootstrap)
    {
        _bootstrapPropertiesFromImages();
    }
    else if (chosen == actionAddProperty)
    {
        const QString name = QInputDialog::getText(this, tr("Add property"),
            tr("Property name (e.g. \"Background\"):"));
        if (!name.trimmed().isEmpty())
        {
            ui->treeViewProperties->setCurrentIndex(
                m_properties->addProperty(name.trimmed()));
        }
    }
    else if (chosen == actionAddValue)
    {
        QModelIndex property = index.siblingAtColumn(0);
        if (property.data(TreeProperties::RoleIsValue).toBool())
        {
            property = property.parent();
        }
        const QString name = QInputDialog::getText(this, tr("Add value"),
            tr("Value name (e.g. \"Street background\"):"));
        if (name.trimmed().isEmpty())
        {
            return;
        }
        const QString fragment = QInputDialog::getMultiLineText(this,
            tr("Add value"), tr("Prompt fragment injected into generation:"));
        const QModelIndex value
            = m_properties->addValue(property, name.trimmed(), fragment.trimmed());
        ui->treeViewProperties->expand(property);
        ui->treeViewProperties->setCurrentIndex(value);
    }
    else if (chosen == actionArchive)
    {
        m_properties->archiveTo(*m_archive, index.siblingAtColumn(0));
    }
    else if (chosen == actionDelete)
    {
        if (QMessageBox::question(this, tr("Delete?"),
                tr("Delete \"%1\" permanently? (Archive keeps its statistics "
                   "history instead.)")
                    .arg(index.siblingAtColumn(0).data().toString()))
            == QMessageBox::Yes)
        {
            m_properties->removeNode(index.siblingAtColumn(0));
        }
    }
}

void PaneGeneration::_bootstrapPropertiesFromImages()
{
    AbstractCli *cli = _promptCli();
    if (!cli)
    {
        QMessageBox::information(this, tr("No CLI available"),
            tr("Choose a CLI at the top of the Generation page first."));
        return;
    }
    const QStringList imagePaths = QFileDialog::getOpenFileNames(this,
        tr("Select reference images"), QString{},
        tr("Images (*.png *.jpg *.jpeg *.webp)"));
    if (imagePaths.isEmpty())
    {
        return;
    }

    // A throwaway analysis workspace — never touches any project's staging,
    // since this step is meant to run before any project even has one.
    QDir bootstrapDir{WorkingDirectoryManager::instance()->workingDir()
        .absoluteFilePath(QStringLiteral("_property_bootstrap"))};
    bootstrapDir.removeRecursively();
    QDir{}.mkpath(bootstrapDir.absolutePath());

    QStringList fileNames;
    for (const QString &path : imagePaths)
    {
        const QString fileName = QFileInfo{path}.fileName();
        if (QFile::copy(path, bootstrapDir.absoluteFilePath(fileName)))
        {
            fileNames << fileName;
        }
    }
    if (fileNames.isEmpty())
    {
        QMessageBox::warning(this, tr("Nothing to analyze"),
            tr("None of the selected images could be copied for analysis."));
        bootstrapDir.removeRecursively();
        return;
    }

    _runPropertyBootstrap(fileNames, bootstrapDir);
}

void PaneGeneration::_runPropertyBootstrap(const QStringList &fileNames,
                                           const QDir &bootstrapDir, int attempt)
{
    constexpr int MAX_BOOTSTRAP_TRIES = 3;
    AbstractCli *cli = _promptCli();
    if (!cli)
    {
        QDir{bootstrapDir}.removeRecursively();
        return;
    }

    // Existing catalog, shown so the CLI adds NEW values/properties instead
    // of duplicating what is already there.
    QStringList existing;
    for (TreeProperties::PropertyNode *property : m_properties->topLevelNodes())
    {
        QStringList values;
        for (TreeProperties::PropertyNode *value : property->children)
        {
            values << value->name;
        }
        existing << QStringLiteral("%1 (%2)").arg(property->name, values.join(QStringLiteral(", ")));
    }

    QString metaPrompt = QStringLiteral(
        "Analyze these %1 reference image(s), available in the current working "
        "directory: %2.\n"
        "For each image, note its background/setting, mood/lighting, camera "
        "angle, outfit/styling, and any other visually distinctive dimension.\n"
        "Then propose an A/B-test property catalog for short social-media videos "
        "that captures the REAL visual diversity actually seen ACROSS these "
        "images — every value must be grounded in something an image genuinely "
        "shows, never invented. Group into 2-5 properties (e.g. background, "
        "mood, camera_angle, outfit), each with 2-5 distinct values seen in "
        "the set.\n").arg(fileNames.size()).arg(fileNames.join(QStringLiteral(", ")));
    if (!existing.isEmpty())
    {
        metaPrompt += QStringLiteral(
            "The catalog already has: %1. Add NEW values to these where an "
            "image shows something not already covered, and/or propose new "
            "properties — never duplicate an existing property or value "
            "name.\n").arg(existing.join(QStringLiteral("; ")));
    }
    metaPrompt += QStringLiteral(
        "Using your file tools, write ONE JSON object to the file "
        "'bootstrap.json' in the current working directory. Valid JSON only — "
        "no markdown fences, no commentary — exactly this shape:\n"
        "{\"properties\": [{\"property\": \"...\", \"values\": [{\"name\": "
        "\"...\", \"fragment\": \"<text to inject in a generation prompt, e.g. "
        "'on a rooftop terrace at golden-hour sunset'>\"}, ...]}]}\n"
        "After writing the file, reply with the single word: done. If you "
        "cannot write files, reply with the JSON object itself instead.");
    if (attempt > 1)
    {
        metaPrompt += QStringLiteral(
            "\nIMPORTANT: your previous reply was invalid or truncated JSON. "
            "Write COMPLETE, valid JSON — shorten the texts if needed.");
    }

    const QString bootstrapFile = bootstrapDir.absoluteFilePath(
        QStringLiteral("bootstrap.json"));
    QFile::remove(bootstrapFile); // a stale file must never be mistaken for the reply

    _logProgress(attempt == 1
        ? tr("Analyzing %1 reference image(s) with %2 to bootstrap the "
             "property catalog...").arg(fileNames.size()).arg(cli->getName())
        : tr("Asking %1 again (attempt %2/%3)...")
            .arg(cli->getName()).arg(attempt).arg(MAX_BOOTSTRAP_TRIES));
    if (!m_progressDlg)
    {
        _openProgress();
    }
    setEnabled(false);
    cli->runPromptAsync(metaPrompt, bootstrapDir.absolutePath(), this,
        [this, cli, fileNames, bootstrapDir, bootstrapFile, attempt,
         MAX_BOOTSTRAP_TRIES](CliRunResult result) {
        setEnabled(true);
        if (!result.processStarted || result.exitCode != 0
            || result.output.trimmed().isEmpty())
        {
            if (cli->classifyError(result.errorOutput) != CliErrorKind::Other
                || attempt >= MAX_BOOTSTRAP_TRIES)
            {
                _finishProgress(tr("Bootstrap failed: %1")
                    .arg(friendlyCliError(cli, result)));
                QDir{bootstrapDir}.removeRecursively();
                return;
            }
            _logProgress(tr("Bootstrap run failed (%1) — starting over.")
                .arg(friendlyCliError(cli, result).left(200)));
            _runPropertyBootstrap(fileNames, bootstrapDir, attempt + 1);
            return;
        }

        QJsonObject object;
        QFile replyFile{bootstrapFile};
        if (replyFile.open(QFile::ReadOnly))
        {
            object = QJsonDocument::fromJson(replyFile.readAll()).object();
        }
        if (object.isEmpty())
        {
            const QString raw = result.output;
            const qsizetype first = raw.indexOf(QLatin1Char('{'));
            const qsizetype last = raw.lastIndexOf(QLatin1Char('}'));
            if (first >= 0 && last > first)
            {
                object = QJsonDocument::fromJson(
                    raw.mid(first, last - first + 1).toUtf8()).object();
            }
        }
        const QJsonArray properties = object.value(QStringLiteral("properties")).toArray();
        if (properties.isEmpty())
        {
            if (attempt < MAX_BOOTSTRAP_TRIES)
            {
                _logProgress(tr("The reply was not valid JSON (likely "
                    "truncated) — asking again."));
                _runPropertyBootstrap(fileNames, bootstrapDir, attempt + 1);
                return;
            }
            _finishProgress(tr("Bootstrap failed after %1 attempts — the CLI "
                "did not reply with the expected JSON: %2")
                .arg(MAX_BOOTSTRAP_TRIES).arg(result.output.left(300)));
            QDir{bootstrapDir}.removeRecursively();
            return;
        }

        int propertiesAdded = 0;
        int valuesAdded = 0;
        for (const QJsonValue &propertyValue : properties)
        {
            const QJsonObject propertyObj = propertyValue.toObject();
            const QString propertyName
                = propertyObj.value(QStringLiteral("property")).toString().trimmed();
            if (propertyName.isEmpty())
            {
                continue;
            }
            QModelIndex propertyIndex;
            for (TreeProperties::PropertyNode *node : m_properties->topLevelNodes())
            {
                if (node->name.compare(propertyName, Qt::CaseInsensitive) == 0)
                {
                    propertyIndex = m_properties->indexFromNode(node);
                    break;
                }
            }
            if (!propertyIndex.isValid())
            {
                propertyIndex = m_properties->addProperty(propertyName,
                    QStringLiteral("image-bootstrap"));
                ++propertiesAdded;
            }
            TreeProperties::PropertyNode *propertyNode = m_properties->nodeFromId(
                propertyIndex.data(TreeProperties::RoleId).toUuid());
            if (!propertyNode)
            {
                continue;
            }
            for (const QJsonValue &valueEntry
                 : propertyObj.value(QStringLiteral("values")).toArray())
            {
                const QJsonObject valueObj = valueEntry.toObject();
                const QString valueName
                    = valueObj.value(QStringLiteral("name")).toString().trimmed();
                if (valueName.isEmpty())
                {
                    continue;
                }
                bool alreadyExists = false;
                for (TreeProperties::PropertyNode *child : propertyNode->children)
                {
                    if (child->name.compare(valueName, Qt::CaseInsensitive) == 0)
                    {
                        alreadyExists = true;
                        break;
                    }
                }
                if (alreadyExists)
                {
                    continue;
                }
                const QString fragment
                    = valueObj.value(QStringLiteral("fragment")).toString().trimmed();
                m_properties->addValue(propertyIndex, valueName, fragment,
                    QStringLiteral("image-bootstrap"));
                ++valuesAdded;
            }
        }
        ui->treeViewProperties->expandAll();
        QDir{bootstrapDir}.removeRecursively();
        _finishProgress(tr("Bootstrap complete: %1 new propertie(s), %2 new "
            "value(s) added from %3 reference image(s).")
            .arg(propertiesAdded).arg(valuesAdded).arg(fileNames.size()));
    });
}

void PaneGeneration::_openHooksDialog()
{
    const int row = currentProjectRow();
    if (row < 0)
    {
        QMessageBox::information(this, tr("No project selected"),
            tr("Select a project in the table first."));
        return;
    }

    // Prefer the generation selected in the tree; else the project's latest.
    QString shortCode;
    if (QTreeWidgetItem *item = ui->treeViewGenerations->currentItem())
    {
        QTreeWidgetItem *topItem = item->parent() ? item->parent() : item;
        if (const auto *record
            = m_videos->recordFromId(topItem->data(0, Qt::UserRole).toUuid()))
        {
            shortCode = record->shortCode;
        }
    }
    if (shortCode.isEmpty())
    {
        const auto records = m_videos->recordsForProject(m_projects->projectId(row));
        if (!records.isEmpty())
        {
            shortCode = records.first()->shortCode;
        }
    }

    _openHooksDialogForGeneration(row, shortCode, /*autoGenerateIfEmpty=*/true);
}

bool PaneGeneration::_openHooksDialogForGeneration(int row,
                                                   const QString &shortCode,
                                                   bool autoGenerateIfEmpty)
{
    if (row < 0 || !m_projects || row >= m_projects->rowCount())
    {
        return false;
    }
    const QDir genDir = !shortCode.isEmpty()
        ? m_projects->generationDir(row, shortCode)
        : m_projects->projectGenerationsDir(row);
    const QDir tempDir = !shortCode.isEmpty()
        ? m_projects->generationTempDir(row, shortCode)
        : m_projects->stagingDir(row);
    QString savedVideoIdea;
    auto hooks = loadHooksFile(tempDir, nullptr, &savedVideoIdea);
    if (hooks.isEmpty() && !shortCode.isEmpty())
    {
        hooks = loadHooksFile(genDir, nullptr, &savedVideoIdea);
    }
    if (hooks.isEmpty() && !shortCode.isEmpty() && m_projects->projectType(row) != QLatin1String("world_3d"))
    {
        hooks = loadHooksFile(m_projects->stagingDir(row), nullptr, &savedVideoIdea);
    }

    QString existingHook, existingDescription;
    readHookDescriptionFile(genDir, &existingHook, &existingDescription);

    DialogHooks::Context context;
    context.keyword = m_projects->data(
        m_projects->index(row, TableProjects::IND_KEYWORD)).toString().trimmed();
    context.hookIdea = m_projects->data(
        m_projects->index(row, TableProjects::IND_HOOK)).toString().trimmed();
    context.videoIdea = savedVideoIdea;
    context.videoFormatLabel = m_runVideoFormatLabel.isEmpty()
        ? QStringLiteral("9:16 vertical") : m_runVideoFormatLabel;
    context.preferredHashtags = m_hashtags ? m_hashtags->hashtags() : QStringList{};
    context.preferredHashtagsModel = m_hashtags;
    context.favoriteHooksPrompt = m_favoriteHooks ? m_favoriteHooks->asPromptSection() : QString{};
    context.favoriteHooks = m_favoriteHooks ? m_favoriteHooks->hooks() : QStringList{};
    context.codeTag = codeTagFromShortCode(shortCode);
    context.workingDir = tempDir.absolutePath();
    if (!shortCode.isEmpty()) context.generationDir = genDir.absolutePath();
    context.topPostsJsonPath = WorkingDirectoryManager::instance()->workingDir()
        .filePath(QStringLiteral("account_top_posts.json"));
    context.availableClis = m_availableClis;
    context.selectedCli = _promptCli();
    context.autoGenerateIfEmpty = autoGenerateIfEmpty;

    if (!shortCode.isEmpty())
    {
        const auto *record = m_videos->recordFromShortCode(shortCode);
        const auto promptEntries = generationPromptEntries(row, record);
        QStringList stepPrompts;
        for (const auto &entry : promptEntries)
        {
            if (!entry.prompt.isEmpty() && !stepPrompts.contains(entry.prompt))
            {
                stepPrompts << entry.prompt;
            }
        }
        if (!stepPrompts.isEmpty())
        {
            context.videoPrompt = stepPrompts.join(QStringLiteral(" | "));
        }
    }

    DialogHooks dialog{hooks, context, this};
    dialog.preselect(existingHook, existingDescription);
    if (dialog.exec() != QDialog::Accepted)
    {
        return false;
    }
    const bool hasSelection = !dialog.selectedHook().isEmpty()
        || !dialog.selectedDescription().isEmpty();
    if (hasSelection)
    {
        _saveChosenHookDescription(row, {qMakePair(genDir, shortCode)}, dialog.selectedHook(),
                                   dialog.selectedDescription());
    }
    if (!shortCode.isEmpty())
    {
        saveHooksFile(tempDir, dialog.allHooks(), shortCode, dialog.videoIdea());
        saveHooksFile(genDir, dialog.allHooks(), shortCode, dialog.videoIdea());
        _refreshHooksView(tempDir);
    }
    else
    {
        saveHooksFile(m_projects->stagingDir(row), dialog.allHooks(), QString{}, dialog.videoIdea());
        _refreshHooksView(m_projects->stagingDir(row));
    }
    return hasSelection;
}

void PaneGeneration::_openProgress()
{
    m_batchCancelled = false;
    if (m_progressDlg)
    {
        m_progressDlg->close(); // previous run's dialog (WA_DeleteOnClose)
    }
    // Parented to the main window, not the pane: the pane is disabled while
    // a CLI runs, which would disable a child dialog's Copy/Cancel buttons.
    m_progressDlg = makeProgressDlg(window(), tr("Generation"), &m_progress);
    m_progressDlg->setMaximumWidth(1600);
    m_progressDlg->resize(760, 480);
    if (m_progress.status)
    {
        m_progress.status->setWordWrap(true);
        m_progress.status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    if (m_progress.cancelBtn)
    {
        connect(m_progress.cancelBtn, &QPushButton::clicked, m_progressDlg, [this]() {
            m_batchCancelled = true;
            for (AbstractGenerationMethodUi *uiMethod : AbstractGenerationMethodUi::orderedMethods())
            {
                uiMethod->cancelActiveWork();
            }
            _stopVideoGeneratorsIfConfigured();
            _logProgress(tr("Cancelling remaining generations after the current steps finish..."));
        });
    }
    m_progressDlg->show();
}

void PaneGeneration::_logProgress(const QString &message)
{
    if (m_progress.log)
    {
        m_progress.log->append(
            QTime::currentTime().toString(QStringLiteral("hh:mm:ss  ")) + message);
    }
    if (m_progress.status)
    {
        const QString compact = message.simplified();
        m_progress.status->setText(
            compact.size() > 180 ? (compact.left(179) + QStringLiteral("…")) : compact);
    }
    if (m_autoBatchRunning)
    {
        emit autoBatchProgress(m_autoBatchCompleted, m_autoBatchTotal, message);
    }
}

void PaneGeneration::_finishProgress(const QString &message)
{
    _logProgress(message);
    if (m_progress.bar)
    {
        m_progress.bar->setRange(0, 1);
        m_progress.bar->setValue(1);
    }
    if (m_progress.closeBtn)
    {
        m_progress.closeBtn->setEnabled(true);
    }
    if (m_progress.cancelBtn)
    {
        m_progress.cancelBtn->hide();
    }
}

void PaneGeneration::_stopVideoGeneratorsIfConfigured()
{
    const auto &generators = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    for (auto it = generators.constBegin(); it != generators.constEnd(); ++it)
    {
        const QString genId = it.key();
        AbstractVideoGenerator *gen = it.value();
        if (!gen)
        {
            continue;
        }
        const bool shouldClose = m_generationSettings
            ? m_generationSettings->settingsFor(genId)
                  .value(QStringLiteral("closeBrowserOnFinish"), true)
                  .toBool()
            : true;
        if (shouldClose)
        {
            gen->stopWorker();
        }
    }
}

QList<PaneGeneration::GenerationPromptEntry> PaneGeneration::generationPromptEntries(
    int row, const TableVideos::VideoRecord *record) const
{
    QList<GenerationPromptEntry> entries;
    if (row < 0 || !record || !m_projects)
    {
        return entries;
    }

    const QDir projDir = m_projects->projectDir(row);
    const QDir projGenDir = m_projects->projectGenerationsDir(row);
    const QDir genDir = m_projects->generationDir(row, record->shortCode, false);
    const QDir tempDir = m_projects->generationTempDir(row, record->shortCode);
    const QString fallbackPrompt = m_projects->data(
        m_projects->index(row, TableProjects::IND_GEN_PROMPT)).toString().trimmed();

    const AbstractGenerationMethod *method = _methodForRow(row);
    if (!method)
    {
        method = AbstractGenerationMethod::methodById(QStringLiteral("single"));
    }
    if (!method)
    {
        return entries;
    }
    for (const auto &pe : method->extractPromptEntries(
             projDir, projGenDir, genDir, tempDir, record->shortCode, fallbackPrompt))
    {
        entries.append({pe.label, pe.prompt});
    }
    return entries;
}

static QString withSentencePunctuation(const QString &text)
{
    if (text.isEmpty())
    {
        return text;
    }
    const QChar last = text.at(text.length() - 1);
    if (last == QLatin1Char('.') || last == QLatin1Char('!') || last == QLatin1Char('?'))
    {
        return text;
    }
    return text + QLatin1Char('.');
}

QString PaneGeneration::appendExtraPromptPhrase(const QString &basePrompt, const QString &extraPhrase)
{
    const QString extra = extraPhrase.trimmed();
    if (extra.isEmpty())
    {
        return basePrompt;
    }

    const QString punctuatedExtra = withSentencePunctuation(extra);

    static const QRegularExpression formatRe{QStringLiteral("(\\s*Video format:.*$)")};
    const auto match = formatRe.match(basePrompt);
    if (match.hasMatch())
    {
        const int formatPos = match.capturedStart(1);
        QString mainPart = basePrompt.left(formatPos).trimmed();
        const QString formatPart = basePrompt.mid(formatPos);

        mainPart = withSentencePunctuation(mainPart);
        if (!mainPart.isEmpty())
        {
            mainPart += QLatin1Char(' ');
        }
        mainPart += punctuatedExtra;
        return mainPart + formatPart;
    }

    QString prompt = withSentencePunctuation(basePrompt.trimmed());
    if (!prompt.isEmpty())
    {
        prompt += QLatin1Char(' ');
    }
    prompt += punctuatedExtra;
    return prompt;
}


void PaneGeneration::_generationsContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = ui->treeViewGenerations->itemAt(position);
    if (!item)
    {
        return;
    }
    QMenu menu{this};

    if (item->data(0, RoleIsPromptItem).toBool())
    {
        const QString promptText = item->data(0, RolePromptText).toString();
        const QString label = item->data(0, RolePromptLabel).toString();
        QAction *actionCopy = menu.addAction(tr("Copy prompt"));
        connect(actionCopy, &QAction::triggered, this, [this, promptText]() {
            QGuiApplication::clipboard()->setText(promptText);
            _logProgress(tr("Copied prompt to clipboard."));
        });

        QAction *actionCopyFormatted = menu.addAction(
            tr("Copy with label (\"%1: ...\")").arg(label));
        const QString fullText = item->text(0);
        connect(actionCopyFormatted, &QAction::triggered, this, [this, fullText]() {
            QGuiApplication::clipboard()->setText(fullText);
            _logProgress(tr("Copied prompt to clipboard."));
        });

        if (m_favoriteVideoPrompts)
        {
            menu.addSeparator();
            QAction *actionFavorite = menu.addAction(tr("★ Favorite this video prompt"));
            connect(actionFavorite, &QAction::triggered, this, [this, promptText]() {
                m_favoriteVideoPrompts->addPrompt(promptText);
                _logProgress(tr("Saved as a favorite video prompt: %1")
                    .arg(promptText.left(150)));
            });
        }
    }
    else if (!item->parent())
    {
        // Top-level item
        QStringList prompts;
        for (int i = 0; i < item->childCount(); ++i)
        {
            QTreeWidgetItem *child = item->child(i);
            if (child->data(0, RoleIsPromptItem).toBool())
            {
                const QString pt = child->data(0, RolePromptText).toString();
                if (!pt.isEmpty())
                {
                    prompts << pt;
                }
            }
        }
        if (!prompts.isEmpty())
        {
            if (prompts.size() == 1)
            {
                const QString single = prompts.first();
                QAction *actionCopy = menu.addAction(tr("Copy prompt"));
                connect(actionCopy, &QAction::triggered, this, [this, single]() {
                    QGuiApplication::clipboard()->setText(single);
                    _logProgress(tr("Copied prompt to clipboard."));
                });
            }
            else
            {
                const QString joined = prompts.join(QStringLiteral("\n\n"));
                QAction *actionCopyAll = menu.addAction(
                    tr("Copy all prompts (%1)").arg(prompts.size()));
                connect(actionCopyAll, &QAction::triggered, this, [this, joined]() {
                    QGuiApplication::clipboard()->setText(joined);
                    _logProgress(tr("Copied prompts to clipboard."));
                });
            }
        }
        menu.addSeparator();
        QAction *actionHooks = menu.addAction(tr("Hooks..."));
        connect(actionHooks, &QAction::triggered, this, &PaneGeneration::_openHooksDialog);
    }
    else
    {
        // Property child item
        const QString text = item->text(0);
        QAction *actionCopy = menu.addAction(tr("Copy"));
        connect(actionCopy, &QAction::triggered, this, [text]() {
            QGuiApplication::clipboard()->setText(text);
        });
    }

    menu.exec(ui->treeViewGenerations->viewport()->mapToGlobal(position));
}

void PaneGeneration::_copySelectedGenerationPrompt()
{
    QTreeWidgetItem *current = ui->treeViewGenerations->currentItem();
    if (!current)
    {
        return;
    }
    if (current->data(0, RoleIsPromptItem).toBool())
    {
        const QString text = current->data(0, RolePromptText).toString();
        if (!text.isEmpty())
        {
            QGuiApplication::clipboard()->setText(text);
            _logProgress(tr("Copied prompt to clipboard."));
        }
        return;
    }

    // Top-level item: copy all prompt items
    QTreeWidgetItem *topItem = current->parent() ? current->parent() : current;
    QStringList prompts;
    for (int i = 0; i < topItem->childCount(); ++i)
    {
        QTreeWidgetItem *child = topItem->child(i);
        if (child->data(0, RoleIsPromptItem).toBool())
        {
            const QString pt = child->data(0, RolePromptText).toString();
            if (!pt.isEmpty())
            {
                prompts << pt;
            }
        }
    }
    if (!prompts.isEmpty())
    {
        QGuiApplication::clipboard()->setText(prompts.join(QStringLiteral("\n\n")));
        _logProgress(tr("Copied prompt(s) to clipboard."));
    }
    else
    {
        QGuiApplication::clipboard()->setText(current->text(0));
    }
}

namespace {

QJsonObject parseFirstJsonObject(const QString &raw)
{
    const qsizetype first = raw.indexOf(QLatin1Char('{'));
    const qsizetype last = raw.lastIndexOf(QLatin1Char('}'));
    if (first < 0 || last <= first)
    {
        return QJsonObject{};
    }
    return QJsonDocument::fromJson(raw.mid(first, last - first + 1).toUtf8()).object();
}

void overlayHookTextOnSlide(const QString &imagePath,
                            const QString &hookText,
                            const QString &overlayPolicy = QStringLiteral("classic_black_pill"),
                            int slideBadgeNumber = 0)
{
    const QString text = hookText.trimmed();
    if (imagePath.isEmpty() || (text.isEmpty() && slideBadgeNumber <= 0))
    {
        return;
    }
    QImage img{imagePath};
    if (img.isNull() || img.width() < 64 || img.height() < 64)
    {
        return;
    }
    img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QPainter painter{&img};
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const bool isEleganceSerif = (overlayPolicy.trimmed().toLower() == QLatin1String("elegance_serif"));

    // Optional compact editorial slide badge ("#1", "#2", "#3", "#4") placed in the top-left safe margin
    // so multi-product comparisons are scannable at a glance without touching faces or shoes.
    if (slideBadgeNumber > 0)
    {
        QFont badgeFont(isEleganceSerif ? QStringLiteral("Georgia") : painter.font().family());
        badgeFont.setPixelSize(qMax(16, img.width() / 22));
        badgeFont.setBold(true);
        painter.setFont(badgeFont);
        const QString badgeText = QStringLiteral("#%1").arg(slideBadgeNumber);
        const QRect bBounds = painter.fontMetrics().boundingRect(badgeText);
        const int bPadX = qMax(12, img.width() / 42);
        const int bPadY = qMax(6, img.height() / 110);
        const int bw = bBounds.width() + 2 * bPadX;
        const int bh = bBounds.height() + 2 * bPadY;
        const QRect badgeRect(qMax(14, int(img.width() * 0.048)),
                              qMax(14, int(img.height() * 0.135)),
                              bw, bh);
        painter.setPen(QPen(QColor(255, 255, 255, 160), 1.5));
        painter.setBrush(QColor(18, 20, 26, 205));
        painter.drawRoundedRect(badgeRect, bh / 2.0, bh / 2.0);
        painter.setPen(QColor(255, 255, 255));
        painter.drawText(badgeRect, Qt::AlignCenter, badgeText);
    }

    if (!text.isEmpty())
    {
        // Place caption cleanly in TikTok's feed + 3:4 profile-grid safe zone (~13.5% from top,
        // compact 1-2 lines ending around ~21%) so it clears BOTH TikTok's top Search bar (~0-11%)
        // AND the 3:4 profile thumbnail top crop (~0-12.5%) while staying above faces (~24%+) and shoes.
        QFont font = isEleganceSerif ? QFont(QStringLiteral("Georgia")) : painter.font();
        font.setPixelSize(qMax(15, img.width() / 24));
        font.setBold(!isEleganceSerif);
        if (isEleganceSerif)
        {
            font.setWeight(QFont::DemiBold);
        }
        painter.setFont(font);

        const int marginX = slideBadgeNumber > 0
            ? qMax(24, int(img.width() * 0.16))
            : qMax(18, int(img.width() * 0.085));
        const int maxTextW = qMax(80, img.width() - 2 * marginX);
        const QRect textBounds = painter.fontMetrics().boundingRect(
            QRect(0, 0, maxTextW, int(img.height() * 0.14)),
            Qt::AlignCenter | Qt::TextWordWrap,
            text);
        const int padX = qMax(14, img.width() / 34);
        const int padY = qMax(7, img.height() / 96);
        const int boxW = qMin(img.width() - 24, textBounds.width() + 2 * padX);
        const int boxH = textBounds.height() + 2 * padY;
        const int topY = qMax(18, int(img.height() * 0.135));
        const QRect pillRect((img.width() - boxW) / 2, topY, boxW, boxH);

        if (isEleganceSerif)
        {
            // Light frosted luxury wash + crisp soft-shadowed serif text (no heavy black slab)
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(18, 16, 20, 118));
            painter.drawRoundedRect(pillRect, 12.0, 12.0);
            painter.setPen(QColor(0, 0, 0, 150));
            painter.drawText(pillRect.adjusted(padX + 1, padY + 2, -padX + 1, -padY + 2),
                             Qt::AlignCenter | Qt::TextWordWrap,
                             text);
            painter.setPen(QColor(255, 252, 246));
            painter.drawText(pillRect.adjusted(padX, padY, -padX, -padY),
                             Qt::AlignCenter | Qt::TextWordWrap,
                             text);
        }
        else
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(15, 18, 24, 188));
            painter.drawRoundedRect(pillRect, 14.0, 14.0);
            painter.setPen(QColor(255, 255, 255));
            painter.drawText(pillRect.adjusted(padX, padY, -padX, -padY),
                             Qt::AlignCenter | Qt::TextWordWrap,
                             text);
        }
    }
    painter.end();
    img.save(imagePath, "PNG");
}

void overlayFourPairGridBadges(const QString &imagePath,
                               const QString &headerText,
                               int pairCount,
                               const QString &overlayPolicy = QStringLiteral("classic_black_pill"))
{
    if (imagePath.isEmpty())
    {
        return;
    }
    QImage img{imagePath};
    if (img.isNull() || img.width() < 64 || img.height() < 64)
    {
        return;
    }
    img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QPainter painter{&img};
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const int n = qBound(2, pairCount, 4);
    const int contentTop = int(img.height() * 0.21);
    const int contentH = img.height() - contentTop;
    const int cols = 2;
    const int rows = (n > 2) ? 2 : 1;
    const int cellW = img.width() / cols;
    const int cellH = contentH / rows;

    QFont badgeFont(QStringLiteral("Georgia"));
    badgeFont.setPixelSize(qMax(16, img.width() / 22));
    badgeFont.setBold(true);
    painter.setFont(badgeFont);

    for (int idx = 0; idx < n; ++idx)
    {
        const int r = idx / cols;
        const int c = idx % cols;
        const QString lbl = QStringLiteral("#%1").arg(idx + 1);
        const QRect bBounds = painter.fontMetrics().boundingRect(lbl);
        const int bPadX = qMax(10, img.width() / 46);
        const int bPadY = qMax(5, img.height() / 120);
        const int bw = bBounds.width() + 2 * bPadX;
        const int bh = bBounds.height() + 2 * bPadY;
        const int bx = c * cellW + qMax(10, cellW / 18);
        const int by = contentTop + r * cellH + qMax(10, cellH / 22);
        const QRect rect(bx, by, bw, bh);
        painter.setPen(QPen(QColor(255, 255, 255, 175), 1.5));
        painter.setBrush(QColor(18, 20, 26, 210));
        painter.drawRoundedRect(rect, bh / 2.0, bh / 2.0);
        painter.setPen(QColor(255, 255, 255));
        painter.drawText(rect, Qt::AlignCenter, lbl);
    }
    painter.end();
    img.save(imagePath, "PNG");

    if (!headerText.trimmed().isEmpty())
    {
        overlayHookTextOnSlide(imagePath, headerText, overlayPolicy, 0);
    }
}

// Normalizes a footwear title to detect size-only duplicate SKUs (e.g., EU-40 vs EU-42 of the same shoe).
QString normalizedFootwearBaseKey(const QString &title, const QString &color)
{
    QString s = title.toLower();
    s.remove(QRegularExpression(QStringLiteral("\\([^)]*\\)")));
    s.remove(QRegularExpression(QStringLiteral("\\b(eu|us|uk)[-\\s]?\\d+(\\.\\d+)?\\b")));
    s.remove(QRegularExpression(QStringLiteral("\\bsize[-\\s]?\\d+(\\.\\d+)?\\b")));
    s.remove(QRegularExpression(QStringLiteral("[^a-z0-9]+")));
    const QString c = color.trimmed().toLower().remove(QRegularExpression(QStringLiteral("[^a-z0-9]+")));
    return s + QLatin1Char('|') + c;
}

QString resolveReadableProductImage(const QJsonObject &prod, const QString &wdPath)
{
    const QString raw = prod.value(QStringLiteral("localImage")).toString().trimmed();
    if (raw.isEmpty())
    {
        return {};
    }
    if (QFileInfo::exists(raw))
    {
        return QFileInfo{raw}.absoluteFilePath();
    }
    const QString rel = QDir{wdPath}.absoluteFilePath(raw);
    return QFileInfo::exists(rel) ? QFileInfo{rel}.absoluteFilePath() : QString{};
}

QList<QJsonObject> pickCloseCompanionProducts(const QJsonObject &primaryProduct,
                                              const QJsonArray &batchProducts,
                                              const QString &wdPath,
                                              const ResearchStore *researchStore,
                                              int neededCount,
                                              const QDate &currentSeasonDate,
                                              int slotSeed)
{
    QList<QJsonObject> picked;
    if (neededCount <= 0)
    {
        return picked;
    }

    const QString primId = primaryProduct.value(QStringLiteral("id")).toString();
    const QString primTitle = primaryProduct.value(QStringLiteral("title")).toString().trimmed();
    const QString primColor = primaryProduct.value(QStringLiteral("color")).toString().trimmed();
    const QString primCat = SocialStatistics::inferProductCategory(
        primTitle, primaryProduct.value(QStringLiteral("category")).toString());
    const QString primBaseKey = normalizedFootwearBaseKey(primTitle, primColor);
    const QString primImg = resolveReadableProductImage(primaryProduct, wdPath);
    const QString primCanonImg = primImg.isEmpty() ? QString{} : QFileInfo{primImg}.canonicalFilePath();
    const bool primIsTallBoot = (primTitle.contains(QLatin1String("thigh"), Qt::CaseInsensitive)
                                 || primTitle.contains(QLatin1String("knee"), Qt::CaseInsensitive)
                                 || primTitle.contains(QLatin1String("over-the-knee"), Qt::CaseInsensitive));

    QSet<QString> seenIds{primId};
    QSet<QString> seenBaseKeys{primBaseKey};
    QSet<QString> seenImgPaths;
    if (!primCanonImg.isEmpty()) seenImgPaths.insert(primCanonImg);

    struct CandidateProd
    {
        QJsonObject obj;
        QString imgPath;
        int score = 0;
        int order = 0;
    };
    QList<CandidateProd> candidates;
    int ord = 0;

    auto considerProduct = [&](const QJsonObject &p, bool fromCheckedBatch) {
        const QString cid = p.value(QStringLiteral("id")).toString();
        const QString title = p.value(QStringLiteral("title")).toString().trimmed();
        const QString color = p.value(QStringLiteral("color")).toString().trimmed();
        if (title.isEmpty() || (!cid.isEmpty() && seenIds.contains(cid)))
        {
            return;
        }
        const QString imgPath = resolveReadableProductImage(p, wdPath);
        if (imgPath.isEmpty())
        {
            return;
        }
        const QString canonImg = QFileInfo{imgPath}.canonicalFilePath();
        const QString baseKey = normalizedFootwearBaseKey(title, color);
        if (seenBaseKeys.contains(baseKey) || (!canonImg.isEmpty() && seenImgPaths.contains(canonImg)))
        {
            return;
        }

        const QString catStr = p.value(QStringLiteral("category")).toString();
        QStringList catParts{catStr};
        for (const QJsonValue &cv : p.value(QStringLiteral("categories")).toArray())
        {
            catParts << cv.toString();
        }
        const QString allCats = catParts.join(QLatin1Char(' '));
        const QString inferredCat = SocialStatistics::inferProductCategory(title, allCats);
        // Never pull non-footwear items (swimwear/dresses/robes) into footwear carousels
        if (primCat != QLatin1String("other") && inferredCat == QLatin1String("other"))
        {
            return;
        }
        // Skip clearly out-of-season sandals in deep winter when pairing with closed heels/boots
        const int m = currentSeasonDate.isValid() ? currentSeasonDate.month() : QDate::currentDate().month();
        if ((m == 11 || m == 12 || m == 1 || m == 2)
            && primCat != QLatin1String("sandals")
            && inferredCat == QLatin1String("sandals")
            && !fromCheckedBatch)
        {
            return;
        }

        int score = fromCheckedBatch ? 30 : 10;
        if (inferredCat == primCat)
        {
            score += 20;
        }
        const bool candIsTallBoot = (title.contains(QLatin1String("thigh"), Qt::CaseInsensitive)
                                     || title.contains(QLatin1String("knee"), Qt::CaseInsensitive)
                                     || title.contains(QLatin1String("over-the-knee"), Qt::CaseInsensitive));
        if (primIsTallBoot && candIsTallBoot)
        {
            score += 8;
        }
        if (!color.isEmpty() && color.compare(primColor, Qt::CaseInsensitive) != 0)
        {
            score += 4; // Slight preference for visibly contrasting color/silhouette across slides
        }

        if (!cid.isEmpty()) seenIds.insert(cid);
        seenBaseKeys.insert(baseKey);
        if (!canonImg.isEmpty()) seenImgPaths.insert(canonImg);

        QJsonObject enriched = p;
        enriched.insert(QStringLiteral("localImage"), imgPath);
        candidates.append(CandidateProd{enriched, imgPath, score, ord++});
    };

    for (const QJsonValue &pv : batchProducts)
    {
        considerProduct(pv.toObject(), true);
    }

    auto considerStoreCatalog = [&](const ResearchStore &store) {
        for (const QJsonValue &pv : store.allProductsWithManual())
        {
            const QJsonObject p = pv.toObject();
            if (store.hasWorkspaceScope() && !store.matchesWorkspaceScope(p))
            {
                continue;
            }
            considerProduct(p, false);
        }
    };
    if (researchStore)
    {
        considerStoreCatalog(*researchStore);
    }
    else if (!wdPath.isEmpty())
    {
        ResearchStore diskStore(wdPath);
        considerStoreCatalog(diskStore);
    }

    if (candidates.isEmpty())
    {
        return picked;
    }

    std::stable_sort(candidates.begin(), candidates.end(), [](const CandidateProd &a, const CandidateProd &b) {
        if (a.score != b.score) return a.score > b.score;
        return a.order < b.order;
    });

    // Rotate within the top compatible tier so consecutive carousels vary companion pairs
    const int topScore = candidates.first().score;
    int topTierEnd = 0;
    while (topTierEnd < candidates.size() && candidates[topTierEnd].score >= topScore - 10)
    {
        ++topTierEnd;
    }
    const int rot = topTierEnd > 1 ? (qAbs(slotSeed) % topTierEnd) : 0;
    for (int i = 0; i < topTierEnd && picked.size() < neededCount; ++i)
    {
        picked.append(candidates.at((rot + i) % topTierEnd).obj);
    }
    for (int i = topTierEnd; i < candidates.size() && picked.size() < neededCount; ++i)
    {
        picked.append(candidates.at(i).obj);
    }
    return picked;
}

QStringList extractMediaFramesIntoDir(const QString &mediaPath,
                                      const QDir &targetDir,
                                      const QString &prefix,
                                      QString *outOpeningSceneName)
{
    if (outOpeningSceneName)
    {
        outOpeningSceneName->clear();
    }
    if (mediaPath.isEmpty() || !QFileInfo::exists(mediaPath))
    {
        return {};
    }
    const QString suffix = QFileInfo{mediaPath}.suffix().toLower();
    const bool isVid = (suffix == QLatin1String("mp4")
                        || suffix == QLatin1String("mov")
                        || suffix == QLatin1String("webm"));
    const QString sceneName = prefix + QStringLiteral("_scene.png");
    const QString sceneDest = targetDir.absoluteFilePath(sceneName);
    QFile::remove(sceneDest);

    if (!isVid)
    {
        QImage img{mediaPath};
        if (!img.isNull() && img.save(sceneDest, "PNG"))
        {
            if (outOpeningSceneName) *outOpeningSceneName = sceneName;
            return {sceneName};
        }
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (!ffmpeg.isEmpty())
        {
            QProcess proc;
            proc.start(ffmpeg, {
                QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                QStringLiteral("-i"), mediaPath,
                QStringLiteral("-frames:v"), QStringLiteral("1"),
                sceneDest
            });
            if (proc.waitForFinished(8'000) && QFileInfo::exists(sceneDest) && !QPixmap{sceneDest}.isNull())
            {
                if (outOpeningSceneName) *outOpeningSceneName = sceneName;
                return {sceneName};
            }
        }
        return {};
    }

    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
    {
        return {};
    }

    double durationSec = 0.0;
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (!ffprobe.isEmpty())
    {
        QProcess probe;
        probe.start(ffprobe, {
            QStringLiteral("-v"), QStringLiteral("error"),
            QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
            QStringLiteral("-of"), QStringLiteral("default=noprint_wrappers=1:nokey=1"),
            mediaPath
        });
        if (probe.waitForFinished(5'000) && probe.exitCode() == 0)
        {
            durationSec = QString::fromUtf8(probe.readAllStandardOutput()).trimmed().toDouble();
        }
    }

    const auto extractAt = [&](double sec, const QString &destPath) -> bool {
        QFile::remove(destPath);
        QProcess proc;
        QStringList args{QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error")};
        if (sec > 0.02)
        {
            args << QStringLiteral("-ss") << QString::number(sec, 'f', 2);
        }
        args << QStringLiteral("-i") << mediaPath
             << QStringLiteral("-frames:v") << QStringLiteral("1")
             << destPath;
        proc.start(ffmpeg, args);
        return proc.waitForFinished(8'000) && QFileInfo::exists(destPath) && !QPixmap{destPath}.isNull();
    };

    const double openSec = durationSec > 0.4 ? qMin(0.20, durationSec * 0.10) : 0.0;
    if (!extractAt(openSec, sceneDest))
    {
        extractAt(0.0, sceneDest);
    }
    if (!QFileInfo::exists(sceneDest))
    {
        return {};
    }
    if (outOpeningSceneName)
    {
        *outOpeningSceneName = sceneName;
    }

    QStringList frames;
    if (durationSec >= 0.8)
    {
        const QList<double> ratios{0.08, 0.40, 0.72, 0.92};
        for (int i = 0; i < ratios.size(); ++i)
        {
            const QString fname = QStringLiteral("%1_frame_%2.png").arg(prefix).arg(i + 1);
            if (extractAt(durationSec * ratios[i], targetDir.absoluteFilePath(fname)))
            {
                frames << fname;
            }
        }
    }
    if (frames.isEmpty())
    {
        frames << sceneName;
    }
    return frames;
}

bool recoverCliOutputFile(AbstractCli *cli,
                          const QDateTime &callStart,
                          const QString &outputFileName,
                          const QString &targetPath,
                          const QString &cliStdout = {})
{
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
        const QString targetCanon = QFileInfo::exists(targetPath)
            ? QFileInfo{targetPath}.canonicalFilePath()
            : QString{};
        while (it.hasNext())
        {
            const QFileInfo fi(it.next().captured(1).trimmed());
            if (!fi.exists() || !fi.isFile() || fi.size() <= 64)
            {
                continue;
            }
            if (!targetCanon.isEmpty() && fi.canonicalFilePath() == targetCanon)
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
    if (!cli)
    {
        return false;
    }
    for (const QString &fallbackDir : cli->outputFallbackDirs())
    {
        const QString fallbackPath = QDir{fallbackDir}.absoluteFilePath(outputFileName);
        const QFileInfo fallbackInfo{fallbackPath};
        if (!fallbackInfo.exists() || fallbackInfo.lastModified() < callStart)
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
    return false;
}

} // namespace

int PaneGeneration::_findOrCreateAutoBatchProject(const QString &accountId,
                                                  const QString &accountLabel,
                                                  const QJsonObject &profile,
                                                  const QJsonObject &product,
                                                  const QJsonObject &primaryReference,
                                                  const QString &primaryRefMediaPath)
{
    const QString productId = product.value(QStringLiteral("id")).toString();
    const QString imagePath = product.value(QStringLiteral("localImage")).toString();
    if (productId.isEmpty() || imagePath.isEmpty() || !QFileInfo::exists(imagePath))
    {
        return -1;
    }

    for (int r = 0; r < m_projects->rowCount(); ++r)
    {
        QFile ctxFile{m_projects->projectDir(r).filePath(QStringLiteral("research_context.json"))};
        if (!ctxFile.open(QIODevice::ReadOnly))
        {
            continue;
        }
        const QJsonObject ctx = QJsonDocument::fromJson(ctxFile.readAll()).object();
        if (ctx.value(QStringLiteral("accountId")).toString() == accountId
            && ctx.value(QStringLiteral("product")).toObject().value(QStringLiteral("id")).toString() == productId)
        {
            return r;
        }
    }

    if (!primaryReference.isEmpty()
        && primaryReference.value(QStringLiteral("status")).toString() == QLatin1String("approved"))
    {
        QJsonObject context{
            {QStringLiteral("schemaVersion"), 1},
            {QStringLiteral("accountId"), accountId},
            {QStringLiteral("accountLabel"), accountLabel},
            {QStringLiteral("profile"), profile},
            {QStringLiteral("product"), product},
            {QStringLiteral("reference"), primaryReference},
            {QStringLiteral("referenceMediaPath"), primaryRefMediaPath}
        };
        QString err;
        const int createdRow = ResearchProject::create(*m_projects, context, imagePath, &err);
        if (createdRow >= 0)
        {
            return createdRow;
        }
    }

    const int row = m_projects->addProject(
        imagePath, {}, seoKeywordForAutoProduct(product), {});
    if (row < 0)
    {
        return -1;
    }
    const QString color = product.value(QStringLiteral("color")).toString().trimmed();
    const QString prodTitle = product.value(QStringLiteral("title")).toString().trimmed();
    const QString projectName = (!color.isEmpty() && !prodTitle.contains(color, Qt::CaseInsensitive))
        ? (color + QStringLiteral(" — ") + prodTitle).left(100)
        : prodTitle.left(100);
    m_projects->setData(m_projects->index(row, TableProjects::IND_NAME), projectName);

    QJsonObject ctx{
        {QStringLiteral("schemaVersion"), 1},
        {QStringLiteral("accountId"), accountId},
        {QStringLiteral("accountLabel"), accountLabel},
        {QStringLiteral("profile"), profile},
        {QStringLiteral("product"), product},
        {QStringLiteral("projectId"), m_projects->projectId(row).toString(QUuid::WithoutBraces)}
    };
    const QByteArray bytes = QJsonDocument{ctx}.toJson();
    QSaveFile out{m_projects->projectDir(row).filePath(QStringLiteral("research_context.json"))};
    if (out.open(QIODevice::WriteOnly))
    {
        out.write(bytes);
        out.commit();
    }
    return row;
}

bool PaneGeneration::startAutoBatch(const QJsonObject &batchSpec)
{
    if (m_autoBatchRunning || m_videoRegenRunning)
    {
        return false;
    }
    const QString reqPromptCli = batchSpec.value(QStringLiteral("promptCli")).toString().trimmed();
    if (!reqPromptCli.isEmpty())
    {
        setSelectedPromptCli(reqPromptCli);
    }
    const QString reqImageCli = batchSpec.value(QStringLiteral("imageCli")).toString().trimmed();
    if (!reqImageCli.isEmpty())
    {
        QSettings().setValue(QStringLiteral("generation/imageCli"), reqImageCli);
    }
    if (!_promptCli())
    {
        QMessageBox::information(this, tr("No CLI available"),
            tr("No AI CLI was found on this machine — install one (claude, codex, ...) and restart."));
        return false;
    }
    if (!_imageCli())
    {
        QMessageBox::information(this, tr("No image CLI available"),
            tr("Auto-batch requires an image-capable AI CLI to generate and swap product scenes."));
        return false;
    }
    const QJsonArray products = batchSpec.value(QStringLiteral("products")).toArray();
    const QString prodSource = batchSpec.value(QStringLiteral("productSelectionSource")).toString();
    const bool mcpAutoMode = (prodSource == QLatin1String("mcp_auto"));
    const bool incImg = batchSpec.value(QStringLiteral("includeImage")).toBool(false);
    const bool incCar = batchSpec.value(QStringLiteral("includeCarousel")).toBool(false);
    const bool incVid = batchSpec.value(QStringLiteral("includeVideo")).toBool(false);
    const bool incStory = AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"))
        && batchSpec.value(QStringLiteral("includeStoryVideo")).toBool(false);
    if ((products.isEmpty() && !mcpAutoMode) || (!incImg && !incCar && !incVid && !incStory))
    {
        return false;
    }

    ui->toolBox->setCurrentIndex(1);
    discardPausedAutoBatch();
    const int initStartProd = qMax(0, batchSpec.value(QStringLiteral("startProductIndex")).toInt(0));
    const int initStartSlot = qMax(0, batchSpec.value(QStringLiteral("startSlotIndex")).toInt(0));
    const int initPriorDone = qMax(0, batchSpec.value(QStringLiteral("priorCampaignCompleted")).toInt(0));
    m_autoBatchTask = std::make_unique<QCoro::Task<void>>(
        _runAutoBatch(batchSpec, initStartProd, initStartSlot, initPriorDone));
    return true;
}

QString PaneGeneration::_pausedAutoBatchFilePath() const
{
    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    return wd.exists() ? wd.filePath(QStringLiteral("paused_auto_batch.json")) : QString{};
}

namespace
{
int enabledFormatCountForSpec(const QJsonObject &spec)
{
    int count = 0;
    if (spec.value(QStringLiteral("includeImage")).toBool(true)) ++count;
    if (spec.value(QStringLiteral("includeCarousel")).toBool(true)) ++count;
    if (spec.value(QStringLiteral("includeVideo")).toBool(true)) ++count;
    if (AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"))
        && spec.value(QStringLiteral("includeStoryVideo")).toBool(false))
    {
        ++count;
    }
    return qMax(1, count);
}

int slotsPerProductForSpec(const QJsonObject &spec)
{
    const int perFormat = qMax(1, spec.value(QStringLiteral("generationsPerProduct")).toInt(1));
    return perFormat * enabledFormatCountForSpec(spec);
}
} // namespace

void PaneGeneration::_loadPausedAutoBatch()
{
    m_pausedAutoBatch = PausedAutoBatchState{};
    const QString path = _pausedAutoBatchFilePath();
    if (path.isEmpty() || !QFileInfo::exists(path))
    {
        _refreshPausedAutoBatchBanner();
        return;
    }
    QFile f{path};
    if (!f.open(QIODevice::ReadOnly))
    {
        _refreshPausedAutoBatchBanner();
        return;
    }
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonObject spec = obj.value(QStringLiteral("batchSpec")).toObject();
    const int total = obj.value(QStringLiteral("totalCreatives")).toInt(0);
    const int nextProd = obj.value(QStringLiteral("nextProductIndex")).toInt(0);
    const int nextSlot = obj.value(QStringLiteral("nextSlotIndex")).toInt(0);
    const int productsCount = spec.value(QStringLiteral("products")).toArray().size();
    const int slotsPerProd = slotsPerProductForSpec(spec);
    if (!spec.isEmpty() && total > 0 && nextProd >= 0 && nextProd < productsCount
        && nextSlot >= 0 && nextSlot < slotsPerProd)
    {
        m_pausedAutoBatch.active = true;
        m_pausedAutoBatch.inFlight = obj.value(QStringLiteral("inFlight")).toBool(false);
        m_pausedAutoBatch.batchSpec = spec;
        m_pausedAutoBatch.nextProductIndex = nextProd;
        m_pausedAutoBatch.nextSlotIndex = nextSlot;
        m_pausedAutoBatch.completedCreatives = qBound(0, obj.value(QStringLiteral("completedCreatives")).toInt(0), total);
        m_pausedAutoBatch.totalCreatives = total;
        m_pausedAutoBatch.limitReason = obj.value(QStringLiteral("limitReason")).toString();
        if (m_pausedAutoBatch.inFlight && m_pausedAutoBatch.limitReason.isEmpty())
        {
            m_pausedAutoBatch.limitReason = tr("Interrupted by application exit/crash — ready to resume.");
        }
        m_pausedAutoBatch.pausedAt = obj.value(QStringLiteral("pausedAt")).toString();
    }
    _refreshPausedAutoBatchBanner();
}

void PaneGeneration::_savePausedAutoBatch() const
{
    const QString path = _pausedAutoBatchFilePath();
    if (path.isEmpty())
    {
        return;
    }
    if (!m_pausedAutoBatch.active)
    {
        QFile::remove(path);
        return;
    }
    QSaveFile sf{path};
    if (sf.open(QIODevice::WriteOnly))
    {
        sf.write(QJsonDocument{QJsonObject{
            {QStringLiteral("schemaVersion"), 1},
            {QStringLiteral("inFlight"), m_pausedAutoBatch.inFlight},
            {QStringLiteral("batchSpec"), m_pausedAutoBatch.batchSpec},
            {QStringLiteral("nextProductIndex"), m_pausedAutoBatch.nextProductIndex},
            {QStringLiteral("nextSlotIndex"), m_pausedAutoBatch.nextSlotIndex},
            {QStringLiteral("completedCreatives"), m_pausedAutoBatch.completedCreatives},
            {QStringLiteral("totalCreatives"), m_pausedAutoBatch.totalCreatives},
            {QStringLiteral("limitReason"), m_pausedAutoBatch.limitReason},
            {QStringLiteral("pausedAt"), m_pausedAutoBatch.pausedAt}
        }}.toJson(QJsonDocument::Indented));
        sf.commit();
    }
}

void PaneGeneration::_writeInFlightBatchCheckpoint(const QJsonObject &spec,
                                                   int prodIdx,
                                                   int slotIdx,
                                                   int completed,
                                                   int total) const
{
    const QString path = _pausedAutoBatchFilePath();
    if (path.isEmpty() || spec.isEmpty() || total <= 0)
    {
        return;
    }
    QSaveFile sf{path};
    if (sf.open(QIODevice::WriteOnly))
    {
        sf.write(QJsonDocument{QJsonObject{
            {QStringLiteral("schemaVersion"), 1},
            {QStringLiteral("inFlight"), true},
            {QStringLiteral("batchSpec"), spec},
            {QStringLiteral("nextProductIndex"), prodIdx},
            {QStringLiteral("nextSlotIndex"), slotIdx},
            {QStringLiteral("completedCreatives"), completed},
            {QStringLiteral("totalCreatives"), total},
            {QStringLiteral("limitReason"), tr("Interrupted by application exit/crash — ready to resume.")},
            {QStringLiteral("pausedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}
        }}.toJson(QJsonDocument::Indented));
        sf.commit();
    }
}

void PaneGeneration::_refreshPausedAutoBatchBanner()
{
    if (!m_pausedBatchBanner)
    {
        return;
    }
    const bool show = m_pausedAutoBatch.active && !m_autoBatchRunning;
    m_pausedBatchBanner->setVisible(show);
    if (show)
    {
        const int rem = pausedAutoBatchRemaining();
        m_pausedBatchLabel->setText(
            tr("⚠ Paused batch (limit reached): %1/%2 saved · %3 creative(s) remaining — %4")
                .arg(m_pausedAutoBatch.completedCreatives)
                .arg(m_pausedAutoBatch.totalCreatives)
                .arg(rem)
                .arg(m_pausedAutoBatch.limitReason));
        m_btnResumePausedBatch->setText(tr("▶ Resume Remaining (%1)").arg(rem));
        m_btnResumePausedBatch->setEnabled(true);
    }
}

bool PaneGeneration::hasPausedAutoBatch() const
{
    return m_pausedAutoBatch.active;
}

int PaneGeneration::pausedAutoBatchCompleted() const
{
    return m_pausedAutoBatch.active ? m_pausedAutoBatch.completedCreatives : 0;
}

int PaneGeneration::pausedAutoBatchTotal() const
{
    return m_pausedAutoBatch.active ? m_pausedAutoBatch.totalCreatives : 0;
}

int PaneGeneration::pausedAutoBatchRemaining() const
{
    if (!m_pausedAutoBatch.active)
    {
        return 0;
    }
    const int explicitWindowRem = m_pausedAutoBatch.batchSpec.value(QStringLiteral("maxCreativesThisRun")).toInt(0);
    if (explicitWindowRem > 0)
    {
        return explicitWindowRem;
    }
    const int slotsPerProd = slotsPerProductForSpec(m_pausedAutoBatch.batchSpec);
    const int cursor = m_pausedAutoBatch.nextProductIndex * slotsPerProd + m_pausedAutoBatch.nextSlotIndex;
    return qMax(1, m_pausedAutoBatch.totalCreatives - cursor);
}

QString PaneGeneration::pausedAutoBatchReason() const
{
    return m_pausedAutoBatch.active ? m_pausedAutoBatch.limitReason : QString{};
}

bool PaneGeneration::wasPausedAutoBatchCrashInterrupted() const
{
    return m_pausedAutoBatch.active && m_pausedAutoBatch.inFlight;
}

bool PaneGeneration::resumePausedAutoBatch(const QString &promptCliOverride,
                                           const QString &imageCliOverride)
{
    if (m_autoBatchRunning || !m_pausedAutoBatch.active)
    {
        return false;
    }
    QJsonObject spec = m_pausedAutoBatch.batchSpec;
    if (!promptCliOverride.trimmed().isEmpty())
    {
        spec.insert(QStringLiteral("promptCli"), promptCliOverride.trimmed());
        setSelectedPromptCli(promptCliOverride.trimmed());
    }
    else
    {
        const QString savedPromptCli = spec.value(QStringLiteral("promptCli")).toString().trimmed();
        if (!savedPromptCli.isEmpty())
        {
            setSelectedPromptCli(savedPromptCli);
        }
    }
    if (!imageCliOverride.trimmed().isEmpty())
    {
        spec.insert(QStringLiteral("imageCli"), imageCliOverride.trimmed());
        QSettings().setValue(QStringLiteral("generation/imageCli"), imageCliOverride.trimmed());
    }
    else
    {
        const QString savedImageCli = spec.value(QStringLiteral("imageCli")).toString().trimmed();
        if (!savedImageCli.isEmpty())
        {
            QSettings().setValue(QStringLiteral("generation/imageCli"), savedImageCli);
        }
    }
    if (!promptCliOverride.trimmed().isEmpty() || !imageCliOverride.trimmed().isEmpty())
    {
        spec.insert(QStringLiteral("policyFallbackCli"), _policyFallbackCliName());
        spec.insert(QStringLiteral("policyFallbackAfter"), _policyFallbackAfter());
    }
    if (!_promptCli() || !_imageCli())
    {
        return false;
    }

    const int startProd = m_pausedAutoBatch.nextProductIndex;
    const int startSlot = m_pausedAutoBatch.nextSlotIndex;
    const int priorDone = m_pausedAutoBatch.completedCreatives;
    m_pausedAutoBatch.active = false;
    m_pausedAutoBatch.inFlight = false;
    _refreshPausedAutoBatchBanner();
    emit pausedAutoBatchChanged();

    ui->toolBox->setCurrentIndex(1);
    m_autoBatchTask = std::make_unique<QCoro::Task<void>>(
        _runAutoBatch(spec, startProd, startSlot, priorDone));
    return true;
}

void PaneGeneration::discardPausedAutoBatch()
{
    const bool wasActive = m_pausedAutoBatch.active;
    m_pausedAutoBatch = PausedAutoBatchState{};
    _savePausedAutoBatch();
    _refreshPausedAutoBatchBanner();
    if (wasActive)
    {
        emit pausedAutoBatchChanged();
    }
}

void PaneGeneration::cancelAutoBatch()
{
    if (!m_autoBatchRunning)
    {
        return;
    }
    m_batchCancelled = true;
    for (AbstractGenerationMethodUi *uiMethod : AbstractGenerationMethodUi::orderedMethods())
    {
        uiMethod->cancelActiveWork();
    }
    if (m_activeStoryWorkflow)
    {
        m_activeStoryWorkflow->cancel();
    }
    if (m_activeRegenWorkflow)
    {
        m_activeRegenWorkflow->cancel();
    }
    _stopVideoGeneratorsIfConfigured();
    _logProgress(tr("Cancelling remaining generations after the current steps finish..."));
}

bool PaneGeneration::deleteUnpublishedCreative(const QString &shortCode, QString *outError)
{
    if (!m_videos || !m_projects)
    {
        if (outError) *outError = tr("Models unavailable.");
        return false;
    }
    const auto *rec = m_videos->recordFromShortCode(shortCode);
    if (!rec)
    {
        if (outError) *outError = tr("Creative %1 was not found.").arg(shortCode);
        return false;
    }
    if (rec->published || m_videos->hasRetrievedStatistics(rec->id))
    {
        if (outError) *outError = tr("Cannot delete %1 because it has already been published.").arg(rec->shortCode);
        return false;
    }
    const QUuid vidId = rec->id;
    const QString exactCode = rec->shortCode;
    const int projRow = m_projects->rowOfId(rec->projectId);

    // Stop inline preview if currently playing a file from this generation folder
    m_currentVideoPreviewPath.clear();
    _releaseMediaPlayer();

    if (projRow >= 0)
    {
        QDir genDir = m_projects->generationDir(projRow, exactCode, false);
        if (genDir.exists())
        {
            genDir.removeRecursively();
        }
    }
    if (!m_videos->removeVideo(vidId))
    {
        if (outError) *outError = tr("Could not remove %1 from video records.").arg(exactCode);
        return false;
    }
    ProductVideoIndex::syncWorkingDirectory(m_projects->workingDir().absolutePath());
    if (projRow >= 0 && currentProjectRow() == projRow)
    {
        _refreshGenerationsView(projRow);
    }
    return true;
}

QString PaneGeneration::_pendingVideoRegensFilePath() const
{
    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    return wd.exists() ? wd.filePath(QStringLiteral("pending_video_regenerations.json")) : QString{};
}

QString PaneGeneration::_pendingVideoRegensRootDirPath() const
{
    const QDir wd = WorkingDirectoryManager::instance()->workingDir();
    return wd.exists() ? wd.filePath(QStringLiteral("pending_video_regenerations")) : QString{};
}

void PaneGeneration::_loadPendingVideoRegenerations()
{
    m_pendingVideoRegens.clear();
    m_videoRegenPausedReason.clear();
    const QString path = _pendingVideoRegensFilePath();
    if (path.isEmpty() || !QFileInfo::exists(path))
    {
        return;
    }
    QFile f{path};
    if (!f.open(QIODevice::ReadOnly))
    {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    m_videoRegenPausedReason = root.value(QStringLiteral("pausedReason")).toString();
    const QJsonArray jobsArr = root.value(QStringLiteral("jobs")).toArray();
    for (const QJsonValue &jv : jobsArr)
    {
        const QJsonObject jo = jv.toObject();
        PendingVideoRegenJob job;
        job.jobId = jo.value(QStringLiteral("jobId")).toString().trimmed();
        job.projectId = QUuid::fromString(jo.value(QStringLiteral("projectId")).toString());
        job.originalShortCode = jo.value(QStringLiteral("originalShortCode")).toString().trimmed();
        job.mode = jo.value(QStringLiteral("mode")).toString(QStringLiteral("single"));
        job.videoFormatLabel = jo.value(QStringLiteral("videoFormatLabel")).toString(QStringLiteral("vertical (9:16)"));
        job.promptCliName = jo.value(QStringLiteral("promptCliName")).toString();
        job.imageCliName = jo.value(QStringLiteral("imageCliName")).toString();
        job.requestedVideoGeneratorId = jo.value(QStringLiteral("requestedVideoGeneratorId")).toString();
        job.contextSummary = jo.value(QStringLiteral("contextSummary")).toString();
        job.hook = jo.value(QStringLiteral("hook")).toString();
        job.description = jo.value(QStringLiteral("description")).toString();
        job.dna = jo.value(QStringLiteral("dna")).toObject();
        job.productJson = jo.value(QStringLiteral("productJson")).toObject();
        job.stagingDirPath = jo.value(QStringLiteral("stagingDirPath")).toString();
        job.queuedAtUtc = jo.value(QStringLiteral("queuedAtUtc")).toString();
        for (const QJsonValue &pv : jo.value(QStringLiteral("propertyValueIds")).toArray())
        {
            const QUuid uid = QUuid::fromString(pv.toString());
            if (!uid.isNull())
            {
                job.propertyValueIds.append(uid);
            }
        }
        for (const QJsonValue &hv : jo.value(QStringLiteral("hooksList")).toArray())
        {
            const QJsonObject ho = hv.toObject();
            job.hooksList.append(qMakePair(ho.value(QStringLiteral("hook")).toString(),
                                           ho.value(QStringLiteral("description")).toString()));
        }
        for (const QJsonValue &sv : jo.value(QStringLiteral("steps")).toArray())
        {
            const QJsonObject so = sv.toObject();
            PendingVideoRegenStep st;
            st.generatorId = so.value(QStringLiteral("generatorId")).toString();
            st.prompt = so.value(QStringLiteral("prompt")).toString();
            for (const QJsonValue &iv : so.value(QStringLiteral("imagePaths")).toArray())
            {
                const QString ip = iv.toString();
                if (!ip.isEmpty() && QFileInfo::exists(ip))
                {
                    st.imagePaths.append(ip);
                }
            }
            st.settings = so.value(QStringLiteral("settings")).toObject().toVariantMap();
            st.imageInputMode = so.value(QStringLiteral("imageInputMode")).toString();
            st.durationSec = so.value(QStringLiteral("durationSec")).toInt(0);
            st.trimSec = so.value(QStringLiteral("trimSec")).toDouble(0.0);
            if (!st.prompt.trimmed().isEmpty())
            {
                job.steps.append(st);
            }
        }
        if (!job.jobId.isEmpty() && !job.projectId.isNull() && !job.steps.isEmpty())
        {
            m_pendingVideoRegens.append(job);
        }
    }
}

void PaneGeneration::_savePendingVideoRegenerations() const
{
    const QString path = _pendingVideoRegensFilePath();
    if (path.isEmpty())
    {
        return;
    }
    if (m_pendingVideoRegens.isEmpty())
    {
        QFile::remove(path);
        return;
    }
    QJsonArray jobsArr;
    for (const auto &job : m_pendingVideoRegens)
    {
        QJsonArray propArr;
        for (const QUuid &uid : job.propertyValueIds)
        {
            propArr.append(uid.toString(QUuid::WithoutBraces));
        }
        QJsonArray hooksArr;
        for (const auto &hp : job.hooksList)
        {
            hooksArr.append(QJsonObject{
                {QStringLiteral("hook"), hp.first},
                {QStringLiteral("description"), hp.second}
            });
        }
        QJsonArray stepsArr;
        for (const auto &st : job.steps)
        {
            stepsArr.append(QJsonObject{
                {QStringLiteral("generatorId"), st.generatorId},
                {QStringLiteral("prompt"), st.prompt},
                {QStringLiteral("imagePaths"), QJsonArray::fromStringList(st.imagePaths)},
                {QStringLiteral("settings"), QJsonObject::fromVariantMap(st.settings)},
                {QStringLiteral("imageInputMode"), st.imageInputMode},
                {QStringLiteral("durationSec"), st.durationSec},
                {QStringLiteral("trimSec"), st.trimSec}
            });
        }
        jobsArr.append(QJsonObject{
            {QStringLiteral("jobId"), job.jobId},
            {QStringLiteral("projectId"), job.projectId.toString(QUuid::WithoutBraces)},
            {QStringLiteral("originalShortCode"), job.originalShortCode},
            {QStringLiteral("propertyValueIds"), propArr},
            {QStringLiteral("mode"), job.mode},
            {QStringLiteral("steps"), stepsArr},
            {QStringLiteral("videoFormatLabel"), job.videoFormatLabel},
            {QStringLiteral("promptCliName"), job.promptCliName},
            {QStringLiteral("imageCliName"), job.imageCliName},
            {QStringLiteral("requestedVideoGeneratorId"), job.requestedVideoGeneratorId},
            {QStringLiteral("contextSummary"), job.contextSummary},
            {QStringLiteral("hook"), job.hook},
            {QStringLiteral("description"), job.description},
            {QStringLiteral("hooksList"), hooksArr},
            {QStringLiteral("dna"), job.dna},
            {QStringLiteral("productJson"), job.productJson},
            {QStringLiteral("stagingDirPath"), job.stagingDirPath},
            {QStringLiteral("queuedAtUtc"), job.queuedAtUtc}
        });
    }
    QSaveFile sf{path};
    if (sf.open(QIODevice::WriteOnly))
    {
        sf.write(QJsonDocument{QJsonObject{
            {QStringLiteral("schemaVersion"), 1},
            {QStringLiteral("pausedReason"), m_videoRegenPausedReason},
            {QStringLiteral("jobs"), jobsArr}
        }}.toJson(QJsonDocument::Indented));
        sf.commit();
    }
}

bool PaneGeneration::queueVideoRegeneration(const QString &shortCode,
                                            const QString &promptCliOverride,
                                            const QString &imageCliOverride,
                                            const QString &videoGeneratorIdOverride,
                                            QString *outError)
{
    if (!m_videos || !m_projects)
    {
        if (outError) *outError = tr("Models unavailable.");
        return false;
    }
    const auto *rec = m_videos->recordFromShortCode(shortCode);
    if (!rec)
    {
        if (outError) *outError = tr("Creative %1 was not found.").arg(shortCode);
        return false;
    }
    if (rec->published || m_videos->hasRetrievedStatistics(rec->id))
    {
        if (outError) *outError = tr("Cannot regenerate %1 because it has already been published.").arg(rec->shortCode);
        return false;
    }
    const int projRow = m_projects->rowOfId(rec->projectId);
    if (projRow < 0)
    {
        if (outError) *outError = tr("Project for %1 was not found.").arg(rec->shortCode);
        return false;
    }
    const QString exactCode = rec->shortCode;
    const QDir genDir = m_projects->generationDir(projRow, exactCode, false);
    if (!genDir.exists())
    {
        if (outError) *outError = tr("Generation directory for %1 does not exist.").arg(exactCode);
        return false;
    }
    const QStringList vidFiles = genDir.entryList(
        {QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")},
        QDir::Files, QDir::Name);
    if (vidFiles.isEmpty())
    {
        if (outError) *outError = tr("Creative %1 is not a video and cannot be regenerated here.").arg(exactCode);
        return false;
    }

    const QDir tempDir = m_projects->generationTempDir(projRow, exactCode);

    // Load creative_dna.json, product.json, hook-description.txt, and hooks.json before deleting!
    QJsonObject dna;
    {
        QFile df{genDir.filePath(QStringLiteral("creative_dna.json"))};
        if (df.open(QIODevice::ReadOnly))
        {
            dna = QJsonDocument::fromJson(df.readAll()).object();
        }
    }
    QJsonObject productJson;
    {
        QFile pf{genDir.filePath(QStringLiteral("product.json"))};
        if (pf.open(QIODevice::ReadOnly))
        {
            productJson = QJsonDocument::fromJson(pf.readAll()).object();
        }
    }
    QString savedHook;
    QString savedDesc;
    readHookDescriptionFile(genDir, &savedHook, &savedDesc);
    if (savedHook.isEmpty())
    {
        savedHook = dna.value(QStringLiteral("hook")).toString().trimmed();
    }
    // Strip the old shortCode tag (qsXXXX or legacy #qsXXXX) so _saveChosenHookDescription writes only the new tag.
    {
        const QString oldTag = codeTagFromShortCode(exactCode);
        if (!oldTag.isEmpty())
        {
            const QRegularExpression oldTagRe(
                QStringLiteral("(?:^|\\s)#?%1(?=\\s|$)").arg(QRegularExpression::escape(oldTag)),
                QRegularExpression::CaseInsensitiveOption);
            savedDesc.replace(oldTagRe, QStringLiteral(" "));
            savedDesc = savedDesc.simplified();
        }
    }
    QList<QPair<QString, QString>> savedHooks = loadHooksFile(genDir);
    if (savedHooks.isEmpty())
    {
        savedHooks = loadHooksFile(tempDir);
    }

    // Prepare persistent crash-safe staging folder for this regeneration job
    const QString jobId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QDir jobStageDir(QDir(_pendingVideoRegensRootDirPath()).filePath(jobId));
    const QDir jobInputsDir(jobStageDir.filePath(QStringLiteral("inputs")));
    if (!QDir{}.mkpath(jobInputsDir.absolutePath()))
    {
        if (outError) *outError = tr("Could not create regeneration staging folder.");
        return false;
    }

    int copiedImageCounter = 0;
    const auto stageInputImages = [&](const QStringList &srcPaths) -> QStringList {
        QStringList staged;
        for (const QString &src : srcPaths)
        {
            if (src.isEmpty() || !QFileInfo::exists(src))
            {
                continue;
            }
            ++copiedImageCounter;
            const QString ext = QFileInfo{src}.suffix().isEmpty()
                ? QStringLiteral("png")
                : QFileInfo{src}.suffix().toLower();
            const QString dest = jobInputsDir.absoluteFilePath(
                QStringLiteral("input_%1.%2").arg(copiedImageCounter, 2, 10, QLatin1Char('0')).arg(ext));
            QFile::remove(dest);
            if (QFile::copy(src, dest))
            {
                staged.append(dest);
            }
        }
        return staged;
    };

    const auto inferFormatLabel = [](const QString &prompt, const QVariantMap &settings) -> QString {
        const QString fromSettings = settings.value(QStringLiteral("videoFormatLabel")).toString().trimmed();
        if (!fromSettings.isEmpty())
        {
            return fromSettings;
        }
        if (prompt.contains(QLatin1String("16:9")))
        {
            return QStringLiteral("horizontal (16:9)");
        }
        if (prompt.contains(QLatin1String("1:1")))
        {
            return QStringLiteral("square (1:1)");
        }
        return QStringLiteral("vertical (9:16)");
    };

    const auto readTextFile = [](const QString &path) -> QString {
        QFile f{path};
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString{};
    };

    const auto collectFallbackImages = [&]() -> QStringList {
        QStringList imgs;
        if (tempDir.exists(QStringLiteral("generation_source.png")))
        {
            imgs << tempDir.absoluteFilePath(QStringLiteral("generation_source.png"));
        }
        else
        {
            const QStringList sources = tempDir.entryList({QStringLiteral("source.*")}, QDir::Files, QDir::Name);
            if (!sources.isEmpty())
            {
                imgs << tempDir.absoluteFilePath(sources.first());
            }
        }
        const QStringList secondary = tempDir.entryList({QStringLiteral("source2.*")}, QDir::Files, QDir::Name);
        if (!secondary.isEmpty())
        {
            imgs << tempDir.absoluteFilePath(secondary.first());
        }
        if (imgs.isEmpty())
        {
            const QString projImg = m_projects->absoluteImagePath(projRow);
            if (!projImg.isEmpty() && QFileInfo::exists(projImg))
            {
                imgs << projImg;
            }
        }
        return imgs;
    };

    PendingVideoRegenJob job;
    job.jobId = jobId;
    job.projectId = rec->projectId;
    job.originalShortCode = exactCode;
    job.propertyValueIds = rec->propertyValueIds;
    job.promptCliName = promptCliOverride.trimmed();
    job.imageCliName = imageCliOverride.trimmed();
    job.requestedVideoGeneratorId = videoGeneratorIdOverride.trimmed();
    job.hook = savedHook;
    job.description = savedDesc;
    job.hooksList = savedHooks;
    job.dna = dna;
    job.productJson = productJson;
    job.stagingDirPath = jobStageDir.absolutePath();
    job.queuedAtUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);

    const QString prodSummary = !dna.value(QStringLiteral("productTitle")).toString().trimmed().isEmpty()
        ? dna.value(QStringLiteral("productTitle")).toString().trimmed()
        : m_projects->data(m_projects->index(projRow, TableProjects::IND_NAME)).toString();
    job.contextSummary = savedHook.isEmpty()
        ? prodSummary
        : QStringLiteral("%1 — %2").arg(prodSummary, savedHook);

    // Detect generation structure: walking_beats -> two_step -> single -> legacy fallback
    QStringList walkBeatDirs;
    for (int bi = 1; bi <= 10; ++bi)
    {
        const QDir bDir(tempDir.filePath(QStringLiteral("walk_beat_%1").arg(bi)));
        if (bDir.exists(QStringLiteral("generation_config.json")))
        {
            walkBeatDirs << bDir.absolutePath();
        }
        else
        {
            break;
        }
    }

    if (walkBeatDirs.size() >= 2)
    {
        job.mode = QStringLiteral("walking_beats");
        for (int bi = 0; bi < walkBeatDirs.size(); ++bi)
        {
            VideoGenerationRecipe r;
            QString rErr;
            if (VideoGenerationRecipe::load(QDir(walkBeatDirs[bi]), &r, &rErr))
            {
                PendingVideoRegenStep st;
                st.generatorId = r.generatorId;
                st.prompt = r.prompt;
                st.imagePaths = stageInputImages(r.imagePaths);
                st.settings = r.settings;
                st.imageInputMode = r.settings.value(QStringLiteral("imageInputMode"), QStringLiteral("composed_start_frame")).toString();
                st.durationSec = r.settings.value(QStringLiteral("durationSec"), 4).toInt();
                st.trimSec = (bi + 1 < walkBeatDirs.size()) ? 2.0 : 2.8;
                job.steps.append(st);
            }
        }
    }
    else if (QDir(tempDir.filePath(QStringLiteral("two_step_1"))).exists(QStringLiteral("generation_config.json"))
             || (dna.value(QStringLiteral("multiStepCount")).toInt(0) == 2
                 && !dna.value(QStringLiteral("step2Prompt")).toString().trimmed().isEmpty()))
    {
        job.mode = QStringLiteral("two_step");
        const QDir s1Dir(tempDir.filePath(QStringLiteral("two_step_1")));
        const QDir s2Dir(tempDir.filePath(QStringLiteral("two_step_2")));
        VideoGenerationRecipe r1;
        QString rErr;
        PendingVideoRegenStep st1;
        if (s1Dir.exists(QStringLiteral("generation_config.json"))
            && VideoGenerationRecipe::load(s1Dir, &r1, &rErr))
        {
            st1.generatorId = r1.generatorId;
            st1.prompt = r1.prompt;
            st1.imagePaths = stageInputImages(r1.imagePaths);
            st1.settings = r1.settings;
            st1.imageInputMode = r1.settings.value(QStringLiteral("imageInputMode"), QStringLiteral("composed_start_frame")).toString();
        }
        else
        {
            st1.generatorId = dna.value(QStringLiteral("step1VideoGeneratorId")).toString(
                dna.value(QStringLiteral("videoGeneratorId")).toString());
            st1.prompt = PromptLessons::stripPromptSection(readTextFile(tempDir.filePath(QStringLiteral("generation_prompt.txt"))));
            if (st1.prompt.isEmpty())
            {
                st1.prompt = dna.value(QStringLiteral("prompt")).toString().trimmed();
            }
            st1.imagePaths = stageInputImages(collectFallbackImages());
            st1.imageInputMode = tempDir.exists(QStringLiteral("generation_source.png"))
                ? QStringLiteral("composed_start_frame")
                : QStringLiteral("subject_reference");
        }
        PendingVideoRegenStep st2;
        VideoGenerationRecipe r2;
        if (s2Dir.exists(QStringLiteral("generation_config.json"))
            && VideoGenerationRecipe::load(s2Dir, &r2, &rErr))
        {
            st2.generatorId = r2.generatorId;
            st2.prompt = r2.prompt;
            st2.settings = r2.settings;
        }
        else
        {
            st2.generatorId = dna.value(QStringLiteral("videoGeneratorId")).toString(st1.generatorId);
            st2.prompt = dna.value(QStringLiteral("step2Prompt")).toString().trimmed();
        }
        if (!st1.prompt.isEmpty())
        {
            job.steps.append(st1);
        }
        if (!st2.prompt.isEmpty())
        {
            job.steps.append(st2);
        }
        if (job.steps.size() < 2)
        {
            job.mode = QStringLiteral("single");
        }
    }
    else if (tempDir.exists(QStringLiteral("generation_config.json")))
    {
        VideoGenerationRecipe r;
        QString rErr;
        if (VideoGenerationRecipe::load(tempDir, &r, &rErr))
        {
            PendingVideoRegenStep st;
            st.generatorId = r.generatorId;
            st.prompt = r.prompt;
            st.imagePaths = stageInputImages(r.imagePaths);
            st.settings = r.settings;
            st.imageInputMode = r.settings.value(QStringLiteral("imageInputMode"), QStringLiteral("auto")).toString();
            if (st.imageInputMode == QLatin1String("auto") && tempDir.exists(QStringLiteral("generation_source.png")))
            {
                st.imageInputMode = QStringLiteral("composed_start_frame");
            }
            st.durationSec = r.settings.value(QStringLiteral("durationSec"),
                                              dna.value(QStringLiteral("targetDurationSec")).toInt(0)).toInt();
            job.steps.append(st);
        }
    }

    if (job.steps.isEmpty())
    {
        // Legacy fallback: generation_prompt.txt or creative_dna.json["prompt"] + source images
        QString fallbackPrompt = PromptLessons::stripPromptSection(
            readTextFile(tempDir.filePath(QStringLiteral("generation_prompt.txt"))));
        if (fallbackPrompt.isEmpty())
        {
            fallbackPrompt = PromptLessons::stripPromptSection(
                dna.value(QStringLiteral("prompt")).toString().trimmed());
        }
        if (fallbackPrompt.isEmpty())
        {
            QDir{jobStageDir.absolutePath()}.removeRecursively();
            if (outError)
            {
                *outError = tr("Cannot regenerate %1: saved prompt and generation recipe were not found.").arg(exactCode);
            }
            return false;
        }
        PendingVideoRegenStep st;
        st.generatorId = dna.value(QStringLiteral("videoGeneratorId")).toString().trimmed();
        st.prompt = fallbackPrompt;
        st.imagePaths = stageInputImages(collectFallbackImages());
        st.imageInputMode = tempDir.exists(QStringLiteral("generation_source.png"))
            ? QStringLiteral("composed_start_frame")
            : QStringLiteral("subject_reference");
        st.durationSec = dna.value(QStringLiteral("targetDurationSec")).toInt(0);
        job.steps.append(st);
    }

    job.videoFormatLabel = inferFormatLabel(job.steps.first().prompt, job.steps.first().settings);

    // Ensure at least one video backend is registered before deleting the failed video
    const auto &allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
    if (allGens.isEmpty())
    {
        QDir{jobStageDir.absolutePath()}.removeRecursively();
        if (outError) *outError = tr("No video generator backend is registered.");
        return false;
    }

    // Persist the regeneration job FIRST (crash-safe) before deleting the defective video
    m_pendingVideoRegens.append(job);
    m_videoRegenPausedReason.clear();
    _savePendingVideoRegenerations();

    // Delete the defective video immediately so it can never be selected or published
    QString delErr;
    if (!deleteUnpublishedCreative(exactCode, &delErr))
    {
        m_pendingVideoRegens.removeLast();
        _savePendingVideoRegenerations();
        QDir{jobStageDir.absolutePath()}.removeRecursively();
        if (outError) *outError = delErr.isEmpty() ? tr("Could not delete defective video %1.").arg(exactCode) : delErr;
        return false;
    }

    emit videoRegenerationQueueChanged(int(m_pendingVideoRegens.size()), m_activeVideoRegenShortCode);
    emit videoRegenerationProgress(
        exactCode,
        m_autoBatchRunning
            ? tr("Deleted defective %1 — queued for regeneration right after the current generation step.").arg(exactCode)
            : (m_videoRegenRunning
                   ? tr("Deleted defective %1 — queued for asynchronous regeneration (%2 in queue).").arg(exactCode).arg(m_pendingVideoRegens.size())
                   : tr("Deleted defective %1 — starting asynchronous video regeneration…").arg(exactCode)));

    _ensureVideoRegenerationRunner();
    return true;
}

bool PaneGeneration::resumePendingVideoRegenerations(const QString &promptCliOverride,
                                                     const QString &imageCliOverride)
{
    if (m_pendingVideoRegens.isEmpty() || m_autoBatchRunning || m_videoRegenRunning)
    {
        return false;
    }
    if (!promptCliOverride.trimmed().isEmpty())
    {
        setSelectedPromptCli(promptCliOverride.trimmed());
        for (auto &job : m_pendingVideoRegens)
        {
            job.promptCliName = promptCliOverride.trimmed();
        }
    }
    if (!imageCliOverride.trimmed().isEmpty())
    {
        QSettings().setValue(QStringLiteral("generation/imageCli"), imageCliOverride.trimmed());
        for (auto &job : m_pendingVideoRegens)
        {
            job.imageCliName = imageCliOverride.trimmed();
        }
    }
    m_videoRegenPausedReason.clear();
    _savePendingVideoRegenerations();
    _ensureVideoRegenerationRunner();
    return true;
}

void PaneGeneration::cancelVideoRegenerations(bool clearPendingQueue)
{
    m_videoRegenCancelled = true;
    if (m_activeRegenWorkflow)
    {
        m_activeRegenWorkflow->cancel();
    }
    if (clearPendingQueue)
    {
        for (const auto &job : m_pendingVideoRegens)
        {
            if (!job.stagingDirPath.isEmpty())
            {
                QDir{job.stagingDirPath}.removeRecursively();
            }
        }
        m_pendingVideoRegens.clear();
        m_videoRegenPausedReason.clear();
        _savePendingVideoRegenerations();
    }
    if (!m_autoBatchRunning)
    {
        _stopVideoGeneratorsIfConfigured();
    }
    emit videoRegenerationQueueChanged(int(m_pendingVideoRegens.size()),
                                       m_videoRegenRunning ? m_activeVideoRegenShortCode : QString{});
}

void PaneGeneration::_ensureVideoRegenerationRunner()
{
    if (m_pendingVideoRegens.isEmpty() || m_autoBatchRunning || m_videoRegenRunning)
    {
        return;
    }
    m_videoRegenTask = std::make_unique<QCoro::Task<void>>(_runVideoRegenerationQueue());
}

QCoro::Task<void> PaneGeneration::_runVideoRegenerationQueue()
{
    if (m_videoRegenRunning || m_autoBatchRunning || m_pendingVideoRegens.isEmpty())
    {
        co_return;
    }
    m_videoRegenRunning = true;
    m_videoRegenCancelled = false;
    const QPointer<PaneGeneration> self(this);

    QString quotaReason;
    bool hitQuota = false;
    hitQuota = co_await _drainPendingVideoRegenerations(nullptr, &quotaReason);
    if (!self)
    {
        co_return;
    }

    m_videoRegenRunning = false;
    m_activeVideoRegenShortCode.clear();
    if (!m_autoBatchRunning)
    {
        _stopVideoGeneratorsIfConfigured();
    }
    Q_UNUSED(hitQuota);
    emit videoRegenerationQueueChanged(int(m_pendingVideoRegens.size()), QString{});
}

QCoro::Task<PaneGeneration::VideoRegenStepResult> PaneGeneration::_runVideoRegenStepWorkflow(
    VideoRegenStepArgs args)
{
    VideoRegenStepResult out;
    const QPointer<PaneGeneration> self(this);

    VideoGeneratorRouter::releaseOtherWorkersIfNeeded(args.genId, m_generationSettings);

    VideoGenerationWorkflow::Request req;
    req.generatorId = args.genId;
    req.repeatUnchanged = (args.decisionCli == nullptr);
    req.prompt = ensureImperativeVideoPrefix(args.step.prompt);
    if (!args.overrideImagePath.isEmpty())
    {
        req.imagePath = args.overrideImagePath;
    }
    else if (!args.multiContinuation && !args.step.imagePaths.isEmpty())
    {
        req.imagePath = args.step.imagePaths.first();
        for (int ii = 1; ii < args.step.imagePaths.size(); ++ii)
        {
            req.extraImagePaths << args.step.imagePaths[ii];
        }
    }
    if (!args.step.imageInputMode.isEmpty())
    {
        req.imageInputMode = AbstractVideoGenerator::imageInputModeFromString(args.step.imageInputMode);
    }
    else if (!req.imagePath.isEmpty())
    {
        req.imageInputMode = AbstractVideoGenerator::ImageInputMode::ComposedStartFrame;
    }
    req.durationSec = args.step.durationSec;
    req.outputDir = args.stepOutputDir;
    req.contextSummary = args.contextSummary;
    req.videoFormatLabel = args.videoFormatLabel;

    QVariantMap mergedSettings = m_generationSettings
        ? m_generationSettings->settingsFor(args.genId)
        : QVariantMap{};
    if (args.genId == args.step.generatorId)
    {
        for (auto it = args.step.settings.cbegin(); it != args.step.settings.cend(); ++it)
        {
            if (it.key() == QLatin1String("chatMode")
                || it.key() == QLatin1String("messageAction")
                || it.key() == QLatin1String("conversationUrl")
                || it.key() == QLatin1String("keepConversation")
                || it.key() == QLatin1String("preservePrompt")
                || it.key() == QLatin1String("_workerObserver"))
            {
                continue;
            }
            mergedSettings.insert(it.key(), it.value());
        }
    }
    if (args.keepConversation)
    {
        mergedSettings.insert(QStringLiteral("keepConversation"), true);
    }
    req.settings = mergedSettings;
    req.chatMode = args.chatMode;
    req.messageAction = QStringLiteral("new");
    req.conversationUrl = args.conversationUrl;
    req.multiVideoContinuation = args.multiContinuation;
    req.previousStepVideoPath = args.prevStepVideoPath;
    req.decisionCli = args.decisionCli;
    req.imageCli = nullptr; // Keep the approved starting frame; re-animate and Vision-QA check
    {
        const QString fbName = _policyFallbackCliName();
        _configurePolicyFallback(req, fbName, _policyFallbackAfter(), _policyFallbackImageCli(fbName));
    }
    req.knownPitfalls = m_promptLessons ? m_promptLessons->asPromptSection() : QString{};
    req.recordLesson = [this](const QString &lesson) {
        if (m_promptLessons)
        {
            m_promptLessons->addLesson(lesson);
        }
    };

    auto wf = std::make_unique<VideoGenerationWorkflow>();
    m_activeRegenWorkflow = wf.get();
    const QString origCode = args.originalShortCode;
    const QString sLabel = args.stepLabel;
    connect(wf.get(), &VideoGenerationWorkflow::progress, this,
            [this, origCode, sLabel](const QString &msg) {
        const QString full = sLabel.isEmpty()
            ? msg
            : QStringLiteral("%1: %2").arg(sLabel, msg);
        emit videoRegenerationProgress(origCode, full);
    });

    QString videoPath;
    QString err;
    bool done = false;
    connect(wf.get(), &VideoGenerationWorkflow::finished, this,
            [&videoPath, &err, &done](const QString &vp, const QString &e) {
        videoPath = vp;
        err = e;
        done = true;
    });

    wf->start(req);
    while (!done)
    {
        if (!self)
        {
            wf->cancel();
            co_return out;
        }
        if (m_videoRegenCancelled || (m_autoBatchRunning && m_batchCancelled))
        {
            wf->cancel();
        }
        co_await QCoro::sleepFor(std::chrono::milliseconds(50));
    }
    if (!self)
    {
        co_return out;
    }
    if (m_activeRegenWorkflow == wf.get())
    {
        m_activeRegenWorkflow = nullptr;
    }
    out.videoPath = videoPath;
    out.conversationUrl = wf->lastConversationUrl();
    out.nativeMergedVideoPath = wf->nativeMergedVideoPath();
    out.error = err;
    out.quotaExceeded = wf->quotaExceeded();
    co_return out;
}

QCoro::Task<bool> PaneGeneration::_drainPendingVideoRegenerations(VideoGeneratorRouter *sharedRouter,
                                                                  QString *outQuotaReason)
{
    const QPointer<PaneGeneration> self(this);
    auto isVideoQuotaFailure = [](const VideoGenerationWorkflow *wf, const QString &err) {
        return (wf && wf->quotaExceeded())
            || err.contains(QStringLiteral("quota"), Qt::CaseInsensitive)
            || err.contains(QStringLiteral("daily limit"), Qt::CaseInsensitive)
            || err.contains(QStringLiteral("full capacity"), Qt::CaseInsensitive)
            || err.contains(QStringLiteral("limit reached"), Qt::CaseInsensitive)
            || err.contains(QStringLiteral("out of credits"), Qt::CaseInsensitive)
            || err.contains(QStringLiteral("insufficient credits"), Qt::CaseInsensitive)
            || err.contains(QStringLiteral("usage limit"), Qt::CaseInsensitive);
    };
    auto generatorDisplayName = [](const QString &genId) {
        if (auto *gen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(genId))
        {
            return gen->getName();
        }
        return genId;
    };
    auto extractLastFramePng = [](const QString &videoPath, const QString &outPngPath) -> bool {
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (ffmpeg.isEmpty() || videoPath.isEmpty() || !QFileInfo::exists(videoPath))
        {
            return false;
        }
        QFile::remove(outPngPath);
        QProcess proc;
        proc.start(ffmpeg, {
            QStringLiteral("-y"),
            QStringLiteral("-sseof"), QStringLiteral("-0.15"),
            QStringLiteral("-i"), videoPath,
            QStringLiteral("-frames:v"), QStringLiteral("1"),
            outPngPath
        });
        return proc.waitForFinished(15000)
            && proc.exitCode() == 0
            && QFileInfo::exists(outPngPath)
            && QFileInfo{outPngPath}.size() > 0;
    };
    auto resolveCliByName = [this](const QString &name) -> AbstractCli * {
        if (!name.isEmpty())
        {
            for (AbstractCli *cli : m_availableClis)
            {
                if (cli && cli->getName() == name)
                {
                    return cli;
                }
            }
        }
        return _promptCli();
    };
    auto isCancelledNow = [this]() -> bool {
        return m_videoRegenCancelled || (m_autoBatchRunning && m_batchCancelled);
    };

    while (!m_pendingVideoRegens.isEmpty() && !isCancelledNow())
    {
        const PendingVideoRegenJob job = m_pendingVideoRegens.first();
        m_activeVideoRegenShortCode = job.originalShortCode;
        emit videoRegenerationQueueChanged(int(m_pendingVideoRegens.size()), m_activeVideoRegenShortCode);

        const int projRow = m_projects ? m_projects->rowOfId(job.projectId) : -1;
        if (projRow < 0 || job.steps.isEmpty())
        {
            const QString errMsg = tr("Could not regenerate %1: project or saved recipe missing.").arg(job.originalShortCode);
            m_pendingVideoRegens.removeFirst();
            if (!job.stagingDirPath.isEmpty())
            {
                QDir{job.stagingDirPath}.removeRecursively();
            }
            _savePendingVideoRegenerations();
            emit videoRegenerationFailed(job.originalShortCode, errMsg, false);
            continue;
        }

        // Build router for this job (reusing sharedRouter when running inside Auto-Batch)
        VideoGeneratorRouter localRouter;
        VideoGeneratorRouter *router = sharedRouter;
        if (!router)
        {
            const QString reqId = job.requestedVideoGeneratorId;
            if (!reqId.isEmpty() && reqId != QLatin1String("auto")
                && AbstractVideoGenerator::ALL_VIDEO_GENERATORS().contains(reqId))
            {
                localRouter = VideoGeneratorRouter::pinned(reqId);
            }
            else
            {
                localRouter = VideoGeneratorRouter::fromSettings(m_generationSettings);
                if (!localRouter.hasAvailable()
                    && !job.steps.first().generatorId.isEmpty()
                    && AbstractVideoGenerator::ALL_VIDEO_GENERATORS().contains(job.steps.first().generatorId))
                {
                    localRouter = VideoGeneratorRouter::pinned(job.steps.first().generatorId);
                }
            }
            router = &localRouter;
        }

        if (!router->hasAvailable())
        {
            const QString errMsg = tr("No available video generator backend to regenerate %1.").arg(job.originalShortCode);
            m_videoRegenPausedReason = errMsg;
            _savePendingVideoRegenerations();
            if (outQuotaReason) *outQuotaReason = errMsg;
            emit videoRegenerationFailed(job.originalShortCode, errMsg, true);
            co_return true;
        }

        AbstractCli *decisionCli = resolveCliByName(job.promptCliName);

        const QDir workDir(QDir(job.stagingDirPath).filePath(QStringLiteral("work")));
        QDir{workDir.absolutePath()}.removeRecursively();
        QDir{}.mkpath(workDir.absolutePath());

        QStringList producedOutputs;
        QString usedGenId;
        QString step1UsedGenId;
        QString lastError;
        bool hitQuota = false;

        if (job.mode == QLatin1String("two_step") && job.steps.size() >= 2)
        {
            const QDir s1Dir(workDir.absoluteFilePath(QStringLiteral("two_step_1")));
            const QDir s2Dir(workDir.absoluteFilePath(QStringLiteral("two_step_2")));
            QDir{}.mkpath(s1Dir.absolutePath());
            QDir{}.mkpath(s2Dir.absolutePath());

            QString step1VideoPath;
            QString step1ConvUrl;
            QString s1GenId = router->pickNext();
            while (!s1GenId.isEmpty() && !isCancelledNow())
            {
                emit videoRegenerationProgress(
                    job.originalShortCode,
                    tr("Regenerating Step 1/2 with %1…").arg(generatorDisplayName(s1GenId)));
                VideoRegenStepArgs stepArgs;
                stepArgs.step = job.steps[0];
                stepArgs.originalShortCode = job.originalShortCode;
                stepArgs.contextSummary = job.contextSummary;
                stepArgs.videoFormatLabel = job.videoFormatLabel;
                stepArgs.genId = s1GenId;
                stepArgs.stepOutputDir = s1Dir.absolutePath();
                stepArgs.stepLabel = tr("Step 1/2");
                stepArgs.chatMode = QStringLiteral("fresh");
                stepArgs.keepConversation = true;
                stepArgs.decisionCli = decisionCli;
                VideoRegenStepResult stepRes;
                stepRes = co_await _runVideoRegenStepWorkflow(stepArgs);
                if (!self) co_return false;
                if (!stepRes.videoPath.isEmpty() && QFileInfo::exists(stepRes.videoPath) && !isCancelledNow())
                {
                    step1VideoPath = stepRes.videoPath;
                    step1ConvUrl = stepRes.conversationUrl;
                    step1UsedGenId = s1GenId;
                    break;
                }
                const QVariantMap baseSet = m_generationSettings ? m_generationSettings->settingsFor(s1GenId) : QVariantMap{};
                if (!stepRes.conversationUrl.isEmpty() && baseSet.value(QStringLiteral("deleteChatOnFinish"), true).toBool())
                {
                    if (auto *vGen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(s1GenId))
                    {
                        const QString convToDel = stepRes.conversationUrl;
                        co_await vGen->deleteConversation(convToDel, baseSet);
                        if (!self) co_return false;
                    }
                }
                if ((stepRes.quotaExceeded || isVideoQuotaFailure(nullptr, stepRes.error)) && !isCancelledNow())
                {
                    const QString nextId = router->failOverFrom(s1GenId);
                    if (!nextId.isEmpty())
                    {
                        emit videoRegenerationProgress(
                            job.originalShortCode,
                            tr("⚠ %1 quota reached — switching to %2…").arg(generatorDisplayName(s1GenId), generatorDisplayName(nextId)));
                        s1GenId = nextId;
                        continue;
                    }
                    hitQuota = true;
                    lastError = stepRes.error.isEmpty() ? tr("%1 video limit reached.").arg(generatorDisplayName(s1GenId)) : stepRes.error;
                    break;
                }
                lastError = stepRes.error.isEmpty() ? tr("Step 1 produced no video.") : stepRes.error;
                break;
            }

            if (!hitQuota && !isCancelledNow() && !step1VideoPath.isEmpty())
            {
                QString s2GenId = (!step1UsedGenId.isEmpty() && !router->isExhausted(step1UsedGenId))
                    ? step1UsedGenId
                    : router->pickNext();
                QString step2VideoPath;
                QString nativeMerged;
                while (!s2GenId.isEmpty() && !isCancelledNow())
                {
                    const bool sameBackend = (!step1UsedGenId.isEmpty() && s2GenId == step1UsedGenId && !step1ConvUrl.isEmpty());
                    QString bridgedImg;
                    if (!sameBackend)
                    {
                        const QString bridged = s2Dir.absoluteFilePath(QStringLiteral("step1_last_frame.png"));
                        bridgedImg = extractLastFramePng(step1VideoPath, bridged)
                            ? bridged
                            : (job.steps[0].imagePaths.isEmpty() ? QString{} : job.steps[0].imagePaths.first());
                    }
                    emit videoRegenerationProgress(
                        job.originalShortCode,
                        tr("Regenerating Step 2/2 with %1…").arg(generatorDisplayName(s2GenId)));
                    VideoRegenStepArgs stepArgs;
                    stepArgs.step = job.steps[1];
                    stepArgs.originalShortCode = job.originalShortCode;
                    stepArgs.contextSummary = job.contextSummary;
                    stepArgs.videoFormatLabel = job.videoFormatLabel;
                    stepArgs.genId = s2GenId;
                    stepArgs.stepOutputDir = s2Dir.absolutePath();
                    stepArgs.stepLabel = tr("Step 2/2");
                    stepArgs.overrideImagePath = bridgedImg;
                    stepArgs.chatMode = sameBackend ? QStringLiteral("conversation") : QStringLiteral("fresh");
                    stepArgs.conversationUrl = sameBackend ? step1ConvUrl : QString{};
                    stepArgs.multiContinuation = sameBackend;
                    stepArgs.prevStepVideoPath = sameBackend ? step1VideoPath : QString{};
                    stepArgs.keepConversation = false;
                    stepArgs.decisionCli = decisionCli;
                    VideoRegenStepResult stepRes;
                    stepRes = co_await _runVideoRegenStepWorkflow(stepArgs);
                    if (!self) co_return false;
                    if (!stepRes.videoPath.isEmpty() && QFileInfo::exists(stepRes.videoPath) && !isCancelledNow())
                    {
                        step2VideoPath = stepRes.videoPath;
                        nativeMerged = stepRes.nativeMergedVideoPath;
                        usedGenId = s2GenId;
                        break;
                    }
                    if ((stepRes.quotaExceeded || isVideoQuotaFailure(nullptr, stepRes.error)) && !isCancelledNow())
                    {
                        const QString nextId = router->failOverFrom(s2GenId);
                        if (!nextId.isEmpty())
                        {
                            s2GenId = nextId;
                            continue;
                        }
                        hitQuota = true;
                        lastError = stepRes.error.isEmpty() ? tr("%1 video limit reached.").arg(generatorDisplayName(s2GenId)) : stepRes.error;
                        break;
                    }
                    lastError = stepRes.error.isEmpty() ? tr("Step 2 produced no video.") : stepRes.error;
                    break;
                }

                if (!step2VideoPath.isEmpty() && !isCancelledNow())
                {
                    const QString finalVideoPath = workDir.absoluteFilePath(QStringLiteral("final_video.mp4"));
                    QFile::remove(finalVideoPath);
                    if (!nativeMerged.isEmpty() && QFileInfo::exists(nativeMerged) && QFile::copy(nativeMerged, finalVideoPath))
                    {
                        producedOutputs << finalVideoPath;
                    }
                    else
                    {
                        const QStringList clipsToMerge{step1VideoPath, step2VideoPath};
                        const std::function<bool()> alwaysCurrent{};
                        VideoClipProcessing::Result mergeRes;
                        mergeRes = co_await VideoClipProcessing::merge(
                            clipsToMerge, finalVideoPath, alwaysCurrent);
                        if (!self) co_return false;
                        if (mergeRes.error.isEmpty() && QFileInfo::exists(mergeRes.path))
                        {
                            producedOutputs << mergeRes.path;
                        }
                        else
                        {
                            lastError = tr("Could not merge regenerated 2-step clips: %1").arg(mergeRes.error);
                        }
                    }
                }
            }
        }
        else if (job.mode == QLatin1String("walking_beats") && job.steps.size() >= 2)
        {
            QStringList trimmedClips;
            for (int bi = 0; bi < job.steps.size() && !isCancelledNow() && !hitQuota; ++bi)
            {
                const QDir beatDir(workDir.absoluteFilePath(QStringLiteral("walk_beat_%1").arg(bi + 1)));
                QDir{}.mkpath(beatDir.absolutePath());
                QString beatGenId = router->pickNext();
                QString beatVideoPath;
                while (!beatGenId.isEmpty() && !isCancelledNow())
                {
                    emit videoRegenerationProgress(
                        job.originalShortCode,
                        tr("Regenerating Walk Beat %1/%2 with %3…")
                            .arg(bi + 1).arg(job.steps.size()).arg(generatorDisplayName(beatGenId)));
                    VideoRegenStepArgs stepArgs;
                    stepArgs.step = job.steps[bi];
                    stepArgs.originalShortCode = job.originalShortCode;
                    stepArgs.contextSummary = job.contextSummary;
                    stepArgs.videoFormatLabel = job.videoFormatLabel;
                    stepArgs.genId = beatGenId;
                    stepArgs.stepOutputDir = beatDir.absolutePath();
                    stepArgs.stepLabel = tr("Beat %1/%2").arg(bi + 1).arg(job.steps.size());
                    stepArgs.chatMode = QStringLiteral("fresh");
                    stepArgs.decisionCli = decisionCli;
                    VideoRegenStepResult stepRes;
                    stepRes = co_await _runVideoRegenStepWorkflow(stepArgs);
                    if (!self) co_return false;
                    if (!stepRes.videoPath.isEmpty() && QFileInfo::exists(stepRes.videoPath) && !isCancelledNow())
                    {
                        beatVideoPath = stepRes.videoPath;
                        usedGenId = beatGenId;
                        break;
                    }
                    if ((stepRes.quotaExceeded || isVideoQuotaFailure(nullptr, stepRes.error)) && !isCancelledNow())
                    {
                        const QString nextId = router->failOverFrom(beatGenId);
                        if (!nextId.isEmpty())
                        {
                            beatGenId = nextId;
                            continue;
                        }
                        hitQuota = true;
                        lastError = stepRes.error.isEmpty() ? tr("%1 video limit reached.").arg(generatorDisplayName(beatGenId)) : stepRes.error;
                        break;
                    }
                    lastError = stepRes.error.isEmpty() ? tr("Beat %1 produced no video.").arg(bi + 1) : stepRes.error;
                    break;
                }
                if (!beatVideoPath.isEmpty() && !isCancelledNow())
                {
                    const double trimSec = job.steps[bi].trimSec > 0.1
                        ? job.steps[bi].trimSec
                        : ((bi + 1 < job.steps.size()) ? 2.0 : 2.8);
                    VideoClipProcessing::Result trimRes;
                    trimRes = co_await VideoClipProcessing::trimHead(beatVideoPath, trimSec);
                    if (!self) co_return false;
                    trimmedClips << ((trimRes.error.isEmpty() && QFileInfo::exists(trimRes.path))
                                         ? trimRes.path
                                         : beatVideoPath);
                }
                else
                {
                    break;
                }
            }
            if (!hitQuota && !isCancelledNow())
            {
                if (trimmedClips.size() >= 2)
                {
                    const QString finalVideoPath = workDir.absoluteFilePath(QStringLiteral("final_video.mp4"));
                    QFile::remove(finalVideoPath);
                    const std::function<bool()> alwaysCurrent{};
                    VideoClipProcessing::Result mergeRes;
                    mergeRes = co_await VideoClipProcessing::merge(trimmedClips, finalVideoPath, alwaysCurrent);
                    if (!self) co_return false;
                    producedOutputs << ((mergeRes.error.isEmpty() && QFileInfo::exists(mergeRes.path))
                                            ? mergeRes.path
                                            : trimmedClips.last());
                }
                else if (trimmedClips.size() == 1)
                {
                    producedOutputs << trimmedClips.first();
                }
            }
        }
        else
        {
            QString curGenId = router->pickNext();
            while (!curGenId.isEmpty() && !isCancelledNow())
            {
                emit videoRegenerationProgress(
                    job.originalShortCode,
                    tr("Regenerating video with %1…").arg(generatorDisplayName(curGenId)));
                VideoRegenStepArgs stepArgs;
                stepArgs.step = job.steps.first();
                stepArgs.originalShortCode = job.originalShortCode;
                stepArgs.contextSummary = job.contextSummary;
                stepArgs.videoFormatLabel = job.videoFormatLabel;
                stepArgs.genId = curGenId;
                stepArgs.stepOutputDir = workDir.absolutePath();
                stepArgs.chatMode = QStringLiteral("fresh");
                stepArgs.decisionCli = decisionCli;
                VideoRegenStepResult stepRes;
                stepRes = co_await _runVideoRegenStepWorkflow(stepArgs);
                if (!self) co_return false;
                if (!stepRes.videoPath.isEmpty() && QFileInfo::exists(stepRes.videoPath) && !isCancelledNow())
                {
                    usedGenId = curGenId;
                    producedOutputs << stepRes.videoPath;
                    break;
                }
                if ((stepRes.quotaExceeded || isVideoQuotaFailure(nullptr, stepRes.error)) && !isCancelledNow())
                {
                    const QString nextId = router->failOverFrom(curGenId);
                    if (!nextId.isEmpty())
                    {
                        emit videoRegenerationProgress(
                            job.originalShortCode,
                            tr("⚠ %1 quota reached — switching to %2…")
                                .arg(generatorDisplayName(curGenId), generatorDisplayName(nextId)));
                        curGenId = nextId;
                        continue;
                    }
                    hitQuota = true;
                    lastError = stepRes.error.isEmpty() ? tr("%1 video limit reached.").arg(generatorDisplayName(curGenId)) : stepRes.error;
                    break;
                }
                lastError = stepRes.error.isEmpty() ? tr("Video regeneration produced no output.") : stepRes.error;
                break;
            }
        }

        if (isCancelledNow())
        {
            break;
        }
        if (hitQuota)
        {
            m_videoRegenPausedReason = lastError;
            _savePendingVideoRegenerations();
            if (outQuotaReason) *outQuotaReason = lastError;
            emit videoRegenerationFailed(job.originalShortCode, lastError, true);
            co_return true;
        }
        if (producedOutputs.isEmpty())
        {
            const QString errMsg = lastError.isEmpty()
                ? tr("Regeneration of %1 failed without output.").arg(job.originalShortCode)
                : lastError;
            m_pendingVideoRegens.removeFirst();
            if (!job.stagingDirPath.isEmpty())
            {
                QDir{job.stagingDirPath}.removeRecursively();
            }
            _savePendingVideoRegenerations();
            emit videoRegenerationFailed(job.originalShortCode, errMsg, false);
            emit videoRegenerationQueueChanged(int(m_pendingVideoRegens.size()), QString{});
            continue;
        }

        // Persist generation_prompt.txt and generation_config.json into workDir before _finalizeGeneration moves them to temp/
        if (!workDir.exists(QStringLiteral("generation_prompt.txt")))
        {
            QFile pf{workDir.absoluteFilePath(QStringLiteral("generation_prompt.txt"))};
            if (pf.open(QIODevice::WriteOnly))
            {
                pf.write(job.steps.first().prompt.toUtf8());
            }
        }
        if (job.mode == QLatin1String("single") && !workDir.exists(QStringLiteral("generation_config.json")))
        {
            QString recipeErr;
            const VideoGenerationRecipe fallbackRecipe{
                usedGenId.isEmpty() ? job.steps.first().generatorId : usedGenId,
                job.steps.first().prompt,
                job.steps.first().imagePaths,
                job.steps.first().settings};
            fallbackRecipe.save(workDir, &recipeErr);
        }

        QString newShortCode;
        const QDir genDir = _finalizeGeneration(
            projRow, job.projectId, producedOutputs, workDir, job.propertyValueIds, &newShortCode);
        const QDir tempDir = m_projects->generationTempDir(projRow, newShortCode);

        if (!job.hooksList.isEmpty())
        {
            saveHooksFile(tempDir, job.hooksList, newShortCode, job.steps.first().prompt);
            saveHooksFile(genDir, job.hooksList, newShortCode, job.steps.first().prompt);
        }
        if (!job.hook.isEmpty() || !job.description.isEmpty())
        {
            _saveChosenHookDescription(projRow, {{genDir, newShortCode}}, job.hook, job.description);
        }
        if (!job.productJson.isEmpty() && !genDir.exists(QStringLiteral("product.json")))
        {
            QSaveFile pf{genDir.filePath(QStringLiteral("product.json"))};
            if (pf.open(QIODevice::WriteOnly))
            {
                pf.write(QJsonDocument{job.productJson}.toJson(QJsonDocument::Indented));
                pf.commit();
            }
            ProductVideoIndex::syncWorkingDirectory(m_projects->workingDir().absolutePath());
        }

        // Grade replacement video motion and write updated creative_dna.json
        VideoClipProcessing::MotionGrade motionGrade;
        {
            const QFileInfoList savedMp4s = genDir.entryInfoList(
                {QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")},
                QDir::Files, QDir::Name);
            if (!savedMp4s.isEmpty())
            {
                const QString savedVidPath = savedMp4s.first().absoluteFilePath();
                const bool expectsMultiAngles = (job.mode == QLatin1String("two_step"));
                motionGrade = co_await VideoClipProcessing::gradeClipMotion(
                    savedVidPath, expectsMultiAngles);
                if (!self) co_return false;
            }
        }

        QJsonObject updatedDna = job.dna;
        updatedDna.insert(QStringLiteral("schemaVersion"), 1);
        updatedDna.insert(QStringLiteral("shortCode"), newShortCode);
        updatedDna.insert(QStringLiteral("createdAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        updatedDna.insert(QStringLiteral("format"), QStringLiteral("video"));
        updatedDna.insert(QStringLiteral("regeneratedFrom"), job.originalShortCode);
        updatedDna.insert(QStringLiteral("regenerationCount"),
                          job.dna.value(QStringLiteral("regenerationCount")).toInt(0) + 1);
        if (!usedGenId.isEmpty())
        {
            updatedDna.insert(QStringLiteral("videoGeneratorId"), usedGenId);
        }
        if (!step1UsedGenId.isEmpty() && step1UsedGenId != usedGenId)
        {
            updatedDna.insert(QStringLiteral("step1VideoGeneratorId"), step1UsedGenId);
        }
        if (motionGrade.error.isEmpty() && motionGrade.durationSec > 0.0)
        {
            updatedDna.insert(QStringLiteral("outcomeQualityScore"), motionGrade.qualityScore);
            updatedDna.insert(QStringLiteral("openingFreezeSec"), motionGrade.openingFreezeSec);
            updatedDna.insert(QStringLiteral("sceneCutCount"), motionGrade.sceneCutCount);
        }
        {
            QSaveFile dnaFile{genDir.filePath(QStringLiteral("creative_dna.json"))};
            if (dnaFile.open(QIODevice::WriteOnly))
            {
                dnaFile.write(QJsonDocument{updatedDna}.toJson(QJsonDocument::Indented));
                dnaFile.commit();
            }
        }

        // Remove completed regeneration job and its temporary staging dir
        m_pendingVideoRegens.removeFirst();
        if (!job.stagingDirPath.isEmpty())
        {
            QDir{job.stagingDirPath}.removeRecursively();
        }
        m_videoRegenPausedReason.clear();
        _savePendingVideoRegenerations();

        if (currentProjectRow() == projRow)
        {
            _refreshGenerationsView(projRow);
        }
        _logProgress(tr("↻ Regenerated %1 → %2.").arg(job.originalShortCode, newShortCode));
        emit creativeGenerated(newShortCode);
        emit videoRegenerationCompleted(job.originalShortCode, newShortCode);
        emit videoRegenerationQueueChanged(int(m_pendingVideoRegens.size()), QString{});
    }

    m_activeVideoRegenShortCode.clear();
    co_return false;
}

QCoro::Task<void> PaneGeneration::_runAutoBatch(QJsonObject batchSpec,
                                                int startProductIdx,
                                                int startSlotIdx,
                                                int priorCompleted)
{
    AbstractCli *promptCli = _promptCli();
    AbstractCli *imgCli = _imageCli();
    if (!promptCli || !imgCli)
    {
        co_return;
    }

    const QString accountId = batchSpec.value(QStringLiteral("accountId")).toString();
    const QString accountLabel = batchSpec.value(QStringLiteral("accountLabel")).toString();
    const QJsonObject profile = batchSpec.value(QStringLiteral("profile")).toObject();
    QJsonArray products = batchSpec.value(QStringLiteral("products")).toArray();
    const QString productSelectionSource = batchSpec.value(QStringLiteral("productSelectionSource"))
        .toString(QStringLiteral("hybrid")).trimmed();
    const bool newStrategiesOnly = batchSpec.value(QStringLiteral("newStrategiesOnly")).toBool(false);
    const int mcpProductCount = qBound(1, batchSpec.value(QStringLiteral("mcpProductCount")).toInt(3), 100);
    McpCatalogClient::Config mcpCfg;
    mcpCfg.workingDir = WorkingDirectoryManager::instance()->workingDir().absolutePath();
    if (newStrategiesOnly)
    {
        const int addedV3 = StrategyEvolution::registerAdvancedTrialCards(mcpCfg.workingDir);
        if (addedV3 > 0)
        {
            _logProgress(tr("🧪 New strategies only: automatically enabled %1 new v3 trial strategy card(s) in strategies.json.")
                .arg(addedV3));
        }
        else
        {
            _logProgress(tr("🧪 New strategies only mode active (100% active trials, least-tested first)."));
        }
    }
    QHash<QString, int> liveCardGenCounts = StrategyEvolution::countGeneratedByCard(mcpCfg.workingDir);
    mcpCfg.endpoint = batchSpec.value(QStringLiteral("mcpEndpoint")).toString().trimmed();
    if (mcpCfg.endpoint.isEmpty() && m_researchStore)
    {
        mcpCfg.endpoint = m_researchStore->workspaceMcpEndpoint();
    }
    mcpCfg.bearerToken = batchSpec.value(QStringLiteral("mcpToken")).toString().trimmed();
    if (mcpCfg.bearerToken.isEmpty() && m_researchStore)
    {
        mcpCfg.bearerToken = m_researchStore->workspaceMcpToken();
    }
    mcpCfg.majorProductType = batchSpec.value(QStringLiteral("workspaceMajorProductType")).toString().trimmed();
    if (mcpCfg.majorProductType.isEmpty() && m_researchStore)
    {
        mcpCfg.majorProductType = m_researchStore->workspaceMajorProductType();
    }
    if (mcpCfg.majorProductType.isEmpty())
    {
        mcpCfg.majorProductType = QStringLiteral("heels");
    }
    mcpCfg.brandName = batchSpec.value(QStringLiteral("workspaceBrand")).toString().trimmed();
    if (mcpCfg.brandName.isEmpty() && m_researchStore && !m_researchStore->workspaceBrand().isEmpty())
    {
        mcpCfg.brandName = m_researchStore->workspaceBrand();
    }
    const bool mcpEnabled = (productSelectionSource != QLatin1String("manual")) && !mcpCfg.endpoint.isEmpty();

    if ((productSelectionSource == QLatin1String("mcp_auto") || products.isEmpty()) && mcpEnabled)
    {
        const int desiredPassEntries = qMax(int(products.size()), mcpProductCount);
        const int maxThisRunEarly = batchSpec.value(QStringLiteral("maxCreativesThisRun")).toInt(0);
        const int remainingEntries = qMax(1, desiredPassEntries - qMax(0, startProductIdx));
        const int fetchWant = (maxThisRunEarly > 0)
            ? qMin(maxThisRunEarly, remainingEntries)
            : remainingEntries;

        McpCatalogClient::SlotSelectionRequest mreq;
        mreq.count = qBound(1, fetchWant, 20);
        mreq.sameProductTypeGroup = false;
        mreq.allowAllProductTypes = false;
        mreq.preferWornImage = false;
        mreq.excludeMcpIds = McpCatalogClient::collectPreviouslyUsedMcpIds(mcpCfg.workingDir).values();
        auto mres = co_await McpCatalogClient::fetchProductsForSlot(mcpCfg, mreq);
        if (mres.products.isEmpty() && !mreq.excludeMcpIds.isEmpty())
        {
            // Catalog already explored once — allow cycling back through bestsellers so window targets never stall!
            mreq.excludeMcpIds.clear();
            mres = co_await McpCatalogClient::fetchProductsForSlot(mcpCfg, mreq);
        }
        if (!mres.products.isEmpty())
        {
            QJsonArray filledProducts;
            const int baseOffset = qMax(0, startProductIdx);
            for (int i = 0; i < desiredPassEntries; ++i)
            {
                const int pickIdx = qMax(0, i - baseOffset) % mres.products.size();
                QJsonObject mp = mres.products.at(pickIdx);
                if (i < products.size() && products.at(i).toObject().contains(QStringLiteral("roundOrdinal")))
                {
                    mp.insert(QStringLiteral("roundOrdinal"),
                              products.at(i).toObject().value(QStringLiteral("roundOrdinal")).toInt(0));
                }
                else
                {
                    mp.insert(QStringLiteral("roundOrdinal"), qMax(0, i - baseOffset) / mres.products.size());
                }
                filledProducts.append(mp);
            }
            products = filledProducts;
            _logProgress(tr("🔌 MCP Auto-Discovery loaded %1 fresh %2 product(s) from %3 (Major Type: %4 · filled %5 pass slot(s)).")
                .arg(mres.products.size())
                .arg(mres.chosenGroupLabel.isEmpty() ? mcpCfg.majorProductType : mres.chosenGroupLabel)
                .arg(mcpCfg.endpoint, McpCatalogClient::majorProductTypeLabel(mcpCfg.majorProductType))
                .arg(products.size()));
        }
        else
        {
            // Strip any synthetic mcp_auto placeholder entries before falling back to real local products
            QJsonArray realLocalProducts;
            for (const QJsonValue &pv : products)
            {
                if (!pv.toObject().value(QStringLiteral("mcpAutoPlaceholder")).toBool(false))
                {
                    realLocalProducts.append(pv);
                }
            }
            products = realLocalProducts;
            if (!mres.error.isEmpty())
            {
                _logProgress(tr("⚠ MCP Auto-Discovery failed (%1); falling back to checked products.").arg(mres.error));
            }
        }
    }
    if (products.isEmpty())
    {
        emit autoBatchFinished(0, 0, false, tr("No products available (neither checked nor fetched via MCP)."));
        co_return;
    }
    const QJsonArray rawApprovedRefs = batchSpec.value(QStringLiteral("approvedReferences")).toArray();
    const int generationsPerFormat = qMax(1, batchSpec.value(QStringLiteral("generationsPerProduct")).toInt(2));
    const bool includeImage = batchSpec.value(QStringLiteral("includeImage")).toBool(true);
    const bool includeCarousel = batchSpec.value(QStringLiteral("includeCarousel")).toBool(true);
    const bool includeVideo = batchSpec.value(QStringLiteral("includeVideo")).toBool(true);
    const bool includeStoryVideo = AbstractGenerationMethod::isAutoGenerationAvailable(QStringLiteral("story"))
        && batchSpec.value(QStringLiteral("includeStoryVideo")).toBool(false);
    const QString storyTemplateId = batchSpec.value(QStringLiteral("storyTemplateId"))
        .toString(QStringLiteral("mix")).trimmed();
    const QString storyUpgradePolicy = batchSpec.value(QStringLiteral("storyUpgradePolicy"))
        .toString(QStringLiteral("ab_test")).trimmed();
    const bool storyShowPrice = batchSpec.value(QStringLiteral("storyShowPrice")).toBool(true);
    const bool storyTeaserMode = batchSpec.value(QStringLiteral("storyTeaserMode")).toBool(true);
    const bool carouselHookOverlay = batchSpec.value(QStringLiteral("carouselHookOverlay")).toBool(false);
    const QString videoFormatLabel = batchSpec.value(QStringLiteral("videoFormat"))
        .toString(QStringLiteral("vertical (9:16)"));
    const QString policyFallbackCliName = _policyFallbackCliName(batchSpec);
    const int policyFallbackAfter = _policyFallbackAfter(batchSpec);
    AbstractCli *policyFallbackImgCli = _policyFallbackImageCli(policyFallbackCliName);
    bool imagePolicyFallbackExhausted = false;
    if (!policyFallbackCliName.isEmpty())
    {
        _logProgress(tr("🛡️ Policy retry fallback (video + image): %1 after %2 failure(s)")
            .arg(policyFallbackCliName).arg(policyFallbackAfter));
    }
    const QString requestedVideoGeneratorId = batchSpec.value(QStringLiteral("videoGeneratorId")).toString().trimmed();
    QStringList allowedVideoGenerators;
    for (const QJsonValue &v : batchSpec.value(QStringLiteral("allowedVideoGenerators")).toArray())
    {
        const QString id = v.toString().trimmed();
        if (!id.isEmpty())
        {
            allowedVideoGenerators << id;
        }
    }
    VideoGeneratorRouter videoRouter = (requestedVideoGeneratorId.isEmpty()
                                        || requestedVideoGeneratorId == QLatin1String("auto"))
        ? VideoGeneratorRouter::fromSettings(m_generationSettings, allowedVideoGenerators)
        : VideoGeneratorRouter::pinned(requestedVideoGeneratorId);

    QList<GenerationJob::Kind> enabledFormats;
    if (includeImage) enabledFormats << GenerationJob::Image;
    if (includeCarousel) enabledFormats << GenerationJob::Slideshow;
    if (includeVideo && videoRouter.hasAvailable()) enabledFormats << GenerationJob::Video;
    if (includeStoryVideo && videoRouter.hasAvailable()) enabledFormats << GenerationJob::StoryVideo;
    if (enabledFormats.isEmpty())
    {
        co_return;
    }
    if ((includeVideo || includeStoryVideo) && videoRouter.hasAvailable())
    {
        const QString routingDesc = videoRouter.isPinned()
            ? (AbstractVideoGenerator::ALL_VIDEO_GENERATORS().contains(requestedVideoGeneratorId)
                   ? AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(requestedVideoGeneratorId)->getName()
                   : requestedVideoGeneratorId)
            : (m_generationSettings ? m_generationSettings->routingSummary() : videoRouter.activeGeneratorIds().join(QStringLiteral(", ")));
        _logProgress(tr("🎬 Video backend routing: %1").arg(routingDesc));
    }
    const int generationsPerProduct = generationsPerFormat * enabledFormats.size();

    // Score approved references AND adaptation modes ("reference_swap" = strict product swap vs
    // "reference_variant" = product + subtle scene/style variation vs "reference_reimagine")
    // using real published post statistics from SocialStatistics across both current & legacy directories.
    if (batchSpec.contains(QStringLiteral("autoArchiveStrategies")))
    {
        SocialStatistics::setAutoArchiveStrategiesEnabled(
            batchSpec.value(QStringLiteral("autoArchiveStrategies")).toBool(true));
    }
    if (SocialStatistics::isAutoArchiveStrategiesEnabled())
    {
        const auto preExp = SocialStatistics::summarizeReferenceExperiment(m_videos);
        const int newlyArchived = SocialStatistics::applyAutoArchiveStrategiesFromExperiment(preExp);
        if (newlyArchived > 0)
        {
            _logProgress(tr("📦 Auto-archived %1 underperforming strategy(s) after ≥8 mature (≥24h) tests with 0 top-10% hits.")
                .arg(newlyArchived));
        }
    }
    const auto refExp = SocialStatistics::summarizeReferenceExperiment(m_videos);
    QHash<QString, int> liveStrategyCounts = SocialStatistics::countRoundGeneratedCreativesByStrategy(m_videos);
    QSet<QString> excludedStrategies;
    for (const QString &es : refExp.earlyStoppedStrategies)
    {
        excludedStrategies.insert(es);
    }
    for (const QString &as : refExp.archivedStrategies)
    {
        excludedStrategies.insert(as);
    }
    const bool forceFullCalibrationPriority = batchSpec.value(QStringLiteral("forceCalibrationPriority100Pct")).toBool(false);
    QHash<QString, SocialStatistics::ReferencePerformance> refPerfById;
    for (const auto &rp : refExp.references)
    {
        refPerfById.insert(rp.referenceId, rp);
    }

    struct RankedRef
    {
        QJsonObject reference;
        QString mediaPath;
        bool isAiPicked = false;
        bool isImageInspiration = false;
        double measuredMedian = -1.0;
        qint64 bestViews = 0;
        int successCount = 0;
        int lowPerformerCount = 0;
        QSet<QString> failedProductIds;
        bool isMeasuredWinner = false;
        bool isRetired = false;
        QString bestStrategy;
        int swapCount = 0;
        int variantCount = 0;
        int originalRank = 0;
    };
    const auto detectImageInspiration = [](const QString &mediaPath, const QJsonObject &ref) -> bool {
        const QString ext = QFileInfo{mediaPath}.suffix().trimmed().toLower();
        if (ext == QLatin1String("png") || ext == QLatin1String("jpg")
            || ext == QLatin1String("jpeg") || ext == QLatin1String("webp")
            || ext == QLatin1String("bmp"))
        {
            return true;
        }
        if (ext == QLatin1String("mp4") || ext == QLatin1String("mov")
            || ext == QLatin1String("webm") || ext == QLatin1String("m4v")
            || ext == QLatin1String("mkv"))
        {
            return false;
        }
        const QString urlLow = ref.value(QStringLiteral("url")).toString().trimmed().toLower();
        if (urlLow.contains(QLatin1String("/photo/"))
            || urlLow.contains(QLatin1String("pinterest."))
            || urlLow.contains(QLatin1String("/pin/")))
        {
            return true;
        }
        return false;
    };
    const bool aiPickerEnabled = batchSpec.value(QStringLiteral("aiPickerEnabled")).toBool(false);
    const QString aiShareMode = batchSpec.value(QStringLiteral("aiShareMode")).toString(QStringLiteral("auto"));
    const int manualAiSharePct = qBound(0, batchSpec.value(QStringLiteral("manualAiSharePct")).toInt(50), 100);
    const int effectiveAiSharePct = !aiPickerEnabled
        ? 0
        : (aiShareMode == QLatin1String("manual") ? manualAiSharePct : refExp.recommendedAiSharePct);

    QList<RankedRef> rankedRefs;
    int retiredLowPerformerRefs = 0;
    for (int i = 0; i < rawApprovedRefs.size(); ++i)
    {
        const QJsonObject item = rawApprovedRefs[i].toObject();
        const QJsonObject ref = item.value(QStringLiteral("reference")).toObject();
        const QString refId = ref.value(QStringLiteral("id")).toString();
        const QString refStatus = ref.value(QStringLiteral("status")).toString();
        if (refStatus == QLatin1String("auto_discarded")
            || refStatus == QLatin1String("rejected"))
        {
            ++retiredLowPerformerRefs;
            continue;
        }
        const bool isAi = (ref.value(QStringLiteral("pickedBy")).toString() == QLatin1String("ai")
                           || refStatus == QLatin1String("ai_approved"));
        if (isAi && !aiPickerEnabled)
        {
            continue;
        }
        RankedRef rr;
        rr.reference = ref;
        rr.mediaPath = item.value(QStringLiteral("mediaPath")).toString();
        rr.isAiPicked = isAi;
        rr.isImageInspiration = detectImageInspiration(rr.mediaPath, ref);
        rr.originalRank = i;
        if (refPerfById.contains(refId))
        {
            const auto &rp = refPerfById[refId];
            rr.measuredMedian = rp.medianScore;
            rr.bestViews = rp.bestViews;
            rr.successCount = rp.successCount;
            rr.lowPerformerCount = rp.lowPerformerCount;
            for (const QString &fpid : rp.failedProductIds)
            {
                rr.failedProductIds.insert(fpid);
            }
            rr.isMeasuredWinner = rp.isWinner;
            rr.isRetired = rp.isRetired;
            rr.bestStrategy = rp.bestStrategy;
            rr.swapCount = rp.swapCount;
            rr.variantCount = rp.variantCount;
        }
        if (rr.isRetired)
        {
            // Stop reusing any source once it accumulates >= 4 low-performing posts across >= 2 products
            ++retiredLowPerformerRefs;
            continue;
        }
        rankedRefs.append(rr);
    }
    // Give video-from-image inspirations a 1.20x ranking boost (they outperformed
    // video-from-video inspirations in pure-motion win rate, full watch %, and female fit).
    constexpr double kImageInspirationRankBoost = 1.20;
    std::stable_sort(rankedRefs.begin(), rankedRefs.end(),
                     [](const RankedRef &a, const RankedRef &b) {
                         if (a.isMeasuredWinner != b.isMeasuredWinner)
                         {
                             return a.isMeasuredWinner;
                         }
                         if (a.isMeasuredWinner)
                         {
                             const double scoreA = a.measuredMedian * (a.isImageInspiration ? kImageInspirationRankBoost : 1.0);
                             const double scoreB = b.measuredMedian * (b.isImageInspiration ? kImageInspirationRankBoost : 1.0);
                             if (scoreA != scoreB)
                             {
                                 return scoreA > scoreB;
                             }
                             if (a.bestViews != b.bestViews)
                             {
                                 return a.bestViews > b.bestViews;
                             }
                         }
                         if ((a.measuredMedian < 0.0) != (b.measuredMedian < 0.0))
                         {
                             // Untested high-velocity approved refs come ahead of 1-flop probation refs
                             return a.measuredMedian < 0.0;
                         }
                         if (a.isImageInspiration != b.isImageInspiration)
                         {
                             return a.isImageInspiration;
                         }
                         return a.originalRank < b.originalRank;
                     });

    QList<int> winnerRefIndices;
    QList<int> freshPoolIndices;
    int activeHumanRefCount = 0;
    int activeAiRefCount = 0;
    int activeImageRefCount = 0;
    int activeVideoRefCount = 0;
    for (int i = 0; i < rankedRefs.size(); ++i)
    {
        if (rankedRefs[i].isAiPicked) ++activeAiRefCount;
        else ++activeHumanRefCount;
        if (rankedRefs[i].isImageInspiration) ++activeImageRefCount;
        else ++activeVideoRefCount;
        if (rankedRefs[i].isMeasuredWinner)
        {
            winnerRefIndices.append(i);
        }
        else
        {
            freshPoolIndices.append(i);
        }
    }
    m_lastBatchReachedWindowCap = false;
    m_lastBatchNextProductIndex = 0;
    m_lastBatchNextSlotIndex = 0;
    m_lastBatchGeneratedCount = 0;

    const int safeStartProd = qBound(0, startProductIdx, int(products.size()));
    const int safeStartSlot = qBound(0, startSlotIdx, generationsPerProduct);
    int humanWinnerCursor = safeStartProd;
    int humanFreshCursor = safeStartProd;
    int aiWinnerCursor = safeStartProd;
    int aiFreshCursor = safeStartProd;
    const int startLinearSlot = safeStartProd * generationsPerProduct + safeStartSlot;
    int batchSlotCounter = startLinearSlot;
    int videoFormatsPerProd = 0;
    int stillFormatsPerProd = 0;
    for (GenerationJob::Kind k : enabledFormats)
    {
        if (k == GenerationJob::Video) ++videoFormatsPerProd;
        else ++stillFormatsPerProd;
    }
    int batchVideoSlotCounter = safeStartProd * videoFormatsPerProd * generationsPerFormat;
    int batchStillSlotCounter = safeStartProd * stillFormatsPerProd * generationsPerFormat;
    int batchCarouselSlotCounter = safeStartProd * (includeCarousel ? generationsPerFormat : 0);
    int batchImageSlotCounter = safeStartProd * (includeImage ? generationsPerFormat : 0);
    QHash<QString, int> globalRefUseCounts;
    QHash<QString, int> recentRefUseCounts;
    // Build a 14-day (productId, referenceId) cooldown set + recent per-reference usage counts
    // from recent generations so we never clone the exact same product + inspiration reference
    // back-to-back or hammer 2-3 references while untested image inspirations sit unused.
    QSet<QString> recentProductRefPairs;
    if (m_videos && m_projects)
    {
        const QDateTime cutoffUtc = QDateTime::currentDateTimeUtc().addDays(-14);
        for (int vr = 0; vr < m_videos->rowCount(); ++vr)
        {
            const auto *rec = m_videos->recordAt(vr);
            if (!rec || !rec->generatedDate.isValid() || rec->generatedDate.toUTC() < cutoffUtc)
            {
                continue;
            }
            const int pRow = m_projects->rowOfId(rec->projectId);
            if (pRow < 0) continue;
            const QDir gDir = m_projects->generationDir(pRow, rec->shortCode, false);
            QFile df{gDir.filePath(QStringLiteral("creative_dna.json"))};
            if (df.open(QIODevice::ReadOnly))
            {
                const QJsonObject dna = QJsonDocument::fromJson(df.readAll()).object();
                const QString dPid = dna.value(QStringLiteral("productId")).toString().trimmed();
                const QString dRid = dna.value(QStringLiteral("referenceId")).toString().trimmed();
                if (!dRid.isEmpty())
                {
                    recentRefUseCounts[dRid] = recentRefUseCounts.value(dRid, 0) + 1;
                }
                if (!dPid.isEmpty() && !dRid.isEmpty())
                {
                    recentProductRefPairs.insert(dPid + QLatin1Char('|') + dRid);
                }
            }
        }
    }

    const int totalCampaignSlots = products.size() * generationsPerProduct;
    const int maxThisRun = batchSpec.value(QStringLiteral("maxCreativesThisRun")).toInt(0);
    const int remainingFromCursor = qMax(0, totalCampaignSlots - startLinearSlot);
    const int targetThisWindow = (maxThisRun > 0)
        ? qMin(maxThisRun, remainingFromCursor)
        : totalCampaignSlots;
    const int totalCreatives = (maxThisRun > 0)
        ? qMax(1, qMax(0, priorCompleted) + targetThisWindow)
        : totalCampaignSlots;
    int completedCreatives = qBound(0, priorCompleted, totalCreatives);
    int attemptedCreatives = (maxThisRun > 0)
        ? completedCreatives
        : qBound(0, startLinearSlot, totalCreatives);
    int generatedThisCall = 0;
    bool reachedWindowCap = false;
    m_runGenerations.clear();
    m_runVideoFormatLabel = videoFormatLabel;
    m_batchCancelled = false;
    m_autoBatchRunning = true;
    m_autoBatchCompleted = completedCreatives;
    m_autoBatchTotal = totalCreatives;

    const bool suppressModalProgress = batchSpec.value(QStringLiteral("suppressModalProgressDialog")).toBool(false);
    if (!suppressModalProgress)
    {
        _openProgress();
        if (m_progress.cancelBtn)
        {
            m_progress.cancelBtn->show();
        }
        if (m_progress.bar)
        {
            m_progress.bar->setRange(0, totalCreatives);
            m_progress.bar->setValue(0);
        }
    }
    else
    {
        if (m_progressDlg)
        {
            m_progressDlg->close();
        }
        m_progress = decltype(m_progress){};
    }

    setEnabled(false);
    const auto restoreUi = qScopeGuard([this]() {
        m_autoBatchRunning = false;
        setEnabled(true);
        _stopVideoGeneratorsIfConfigured();
    });

    emit autoBatchStarted(totalCreatives);

    if (maxThisRun > 0 && totalCampaignSlots > totalCreatives)
    {
        _logProgress(tr("Starting Auto-Batch Window: generating up to %1 creative(s) in this window "
                        "(pass cursor %2/%3 across %4 campaign slot(s) · %5 active reference(s), %6 proven winner(s) privileged, "
                        "%7 auto-discarded/retired source(s) skipped · Content CLI: %8 · Image CLI: %9).")
            .arg(targetThisWindow)
            .arg(startLinearSlot + 1)
            .arg(totalCampaignSlots)
            .arg(totalCampaignSlots)
            .arg(rankedRefs.size())
            .arg(winnerRefIndices.size())
            .arg(retiredLowPerformerRefs)
            .arg(promptCli->getName(), imgCli->getName()));
    }
    else
    {
        _logProgress(tr("Starting Auto-Batch: %1 product(s) × %2 per format × %3 format(s) = %4 creative(s) "
                        "(%5 active reference(s), %6 proven winner(s) privileged, %7 auto-discarded/retired source(s) skipped · Content CLI: %8 · Image CLI: %9).")
            .arg(products.size())
            .arg(generationsPerFormat)
            .arg(enabledFormats.size())
            .arg(totalCreatives)
            .arg(rankedRefs.size())
            .arg(winnerRefIndices.size())
            .arg(retiredLowPerformerRefs)
            .arg(promptCli->getName(), imgCli->getName()));
    }
    if (!refExp.calibratingStrategies.isEmpty())
    {
        QStringList calibParts;
        for (const QString &sid : refExp.calibratingStrategies)
        {
            const auto *m = InspirationAdaptationMethod::all().value(sid, nullptr);
            const int tgt = m ? m->calibrationTargetCount() : 8;
            calibParts << QStringLiteral("%1 (%2/%3)").arg(sid).arg(liveStrategyCounts.value(sid, 0)).arg(tgt);
        }
        _logProgress(tr("🧪 Cold-Start Strategy Calibration active (%1 priority): %2.")
            .arg(forceFullCalibrationPriority ? tr("100% burst") : tr("50% interleaved"))
            .arg(calibParts.join(QStringLiteral(", "))));
    }
    if (!refExp.earlyStoppedStrategies.isEmpty())
    {
        _logProgress(tr("⛔ Early-stopped strategy(s) skipped (≥4 flops across ≥2 products, 0 wins): %1.")
            .arg(refExp.earlyStoppedStrategies.join(QStringLiteral(", "))));
    }
    if (!refExp.archivedStrategies.isEmpty())
    {
        _logProgress(tr("📦 Archived strategy(s) skipped: %1 (use \"Put in test again\" in Statistics or Workflow to re-test on new products).")
            .arg(refExp.archivedStrategies.join(QStringLiteral(", "))));
    }
    if (activeImageRefCount > 0 || activeVideoRefCount > 0)
    {
        _logProgress(tr("🖼 Inspiration Media Weighting: %1 image inspiration(s) (~70% target weight for videos) / %2 video inspiration(s).")
            .arg(activeImageRefCount)
            .arg(activeVideoRefCount));
    }
    if (aiPickerEnabled)
    {
        _logProgress(tr("🤖 Human vs AI Inspiration Split: %1% AI (%2 AI pick(s)) / %3% Human (%4 human pick(s)) [%5 mode].")
            .arg(effectiveAiSharePct)
            .arg(activeAiRefCount)
            .arg(100 - effectiveAiSharePct)
            .arg(activeHumanRefCount)
            .arg(aiShareMode == QLatin1String("manual") ? tr("manual override") : tr("auto-merit")));
    }
    if (rankedRefs.isEmpty() && retiredLowPerformerRefs > 0)
    {
        _logProgress(tr("⚠ All %1 approved inspiration(s) failed ≥4 times across ≥2 products and were auto-discarded — "
                        "generating fresh editorial A/B scenes from product photos until new inspirations are approved.")
            .arg(retiredLowPerformerRefs));
    }

    const bool enforceWindowTarget = batchSpec.value(QStringLiteral("enforceWindowTarget")).toBool(false);
    bool hitHardStopError = false;
    QString hardStopReason;
    int pausedProductIdx = safeStartProd;
    int pausedSlotIdx = safeStartSlot;
    int consecutiveProductNoProgress = 0;
    const int maxLoopSteps = (enforceWindowTarget && maxThisRun > 0 && !products.isEmpty())
        ? (int(products.size()) + qMin(targetThisWindow, 10))
        : int(products.size());

    for (int loopStep = safeStartProd;
         loopStep < maxLoopSteps && !products.isEmpty() && !m_batchCancelled && !hitHardStopError && !reachedWindowCap;
         ++loopStep)
    {
        const bool wrappedFillPass = (loopStep >= int(products.size()));
        if (wrappedFillPass)
        {
            if (!enforceWindowTarget || maxThisRun <= 0 || generatedThisCall >= targetThisWindow
                || consecutiveProductNoProgress >= 3)
            {
                break;
            }
            _logProgress(tr("↻ Continuing window to hit target %1/%2 saved creative(s) (re-using product #%3)…")
                .arg(generatedThisCall)
                .arg(targetThisWindow)
                .arg((loopStep % int(products.size())) + 1));
        }
        const int pIdx = loopStep % int(products.size());
        const int genBeforeProduct = generatedThisCall;
        const int firstSlotForProduct = (loopStep == safeStartProd) ? safeStartSlot : 0;
        const QJsonObject product = products[pIdx].toObject();
        const int roundOrdinal = qMax(0, product.value(QStringLiteral("roundOrdinal")).toInt(0));
        const QString productId = product.value(QStringLiteral("id")).toString();
        const QString productTitle = product.value(QStringLiteral("title")).toString().trimmed();
        const QString productColor = product.value(QStringLiteral("color")).toString().trimmed();
        const QString productBrand = product.value(QStringLiteral("brand")).toString().trimmed();
        QString productCategory = seoKeywordForAutoProduct(product);
        const QString rawProdImg = product.value(QStringLiteral("localImage")).toString();

        const QJsonObject primaryRef = rankedRefs.isEmpty() ? QJsonObject{} : rankedRefs.first().reference;
        const QString primaryRefMedia = rankedRefs.isEmpty() ? QString{} : rankedRefs.first().mediaPath;
        const int row = _findOrCreateAutoBatchProject(
            accountId, accountLabel, profile, product, primaryRef, primaryRefMedia);
        if (row < 0)
        {
            _logProgress(tr("[Product %1/%2] Skipped %3: missing readable product image.")
                .arg(pIdx + 1).arg(products.size()).arg(productTitle));
            continue;
        }
        const QString existingKw = m_projects->data(
            m_projects->index(row, TableProjects::IND_KEYWORD)).toString().trimmed();
        if (existingKw.isEmpty() && !productCategory.isEmpty())
        {
            m_projects->setData(m_projects->index(row, TableProjects::IND_KEYWORD), productCategory);
        }
        else if (productCategory.isEmpty() && !existingKw.isEmpty())
        {
            productCategory = existingKw;
        }
        selectProjectRow(row);
        const QUuid projectId = m_projects->projectId(row);
        const QString projectProductImg = m_projects->absoluteImagePath(row);

        QStringList prodSummaryParts;
        if (!productBrand.isEmpty()) prodSummaryParts << productBrand;
        if (!productColor.isEmpty()) prodSummaryParts << productColor;
        if (!productTitle.isEmpty()) prodSummaryParts << productTitle;
        const QString productSummary = prodSummaryParts.join(QStringLiteral(" · "));

        // Build N diverse slots for this product (80% exploit / 20% explore)
        const int exploreCount = generationsPerProduct >= 4
            ? qMax(1, generationsPerProduct / 5)
            : 0;
        const int exploitCount = generationsPerProduct - exploreCount;
        const auto sampledVariants = PropertySampler::sampleVariants(
            *m_properties, *m_videos, generationsPerProduct);

        const QString resumeSlotCheckpointPath = m_projects->stagingDir(row).filePath(
            QStringLiteral("auto_slot_%1/slot_checkpoint.json")
                .arg(firstSlotForProduct + 1, 2, 10, QLatin1Char('0')));
        if (!QFileInfo::exists(resumeSlotCheckpointPath))
        {
            m_projects->resetStagingDir(row);
        }
        const QDir baseStaging = m_projects->stagingDir(row);
        const QDir planDir{baseStaging.absoluteFilePath(QStringLiteral("auto_plan"))};
        QDir{}.mkpath(planDir.absolutePath());

        const QString prodExt = QFileInfo{projectProductImg}.suffix().isEmpty()
            ? QStringLiteral("jpg")
            : QFileInfo{projectProductImg}.suffix().toLower();
        const QString planProdFile = QStringLiteral("my_product.%1").arg(prodExt);
        QFile::copy(projectProductImg, planDir.absoluteFilePath(planProdFile));

        struct PlannedSlot
        {
            GenerationJob::Kind kind = GenerationJob::Video;
            QString formatName;
            const InspirationAdaptationMethod *method = nullptr;
            QString strategy;
            bool isExploration = false;
            QJsonObject reference;
            QString referenceMediaPath;
            QStringList stagedPlanRefFrames;
            QList<PropertySampler::SampledValue> sampledProps;
            QList<QUuid> keptValueIds;
            QString prompt;
            QString step2Prompt;
            QString hook;
            QString description;
            QString hookCategory;
            QString comparisonAxis;
            QString comparisonPair;
            QStringList slideTexts;
            QList<QJsonObject> companionProducts;
            StrategyEvolution::StrategyCard strategyCard;
            StrategyEvolution::EducationTopic eduTopic;
            CreatorSearchKeywords::KeywordMatch creatorSearchMatch;
            bool useCardExecution = false;

            QString cardExecutionFormat() const
            {
                return useCardExecution ? strategyCard.executionFormat : QString{};
            }
            bool hasDedicatedKeywordScene() const
            {
                const QString &kw = creatorSearchMatch.strategyId;
                return kw == QLatin1String("walking_confidence_stride")
                    || kw == QLatin1String("office_work_styling")
                    || kw == QLatin1String("full_outfit_styling");
            }
            bool isTwoStepMethod() const
            {
                return method && method->isTwoStepVideoStrategy();
            }
            bool hasExplicitStructuredCard() const
            {
                const QString fmt = cardExecutionFormat();
                if (StrategySlotExecutor::handlesExecutionFormat(fmt))
                {
                    return true;
                }
                return fmt == QLatin1String("walking_outfit_upgrade")
                    || fmt == QLatin1String("multi_camera_views_10")
                    || fmt == QLatin1String("inspiring_outfit_quote")
                    || fmt == QLatin1String("belief_opposition_cut")
                    || fmt == QLatin1String("outfit_upgrade_steps")
                    || fmt == QLatin1String("reference_swap")
                    || fmt == QLatin1String("multi_product_same_outfit_swap")
                    || fmt == QLatin1String("multi_product_occasion_lineup")
                    || fmt == QLatin1String("multi_product_2slide_battle")
                    || fmt == QLatin1String("single_product_4_outfits_carousel")
                    || fmt == QLatin1String("single_image_women_quote_reel")
                    || fmt == QLatin1String("single_image_4pair_grid_reel");
            }
            bool isBeliefOpposition() const
            {
                const QString fmt = cardExecutionFormat();
                return !isTwoStepMethod() && !hasDedicatedKeywordScene()
                    && fmt == QLatin1String("belief_opposition_cut");
            }
            bool isOutfitUpgrade() const
            {
                const QString fmt = cardExecutionFormat();
                if (isTwoStepMethod())
                {
                    return false;
                }
                if (fmt == QLatin1String("outfit_upgrade_steps"))
                {
                    return !hasDedicatedKeywordScene();
                }
                return !hasExplicitStructuredCard() && !hasDedicatedKeywordScene()
                    && useCardExecution && creatorSearchMatch.strategyId == QLatin1String("outfit_upgrade_steps");
            }
            bool isWalkingOutfitUpgrade() const
            {
                const QString fmt = cardExecutionFormat();
                return !isTwoStepMethod()
                    && fmt == QLatin1String("walking_outfit_upgrade");
            }
            bool isMultiCameraViews10() const
            {
                const QString fmt = cardExecutionFormat();
                return kind == GenerationJob::Video && !isTwoStepMethod()
                    && fmt == QLatin1String("multi_camera_views_10");
            }
            bool isInspiringQuote() const
            {
                const QString fmt = cardExecutionFormat();
                if (fmt == QLatin1String("inspiring_outfit_quote"))
                {
                    return true;
                }
                return !hasExplicitStructuredCard() && !hasDedicatedKeywordScene()
                    && useCardExecution && creatorSearchMatch.strategyId == QLatin1String("inspiring_outfit_quote");
            }
            bool isMultiProductSameOutfitSwap() const
            {
                return kind == GenerationJob::Slideshow
                    && cardExecutionFormat() == QLatin1String("multi_product_same_outfit_swap");
            }
            bool isMultiProductOccasionLineup() const
            {
                return kind == GenerationJob::Slideshow
                    && cardExecutionFormat() == QLatin1String("multi_product_occasion_lineup");
            }
            bool isMultiProduct2SlideBattle() const
            {
                return kind == GenerationJob::Slideshow
                    && cardExecutionFormat() == QLatin1String("multi_product_2slide_battle");
            }
            bool isSingleProductFourOutfits() const
            {
                return kind == GenerationJob::Slideshow
                    && cardExecutionFormat() == QLatin1String("single_product_4_outfits_carousel");
            }
            bool isMultiProductCarousel() const
            {
                return isMultiProductSameOutfitSwap()
                    || isMultiProductOccasionLineup()
                    || isMultiProduct2SlideBattle();
            }
            bool isSingleImageQuoteReel() const
            {
                return kind == GenerationJob::Image
                    && cardExecutionFormat() == QLatin1String("single_image_women_quote_reel");
            }
            bool isSingleImageFourPairGrid() const
            {
                return kind == GenerationJob::Image
                    && cardExecutionFormat() == QLatin1String("single_image_4pair_grid_reel");
            }
            bool isChainedSingleModelCard() const
            {
                return isOutfitUpgrade() || isBeliefOpposition() || isWalkingOutfitUpgrade();
            }
            // Chained outfit_upgrade_steps cards strictly own the single-woman
            // 3-step wardrobe progression and must never pull A/B scene properties
            // (e.g. "2 models" or "slit midi dress") into prompts or Creative DNA.
            // walking_outfit_upgrade and structured carousel/image cards allow Background
            // & Lighting properties while blocking Model & Outfit overrides.
            bool allowsSceneProperties() const
            {
                if (isOutfitUpgrade())
                {
                    return false;
                }
                return !method || method->usesSceneProperties();
            }
            // Allow background/lighting A/B properties while blocking properties that override
            // model count or wardrobe on structured cards.
            bool propertyConflictsWithCard(const QString &propName,
                                           const QString &valName,
                                           const QString &fragment) const
            {
                if (isOutfitUpgrade())
                {
                    return true;
                }
                if (isMultiCameraViews10())
                {
                    const QString propLow = propName.trimmed().toLower();
                    const QString combined = (valName + QLatin1Char(' ') + fragment).toLower();
                    if (propLow.contains(QLatin1String("camera"))
                        && (combined.contains(QLatin1String("single")) || combined.contains(QLatin1String("one "))))
                    {
                        return true;
                    }
                    return false;
                }
                if (!isBeliefOpposition() && !isInspiringQuote() && !isWalkingOutfitUpgrade()
                    && !isMultiProductCarousel() && !isSingleProductFourOutfits()
                    && !isSingleImageQuoteReel() && !isSingleImageFourPairGrid())
                {
                    return false;
                }
                const QString propLow = propName.trimmed().toLower();
                if (propLow.contains(QLatin1String("model"))
                    || propLow.contains(QLatin1String("subject"))
                    || propLow.contains(QLatin1String("person"))
                    || propLow.contains(QLatin1String("outfit"))
                    || propLow.contains(QLatin1String("wardrobe"))
                    || propLow.contains(QLatin1String("cloth"))
                    || propLow.contains(QLatin1String("dress")))
                {
                    return true;
                }
                const QString combined = (valName + QLatin1Char(' ') + fragment).toLower();
                return combined.contains(QLatin1String("2 models"))
                    || combined.contains(QLatin1String("two models"))
                    || combined.contains(QLatin1String("two women"))
                    || combined.contains(QLatin1String("both women"))
                    || combined.contains(QLatin1String("slit midi dress"))
                    || combined.contains(QLatin1String("evening dress"));
            }
        };

        const QDate currentSeasonDate = InspirationAdaptationMethod::effectiveCurrentDate();
        const QString productSeasonText = productSummary + QLatin1Char(' ') + productCategory;
        const QString productSeasonRule = InspirationAdaptationMethod::seasonalGuardrailInstruction(
            productSeasonText, currentSeasonDate);
        const QString productCoherenceRule = InspirationAdaptationMethod::productStylingCoherenceInstruction(
            productSeasonText);

        // Filter ranked inspirations for seasonal, weather & product-occasion compatibility with THIS product
        // (e.g. never pair thigh-high stiletto boots or glitter platforms with office/work scenes),
        // partitioned into Human-picked vs AI-picked pools so slots honor effectiveAiSharePct!
        QList<int> compatHumanWinners, compatHumanFresh;
        QList<int> compatAiWinners, compatAiFresh;
        for (int idx : winnerRefIndices)
        {
            QString clashWhy;
            if (InspirationAdaptationMethod::hasReferenceProductCompatibilityClash(
                    rankedRefs[idx].reference, product, currentSeasonDate, &clashWhy))
            {
                const bool isSeasonal = InspirationAdaptationMethod::hasReferenceSeasonalClash(
                    rankedRefs[idx].reference, product, currentSeasonDate);
                _logProgress(tr("[Product %1/%2] %3 winner inspiration \"%4\" (%5).")
                    .arg(pIdx + 1).arg(products.size())
                    .arg(isSeasonal
                             ? tr("Skipping seasonally incompatible")
                             : tr("Skipping product-occasion incompatible"))
                    .arg(rankedRefs[idx].reference.value(QStringLiteral("title")).toString(), clashWhy));
                continue;
            }
            if (rankedRefs[idx].isAiPicked) compatAiWinners.append(idx);
            else compatHumanWinners.append(idx);
        }
        for (int idx : freshPoolIndices)
        {
            QString clashWhy;
            if (InspirationAdaptationMethod::hasReferenceProductCompatibilityClash(
                    rankedRefs[idx].reference, product, currentSeasonDate, &clashWhy))
            {
                const bool isSeasonal = InspirationAdaptationMethod::hasReferenceSeasonalClash(
                    rankedRefs[idx].reference, product, currentSeasonDate);
                _logProgress(tr("[Product %1/%2] %3 inspiration \"%4\" (%5).")
                    .arg(pIdx + 1).arg(products.size())
                    .arg(isSeasonal
                             ? tr("Skipping seasonally incompatible")
                             : tr("Skipping product-occasion incompatible"))
                    .arg(rankedRefs[idx].reference.value(QStringLiteral("title")).toString(), clashWhy));
                continue;
            }
            if (rankedRefs[idx].isAiPicked) compatAiFresh.append(idx);
            else compatHumanFresh.append(idx);
        }
        const bool hasCompatHuman = !compatHumanWinners.isEmpty() || !compatHumanFresh.isEmpty();
        const bool hasCompatAi = !compatAiWinners.isEmpty() || !compatAiFresh.isEmpty();
        const bool hasAnyCompatRef = hasCompatHuman || hasCompatAi;

        QList<PlannedSlot> slotsForProduct;
        QHash<QString, QStringList> cachedPlanFramesByRefId;
        QHash<QString, int> refUseCounts;

        for (int s = 0; s < generationsPerProduct; ++s)
        {
            const int globalSlot = batchSlotCounter++;
            PlannedSlot slot;
            slot.kind = enabledFormats[s % enabledFormats.size()];
            const bool isVideoSlot = (slot.kind == GenerationJob::Video);
            const int poolSlotIdx = isVideoSlot ? batchVideoSlotCounter++ : batchStillSlotCounter++;
            const int cardSlotIdx = isVideoSlot
                ? poolSlotIdx
                : (slot.kind == GenerationJob::Slideshow ? batchCarouselSlotCounter++ : batchImageSlotCounter++);
            const int methodSlotIndex = poolSlotIdx + roundOrdinal;
            slot.formatName = slot.kind == GenerationJob::StoryVideo
                ? QStringLiteral("story_video")
                : (slot.kind == GenerationJob::Video
                       ? QStringLiteral("video")
                       : (slot.kind == GenerationJob::Slideshow
                              ? QStringLiteral("carousel")
                              : QStringLiteral("image")));

            // Determine whether this slot prefers an AI-picked inspiration vs Human-approved inspiration
            // using deterministic Bresenham routing (e.g. 50% -> H, A, H, A; 67% -> A, H, A, A, H, A).
            bool wantAiPool = false;
            if (aiPickerEnabled && effectiveAiSharePct > 0)
            {
                if (effectiveAiSharePct >= 100)
                {
                    wantAiPool = true;
                }
                else
                {
                    wantAiPool = (((globalSlot * effectiveAiSharePct) % 100) + effectiveAiSharePct) >= 100;
                }
            }
            if (wantAiPool && !hasCompatAi) wantAiPool = false;
            else if (!wantAiPool && !hasCompatHuman && hasCompatAi) wantAiPool = true;

            const QList<int> &poolWinners = wantAiPool ? compatAiWinners : compatHumanWinners;
            const QList<int> &poolFresh = wantAiPool ? compatAiFresh : compatHumanFresh;
            int &poolWinnerCursor = wantAiPool ? aiWinnerCursor : humanWinnerCursor;
            int &poolFreshCursor = wantAiPool ? aiFreshCursor : humanFreshCursor;

            // Privilege proven winners from their very 1st success across 80% of batch slots
            // (slots 0..3 of every 5), reserving 20% (slot 4 of every 5) to explore fresh sources.
            if (!poolWinners.isEmpty() && !poolFresh.isEmpty())
            {
                slot.isExploration = ((globalSlot % 5) == 4);
            }
            else
            {
                slot.isExploration = (s >= exploitCount);
            }

            bool hasRefMedia = false;
            int totalPriorForRef = 0;
            QString refBestMethodId;

            if (hasAnyCompatRef)
            {
                // Weight video-from-image inspirations higher (~70% image / ~30% video when both
                // exist) and pick least-recently-used compatible candidates to prevent repeating
                // the same 2-3 pins while untested approved image inspirations sit idle.
                const bool preferImageRef = !isVideoSlot || ((qAbs(poolSlotIdx) % 10) < 7);
                auto pickBestFromPool = [&](const QList<int> &pool, int &cursor, bool checkFailedProduct) -> int {
                    const auto usageScore = [&](int candIdx) -> int {
                        const QString candRid = rankedRefs[candIdx].reference.value(QStringLiteral("id")).toString();
                        return globalRefUseCounts.value(candRid, 0) * 3 + recentRefUseCounts.value(candRid, 0);
                    };
                    auto findLowestUse = [&](bool requireMediaMatch, bool requireFreshPair, bool requireNotFailed) -> int {
                        int bestCand = -1;
                        int bestUse = std::numeric_limits<int>::max();
                        int bestStep = 0;
                        for (int attempt = 0; attempt < pool.size(); ++attempt)
                        {
                            const int cand = pool[(cursor + attempt) % pool.size()];
                            if (requireMediaMatch && rankedRefs[cand].isImageInspiration != preferImageRef)
                            {
                                continue;
                            }
                            const QString candRid = rankedRefs[cand].reference.value(QStringLiteral("id")).toString();
                            const QString pairKey = productId + QLatin1Char('|') + candRid;
                            if (requireNotFailed && !productId.isEmpty()
                                && rankedRefs[cand].failedProductIds.contains(productId))
                            {
                                continue;
                            }
                            if (requireFreshPair && !productId.isEmpty()
                                && recentProductRefPairs.contains(pairKey))
                            {
                                continue;
                            }
                            const int u = usageScore(cand);
                            if (bestCand < 0 || u < bestUse)
                            {
                                bestCand = cand;
                                bestUse = u;
                                bestStep = attempt + 1;
                            }
                        }
                        if (bestCand >= 0)
                        {
                            cursor += bestStep;
                        }
                        return bestCand;
                    };
                    int picked = findLowestUse(true, true, checkFailedProduct);
                    if (picked < 0) picked = findLowestUse(false, true, checkFailedProduct);
                    if (picked < 0 && checkFailedProduct) picked = findLowestUse(true, false, true);
                    if (picked < 0 && checkFailedProduct) picked = findLowestUse(false, false, true);
                    if (picked < 0) picked = findLowestUse(true, false, false);
                    if (picked < 0)
                    {
                        picked = pool[cursor % pool.size()];
                        ++cursor;
                    }
                    return picked;
                };
                auto pickFromWinnerPoolForProduct = [&]() -> int {
                    return pickBestFromPool(poolWinners, poolWinnerCursor, false);
                };
                auto pickFromFreshPoolForProduct = [&]() -> int {
                    return pickBestFromPool(poolFresh, poolFreshCursor, true);
                };

                int chosenRefIdx = 0;
                if (!slot.isExploration)
                {
                    if (!poolWinners.isEmpty())
                    {
                        chosenRefIdx = pickFromWinnerPoolForProduct();
                    }
                    else
                    {
                        chosenRefIdx = pickFromFreshPoolForProduct();
                    }
                }
                else
                {
                    if (!poolFresh.isEmpty())
                    {
                        chosenRefIdx = pickFromFreshPoolForProduct();
                    }
                    else
                    {
                        chosenRefIdx = pickFromWinnerPoolForProduct();
                    }
                }
                const RankedRef &picked = rankedRefs[chosenRefIdx];
                slot.reference = picked.reference;
                slot.referenceMediaPath = picked.mediaPath;
                const QString rid = picked.reference.value(QStringLiteral("id")).toString();
                if (!productId.isEmpty() && !rid.isEmpty())
                {
                    recentProductRefPairs.insert(productId + QLatin1Char('|') + rid);
                }
                const int priorUses = refUseCounts.value(rid, 0);
                refUseCounts[rid] = priorUses + 1;
                const int globalUses = globalRefUseCounts.value(rid, 0);
                globalRefUseCounts[rid] = globalUses + 1;

                hasRefMedia = !slot.referenceMediaPath.isEmpty()
                    && QFileInfo::exists(slot.referenceMediaPath);
                totalPriorForRef = picked.swapCount + picked.variantCount + globalUses;
                if (picked.isMeasuredWinner)
                {
                    refBestMethodId = picked.bestStrategy;
                }

                if (hasRefMedia && cachedPlanFramesByRefId.size() < 8 && !cachedPlanFramesByRefId.contains(rid))
                {
                    QString openName;
                    const QString prefix = QStringLiteral("ref_%1").arg(cachedPlanFramesByRefId.size() + 1);
                    cachedPlanFramesByRefId.insert(
                        rid,
                        extractMediaFramesIntoDir(slot.referenceMediaPath, planDir, prefix, &openName));
                }
                slot.stagedPlanRefFrames = cachedPlanFramesByRefId.value(rid);
            }

            slot.method = InspirationAdaptationMethod::selectForSlot(
                hasRefMedia,
                methodSlotIndex,
                totalPriorForRef,
                slot.isExploration,
                refBestMethodId,
                refExp.winningStrategy,
                isVideoSlot,
                liveStrategyCounts,
                excludedStrategies,
                forceFullCalibrationPriority);
            if (slot.method)
            {
                liveStrategyCounts[slot.method->id()] = liveStrategyCounts.value(slot.method->id(), 0) + 1;
            }
            slot.strategy = slot.method ? slot.method->id() : QStringLiteral("editorial_ab");

            // Assign a concrete executable Strategy Card from strategies.json (65% proven winners,
            // 35% active trials — or 50% trials while untested cards exist, or 100% active trials
            // when "New strategies only" is checked). Passes liveCardGenCounts so recurring 5-video
            // daemon cycles always rotate least-tested trials first without starving trials[1..N].
            const QString wdPathForCard = WorkingDirectoryManager::instance()->workingDir().absolutePath();
            const QString inferredProdCat = SocialStatistics::inferProductCategory(productTitle, productCategory);
            const QString slotMediaKind = isVideoSlot
                ? QStringLiteral("video")
                : (slot.kind == GenerationJob::Image ? QStringLiteral("image") : QStringLiteral("carousel"));
            slot.strategyCard = StrategyEvolution::selectCardForSlot(
                wdPathForCard, inferredProdCat, isVideoSlot, cardSlotIdx, productSummary, slotMediaKind,
                &liveCardGenCounts, newStrategiesOnly);
            if (!slot.strategyCard.id.isEmpty())
            {
                liveCardGenCounts[slot.strategyCard.id] = liveCardGenCounts.value(slot.strategyCard.id, 0) + 1;
            }
            const bool slotMethodCalibrating = !newStrategiesOnly
                && (forceFullCalibrationPriority
                    || refExp.calibratingStrategies.contains(slot.strategy));
            slot.useCardExecution = !slot.strategyCard.id.isEmpty() && !slotMethodCalibrating;
            if (slot.useCardExecution
                && slot.strategyCard.executionFormat == QLatin1String("educational_styling_carousel"))
            {
                slot.eduTopic = StrategyEvolution::pickEducationTopic(inferredProdCat, globalSlot);
            }
            if (slot.useCardExecution && (slot.isMultiProductCarousel() || slot.isSingleImageFourPairGrid()))
            {
                const int neededCompanions = slot.isMultiProduct2SlideBattle() ? 1 : 3;
                slot.companionProducts = pickCloseCompanionProducts(
                    product, products, wdPathForCard, m_researchStore,
                    neededCompanions, currentSeasonDate, globalSlot + pIdx);
                if (mcpEnabled && slot.companionProducts.size() < neededCompanions)
                {
                    McpCatalogClient::SlotSelectionRequest compReq;
                    compReq.count = neededCompanions - slot.companionProducts.size();
                    compReq.sameProductTypeGroup = true;
                    compReq.allowAllProductTypes = slot.strategyCard.allowAllProductTypes;
                    compReq.targetCategory = inferredProdCat;
                    compReq.slotSeed = globalSlot + pIdx;
                    const int primaryMcpId = product.value(QStringLiteral("mcpProductId")).toInt(0);
                    if (primaryMcpId > 0) compReq.excludeMcpIds.append(primaryMcpId);
                    const auto mcpComp = co_await McpCatalogClient::fetchProductsForSlot(mcpCfg, compReq);
                    for (const QJsonObject &cp : mcpComp.products)
                    {
                        if (slot.companionProducts.size() >= neededCompanions) break;
                        slot.companionProducts.append(cp);
                    }
                }
            }
            const bool allowRoundup = (slot.kind == GenerationJob::Slideshow);
            if (m_creatorSearchKeywords)
            {
                slot.creatorSearchMatch = m_creatorSearchKeywords->pickMatchForProduct(
                    productSummary, productCategory, globalSlot, currentSeasonDate, allowRoundup);
            }
            else
            {
                CreatorSearchKeywords diskCsk(wdPathForCard);
                slot.creatorSearchMatch = diskCsk.pickMatchForProduct(
                    productSummary, productCategory, globalSlot, currentSeasonDate, allowRoundup);
            }

            if (slot.allowsSceneProperties())
            {
                for (const auto &sp : sampledVariants.value(s))
                {
                    if (slot.propertyConflictsWithCard(sp.propertyName, sp.valueName, sp.promptFragment))
                    {
                        continue;
                    }
                    const QString propLow = sp.propertyName.trimmed().toLower();
                    const bool checkSilhouette = propLow.contains(QLatin1String("outfit"))
                        || propLow.contains(QLatin1String("wardrobe"))
                        || propLow.contains(QLatin1String("cloth"))
                        || propLow.contains(QLatin1String("dress"));
                    QString clashWhy;
                    if (InspirationAdaptationMethod::hasTextProductCompatibilityClash(
                            sp.valueName + QLatin1Char(' ') + sp.promptFragment,
                            productSeasonText,
                            currentSeasonDate,
                            &clashWhy,
                            checkSilhouette))
                    {
                        // Pick a compatible sibling from the same property (e.g. swap snowy or office
                        // background for a luxury indoor hotel background) instead of losing the axis.
                        PropertySampler::SampledValue swapped = sp;
                        bool foundSibling = false;
                        for (int k = 0; k < sp.siblings.size(); ++k)
                        {
                            const auto &sib = sp.siblings.at((s + k) % sp.siblings.size());
                            if (sib.id == sp.id)
                            {
                                continue;
                            }
                            if (slot.propertyConflictsWithCard(sp.propertyName, sib.name, sib.promptFragment))
                            {
                                continue;
                            }
                            if (!InspirationAdaptationMethod::hasTextProductCompatibilityClash(
                                    sib.name + QLatin1Char(' ') + sib.promptFragment,
                                    productSeasonText,
                                    currentSeasonDate,
                                    nullptr,
                                    checkSilhouette))
                            {
                                swapped.id = sib.id;
                                swapped.valueName = sib.name;
                                swapped.promptFragment = sib.promptFragment;
                                foundSibling = true;
                                break;
                            }
                        }
                        if (foundSibling)
                        {
                            _logProgress(tr("[Product %1/%2 · Slot %3] Swapped incompatible %4 \"%5\" -> \"%6\" (%7).")
                                .arg(pIdx + 1).arg(products.size()).arg(s + 1)
                                .arg(sp.propertyName, sp.valueName, swapped.valueName, clashWhy));
                            slot.sampledProps << swapped;
                            slot.keptValueIds << swapped.id;
                        }
                        else
                        {
                            _logProgress(tr("[Product %1/%2 · Slot %3] Skipped incompatible %4 \"%5\" (%6).")
                                .arg(pIdx + 1).arg(products.size()).arg(s + 1)
                                .arg(sp.propertyName, sp.valueName, clashWhy));
                        }
                        continue;
                    }
                    slot.sampledProps << sp;
                    slot.keptValueIds << sp.id;
                }
            }
            slotsForProduct << slot;
        }

        // Single async AI planning call for all standard (non-story) slots of this product.
        // StoryVideo slots use StoryPlanner::planAndScoreStory() directly.
        bool hasNonStorySlot = false;
        for (const auto &sl : slotsForProduct)
        {
            if (sl.kind != GenerationJob::StoryVideo)
            {
                hasNonStorySlot = true;
                break;
            }
        }
        const QString planFileName = QStringLiteral("auto_plan.json");
        QFile::remove(planDir.absoluteFilePath(planFileName));
        const bool catalogWasEmpty = m_properties->topLevelNodes().isEmpty();

        QJsonObject planObj;
        if (hasNonStorySlot)
        {
        QString planPrompt = QStringLiteral(
            "Plan an unattended creative batch of %1 social-media post(s) in %2 format.\n"
            "Product: %3\n"
            "Product photo in working directory: '%4'\n")
            .arg(generationsPerProduct)
            .arg(videoFormatLabel, productSummary, planProdFile);
        if (!productCategory.isEmpty())
        {
            planPrompt += QStringLiteral("Target SEO keyword: %1\n").arg(productCategory);
        }
        planPrompt += QStringLiteral(
            "SEASONAL & WEATHER COHERENCE (NON-NEGOTIABLE): %1\n"
            "PRODUCT-OCCASION & SILHOUETTE MATCH (NON-NEGOTIABLE): %2\n"
            "- Inspect any reference frames attached to each slot below against '%3' and the current season.\n"
            "- If a slot's reference scene VISIBLY depicts out-of-season weather/decor (e.g. snow/frost/winter coats "
            "in summer, sunny beach/poolside in winter) OR clashes with the footwear's weather or occasion (e.g. "
            "open-toe/delicate satin heels outdoors in snow/slush, winter boots on a summer beach, OR thigh-high "
            "stiletto boots / party platforms / glitter heels in a conservative office/workplace cubicle), set "
            "\"seasonalClash\": true and \"seasonalClashReason\": \"<short reason>\" on that slot, and write "
            "\"prompt\" (and \"step2Prompt\" if applicable) for a matching setting (such as a luxury light-colored "
            "hotel lobby, warm modern interior, or evening lounge)!\n"
            "Style rules: tasteful, brand-safe fashion-editorial — NEVER hide or shrink the product; "
            "keep the product accurate and prominent in every frame.\n\n"
            "Slots to plan:\n")
            .arg(productSeasonRule, productCoherenceRule, planProdFile);
        for (int s = 0; s < slotsForProduct.size(); ++s)
        {
            const auto &sl = slotsForProduct[s];
            if (sl.kind == GenerationJob::StoryVideo)
            {
                continue;
            }
            QStringList propFrags;
            for (const auto &sp : sl.sampledProps)
            {
                if (!sp.promptFragment.trimmed().isEmpty())
                {
                    propFrags << QStringLiteral("%1=%2 (%3)").arg(sp.propertyName, sp.valueName, sp.promptFragment);
                }
            }
            const QString refTitle = sl.reference.value(QStringLiteral("title")).toString();
            const QString refNotes = sl.reference.value(QStringLiteral("notes")).toString();
            InspirationAdaptationMethod::PromptContext planCtx;
            planCtx.productImageFile = planProdFile;
            planCtx.productSummary = productSummary;
            planCtx.referenceFrames = sl.stagedPlanRefFrames;
            planCtx.referenceTitle = refTitle;
            planCtx.adaptationNotes = refNotes;
            planCtx.videoFormatLabel = videoFormatLabel;

            const bool includeRefInPlan = !sl.isChainedSingleModelCard();
            planPrompt += QStringLiteral(
                "- Slot %1: format=%2 | method=%3 (%4)%5%6%7\n")
                .arg(s)
                .arg(sl.formatName,
                     sl.strategy,
                     sl.method ? sl.method->name() : QStringLiteral("Editorial"),
                     (!includeRefInPlan || refTitle.isEmpty()) ? QString{} : QStringLiteral(" | reference=\"%1\"").arg(refTitle),
                     (!includeRefInPlan || refNotes.isEmpty()) ? QString{} : QStringLiteral(" | notes=\"%1\"").arg(refNotes),
                     (!includeRefInPlan || sl.stagedPlanRefFrames.isEmpty())
                         ? QString{}
                         : QStringLiteral(" | reference frames: %1").arg(sl.stagedPlanRefFrames.join(QStringLiteral(", "))));
            if (sl.method && !sl.isChainedSingleModelCard())
            {
                planPrompt += QStringLiteral("  Method rule: %1\n").arg(sl.method->plannerSlotInstruction(planCtx));
            }
            if (sl.useCardExecution && !sl.strategyCard.id.isEmpty())
            {
                planPrompt += QStringLiteral("  Assigned Strategy Card: [%1] format=%2 | hook inspiration=\"%3\" | direction: %4\n")
                    .arg(sl.strategyCard.id, sl.strategyCard.executionFormat,
                         sl.strategyCard.hookTemplate, sl.strategyCard.visualDirection);
                if (sl.isMultiCameraViews10())
                {
                    planPrompt += QStringLiteral(
                        "  PROVEN WINNER + 10 CAMERA VIEWS RULE (GEMINI): Step 1 uses the exact same proven "
                        "starting frame (reference_swap / top background + our exact catalog footwear). Step 2 "
                        "directs Gemini Veo to begin identically from that starting frame and edit across 10 rapid, "
                        "distinct fashion-editorial camera views (full-length, low-angle stride, heel close-up, "
                        "side/rear tracking, macro detail, high-angle gaze) keeping the EXACT SAME woman, outfit, "
                        "setting, and footwear in every view. Write a natural hook/description matching our proven winners.\n");
                }
                if (sl.isWalkingOutfitUpgrade())
                {
                    if (!sl.strategyCard.stepActions.isEmpty())
                    {
                        planPrompt += QStringLiteral("  Walking outfit-upgrade beats: %1\n")
                            .arg(sl.strategyCard.stepActions.join(QStringLiteral(" -> ")));
                    }
                    planPrompt += QStringLiteral(
                        "  QUICK WALKING CLOTHING UPGRADE RULE (3 MERGED SHORT LIVE-MOTION CLIPS): "
                        "This slot renders 3 short live-motion walking clips (~2.0s + 2.0s + 2.8s merged into ~6.8s) "
                        "showing the EXACT SAME single woman walking continuously forward in the exact same setting "
                        "while her clothing style or colors upgrade mid-stride and our exact catalog footwear stays "
                        "prominent in every beat. Write a punchy hook/description about the quick walking outfit/color upgrade.\n");
                }
                else if (sl.isChainedSingleModelCard())
                {
                    if (!sl.strategyCard.stepActions.isEmpty())
                    {
                        planPrompt += QStringLiteral("  Card progression steps: %1\n")
                            .arg(sl.strategyCard.stepActions.join(QStringLiteral(" -> ")));
                    }
                    else if (!sl.strategyCard.beliefADirection.isEmpty())
                    {
                        planPrompt += QStringLiteral("  Card Beat 1 ('Before'): %1\n")
                            .arg(sl.strategyCard.beliefADirection);
                    }
                    planPrompt += QStringLiteral(
                        "  MANDATORY SINGLE-WOMAN CHAINED PROGRESSION RULE: Earlier still beat(s) and Frame 0 "
                        "(generation_source.png) show ONE woman in this exact card outfit and setting. "
                        "Write \"prompt\" to animate ONLY that exact single woman, her exact final-step outfit, "
                        "and her exact room — NEVER introduce a second woman, NEVER change her wardrobe (e.g. to evening "
                        "or slit dresses), and NEVER copy subjects or outfits from external reference clips.\n");
                }
                if (sl.isInspiringQuote() || sl.isSingleImageQuoteReel())
                {
                    const QStringList quotes = StrategyEvolution::womenQuoteBank();
                    const QString q1 = quotes.value(s % qMax(1, int(quotes.size())));
                    const QString q2 = quotes.value((s + 3) % qMax(1, int(quotes.size())));
                    planPrompt += QStringLiteral(
                        "  WOMEN'S QUOTE FOCUS (NON-NEGOTIABLE): Write a concise, saveable, female-empowering "
                        "editorial/confidence quote as \"hook\" (6-12 words max, e.g. \"%1\" or \"%2\" — create a fresh "
                        "original quote in this exact tone for women) paired with a luxury editorial look.\n")
                        .arg(q1, q2);
                }
                if (sl.isMultiProductCarousel() && !sl.companionProducts.isEmpty())
                {
                    QStringList pairLabels;
                    pairLabels << QStringLiteral("#1 %1").arg(productTitle);
                    for (int ci = 0; ci < sl.companionProducts.size(); ++ci)
                    {
                        pairLabels << QStringLiteral("#%1 %2")
                            .arg(ci + 2)
                            .arg(sl.companionProducts[ci].value(QStringLiteral("title")).toString());
                    }
                    const int slideTarget = sl.isMultiProduct2SlideBattle() ? 2 : qMin(4, pairLabels.size());
                    planPrompt += QStringLiteral(
                        "  MULTI-PRODUCT CLOSE-PAIR CAROUSEL (%1 slides — products: %2): "
                        "Write an interactive female-voting \"hook\" (e.g. \"Same outfit, %1 heels — which wins?\" or "
                        "\"Be honest: Pair #1 or Pair #2?\") and populate \"slideTexts\" with %1 ultra-short (3-6 words) "
                        "swipe/vote captions (NEVER Amazon spec-sheet copy!) so women comment their favorite number.\n")
                        .arg(slideTarget)
                        .arg(pairLabels.join(QStringLiteral(" | ")));
                }
                else if (sl.isSingleProductFourOutfits())
                {
                    planPrompt += QStringLiteral(
                        "  1-PRODUCT / 4-DISTINCT-OUTFITS CAROUSEL: Populate \"slideTexts\" with 4 crisp outfit-style "
                        "labels (3-6 words each, e.g. \"Look 1: Quiet-luxury wool coat\", ..., \"Which look wins? 1-4\") "
                        "— NEVER boring shoe-spec copy and NEVER near-duplicate slides.\n");
                }
                else if (sl.isSingleImageFourPairGrid() && !sl.companionProducts.isEmpty())
                {
                    QStringList pairLabels;
                    pairLabels << QStringLiteral("#1 %1").arg(productTitle);
                    for (int ci = 0; ci < sl.companionProducts.size(); ++ci)
                    {
                        pairLabels << QStringLiteral("#%1 %2")
                            .arg(ci + 2)
                            .arg(sl.companionProducts[ci].value(QStringLiteral("title")).toString());
                    }
                    planPrompt += QStringLiteral(
                        "  4-PAIR COMPARISON MOODBOARD SINGLE IMAGE (auto-wrapped as 5s slow-zoom TikTok video — pairs: %1): "
                        "Write a short interactive poll \"hook\" (4-8 words, e.g. \"Pick your signature heel: 1-4?\").\n")
                        .arg(pairLabels.join(QStringLiteral(" | ")));
                }
                if (!sl.eduTopic.id.isEmpty())
                {
                    planPrompt += QStringLiteral("  Curated Fashion Education Topic: \"%1\" (%2) — suggested 4 slides: %3\n")
                        .arg(sl.eduTopic.title, sl.eduTopic.visualGuidance,
                             sl.eduTopic.slideCaptions.join(QStringLiteral(" | ")));
                }
            }
            if (!sl.creatorSearchMatch.keyword.isEmpty())
            {
                const bool cardOwnsHookAndScene = sl.isInspiringQuote() || sl.isSingleImageQuoteReel()
                    || sl.isWalkingOutfitUpgrade() || sl.isMultiCameraViews10()
                    || sl.isMultiProductCarousel() || sl.isSingleProductFourOutfits()
                    || sl.isSingleImageFourPairGrid();
                if (cardOwnsHookAndScene)
                {
                    planPrompt += QStringLiteral(
                        "  Optional TikTok SEO Keyword (weave naturally into \"description\" ONLY — do NOT replace this card's "
                        "quote/poll/upgrade \"hook\" or scene structure): \"%1\"\n")
                        .arg(sl.creatorSearchMatch.keyword);
                }
                else
                {
                    planPrompt += QStringLiteral(
                        "  Target TikTok Creator Search Keyword (product-compatible, in-season): \"%1\" — weave this exact phrase naturally "
                        "into BOTH the on-screen hook text (TikTok OCR signal) and the opening sentence of \"description\"!\n")
                        .arg(sl.creatorSearchMatch.keyword);
                    if (!sl.creatorSearchMatch.visualDirective.isEmpty())
                    {
                        planPrompt += QStringLiteral("  MANDATORY Keyword Strategy (%1): %2\n")
                            .arg(CreatorSearchKeywords::strategyDisplayLabel(sl.creatorSearchMatch.strategyId),
                                 sl.creatorSearchMatch.visualDirective);
                    }
                }
            }
            if (!propFrags.isEmpty() && sl.allowsSceneProperties())
            {
                planPrompt += QStringLiteral("  A/B properties: %1\n").arg(propFrags.join(QStringLiteral("; ")));
            }
        }
        if (m_hashtags)
        {
            planPrompt += m_hashtags->viralHashtagPromptSection(productCategory);
        }
        if (m_favoriteHooks)
        {
            planPrompt += m_favoriteHooks->asPromptSection();
        }
        if (m_favoriteVideoPrompts)
        {
            planPrompt += m_favoriteVideoPrompts->asPromptSection();
        }
        if (m_creatorSearchKeywords)
        {
            planPrompt += m_creatorSearchKeywords->asPromptSection(false, currentSeasonDate);
        }
        else
        {
            CreatorSearchKeywords diskCsk(WorkingDirectoryManager::instance()->workingDir().absolutePath());
            planPrompt += diskCsk.asPromptSection(false, currentSeasonDate);
        }
        planPrompt += buildMeasuredWinnersPromptSection(m_projects, m_videos);
        planPrompt += refExp.plannerPromptAddendum();
        planPrompt += StrategyEvolution::plannerPromptAddendum(
            WorkingDirectoryManager::instance()->workingDir().absolutePath());
        planPrompt += QStringLiteral(
            "VIRAL HOOK GUIDELINES (Maximize Female Saves & Outfit Debate Comments):\n"
            "Write 10 short, punchy hooks (< 8 words each) designed specifically for stylish women shopping outfits (NEVER male-gaze clickbait):\n"
            "- Women's Styling Debate (HIGHEST PRIORITY for comments & saves — e.g. \"Would you wear 12cm heels with jeans?\", \"Tights or bare legs with patent boots?\", \"Wide-leg trousers or midi dress with pumps?\")\n"
            "- Silhouette / Choice Contrast (e.g. \"Stiletto boots or chunky winter boots?\", \"Kitten heels or classic 10cm pumps?\")\n"
            "- Color-Formula Teaching (e.g. \"Burgundy patent + charcoal wool = winter chic\")\n"
            "- Pattern Interrupt / Contrarian (e.g. \"Stop hiding your height in flats\")\n"
            "- Transformation / Direct Value (e.g. \"The easiest way to elevate winter denim\")\n"
            "IMPORTANT: Do NOT repeat the hook text verbatim at the start of \"description\" — the publisher joins hook + description automatically.\n");
        if (!productCategory.isEmpty())
        {
            const QString keywordHashtag = QStringLiteral("#")
                + QString{productCategory}.remove(QLatin1Char(' ')).toLower();
            planPrompt += QStringLiteral(
                "SEO — non-negotiable: the target keyword is \"%1\". EVERY description "
                "(both in \"slots\" and in \"hooks\") must include \"%1\" as plain readable text "
                "AND include %2 among its hashtags (at most 5 hashtags total).\n")
                .arg(productCategory, keywordHashtag);
        }
        const QString newPropsInstruction = catalogWasEmpty
            ? QStringLiteral(
                ", \"newProperties\": [{\"property\": \"...\", \"values\": "
                "[{\"name\": \"...\", \"fragment\": \"...\"}], \"used\": \"...\"}]")
            : QString{};
        planPrompt += QStringLiteral(
            "\nUsing your file tools, write ONE valid JSON object (no markdown fences) to '%1' "
            "in the current working directory with this exact shape:\n"
            "{\"slots\": [{\"slot\": 0, \"seasonalClash\": false, \"seasonalClashReason\": \"\", "
            "\"prompt\": \"...\", \"step2Prompt\": \"\", \"hook\": \"...\", "
            "\"description\": \"...\", \"hookCategory\": \"curiosity|contrarian|transformation|style_question|direct_value\", "
            "\"comparisonAxis\": \"outfit_pairing|silhouette_choice|color_contrast|style_debate\", "
            "\"comparisonPair\": \"e.g. heels_with_jeans or stiletto_vs_flat (empty if not a comparison)\", "
            "\"slideTexts\": [\"Slide 1 hook\", \"Slide 2 point\", \"Slide 3 detail\", \"Slide 4 CTA\"]}], "
            "\"hooks\": [{\"hook\": \"...\", \"description\": \"...\"}]%2}\n"
            "Guidelines:\n"
            "- \"hooks\": 10 catchy hook + post description pairs (each ending with up to 5 optimized hashtags) "
            "so the user also has 10 ready-to-pick alternatives in the Hooks dialog.\n"
            "- For format=video (FIRST-FRAME ANIMATION RULE for Google Flow & Gemini): Step 1 generates the exact "
            "pixel-locked Frame 0 (`generation_source.png`), NOT a loose inspiration image. Therefore, start \"prompt\" "
            "with \"Generate a video: \" and describe IMMEDIATE smooth physical motion + gentle camera glide starting "
            "directly on frame 1 from that exact pose, framing, outfit, and environment. NEVER write opening-cut or "
            "scene-setup phrases (\"open on...\", \"cut to...\", \"start from the attached photo...\") and NEVER ask "
            "the video model to change the model's hair, outfit, or opening camera framing mid-video (that causes "
            "Google Flow to freeze on Frame 0 or jump-cut). When method=two_step_reveal, also populate \"step2Prompt\" "
            "starting with \"Generate a video: In the next video, \" for Step 2's multi-angle alternating close-up / "
            "full-model continuation.\n"
            "- For format=carousel: describe a cohesive 4-slide story showcasing the exact product "
            "(opening hook pose, full outfit styling, close-up product detail, confident stride), "
            "and populate \"slideTexts\" with 4 short, punchy on-slide overlay captions (4-9 words each) "
            "that make viewers swipe from Slide 1 through Slide 4.\n"
            "- For format=image: describe one crisp, scroll-stopping editorial photo showcasing the exact product.\n"
            "After writing '%1', reply with: done. If you cannot write files, output the JSON object directly.")
            .arg(planFileName, newPropsInstruction);

        _logProgress(tr("[Product %1/%2 — %3] Planning %4 diverse creative(s) with %5...")
            .arg(pIdx + 1).arg(products.size()).arg(productSummary).arg(generationsPerProduct)
            .arg(promptCli->getName()));

        CliRunResult planResult;
        planResult = co_await promptCli->runPrompt(planPrompt, planDir.absolutePath());
        if (m_batchCancelled)
        {
            break;
        }
        if ((!planResult.processStarted || planResult.exitCode != 0)
            && promptCli->classifyError(planResult.errorOutput) != CliErrorKind::Other)
        {
            hitHardStopError = true;
            hardStopReason = friendlyCliError(promptCli, planResult);
            pausedProductIdx = pIdx;
            pausedSlotIdx = firstSlotForProduct;
            break;
        }

        QFile planFile{planDir.absoluteFilePath(planFileName)};
        if (planFile.open(QIODevice::ReadOnly))
        {
            planObj = QJsonDocument::fromJson(planFile.readAll()).object();
        }
        if (planObj.isEmpty())
        {
            planObj = parseFirstJsonObject(planResult.output);
        }
        } // end if (hasNonStorySlot)

        // Auto-seed initial A/B properties when starting on a brand-new empty catalog
        if (catalogWasEmpty)
        {
            const QJsonArray newProps = planObj.value(QStringLiteral("newProperties")).toArray();
            for (const QJsonValue &npVal : newProps)
            {
                const QJsonObject npObj = npVal.toObject();
                const QString propName = npObj.value(QStringLiteral("property")).toString().trimmed();
                if (propName.isEmpty())
                {
                    continue;
                }
                const QModelIndex propIdx = m_properties->addProperty(propName, QStringLiteral("auto-bootstrap"));
                QList<QUuid> addedValIds;
                QList<QString> addedFragments;
                for (const QJsonValue &vEntry : npObj.value(QStringLiteral("values")).toArray())
                {
                    const QJsonObject vObj = vEntry.toObject();
                    const QString vName = vObj.value(QStringLiteral("name")).toString().trimmed();
                    const QString vFrag = vObj.value(QStringLiteral("fragment")).toString().trimmed();
                    if (!vName.isEmpty())
                    {
                        const QModelIndex valIdx = m_properties->addValue(
                            propIdx, vName, vFrag, QStringLiteral("auto-bootstrap"));
                        addedValIds << valIdx.data(TreeProperties::RoleId).toUuid();
                        addedFragments << vFrag;
                    }
                }
                if (!addedValIds.isEmpty())
                {
                    for (int s = 0; s < slotsForProduct.size(); ++s)
                    {
                        if (!slotsForProduct[s].allowsSceneProperties())
                        {
                            continue;
                        }
                        const int pick = s % addedValIds.size();
                        if (slotsForProduct[s].propertyConflictsWithCard(
                                propName, QString{}, addedFragments[pick]))
                        {
                            continue;
                        }
                        slotsForProduct[s].keptValueIds << addedValIds[pick];
                        PropertySampler::SampledValue sv;
                        sv.id = addedValIds[pick];
                        sv.propertyName = propName;
                        sv.promptFragment = addedFragments[pick];
                        slotsForProduct[s].sampledProps << sv;
                    }
                }
            }
        }

        QList<QPair<QString, QString>> productHookPool;
        for (const QJsonValue &hv : planObj.value(QStringLiteral("hooks")).toArray())
        {
            const QJsonObject ho = hv.toObject();
            const QString hk = ho.value(QStringLiteral("hook")).toString().trimmed();
            QString ds = ho.value(QStringLiteral("description")).toString().trimmed();
            if (hk.isEmpty())
            {
                continue;
            }
            if (m_hashtags)
            {
                ds = m_hashtags->optimizeDescriptionHashtags(ds, productCategory);
            }
            productHookPool << qMakePair(hk, ds);
        }

        QHash<int, QJsonObject> plannedBySlot;
        for (const QJsonValue &sv : planObj.value(QStringLiteral("slots")).toArray())
        {
            const QJsonObject so = sv.toObject();
            plannedBySlot.insert(so.value(QStringLiteral("slot")).toInt(-1), so);
        }

        static const QStringList kFallbackHookCats{
            QStringLiteral("curiosity"),
            QStringLiteral("transformation"),
            QStringLiteral("style_question"),
            QStringLiteral("direct_value"),
            QStringLiteral("contrarian")
        };

        for (int s = 0; s < slotsForProduct.size(); ++s)
        {
            auto &sl = slotsForProduct[s];
            const QJsonObject so = plannedBySlot.value(s);
            if (so.value(QStringLiteral("seasonalClash")).toBool(false) && !sl.reference.isEmpty())
            {
                const QString clashReason = so.value(QStringLiteral("seasonalClashReason")).toString().trimmed();
                _logProgress(tr("[Product %1/%2 · Slot %3] ⚠ Visual seasonal/weather clash in reference%4 — switching to season-appropriate setting.")
                    .arg(pIdx + 1).arg(products.size()).arg(s + 1)
                    .arg(clashReason.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(clashReason)));
                sl.reference = QJsonObject{};
                sl.referenceMediaPath.clear();
                sl.stagedPlanRefFrames.clear();
                const bool keepTwoStep = (sl.kind == GenerationJob::Video && sl.method && sl.method->isTwoStepVideoStrategy());
                const QString fallbackMethodId = keepTwoStep
                    ? QStringLiteral("two_step_reveal")
                    : QStringLiteral("editorial_ab");
                sl.method = InspirationAdaptationMethod::all().value(fallbackMethodId, nullptr);
                sl.strategy = fallbackMethodId;
                if (sl.sampledProps.isEmpty() && sl.allowsSceneProperties())
                {
                    for (const auto &sp : sampledVariants.value(s))
                    {
                        if (sl.propertyConflictsWithCard(sp.propertyName, sp.valueName, sp.promptFragment))
                        {
                            continue;
                        }
                        const QString propLow = sp.propertyName.trimmed().toLower();
                        const bool checkSilhouette = propLow.contains(QLatin1String("outfit"))
                            || propLow.contains(QLatin1String("wardrobe"))
                            || propLow.contains(QLatin1String("cloth"))
                            || propLow.contains(QLatin1String("dress"));
                        if (!InspirationAdaptationMethod::hasTextProductCompatibilityClash(
                                sp.valueName + QLatin1Char(' ') + sp.promptFragment,
                                productSeasonText,
                                currentSeasonDate,
                                nullptr,
                                checkSilhouette))
                        {
                            sl.sampledProps << sp;
                            sl.keptValueIds << sp.id;
                        }
                        else
                        {
                            for (int k = 0; k < sp.siblings.size(); ++k)
                            {
                                const auto &sib = sp.siblings.at((s + k) % sp.siblings.size());
                                if (sib.id == sp.id) continue;
                                if (sl.propertyConflictsWithCard(sp.propertyName, sib.name, sib.promptFragment)) continue;
                                if (!InspirationAdaptationMethod::hasTextProductCompatibilityClash(
                                        sib.name + QLatin1Char(' ') + sib.promptFragment,
                                        productSeasonText,
                                        currentSeasonDate,
                                        nullptr,
                                        checkSilhouette))
                                {
                                    PropertySampler::SampledValue swapped = sp;
                                    swapped.id = sib.id;
                                    swapped.valueName = sib.name;
                                    swapped.promptFragment = sib.promptFragment;
                                    sl.sampledProps << swapped;
                                    sl.keptValueIds << swapped.id;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            QString basePrompt = so.value(QStringLiteral("prompt")).toString().trimmed();
            if (basePrompt.isEmpty())
            {
                const QString refNotes = sl.reference.value(QStringLiteral("notes")).toString().trimmed();
                if (sl.kind == GenerationJob::Video)
                {
                    basePrompt = QStringLiteral(
                        "Generate a video: Smoothly animate the starting image with natural motion "
                        "and steady camera tracking showcasing %1%2")
                        .arg(productSummary,
                             refNotes.isEmpty() ? QString{} : QStringLiteral(" (%1)").arg(refNotes));
                }
                else if (sl.kind == GenerationJob::Slideshow)
                {
                    basePrompt = QStringLiteral(
                        "Cohesive 4-slide fashion-editorial carousel showcasing %1 across opening "
                        "pose, full outfit styling, crisp close-up product detail, and confident stride")
                        .arg(productSummary);
                }
                else
                {
                    basePrompt = QStringLiteral(
                        "Editorial social-media fashion photo showcasing %1 in sharp focus with "
                        "clean natural lighting")
                        .arg(productSummary);
                }
            }
            QStringList slotPropFragments;
            if (sl.allowsSceneProperties())
            {
                for (const auto &sp : sl.sampledProps)
                {
                    const QString frag = sp.promptFragment.trimmed();
                    if (!frag.isEmpty())
                    {
                        slotPropFragments << frag;
                    }
                }
            }
            InspirationAdaptationMethod::PromptContext finalizeCtx;
            finalizeCtx.productImageFile = planProdFile;
            finalizeCtx.productSummary = productSummary;
            finalizeCtx.referenceFrames = sl.stagedPlanRefFrames;
            finalizeCtx.referenceTitle = sl.reference.value(QStringLiteral("title")).toString();
            finalizeCtx.adaptationNotes = sl.reference.value(QStringLiteral("notes")).toString();
            const QJsonObject aiPickMeta = sl.reference.value(QStringLiteral("aiPicker")).toObject();
            const QString aiPostProcNote = aiPickMeta.value(QStringLiteral("postProcessInstruction")).toString().trimmed();
            if (!aiPostProcNote.isEmpty() && !aiPickMeta.value(QStringLiteral("postProcessed")).toBool(false))
            {
                finalizeCtx.adaptationNotes = finalizeCtx.adaptationNotes.isEmpty()
                    ? aiPostProcNote
                    : (finalizeCtx.adaptationNotes + QStringLiteral(". ") + aiPostProcNote);
            }
            if (!sl.creatorSearchMatch.visualDirective.isEmpty())
            {
                finalizeCtx.adaptationNotes = finalizeCtx.adaptationNotes.isEmpty()
                    ? sl.creatorSearchMatch.visualDirective
                    : (finalizeCtx.adaptationNotes + QStringLiteral(". ") + sl.creatorSearchMatch.visualDirective);
            }
            finalizeCtx.videoFormatLabel = videoFormatLabel;
            finalizeCtx.propertyFragments = slotPropFragments.join(QStringLiteral(". "));
            finalizeCtx.seasonalGuidance = productSeasonRule;

            if (sl.kind == GenerationJob::Video && sl.isMultiCameraViews10())
            {
                sl.prompt = InspirationAdaptationMethod::buildMultiCameraViewsVideoPrompt(
                    finalizeCtx, basePrompt, 10);
            }
            else if (sl.kind == GenerationJob::Video && sl.method)
            {
                sl.prompt = sl.method->finalizeVideoAnimationPrompt(basePrompt, finalizeCtx);
                if (sl.method->isTwoStepVideoStrategy())
                {
                    sl.step2Prompt = sl.method->finalizeSecondStepVideoPrompt(
                        so.value(QStringLiteral("step2Prompt")).toString(), finalizeCtx);
                }
            }
            else if (sl.method && sl.method->appendsPropertiesToVideoPrompt())
            {
                QStringList fullParts;
                if (!basePrompt.endsWith(QLatin1Char('.')))
                {
                    basePrompt += QLatin1Char('.');
                }
                fullParts << basePrompt;
                for (QString frag : slotPropFragments)
                {
                    if (!frag.endsWith(QLatin1Char('.'))) frag += QLatin1Char('.');
                    fullParts << frag;
                }
                sl.prompt = fullParts.join(QStringLiteral(" "));
            }
            else
            {
                sl.prompt = basePrompt;
            }

            sl.hook = so.value(QStringLiteral("hook")).toString().trimmed();
            sl.description = so.value(QStringLiteral("description")).toString().trimmed();
            for (const QJsonValue &stv : so.value(QStringLiteral("slideTexts")).toArray())
            {
                const QString st = stv.toString().trimmed();
                if (!st.isEmpty())
                {
                    sl.slideTexts << st;
                }
            }
            if (sl.hook.isEmpty() && !productHookPool.isEmpty())
            {
                const auto &poolPick = productHookPool[s % productHookPool.size()];
                sl.hook = poolPick.first;
                if (sl.description.isEmpty())
                {
                    sl.description = poolPick.second;
                }
            }
            if (sl.hook.isEmpty())
            {
                sl.hook = tr("Wait until you see how %1 styles").arg(
                    !productColor.isEmpty() ? productColor.toLower() : productTitle.left(28));
            }
            if (sl.description.isEmpty())
            {
                const QString tagWord = QString{productCategory.isEmpty() ? QStringLiteral("fashion") : productCategory}
                    .remove(QLatin1Char(' ')).toLower();
                sl.description = QStringLiteral("%1 — styled for effortless impact. #%2 #ootd #style")
                    .arg(productSummary, tagWord);
            }
            if (m_hashtags)
            {
                sl.description = m_hashtags->optimizeDescriptionHashtags(sl.description, productCategory);
            }
            sl.hookCategory = so.value(QStringLiteral("hookCategory")).toString().trimmed();
            if (sl.hookCategory.isEmpty())
            {
                sl.hookCategory = kFallbackHookCats[s % kFallbackHookCats.size()];
            }
            sl.comparisonAxis = so.value(QStringLiteral("comparisonAxis")).toString().trimmed();
            sl.comparisonPair = so.value(QStringLiteral("comparisonPair")).toString().trimmed();
            if (sl.comparisonPair.isEmpty())
            {
                sl.comparisonPair = SocialStatistics::extractComparisonPairKey(sl.hook, sl.comparisonAxis);
            }
            // Ensure every slot's hook/description is also represented in productHookPool
            bool alreadyInPool = false;
            for (const auto &hp : productHookPool)
            {
                if (hp.first.compare(sl.hook, Qt::CaseInsensitive) == 0)
                {
                    alreadyInPool = true;
                    break;
                }
            }
            if (!alreadyInPool)
            {
                productHookPool.append(qMakePair(sl.hook, sl.description));
            }
        }

        // Execute each planned slot unattended (resuming at firstSlotForProduct if paused earlier)
        for (int s = firstSlotForProduct; s < slotsForProduct.size() && !m_batchCancelled && !hitHardStopError && !reachedWindowCap; ++s)
        {
            if (!m_pendingVideoRegens.isEmpty() && !m_batchCancelled && !hitHardStopError)
            {
                bool hitRegenQuota = false;
                hitRegenQuota = co_await _drainPendingVideoRegenerations(&videoRouter, &hardStopReason);
                if (hitRegenQuota)
                {
                    hitHardStopError = true;
                    pausedProductIdx = pIdx;
                    pausedSlotIdx = s;
                    break;
                }
                if (m_batchCancelled)
                {
                    break;
                }
            }
            QJsonObject ckptSpec = batchSpec;
            if (maxThisRun > 0)
            {
                ckptSpec.insert(QStringLiteral("maxCreativesThisRun"), qMax(1, targetThisWindow - generatedThisCall));
            }
            _writeInFlightBatchCheckpoint(ckptSpec, pIdx, s, completedCreatives, totalCreatives);
            ++attemptedCreatives;
            auto &sl = slotsForProduct[s];

            const QDir slotStaging{baseStaging.absoluteFilePath(
                QStringLiteral("auto_slot_%1").arg(s + 1, 2, 10, QLatin1Char('0')))};
            QDir{}.mkpath(slotStaging.absolutePath());
            const QString slotCkptPath = slotStaging.absoluteFilePath(QStringLiteral("slot_checkpoint.json"));
            QJsonObject slotCkptObj;
            {
                QFile ckptFile{slotCkptPath};
                if (ckptFile.open(QIODevice::ReadOnly))
                {
                    slotCkptObj = QJsonDocument::fromJson(ckptFile.readAll()).object();
                }
            }
            if (!slotCkptObj.isEmpty())
            {
                const QString ckptStrategy = slotCkptObj.value(QStringLiteral("plannedStrategy")).toString();
                if (!ckptStrategy.isEmpty())
                {
                    if (const auto *ckptMethod = InspirationAdaptationMethod::all().value(ckptStrategy, nullptr))
                    {
                        sl.method = ckptMethod;
                        sl.strategy = ckptStrategy;
                    }
                }
                const QString ckptPrompt = slotCkptObj.value(QStringLiteral("plannedPrompt")).toString();
                if (!ckptPrompt.isEmpty())
                {
                    sl.prompt = ckptPrompt;
                }
                const QString ckptStep2Prompt = slotCkptObj.value(QStringLiteral("plannedStep2Prompt")).toString();
                if (!ckptStep2Prompt.isEmpty())
                {
                    sl.step2Prompt = ckptStep2Prompt;
                }
                const QString ckptHook = slotCkptObj.value(QStringLiteral("plannedHook")).toString();
                if (!ckptHook.isEmpty())
                {
                    sl.hook = ckptHook;
                }
                const QString ckptDesc = slotCkptObj.value(QStringLiteral("plannedDescription")).toString();
                if (!ckptDesc.isEmpty())
                {
                    sl.description = ckptDesc;
                }
            }

            const QString slotTag = tr("Auto %1/%2 · %3 · %4")
                .arg(attemptedCreatives)
                .arg(totalCreatives)
                .arg(productColor.isEmpty() ? productTitle.left(22) : productColor,
                     sl.formatName);

            QString snapErr;
            ResearchProject::snapshot(m_projects->projectDir(row), slotStaging, &snapErr);

            // Persist per-slot reference media copy if different from project default
            if (!sl.referenceMediaPath.isEmpty() && QFileInfo::exists(sl.referenceMediaPath))
            {
                const QString slotRefCopy = QStringLiteral("slot-reference.")
                    + QFileInfo{sl.referenceMediaPath}.suffix().toLower();
                QFile::copy(sl.referenceMediaPath, slotStaging.absoluteFilePath(slotRefCopy));
            }

            const QString stagedProdName = QStringLiteral("my_product.%1").arg(prodExt);
            const QString stagedProdPath = slotStaging.absoluteFilePath(stagedProdName);
            QFile::remove(stagedProdPath);
            QFile::copy(projectProductImg, stagedProdPath);

            QString refSceneName;
            if (!sl.referenceMediaPath.isEmpty() && QFileInfo::exists(sl.referenceMediaPath))
            {
                extractMediaFramesIntoDir(sl.referenceMediaPath, slotStaging,
                                          QStringLiteral("reference"), &refSceneName);
            }

            QStringList producedOutputs;
            QString slotUsedVideoGeneratorId;
            QString slotStep1VideoGeneratorId;
            int walkingMergedBeatCount = 0;
            bool imageKenBurnsWrapped = false;
            bool hasBakedImageText = false;
            QStringList slotCompanionProductIds;
            QString slotDerivation = QStringLiteral("original");
            QList<QUuid> slotSourceVideoIds;
            QStringList slotSourceWinnerShortCodes;
            QString slotWinnerCombinationKey;
            QString slotRemixMode;
            QList<int> slotUsedMcpIds;

            auto runFrameWithPolicyFallback = [&](QString fileName,
                                                  QString rawPrompt,
                                                  int basePrimaryTries) -> QCoro::Task<bool> {
                const QString targetPath = slotStaging.absoluteFilePath(fileName);
                if (QFileInfo::exists(targetPath) && QFileInfo{targetPath}.size() > 0)
                {
                    co_return true;
                }
                const bool canFallback = policyFallbackImgCli
                    && policyFallbackImgCli != imgCli
                    && policyFallbackImgCli->canGenImages()
                    && !imagePolicyFallbackExhausted;
                const int primaryTries = canFallback ? policyFallbackAfter : basePrimaryTries;
                for (int tryIdx = 1; tryIdx <= primaryTries && !m_batchCancelled; ++tryIdx)
                {
                    const QDateTime callStart = QDateTime::currentDateTime();
                    CliRunResult res;
                    res = co_await imgCli->runPrompt(rawPrompt, slotStaging.absolutePath());
                    if ((!res.processStarted || res.exitCode != 0)
                        && imgCli->classifyError(res.errorOutput) != CliErrorKind::Other)
                    {
                        hitHardStopError = true;
                        hardStopReason = friendlyCliError(imgCli, res);
                        pausedProductIdx = pIdx;
                        pausedSlotIdx = s;
                        co_return false;
                    }
                    if (res.processStarted && res.exitCode == 0
                        && recoverCliOutputFile(imgCli, callStart, fileName, targetPath, res.output))
                    {
                        co_return true;
                    }
                }
                if (!hitHardStopError && !m_batchCancelled && canFallback)
                {
                    _logProgress(tr("[%1] ⚠ %2 failed image '%3' %4 time(s) — switching automatically to %5 fallback!")
                        .arg(slotTag, imgCli->getName(), fileName)
                        .arg(primaryTries)
                        .arg(policyFallbackImgCli->getName()));
                    QString fbPrompt = rawPrompt;
                    const QString rasterMarker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER);
                    if (!fbPrompt.contains(rasterMarker))
                    {
                        fbPrompt = rasterMarker + QLatin1Char('\n') + fbPrompt;
                    }
                    const QDateTime fbStart = QDateTime::currentDateTime();
                    CliRunResult fbRes;
                    fbRes = co_await policyFallbackImgCli->runPrompt(fbPrompt, slotStaging.absolutePath());
                    if (fbRes.processStarted && fbRes.exitCode == 0
                        && recoverCliOutputFile(policyFallbackImgCli, fbStart, fileName, targetPath, fbRes.output))
                    {
                        _logProgress(tr("[%1] Image '%2' succeeded via %3 fallback!")
                            .arg(slotTag, fileName, policyFallbackImgCli->getName()));
                        co_return true;
                    }
                    const QString fbCombined = (fbRes.errorOutput + QLatin1Char('\n') + fbRes.output).trimmed();
                    if (isFallbackQuotaErrorText(policyFallbackImgCli, fbCombined))
                    {
                        imagePolicyFallbackExhausted = true;
                        _logProgress(tr("[%1] ⚠ %2 fallback quota/limit reached — disabling image fallback for remaining slots.")
                            .arg(slotTag, policyFallbackImgCli->getName()));
                    }
                }
                co_return false;
            };
            QStringList slotTwoWordProductTags;
            if (const int pidMcp = product.value(QStringLiteral("mcpProductId")).toInt(0); pidMcp > 0)
            {
                slotUsedMcpIds.append(pidMcp);
            }

            if (sl.kind == GenerationJob::StoryVideo)
            {
                // Full multi-shot storytelling pipeline using StoryPlanner + StoryProductionWorkflow
                // Persist story workspace under projects/<id>/stories/story_<id>/ so teaser-to-full
                // continuation from Step 2 survives staging cleanup and never collides across slots!
                const int storyOrdinal = (pIdx * slotsForProduct.size()) + s;
                const QString persistentStoryId = slotCkptObj.value(QStringLiteral("storyId")).toString().trimmed().isEmpty()
                    ? QUuid::createUuid().toString(QUuid::WithoutBraces).left(12)
                    : slotCkptObj.value(QStringLiteral("storyId")).toString().trimmed();
                const QString storyWorkDir = m_projects->projectDir(row).absoluteFilePath(
                    QStringLiteral("stories/story_%1").arg(persistentStoryId));
                QDir().mkpath(storyWorkDir);
                const QString storyManifestPath = QDir(storyWorkDir).absoluteFilePath(QStringLiteral("story_production.json"));

                // Save storyId into slot checkpoint so quota-pause resume picks up the exact same story workspace
                {
                    QJsonObject ckpt = slotCkptObj;
                    ckpt.insert(QStringLiteral("storyId"), persistentStoryId);
                    QSaveFile sf(slotCkptPath);
                    if (sf.open(QIODevice::WriteOnly))
                    {
                        sf.write(QJsonDocument(ckpt).toJson(QJsonDocument::Indented));
                        sf.commit();
                    }
                }

                const auto reviewers = WidgetStoryStudio::savedReviewClis(m_availableClis, promptCli);
                Storytelling::StoryProductionState storyState;
                const bool resumedStory = QFileInfo::exists(storyManifestPath)
                    && Storytelling::StoryProductionState::loadFromFile(storyManifestPath, &storyState);
                if (!resumedStory)
                {
                    storyState.storyId = persistentStoryId;
                    const auto allTpls = Storytelling::availableTemplates();
                    QString chosenTplId = storyTemplateId;
                    if ((chosenTplId.isEmpty() || chosenTplId == QLatin1String("mix")) && !allTpls.isEmpty())
                    {
                        chosenTplId = allTpls[storyOrdinal % allTpls.size()].id;
                    }
                    const auto tplInfo = Storytelling::templateById(chosenTplId);
                    storyState.templateId = tplInfo.id;
                    storyState.emotionalTerritory = tplInfo.emotionalTerritory;
                    storyState.primaryTransformation = tplInfo.primaryTransformation;
                    storyState.narrativeMechanism = tplInfo.narrativeMechanism;
                    storyState.teaserMode = storyTeaserMode;
                    storyState.videoFormatLabel = videoFormatLabel;

                    // Prefer Google Flow for multi-shot storytelling when available
                    const auto allGens = AbstractVideoGenerator::ALL_VIDEO_GENERATORS();
                    if (allGens.contains(QStringLiteral("google-flow-browser")))
                    {
                        storyState.generatorId = QStringLiteral("google-flow-browser");
                    }
                    else if (!videoRouter.activeGeneratorIds().isEmpty())
                    {
                        storyState.generatorId = videoRouter.activeGeneratorIds().first();
                    }

                    // Populate Production Bible with product's customized display name & effective price
                    const QString displayName = ResearchStore::productDisplayName(product);
                    const QString prodType = ResearchStore::productEffectiveType(product);
                    const QString priceText = ResearchStore::productFormattedPrice(product);
                    storyState.bible.productId = productId;
                    storyState.bible.productDisplayName = displayName.isEmpty() ? productTitle : displayName;
                    storyState.bible.productType = prodType.isEmpty() ? productCategory : prodType;
                    storyState.bible.productPriceText = priceText;
                    storyState.bible.productUrl = product.value(QStringLiteral("url")).toString().trimmed();
                    if (storyState.bible.productUrl.isEmpty())
                    {
                        storyState.bible.productUrl = product.value(QStringLiteral("productUrl")).toString().trimmed();
                    }
                    if (!projectProductImg.isEmpty() && QFileInfo::exists(projectProductImg))
                    {
                        storyState.bible.productImagePaths = {projectProductImg};
                    }

                    // Configure optional Pradize upgrade overlay (A/B test or explicit mode)
                    QString effectiveStyle = storyUpgradePolicy;
                    if (effectiveStyle == QLatin1String("ab_test"))
                    {
                        static const QStringList kAbCycle{
                            QStringLiteral("none"),
                            QStringLiteral("luxury_upgrade"),
                            QStringLiteral("luxury_gaming")
                        };
                        effectiveStyle = kAbCycle[storyOrdinal % kAbCycle.size()];
                    }
                    if (effectiveStyle == QLatin1String("none"))
                    {
                        storyState.upgradeOverlay.enabled = false;
                        storyState.upgradeOverlay.visualStyle = QStringLiteral("none");
                    }
                    else
                    {
                        storyState.upgradeOverlay = UpgradeOverlayComposer::UpgradeOverlaySpec::fromProduct(
                            product, effectiveStyle, storyShowPrice && !priceText.isEmpty());
                        storyState.upgradeOverlay.enabled = true;
                        if (storyState.upgradeOverlay.productName.isEmpty())
                        {
                            storyState.upgradeOverlay.productName = storyState.bible.productDisplayName;
                        }
                        if (storyState.upgradeOverlay.productType.isEmpty())
                        {
                            storyState.upgradeOverlay.productType = storyState.bible.productType;
                        }
                        if (storyState.upgradeOverlay.thumbnailPath.isEmpty() && QFileInfo::exists(projectProductImg))
                        {
                            storyState.upgradeOverlay.thumbnailPath = projectProductImg;
                        }
                    }

                    if (storyState.templateId == QLatin1String("dramabox_long_microdrama"))
                    {
                        // The legacy single-product fields omit the brand needed by the wardrobe editor.
                        auto featured = storyState.bible.effectiveFeaturedProducts();
                        if (!featured.isEmpty())
                            featured.first().brand = product.value(QStringLiteral("brand")).toString().trimmed();
                        storyState.bible.featuredProducts = featured;
                        storyState.userBrief = QStringLiteral(
                            "Write an original short drama about a woman who has been underestimated. "
                            "Give her a surprising way to turn the tables and a satisfying ending.");
                    }
                    else
                    {
                        storyState.userBrief = QStringLiteral(
                            "Create a compelling Pradize %1 vertical short story featuring \"%2\" (%3%4). "
                            "Keep shoe sizes completely out of the story. Focus on female aspiration, visual contrast, "
                            "and authentic product showcase.")
                            .arg(tplInfo.name,
                                 storyState.bible.productDisplayName,
                                 storyState.bible.productType,
                                 priceText.isEmpty() ? QString{} : QStringLiteral(", %1").arg(priceText));
                    }

                    _logProgress(tr("[%1] Planning %2 story (%3, overlay=%4)...")
                        .arg(slotTag, tplInfo.name,
                             storyTeaserMode ? tr("teaser ~30%") : tr("full"),
                             storyState.upgradeOverlay.enabled ? storyState.upgradeOverlay.visualStyle : QStringLiteral("none")));

                    const bool plannedOk = co_await Storytelling::StoryPlanner::planAndScoreStory(
                        storyState, promptCli, storyWorkDir,
                        [this, slotTag](const QString &m) {
                            _logProgress(QStringLiteral("[%1] %2").arg(slotTag, m));
                        }, {}, {}, reviewers.storyJury, [this]() { return m_batchCancelled; });
                    if (!plannedOk || storyState.shots.isEmpty())
                    {
                        _logProgress(tr("[%1] Unapproved screenplay. Skipping production.").arg(slotTag));
                        continue;
                    }
                    storyState.saveToFile(storyManifestPath);
                }
                else
                {
                    _logProgress(tr("[%1] Resuming existing story \"%2\" (%3 shots)...")
                        .arg(slotTag, storyState.title).arg(storyState.shots.size()));
                }

                if (m_batchCancelled)
                {
                    break;
                }

                Storytelling::StoryProductionWorkflow storyWf;
                m_activeStoryWorkflow = &storyWf;
                storyWf.setManifestPath(storyManifestPath);
                storyWf.setState(storyState);
                QString storyPauseReason;
                connect(&storyWf, &Storytelling::StoryProductionWorkflow::progress, this,
                        [this, slotTag](const QString &m) {
                            _logProgress(QStringLiteral("[%1] %2").arg(slotTag, m));
                        });
                connect(&storyWf, &Storytelling::StoryProductionWorkflow::paused, this,
                        [&storyPauseReason](const QString &reason) {
                            storyPauseReason = reason;
                        });

                const bool assetsOk = co_await storyWf.generateAssets(
                    storyWorkDir, imgCli, reviewers.visualQa, /*forceRegenerate=*/false);
                if (m_batchCancelled)
                {
                    m_activeStoryWorkflow.clear();
                    break;
                }
                if (!assetsOk && !storyPauseReason.isEmpty())
                {
                    const bool isQuota = (imgCli && imgCli->classifyError(storyPauseReason) != CliErrorKind::Other)
                        || storyPauseReason.contains(QLatin1String("quota"), Qt::CaseInsensitive)
                        || storyPauseReason.contains(QLatin1String("limit"), Qt::CaseInsensitive)
                        || storyPauseReason.contains(QLatin1String("login"), Qt::CaseInsensitive);
                    m_activeStoryWorkflow.clear();
                    if (isQuota)
                    {
                        hitHardStopError = true;
                        hardStopReason = storyPauseReason;
                        pausedProductIdx = pIdx;
                        pausedSlotIdx = s;
                        _logProgress(tr("[%1] ⚠ Story asset limit reached — pausing batch: %2")
                            .arg(slotTag, storyPauseReason));
                        break;
                    }
                    _logProgress(tr("[%1] Story assets paused: %2").arg(slotTag, storyPauseReason));
                    continue;
                }

                if (!assetsOk)
                {
                    m_activeStoryWorkflow.clear();
                    continue;
                }
                const bool prodOk = co_await storyWf.runProduction(
                    storyWorkDir, m_generationSettings, reviewers.visualQa, imgCli, storyTeaserMode);
                if (m_batchCancelled)
                {
                    m_activeStoryWorkflow.clear();
                    break;
                }
                if (!prodOk && !storyPauseReason.isEmpty())
                {
                    const bool isQuota = storyPauseReason.contains(QLatin1String("quota"), Qt::CaseInsensitive)
                        || storyPauseReason.contains(QLatin1String("limit"), Qt::CaseInsensitive)
                        || storyPauseReason.contains(QLatin1String("credit"), Qt::CaseInsensitive)
                        || storyPauseReason.contains(QLatin1String("sign in"), Qt::CaseInsensitive)
                        || storyPauseReason.contains(QLatin1String("login"), Qt::CaseInsensitive);
                    if (isQuota)
                    {
                        m_activeStoryWorkflow.clear();
                        hitHardStopError = true;
                        hardStopReason = storyPauseReason;
                        pausedProductIdx = pIdx;
                        pausedSlotIdx = s;
                        _logProgress(tr("[%1] ⚠ Story video limit reached — pausing batch: %2")
                            .arg(slotTag, storyPauseReason));
                        break;
                    }
                    _logProgress(tr("[%1] Story production paused/escalated: %2 (open Story Studio to review).")
                        .arg(slotTag, storyPauseReason));
                }

                if (!prodOk)
                {
                    m_activeStoryWorkflow.clear();
                    continue;
                }
                const QString outFile = QDir(storyWorkDir).absoluteFilePath(
                    storyTeaserMode ? QStringLiteral("assembled_teaser.mp4") : QStringLiteral("assembled_story.mp4"));
                const QString assembledPath = co_await storyWf.assembleVideo(storyWorkDir, outFile, storyTeaserMode);
                if (!assembledPath.isEmpty() && !storyWf.state().storyArc.isEmpty())
                {
                    const auto review = co_await storyWf.runColdAudienceReview(
                        storyWorkDir, reviewers.visualQa, storyTeaserMode ? 1 : 0, reviewers.storyJury);
                    if (!review.completed || !review.passed || m_batchCancelled)
                    {
                        _logProgress(tr("[%1] Story needs human review. %2").arg(slotTag, review.summary));
                        m_activeStoryWorkflow.clear();
                        continue;
                    }
                }
                const Storytelling::StoryProductionState finalStoryState = storyWf.state();
                m_activeStoryWorkflow.clear();

                if (assembledPath.isEmpty() || !QFileInfo::exists(assembledPath))
                {
                    _logProgress(tr("[%1] Story assembly produced no video (shots may need manual review in Story Studio).")
                        .arg(slotTag));
                    continue;
                }

                const QString storyShortCode = StoryVideoGenerationMethodUi::finalizeStoryCreative(
                    *this, row, projectId, assembledPath, finalStoryState,
                    storyTeaserMode ? QStringLiteral("part1") : QStringLiteral("full"));
                if (storyShortCode.isEmpty())
                {
                    _logProgress(tr("[%1] Failed to finalize assembled story video.").arg(slotTag));
                    continue;
                }
                // Record accountId into creative_dna.json alongside story telemetry
                {
                    const QDir gDir = m_projects->generationDir(row, storyShortCode, false);
                    const QString dnaPath = gDir.absoluteFilePath(QStringLiteral("creative_dna.json"));
                    QFile rf(dnaPath);
                    if (rf.open(QIODevice::ReadOnly))
                    {
                        QJsonObject dna = QJsonDocument::fromJson(rf.readAll()).object();
                        rf.close();
                        dna.insert(QStringLiteral("accountId"), accountId);
                        dna.insert(QStringLiteral("productId"), productId);
                        dna.insert(QStringLiteral("productTitle"), productTitle);
                        dna.insert(QStringLiteral("productColor"), productColor);
                        dna.insert(QStringLiteral("productCategory"), SocialStatistics::inferProductCategory(productTitle, productCategory));
                        ProductVideoIndex::applyProductFieldsToDna(dna, product);
                        QSaveFile sf(dnaPath);
                        if (sf.open(QIODevice::WriteOnly))
                        {
                            sf.write(QJsonDocument(dna).toJson(QJsonDocument::Indented));
                            sf.commit();
                        }
                    }
                }
                QFile::remove(slotCkptPath);

                ++completedCreatives;
                m_autoBatchCompleted = completedCreatives;
                if (m_progress.bar)
                {
                    m_progress.bar->setValue(completedCreatives);
                }
                _logProgress(tr("[%1] Saved Story %2 (%3/%4 complete).")
                    .arg(slotTag, storyShortCode).arg(completedCreatives).arg(totalCreatives));

                ++generatedThisCall;
                m_lastBatchGeneratedCount = generatedThisCall;
                if (maxThisRun > 0 && generatedThisCall >= targetThisWindow)
                {
                    const int linearDone = startLinearSlot + generatedThisCall;
                    const int nextProd = linearDone / qMax(1, generationsPerProduct);
                    const int nextSlot = linearDone % qMax(1, generationsPerProduct);
                    if (nextProd < products.size() && linearDone < totalCampaignSlots)
                    {
                        reachedWindowCap = true;
                        m_lastBatchReachedWindowCap = true;
                        m_lastBatchNextProductIndex = nextProd;
                        m_lastBatchNextSlotIndex = nextSlot;
                    }
                    else
                    {
                        reachedWindowCap = true;
                        m_lastBatchReachedWindowCap = false;
                        m_lastBatchNextProductIndex = 0;
                        m_lastBatchNextSlotIndex = 0;
                    }
                    break;
                }
                continue;
            }
            else if (sl.kind == GenerationJob::Video
                     && StrategySlotExecutor::handlesExecutionFormat(sl.cardExecutionFormat()))
            {
                QStringList variantPropHints;
                if (sl.allowsSceneProperties())
                {
                    for (const auto &sp : sl.sampledProps)
                    {
                        if (!sp.promptFragment.trimmed().isEmpty())
                        {
                            variantPropHints << sp.promptFragment.trimmed();
                        }
                    }
                }

                StrategySlotExecutor::Context execCtx;
                execCtx.card = sl.strategyCard;
                execCtx.primaryProduct = product;
                for (const QJsonValue &pv : products)
                {
                    execCtx.extraProducts.append(pv.toObject());
                }
                execCtx.mcpConfig = mcpCfg;
                execCtx.mcpEnabled = mcpEnabled;
                execCtx.workingDir = WorkingDirectoryManager::instance()->workingDir().absolutePath();
                execCtx.slotStagingDir = slotStaging.absolutePath();
                execCtx.slotTag = slotTag;
                execCtx.videoFormatLabel = videoFormatLabel;
                execCtx.variantDirection = variantPropHints.join(QStringLiteral("; "));
                execCtx.productSeasonRule = productSeasonRule;
                execCtx.productSummary = productSummary;
                execCtx.stagedProdPath = stagedProdPath;
                execCtx.stagedProdName = stagedProdName;
                execCtx.preferredCategory = SocialStatistics::inferProductCategory(productTitle, productCategory);
                execCtx.slotSeed = (pIdx * slotsForProduct.size()) + s + roundOrdinal * 7;
                execCtx.videosModel = m_videos;
                execCtx.winnerCriteria.minViews = 650;
                execCtx.winnerCriteria.minFemalePercent = 55.0;
                execCtx.logProgress = [this](const QString &msg) { _logProgress(msg); };
                execCtx.isCancelled = [this]() { return m_batchCancelled; };

                execCtx.generateImageFrame = [&](const QString &fileName, const QString &framePrompt) -> QCoro::Task<bool> {
                    QString effectivePrompt = framePrompt;
                    const QString rasterMarker = QString::fromLatin1(RASTER_IMAGE_PROMPT_MARKER);
                    if (!effectivePrompt.contains(rasterMarker))
                    {
                        effectivePrompt = rasterMarker + QLatin1Char('\n') + effectivePrompt;
                    }
                    if (!effectivePrompt.contains(fileName))
                    {
                        effectivePrompt += QStringLiteral(
                            "\nSave the result in the current working directory as exactly '%1'.\n"
                            "Do not modify the input files. Reply with just the output file name.")
                            .arg(fileName);
                    }
                    co_return co_await runFrameWithPolicyFallback(fileName, effectivePrompt, 2);
                };

                execCtx.generateVideoClip = [&](const StrategySlotExecutor::ClipGenRequest &creq)
                    -> QCoro::Task<StrategySlotExecutor::ClipGenResult> {
                    auto isQuotaErr = [](const VideoGenerationWorkflow *wf, const QString &err) {
                        return (wf && wf->quotaExceeded())
                            || err.contains(QStringLiteral("quota"), Qt::CaseInsensitive)
                            || err.contains(QStringLiteral("daily limit"), Qt::CaseInsensitive)
                            || err.contains(QStringLiteral("full capacity"), Qt::CaseInsensitive)
                            || err.contains(QStringLiteral("limit reached"), Qt::CaseInsensitive)
                            || err.contains(QStringLiteral("out of credits"), Qt::CaseInsensitive)
                            || err.contains(QStringLiteral("insufficient credits"), Qt::CaseInsensitive)
                            || err.contains(QStringLiteral("usage limit"), Qt::CaseInsensitive);
                    };
                    auto genDisplayName = [](const QString &genId) {
                        if (auto *gen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(genId))
                        {
                            return gen->getName();
                        }
                        return genId;
                    };
                    StrategySlotExecutor::ClipGenResult out;
                    QString currentGenId = creq.preferGemini
                        ? videoRouter.pickNextPreferring(QStringLiteral("gemini-browser"))
                        : videoRouter.pickNext();
                    while (!currentGenId.isEmpty() && !m_batchCancelled)
                    {
                        VideoGeneratorRouter::releaseOtherWorkersIfNeeded(currentGenId, m_generationSettings);
                        _logProgress(tr("[%1] %2 via %3...")
                            .arg(slotTag, creq.stepLabel, genDisplayName(currentGenId)));

                        VideoGenerationWorkflow::Request req;
                        req.generatorId = currentGenId;
                        req.prompt = ensureImperativeVideoPrefix(creq.prompt);
                        req.imagePath = creq.imagePath;
                        req.imageInputMode = AbstractVideoGenerator::ImageInputMode::ComposedStartFrame;
                        req.strictStartFrameContinuity = creq.strictStartFrameContinuity;
                        req.durationSec = qBound(3, creq.durationSec, 15);
                        req.outputDir = creq.outputDir;
                        req.contextSummary = creq.contextSummary;
                        req.videoFormatLabel = videoFormatLabel;
                        req.settings = m_generationSettings->settingsFor(currentGenId);
                        req.decisionCli = promptCli;
                        req.imageCli = imgCli;
                        _configurePolicyFallback(req, policyFallbackCliName, policyFallbackAfter,
                                                 imagePolicyFallbackExhausted ? nullptr : policyFallbackImgCli);
                        req.knownPitfalls = m_promptLessons->asPromptSection();
                        req.recordLesson = [this](const QString &lesson) {
                            m_promptLessons->addLesson(lesson);
                        };

                        auto workflow = std::make_unique<VideoGenerationWorkflow>();
                        if (m_progress.cancelBtn)
                        {
                            connect(m_progress.cancelBtn, &QPushButton::clicked,
                                    workflow.get(), &VideoGenerationWorkflow::cancel);
                        }
                        connect(workflow.get(), &VideoGenerationWorkflow::progress,
                                this, [this, slotTag](const QString &msg) {
                            _logProgress(QStringLiteral("[%1] %2").arg(slotTag, msg));
                        });

                        QString generatedVideoPath;
                        QString videoErr;
                        bool videoDone = false;
                        connect(workflow.get(), &VideoGenerationWorkflow::finished,
                                this, [&generatedVideoPath, &videoErr, &videoDone](const QString &vp, const QString &err) {
                            generatedVideoPath = vp;
                            videoErr = err;
                            videoDone = true;
                        });
                        workflow->start(req);
                        while (!videoDone)
                        {
                            if (m_batchCancelled) workflow->cancel();
                            co_await QCoro::sleepFor(std::chrono::milliseconds(50));
                        }

                        if (!generatedVideoPath.isEmpty() && QFileInfo::exists(generatedVideoPath))
                        {
                            out.videoPath = generatedVideoPath;
                            out.usedGeneratorId = currentGenId;
                            co_return out;
                        }
                        if (isQuotaErr(workflow.get(), videoErr) && !m_batchCancelled)
                        {
                            const QString prevName = genDisplayName(currentGenId);
                            const QString nextId = videoRouter.failOverFrom(currentGenId);
                            if (!nextId.isEmpty())
                            {
                                _logProgress(tr("[%1] ⚠ %2 quota reached — switching to %3 automatically!")
                                    .arg(slotTag, prevName, genDisplayName(nextId)));
                                currentGenId = nextId;
                                continue;
                            }
                            out.quotaExhausted = true;
                            out.error = videoErr.isEmpty() ? tr("%1 video limit reached.").arg(prevName) : videoErr;
                            co_return out;
                        }
                        out.error = videoErr.isEmpty() ? tr("no video produced") : videoErr;
                        co_return out;
                    }
                    co_return out;
                };

                const auto execRes = co_await StrategySlotExecutor::execute(execCtx);
                if (execRes.hitHardStopError)
                {
                    hitHardStopError = true;
                    hardStopReason = execRes.hardStopReason;
                    pausedProductIdx = pIdx;
                    pausedSlotIdx = s;
                    break;
                }
                if (!execRes.outputVideoPath.isEmpty() && QFileInfo::exists(execRes.outputVideoPath))
                {
                    producedOutputs << execRes.outputVideoPath;
                    if (!execRes.hook.isEmpty()) sl.hook = execRes.hook;
                    if (!execRes.description.isEmpty()) sl.description = execRes.description;
                    if (!execRes.usedVideoGeneratorId.isEmpty()) slotUsedVideoGeneratorId = execRes.usedVideoGeneratorId;
                    slotDerivation = execRes.derivation;
                    slotSourceVideoIds = execRes.sourceVideoIds;
                    slotSourceWinnerShortCodes = execRes.sourceWinnerShortCodes;
                    slotWinnerCombinationKey = execRes.winnerCombinationKey;
                    slotRemixMode = execRes.remixMode;
                    for (int mid : execRes.usedMcpIds)
                    {
                        if (mid > 0 && !slotUsedMcpIds.contains(mid)) slotUsedMcpIds.append(mid);
                    }
                    slotTwoWordProductTags = execRes.twoWordProductTags;
                }
                else if (!execRes.error.isEmpty())
                {
                    _logProgress(tr("[%1] Strategy '%2' skipped: %3")
                        .arg(slotTag, sl.cardExecutionFormat(), execRes.error));
                }
            }
            else if (sl.kind == GenerationJob::Video)
            {
                // Step 1: Unattended starting-frame generation + AI product-fidelity gate
                const QString swappedTarget = slotStaging.absoluteFilePath(GENERATED_IMAGE_NAME);
                const QString swappedBackup = swappedTarget + QStringLiteral(".prev");
                QString swapFixNote;
                bool haveStartingFrame = false;

                const int maxFidelityRounds = 2;
                const InspirationAdaptationMethod *slotMethod = sl.method
                    ? sl.method
                    : InspirationAdaptationMethod::all().value(
                          refSceneName.isEmpty() ? QStringLiteral("editorial_ab") : QStringLiteral("reference_swap"),
                          nullptr);

                QStringList variantPropHints;
                if (sl.allowsSceneProperties())
                {
                    for (const auto &sp : sl.sampledProps)
                    {
                        if (!sp.promptFragment.trimmed().isEmpty())
                        {
                            variantPropHints << sp.promptFragment.trimmed();
                        }
                    }
                }
                const QString variantDirection = variantPropHints.join(QStringLiteral("; "));

                auto writeSlotCheckpoint = [&](bool step0Done,
                                               bool step1Done,
                                               const QString &s1Video,
                                               const QString &s1ConvUrl,
                                               const QString &s1GenId = QString{}) {
                    QSaveFile sf{slotCkptPath};
                    if (sf.open(QIODevice::WriteOnly))
                    {
                        sf.write(QJsonDocument{QJsonObject{
                            {QStringLiteral("schemaVersion"), 1},
                            {QStringLiteral("plannedStrategy"), sl.strategy},
                            {QStringLiteral("plannedPrompt"), sl.prompt},
                            {QStringLiteral("plannedStep2Prompt"), sl.step2Prompt},
                            {QStringLiteral("plannedHook"), sl.hook},
                            {QStringLiteral("plannedDescription"), sl.description},
                            {QStringLiteral("step0Done"), step0Done},
                            {QStringLiteral("step1Done"), step1Done},
                            {QStringLiteral("step1Video"), s1Video},
                            {QStringLiteral("conversationUrl"), s1ConvUrl},
                            {QStringLiteral("step1GeneratorId"), s1GenId}
                        }}.toJson(QJsonDocument::Indented));
                        sf.commit();
                    }
                };

                if (slotCkptObj.value(QStringLiteral("step0Done")).toBool() && QFileInfo::exists(swappedTarget))
                {
                    haveStartingFrame = true;
                    _logProgress(tr("[%1] Reusing checkpointed starting frame from interrupted slot.").arg(slotTag));
                }

                const QString cardExecFormat = sl.cardExecutionFormat();
                const bool isBeliefOpposition = sl.isBeliefOpposition();
                const bool isOutfitUpgrade = sl.isOutfitUpgrade();
                const bool isWalkingOutfitUpgrade = sl.isWalkingOutfitUpgrade();
                const bool isMultiCameraViews10 = sl.isMultiCameraViews10();
                const bool isInspiringQuote = sl.isInspiringQuote();
                QStringList preHeroBeatImages; // Optional Beat-1/Beat-2 stills merged before the animated hero clip
                QStringList walkingBeatFrames; // Chained Beat 1..3 walking start frames for multi-short-clip merge
                const QStringList rawWalkingBeatActions = (isWalkingOutfitUpgrade && sl.strategyCard.stepActions.size() >= 3)
                    ? sl.strategyCard.stepActions
                    : QStringList{
                          QStringLiteral("Casual everyday walking base: relaxed straight-leg denim jeans and a simple fitted knit sweater while walking smoothly forward in OUR EXACT CATALOG HEELS/BOOTS."),
                          QStringLiteral("Mid-stride style upgrade: instant switch into tailored wide-leg wool trousers, a belted structured wool coat, and a sleek leather handbag on the EXACT SAME woman walking continuously in OUR EXACT CATALOG HEELS/BOOTS."),
                          QStringLiteral("Final luxury hero look: instant switch into a refined long fur-trimmed coat or sleek slit midi dress with delicate gold accents while striding confidently in OUR EXACT CATALOG HEELS/BOOTS.")
                      };
                QStringList walkingBeatActions;
                walkingBeatActions.reserve(rawWalkingBeatActions.size());
                for (const QString &rawBeat : rawWalkingBeatActions)
                {
                    walkingBeatActions << InspirationAdaptationMethod::adaptBeatActionForProduct(rawBeat, productSeasonText);
                }
                if (haveStartingFrame)
                {
                    if (isBeliefOpposition)
                    {
                        const QString existingA = slotStaging.absoluteFilePath(QStringLiteral("frame_a.png"));
                        if (QFileInfo::exists(existingA) && QFileInfo{existingA}.size() > 0)
                        {
                            preHeroBeatImages << existingA;
                        }
                    }
                    else if (isOutfitUpgrade)
                    {
                        for (const QString &stepFile : {QStringLiteral("upgrade_step_1.png"), QStringLiteral("upgrade_step_2.png")})
                        {
                            const QString existingStep = slotStaging.absoluteFilePath(stepFile);
                            if (QFileInfo::exists(existingStep) && QFileInfo{existingStep}.size() > 0)
                            {
                                preHeroBeatImages << existingStep;
                            }
                        }
                    }
                    else if (isWalkingOutfitUpgrade)
                    {
                        for (const QString &wf : {QStringLiteral("walk_beat_1.png"), QStringLiteral("walk_beat_2.png")})
                        {
                            const QString existingWalk = slotStaging.absoluteFilePath(wf);
                            if (QFileInfo::exists(existingWalk) && QFileInfo{existingWalk}.size() > 0)
                            {
                                walkingBeatFrames << existingWalk;
                            }
                        }
                    }
                }

                auto generateChainedFrame = [&](const QString &fileName, const QString &framePrompt) -> QCoro::Task<bool> {
                    co_return co_await runFrameWithPolicyFallback(fileName, framePrompt, 2);
                };

                if (!haveStartingFrame && !m_batchCancelled && isBeliefOpposition)
                {
                    _logProgress(tr("[%1] Belief Opposition — Generating Beat 1 ('Before') contrast frame...").arg(slotTag));
                    InspirationAdaptationMethod::PromptContext aCtx;
                    aCtx.productImageFile = stagedProdName;
                    aCtx.productSummary = productSummary;
                    aCtx.videoFormatLabel = videoFormatLabel;
                    aCtx.outputImageFile = QStringLiteral("frame_a.png");
                    aCtx.propertyFragments = variantDirection;
                    aCtx.seasonalGuidance = productSeasonRule;
                    const QString promptA = InspirationAdaptationMethod::buildBeliefOppositionFrameAPrompt(
                        aCtx, sl.strategyCard.beliefADirection);
                    const bool okA = co_await generateChainedFrame(QStringLiteral("frame_a.png"), promptA);
                    if (okA)
                    {
                        preHeroBeatImages << slotStaging.absoluteFilePath(QStringLiteral("frame_a.png"));
                    }
                }
                else if (!haveStartingFrame && !m_batchCancelled && isOutfitUpgrade)
                {
                    const QStringList steps = sl.strategyCard.stepActions.size() >= 3
                        ? sl.strategyCard.stepActions
                        : QStringList{
                              QStringLiteral("Basic everyday base outfit: plain dark straight-leg jeans, simple knit top, and basic flat shoes in a bright full-length boutique mirror."),
                              QStringLiteral("Add a tailored long wool coat, structured leather handbag, and delicate gold jewelry over the exact same base outfit."),
                              QStringLiteral("Swap the plain flat shoes for OUR EXACT CATALOG HEELS/BOOTS — elevated quiet-luxury silhouette.")
                          };
                    _logProgress(tr("[%1] Step-by-Step Outfit Upgrade — Generating Step 1 & Step 2 base frames...").arg(slotTag));
                    InspirationAdaptationMethod::PromptContext s1Ctx;
                    s1Ctx.productImageFile = stagedProdName;
                    s1Ctx.productSummary = productSummary;
                    s1Ctx.videoFormatLabel = videoFormatLabel;
                    s1Ctx.outputImageFile = QStringLiteral("upgrade_step_1.png");
                    s1Ctx.seasonalGuidance = productSeasonRule;
                    const bool okS1 = co_await generateChainedFrame(
                        QStringLiteral("upgrade_step_1.png"),
                        InspirationAdaptationMethod::buildOutfitUpgradeStepPrompt(s1Ctx, 1, 3, QString{}, steps[0]));
                    if (okS1 && !hitHardStopError && !m_batchCancelled)
                    {
                        preHeroBeatImages << slotStaging.absoluteFilePath(QStringLiteral("upgrade_step_1.png"));
                        InspirationAdaptationMethod::PromptContext s2Ctx = s1Ctx;
                        s2Ctx.outputImageFile = QStringLiteral("upgrade_step_2.png");
                        const bool okS2 = co_await generateChainedFrame(
                            QStringLiteral("upgrade_step_2.png"),
                            InspirationAdaptationMethod::buildOutfitUpgradeStepPrompt(
                                s2Ctx, 2, 3, QStringLiteral("upgrade_step_1.png"), steps[1]));
                        if (okS2)
                        {
                            preHeroBeatImages << slotStaging.absoluteFilePath(QStringLiteral("upgrade_step_2.png"));
                        }
                    }
                }
                else if (!haveStartingFrame && !m_batchCancelled && isWalkingOutfitUpgrade)
                {
                    _logProgress(tr("[%1] Quick Walking Clothing Upgrade — Generating Beat 1 & Beat 2 walking start frames...").arg(slotTag));
                    InspirationAdaptationMethod::PromptContext w1Ctx;
                    w1Ctx.productImageFile = stagedProdName;
                    w1Ctx.productSummary = productSummary;
                    w1Ctx.videoFormatLabel = videoFormatLabel;
                    w1Ctx.outputImageFile = QStringLiteral("walk_beat_1.png");
                    w1Ctx.propertyFragments = variantDirection;
                    w1Ctx.seasonalGuidance = productSeasonRule;
                    const bool okW1 = co_await generateChainedFrame(
                        QStringLiteral("walk_beat_1.png"),
                        InspirationAdaptationMethod::buildWalkingOutfitUpgradeFramePrompt(
                            w1Ctx, 1, 3, QString{}, walkingBeatActions[0]));
                    if (okW1 && !hitHardStopError && !m_batchCancelled)
                    {
                        walkingBeatFrames << slotStaging.absoluteFilePath(QStringLiteral("walk_beat_1.png"));
                        InspirationAdaptationMethod::PromptContext w2Ctx = w1Ctx;
                        w2Ctx.outputImageFile = QStringLiteral("walk_beat_2.png");
                        const bool okW2 = co_await generateChainedFrame(
                            QStringLiteral("walk_beat_2.png"),
                            InspirationAdaptationMethod::buildWalkingOutfitUpgradeFramePrompt(
                                w2Ctx, 2, 3, QStringLiteral("walk_beat_1.png"), walkingBeatActions[1]));
                        if (okW2)
                        {
                            walkingBeatFrames << slotStaging.absoluteFilePath(QStringLiteral("walk_beat_2.png"));
                        }
                    }
                }
                if (hitHardStopError || m_batchCancelled)
                {
                    break;
                }

                for (int round = 1; !haveStartingFrame && round <= maxFidelityRounds && !m_batchCancelled; ++round)
                {
                    _logProgress(tr("[%1] Step 1/2 — Generating starting frame via %2 (round %3/%4)...")
                        .arg(slotTag,
                             sl.useCardExecution && !cardExecFormat.isEmpty()
                                 ? cardExecFormat
                                 : (slotMethod ? slotMethod->name() : sl.strategy))
                        .arg(round)
                        .arg(maxFidelityRounds));

                    if (QFileInfo::exists(swappedTarget))
                    {
                        QFile::remove(swappedBackup);
                        QFile::rename(swappedTarget, swappedBackup);
                    }

                    InspirationAdaptationMethod::PromptContext stepCtx;
                    stepCtx.productImageFile = stagedProdName;
                    stepCtx.productSummary = productSummary;
                    stepCtx.referenceSceneFile = refSceneName;
                    stepCtx.referenceFrames = sl.stagedPlanRefFrames;
                    stepCtx.referenceTitle = sl.reference.value(QStringLiteral("title")).toString();
                    stepCtx.adaptationNotes = sl.reference.value(QStringLiteral("notes")).toString();
                    if (!sl.creatorSearchMatch.visualDirective.isEmpty())
                    {
                        stepCtx.adaptationNotes = stepCtx.adaptationNotes.isEmpty()
                            ? sl.creatorSearchMatch.visualDirective
                            : (stepCtx.adaptationNotes + QStringLiteral(". ") + sl.creatorSearchMatch.visualDirective);
                    }
                    stepCtx.videoFormatLabel = videoFormatLabel;
                    stepCtx.outputImageFile = GENERATED_IMAGE_NAME;
                    stepCtx.propertyFragments = variantDirection;
                    stepCtx.seasonalGuidance = productSeasonRule;
                    stepCtx.refinementFixNote = swapFixNote;

                    QString stepPrompt;
                    if (isBeliefOpposition && QFileInfo::exists(slotStaging.absoluteFilePath(QStringLiteral("frame_a.png"))))
                    {
                        stepPrompt = InspirationAdaptationMethod::buildBeliefOppositionFrameBPrompt(
                            stepCtx, QStringLiteral("frame_a.png"), sl.strategyCard.visualDirection);
                    }
                    else if (isOutfitUpgrade && !preHeroBeatImages.isEmpty())
                    {
                        const QString prevName = QFileInfo{preHeroBeatImages.last()}.fileName();
                        const QString finalAction = sl.strategyCard.stepActions.size() >= 3
                            ? sl.strategyCard.stepActions.last()
                            : QStringLiteral("Complete the upgrade with OUR EXACT CATALOG HEELS/BOOTS.");
                        stepPrompt = InspirationAdaptationMethod::buildOutfitUpgradeStepPrompt(
                            stepCtx, 3, 3, prevName, finalAction);
                    }
                    else if (isWalkingOutfitUpgrade && !walkingBeatFrames.isEmpty())
                    {
                        const QString prevName = QFileInfo{walkingBeatFrames.last()}.fileName();
                        stepPrompt = InspirationAdaptationMethod::buildWalkingOutfitUpgradeFramePrompt(
                            stepCtx, 3, 3, prevName, walkingBeatActions[2]);
                    }
                    else if (isInspiringQuote)
                    {
                        stepPrompt = InspirationAdaptationMethod::buildInspiringQuoteFramePrompt(
                            stepCtx, sl.strategyCard.visualDirection);
                    }
                    else
                    {
                        stepPrompt = slotMethod
                            ? slotMethod->buildVideoStartingFramePrompt(stepCtx)
                            : imageStepPrompt(DialogGenerationOptions::ImageMode::BootstrapImage,
                                              stagedProdName, videoFormatLabel, false,
                                              GENERATED_IMAGE_NAME);
                    }

                    const bool wroteFrame = co_await runFrameWithPolicyFallback(
                        GENERATED_IMAGE_NAME, stepPrompt, 3);
                    if (hitHardStopError || m_batchCancelled)
                    {
                        break;
                    }
                    if (!wroteFrame)
                    {
                        if (QFileInfo::exists(swappedBackup))
                        {
                            QFile::rename(swappedBackup, swappedTarget);
                            haveStartingFrame = true;
                        }
                        break;
                    }
                    QFile::remove(swappedBackup);
                    haveStartingFrame = true;

                    if (round >= maxFidelityRounds)
                    {
                        break;
                    }

                    // Automatic AI vision check across ALL video modes: verify our exact product design,
                    // clean frame, AND that any requested model/hair/wardrobe/scene overrides are already
                    // baked into generation_source.png (preventing 1-2s flashes of an un-updated model).
                    const QString stylingReq = !variantDirection.isEmpty()
                        ? QStringLiteral(" (3) Are ALL requested scene/model/styling properties (%1) already "
                                         "fully applied in '%2' with zero conflicting traits left over from the input photo(s)?")
                              .arg(variantDirection, GENERATED_IMAGE_NAME)
                        : QString{};
                    const QString verifyPrompt = QStringLiteral(
                        "You are an independent luxury women's fashion QA critic (ignore any producer intent).\n"
                        "Inspect '%1' (generated starting frame) against '%2' (our real product: %3) "
                        "in the current working directory.\n"
                        "Check ALL 5 strict pass/fail gates:\n"
                        "(1) Product fidelity: Does the featured product accurately match our exact real product "
                        "(silhouette, heel shape/height, straps, color/pattern)?\n"
                        "(2) Cleanliness & anatomy: Is the frame crisp and free of watermarks, social icons, text, and garbled anatomy?\n"
                        "%4"
                        "(4) Seasonal & footwear-weather coherence: %5\n"
                        "(5) Female-Gaze & Saveability Gate: Would a stylish woman SAVE this image for outfit/shopping inspiration "
                        "(wearable outfit pairing such as denim, tights, tailored coat, midi dress, handbag, or chic boutique/street/lounge setting)? "
                        "REJECT (ok=false) if it looks like male-gaze thirst-trap bait (rear-view micro-dress buttock focus facing an empty bedroom wall, "
                        "floor-up worm's-eye angle under a micro-hem, or fetish-coded bare-thigh posing with zero outfit context).\n"
                        "Reply with STRICT JSON only:\n"
                        "{\"ok\": true|false, \"femaleSaveable\": true|false, \"fix\": \"<concise fix instruction if ok is false>\"}")
                        .arg(GENERATED_IMAGE_NAME, stagedProdName, productSummary, stylingReq, productSeasonRule);
                    CliRunResult verifyRes;
                    verifyRes = co_await promptCli->runPrompt(verifyPrompt, slotStaging.absolutePath());
                    const QJsonObject vObj = parseFirstJsonObject(verifyRes.output);
                    const bool gateOk = vObj.isEmpty()
                        || (vObj.value(QStringLiteral("ok")).toBool(true)
                            && vObj.value(QStringLiteral("femaleSaveable")).toBool(true));
                    if (gateOk)
                    {
                        _logProgress(tr("[%1] AI quality gate passed on starting frame.").arg(slotTag));
                        break;
                    }
                    swapFixNote = vObj.value(QStringLiteral("fix")).toString().trimmed();
                    _logProgress(tr("[%1] AI quality gate requested refinement: %2")
                        .arg(slotTag, swapFixNote));
                }

                if (hitHardStopError || m_batchCancelled)
                {
                    break;
                }
                if (haveStartingFrame && !slotCkptObj.value(QStringLiteral("step0Done")).toBool())
                {
                    writeSlotCheckpoint(true, false, QString{}, QString{});
                }

                const QString frameToAnimate = haveStartingFrame ? swappedTarget : stagedProdPath;
                const bool isTwoStepVideo = slotMethod && slotMethod->isTwoStepVideoStrategy();

                auto isVideoQuotaFailure = [](const VideoGenerationWorkflow *wf, const QString &err) {
                    return (wf && wf->quotaExceeded())
                        || err.contains(QStringLiteral("quota"), Qt::CaseInsensitive)
                        || err.contains(QStringLiteral("daily limit"), Qt::CaseInsensitive)
                        || err.contains(QStringLiteral("full capacity"), Qt::CaseInsensitive)
                        || err.contains(QStringLiteral("limit reached"), Qt::CaseInsensitive)
                        || err.contains(QStringLiteral("out of credits"), Qt::CaseInsensitive)
                        || err.contains(QStringLiteral("insufficient credits"), Qt::CaseInsensitive)
                        || err.contains(QStringLiteral("usage limit"), Qt::CaseInsensitive);
                };

                auto generatorDisplayName = [](const QString &genId) {
                    if (auto *gen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(genId))
                    {
                        return gen->getName();
                    }
                    return genId;
                };

                auto extractLastFramePng = [](const QString &videoPath, const QString &outPngPath) -> bool {
                    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
                    if (ffmpeg.isEmpty() || videoPath.isEmpty() || !QFileInfo::exists(videoPath))
                    {
                        return false;
                    }
                    QFile::remove(outPngPath);
                    QProcess proc;
                    proc.start(ffmpeg, {
                        QStringLiteral("-y"),
                        QStringLiteral("-sseof"), QStringLiteral("-0.15"),
                        QStringLiteral("-i"), videoPath,
                        QStringLiteral("-frames:v"), QStringLiteral("1"),
                        outPngPath
                    });
                    return proc.waitForFinished(15000)
                        && proc.exitCode() == 0
                        && QFileInfo::exists(outPngPath)
                        && QFileInfo{outPngPath}.size() > 0;
                };

                if (isWalkingOutfitUpgrade && haveStartingFrame && !walkingBeatFrames.isEmpty())
                {
                    if (!walkingBeatFrames.contains(frameToAnimate))
                    {
                        walkingBeatFrames << frameToAnimate;
                    }
                }
                if (isTwoStepVideo)
                {
                    const QDir step1Dir{slotStaging.absoluteFilePath(QStringLiteral("two_step_1"))};
                    const QDir step2Dir{slotStaging.absoluteFilePath(QStringLiteral("two_step_2"))};
                    QDir{}.mkpath(step1Dir.absolutePath());
                    QDir{}.mkpath(step2Dir.absolutePath());

                    QString step1VideoPath;
                    QString step1ConvUrl;
                    QString step1Err;
                    QString step1GenId;

                    const QString ckptStep1Video = slotCkptObj.value(QStringLiteral("step1Video")).toString();
                    const QString ckptStep1Conv = slotCkptObj.value(QStringLiteral("conversationUrl")).toString();
                    const QString ckptStep1Gen = slotCkptObj.value(QStringLiteral("step1GeneratorId")).toString().trimmed();
                    if (slotCkptObj.value(QStringLiteral("step1Done")).toBool()
                        && !ckptStep1Video.isEmpty() && QFileInfo::exists(ckptStep1Video))
                    {
                        step1VideoPath = ckptStep1Video;
                        step1ConvUrl = ckptStep1Conv;
                        step1GenId = !ckptStep1Gen.isEmpty()
                            ? ckptStep1Gen
                            : videoRouter.pickNext();
                        _logProgress(tr("[%1] Reusing checkpointed Step 1 reveal video — resuming directly at Step 2...").arg(slotTag));
                    }
                    else
                    {
                        step1GenId = videoRouter.pickNext();
                        while (!step1GenId.isEmpty() && !m_batchCancelled)
                        {
                            step1VideoPath.clear();
                            step1ConvUrl.clear();
                            step1Err.clear();

                            VideoGeneratorRouter::releaseOtherWorkersIfNeeded(step1GenId, m_generationSettings);
                            _logProgress(tr("[%1] Video Step 1/2 (%2) — Slow-motion bottom-to-top close-up reveal...")
                                .arg(slotTag, generatorDisplayName(step1GenId)));

                            VideoGenerationWorkflow::Request req1;
                            req1.generatorId = step1GenId;
                            req1.prompt = ensureImperativeVideoPrefix(sl.prompt);
                            req1.imagePath = frameToAnimate;
                            req1.imageInputMode = haveStartingFrame
                                ? AbstractVideoGenerator::ImageInputMode::ComposedStartFrame
                                : AbstractVideoGenerator::ImageInputMode::SubjectReference;
                            req1.outputDir = step1Dir.absolutePath();
                            req1.contextSummary = QStringLiteral("%1 — Step 1 slow-mo bottom-to-top reveal (%2)").arg(productSummary, sl.hook);
                            req1.videoFormatLabel = videoFormatLabel;
                            req1.settings = m_generationSettings->settingsFor(step1GenId);
                            req1.settings.insert(QStringLiteral("keepConversation"), true);
                            req1.chatMode = QStringLiteral("fresh");
                            req1.messageAction = QStringLiteral("new");
                            req1.decisionCli = promptCli;
                            req1.imageCli = imgCli;
                            _configurePolicyFallback(req1, policyFallbackCliName, policyFallbackAfter,
                                                     imagePolicyFallbackExhausted ? nullptr : policyFallbackImgCli);
                            req1.knownPitfalls = m_promptLessons->asPromptSection();
                            req1.recordLesson = [this](const QString &lesson) {
                                m_promptLessons->addLesson(lesson);
                            };

                            auto workflow1 = std::make_unique<VideoGenerationWorkflow>();
                            if (m_progress.cancelBtn)
                            {
                                connect(m_progress.cancelBtn, &QPushButton::clicked,
                                        workflow1.get(), &VideoGenerationWorkflow::cancel);
                            }
                            connect(workflow1.get(), &VideoGenerationWorkflow::progress,
                                    this, [this, slotTag](const QString &msg) {
                                _logProgress(QStringLiteral("[%1 · Step 1/2] %2").arg(slotTag, msg));
                            });

                            bool step1Done = false;
                            connect(workflow1.get(), &VideoGenerationWorkflow::finished,
                                    this, [&step1VideoPath, &step1Err, &step1Done](const QString &vp, const QString &err) {
                                step1VideoPath = vp;
                                step1Err = err;
                                step1Done = true;
                            });

                            workflow1->start(req1);
                            while (!step1Done)
                            {
                                if (m_batchCancelled)
                                {
                                    workflow1->cancel();
                                }
                                co_await QCoro::sleepFor(std::chrono::milliseconds(50));
                            }

                            step1ConvUrl = workflow1->lastConversationUrl();
                            if (!step1VideoPath.isEmpty() && QFileInfo::exists(step1VideoPath) && !m_batchCancelled)
                            {
                                writeSlotCheckpoint(haveStartingFrame, true, step1VideoPath, step1ConvUrl, step1GenId);
                                break;
                            }

                            const QVariantMap baseVidSettings = m_generationSettings->settingsFor(step1GenId);
                            if (!step1ConvUrl.isEmpty() && baseVidSettings.value(QStringLiteral("deleteChatOnFinish"), true).toBool())
                            {
                                if (auto *vGen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(step1GenId))
                                {
                                    co_await vGen->deleteConversation(step1ConvUrl, baseVidSettings);
                                }
                            }

                            if (isVideoQuotaFailure(workflow1.get(), step1Err) && !m_batchCancelled)
                            {
                                const QString prevGenName = generatorDisplayName(step1GenId);
                                const QString nextGenId = videoRouter.failOverFrom(step1GenId);
                                if (!nextGenId.isEmpty())
                                {
                                    _logProgress(tr("[%1] ⚠ %2 quota reached on Step 1 — switching to %3 automatically!")
                                        .arg(slotTag, prevGenName, generatorDisplayName(nextGenId)));
                                    step1GenId = nextGenId;
                                    continue;
                                }
                                hitHardStopError = true;
                                hardStopReason = step1Err.isEmpty()
                                    ? tr("%1 video limit reached.").arg(prevGenName)
                                    : step1Err;
                                pausedProductIdx = pIdx;
                                pausedSlotIdx = s;
                                _logProgress(tr("[%1] ⚠ Video limit reached on Step 1 across all active backends — pausing batch here (%2/%3 saved, resumable later): %4")
                                    .arg(slotTag).arg(completedCreatives).arg(totalCreatives).arg(hardStopReason));
                                break;
                            }
                            _logProgress(tr("[%1] 2-step video failed at Step 1: %2")
                                .arg(slotTag, step1Err.isEmpty() ? tr("no video produced") : step1Err));
                            break;
                        }
                    }

                    slotStep1VideoGeneratorId = step1GenId;

                    if (hitHardStopError)
                    {
                        break;
                    }

                    if (!step1VideoPath.isEmpty() && QFileInfo::exists(step1VideoPath) && !m_batchCancelled)
                    {
                        InspirationAdaptationMethod::PromptContext s2Ctx;
                        s2Ctx.productImageFile = stagedProdName;
                        s2Ctx.productSummary = productSummary;
                        s2Ctx.videoFormatLabel = videoFormatLabel;
                        const QString step2PromptText = sl.step2Prompt.isEmpty()
                            ? slotMethod->finalizeSecondStepVideoPrompt(QString{}, s2Ctx)
                            : sl.step2Prompt;

                        QString step2GenId = (!step1GenId.isEmpty() && !videoRouter.isExhausted(step1GenId))
                            ? step1GenId
                            : videoRouter.pickNext();
                        QString step2VideoPath;
                        QString step2Err;
                        QString nativeMergedPath;

                        while (!step2GenId.isEmpty() && !m_batchCancelled)
                        {
                            step2VideoPath.clear();
                            step2Err.clear();
                            nativeMergedPath.clear();

                            const bool sameBackendAsStep1 = (!step1GenId.isEmpty() && step2GenId == step1GenId);
                            VideoGeneratorRouter::releaseOtherWorkersIfNeeded(step2GenId, m_generationSettings);

                            VideoGenerationWorkflow::Request req2;
                            req2.generatorId = step2GenId;
                            req2.prompt = ensureImperativeVideoPrefix(step2PromptText);
                            req2.outputDir = step2Dir.absolutePath();
                            req2.contextSummary = QStringLiteral("%1 — Step 2 alternating close-up & full-body views (%2)").arg(productSummary, sl.hook);
                            req2.videoFormatLabel = videoFormatLabel;
                            req2.settings = m_generationSettings->settingsFor(step2GenId);
                            req2.decisionCli = promptCli;
                            req2.imageCli = nullptr;
                            _configurePolicyFallback(req2, policyFallbackCliName, policyFallbackAfter, nullptr);
                            req2.knownPitfalls = m_promptLessons->asPromptSection();
                            req2.recordLesson = [this](const QString &lesson) {
                                m_promptLessons->addLesson(lesson);
                            };

                            if (sameBackendAsStep1)
                            {
                                _logProgress(tr("[%1] Video Step 2/2 (%2) — Alternating close-up & full-model camera views in same chat...")
                                    .arg(slotTag, generatorDisplayName(step2GenId)));
                                req2.imagePath.clear(); // Zero image upload in Step 2 preserves scene continuity
                                req2.chatMode = QStringLiteral("conversation");
                                req2.messageAction = QStringLiteral("new");
                                req2.conversationUrl = step1ConvUrl;
                                req2.multiVideoContinuation = true;
                                req2.previousStepVideoPath = step1VideoPath;
                            }
                            else
                            {
                                // Cross-backend failover on Step 2: seed the fallback backend
                                // with Step 1's last frame so visual continuity is preserved.
                                const QString bridgedFrame = step2Dir.absoluteFilePath(QStringLiteral("step1_last_frame.png"));
                                req2.imagePath = extractLastFramePng(step1VideoPath, bridgedFrame)
                                    ? bridgedFrame
                                    : frameToAnimate;
                                req2.imageInputMode = AbstractVideoGenerator::ImageInputMode::ComposedStartFrame;
                                req2.chatMode = QStringLiteral("fresh");
                                req2.messageAction = QStringLiteral("new");
                                req2.conversationUrl.clear();
                                req2.multiVideoContinuation = false;
                                req2.previousStepVideoPath.clear();
                                _logProgress(tr("[%1] Video Step 2/2 (%2) — Cross-backend continuation from Step 1's last frame...")
                                    .arg(slotTag, generatorDisplayName(step2GenId)));
                            }

                            auto workflow2 = std::make_unique<VideoGenerationWorkflow>();
                            if (m_progress.cancelBtn)
                            {
                                connect(m_progress.cancelBtn, &QPushButton::clicked,
                                        workflow2.get(), &VideoGenerationWorkflow::cancel);
                            }
                            connect(workflow2.get(), &VideoGenerationWorkflow::progress,
                                    this, [this, slotTag](const QString &msg) {
                                _logProgress(QStringLiteral("[%1 · Step 2/2] %2").arg(slotTag, msg));
                            });

                            bool step2Done = false;
                            connect(workflow2.get(), &VideoGenerationWorkflow::finished,
                                    this, [&step2VideoPath, &step2Err, &step2Done](const QString &vp, const QString &err) {
                                step2VideoPath = vp;
                                step2Err = err;
                                step2Done = true;
                            });

                            workflow2->start(req2);
                            while (!step2Done)
                            {
                                if (m_batchCancelled)
                                {
                                    workflow2->cancel();
                                }
                                co_await QCoro::sleepFor(std::chrono::milliseconds(50));
                            }

                            const QString finalConvUrl = !workflow2->lastConversationUrl().isEmpty()
                                ? workflow2->lastConversationUrl()
                                : (sameBackendAsStep1 ? step1ConvUrl : QString{});
                            if (!finalConvUrl.isEmpty() && req2.settings.value(QStringLiteral("deleteChatOnFinish"), true).toBool())
                            {
                                if (auto *vGen = AbstractVideoGenerator::ALL_VIDEO_GENERATORS().value(step2GenId))
                                {
                                    co_await vGen->deleteConversation(finalConvUrl, req2.settings);
                                }
                            }

                            if (!step2VideoPath.isEmpty() && QFileInfo::exists(step2VideoPath))
                            {
                                nativeMergedPath = workflow2->nativeMergedVideoPath();
                                slotUsedVideoGeneratorId = step2GenId;
                                break;
                            }

                            if (isVideoQuotaFailure(workflow2.get(), step2Err) && !m_batchCancelled)
                            {
                                const QString prevGenName = generatorDisplayName(step2GenId);
                                const QString nextGenId = videoRouter.failOverFrom(step2GenId);
                                if (!nextGenId.isEmpty())
                                {
                                    _logProgress(tr("[%1] ⚠ %2 quota reached on Step 2 — switching to %3 automatically!")
                                        .arg(slotTag, prevGenName, generatorDisplayName(nextGenId)));
                                    step2GenId = nextGenId;
                                    continue;
                                }
                                hitHardStopError = true;
                                hardStopReason = step2Err.isEmpty()
                                    ? tr("%1 video limit reached.").arg(prevGenName)
                                    : step2Err;
                                pausedProductIdx = pIdx;
                                pausedSlotIdx = s;
                                _logProgress(tr("[%1] ⚠ Video limit reached on Step 2 across all active backends — pausing batch here (%2/%3 saved, resumable later): %4")
                                    .arg(slotTag).arg(completedCreatives).arg(totalCreatives).arg(hardStopReason));
                                break;
                            }
                            _logProgress(tr("[%1] 2-step video failed at Step 2: %2")
                                .arg(slotTag, step2Err.isEmpty() ? tr("no video produced") : step2Err));
                            break;
                        }

                        if (hitHardStopError)
                        {
                            break;
                        }

                        if (!step2VideoPath.isEmpty() && QFileInfo::exists(step2VideoPath))
                        {
                            const QDir takesBackupDir{slotStaging.absoluteFilePath(QStringLiteral("takes"))};
                            QDir{}.mkpath(takesBackupDir.absolutePath());
                            QFile::copy(step1VideoPath, takesBackupDir.absoluteFilePath(QStringLiteral("01_step1_reveal.mp4")));
                            QFile::copy(step2VideoPath, takesBackupDir.absoluteFilePath(QStringLiteral("02_step2_angles.mp4")));

                            const QString finalVideoPath = slotStaging.absoluteFilePath(QStringLiteral("final_video.mp4"));
                            QFile::remove(finalVideoPath);
                            if (!nativeMergedPath.isEmpty() && QFileInfo::exists(nativeMergedPath))
                            {
                                _logProgress(tr("[%1] Using native merged 2-step video (prefix verified, lossless).").arg(slotTag));
                                if (QFile::copy(nativeMergedPath, finalVideoPath))
                                {
                                    producedOutputs << finalVideoPath;
                                }
                            }
                            if (producedOutputs.isEmpty())
                            {
                                _logProgress(tr("[%1] Merging Step 1 + Step 2 clips into final video...").arg(slotTag));
                                const QStringList clipsToMerge{step1VideoPath, step2VideoPath};
                                const std::function<bool()> alwaysCurrent{};
                                VideoClipProcessing::Result mergeRes;
                                mergeRes = co_await VideoClipProcessing::merge(
                                    clipsToMerge, finalVideoPath, alwaysCurrent);
                                if (mergeRes.error.isEmpty() && QFileInfo::exists(mergeRes.path))
                                {
                                    producedOutputs << mergeRes.path;
                                }
                                else
                                {
                                    _logProgress(tr("[%1] Could not merge 2-step clips: %2").arg(slotTag, mergeRes.error));
                                }
                            }
                        }
                    }
                }
                else if (isWalkingOutfitUpgrade && walkingBeatFrames.size() >= 2)
                {
                    // Quick Walking Clothing Upgrade: animate each chained walking beat as a short
                    // live-motion clip, trim each beat cleanly (~2.0s, ~2.0s, ~2.8s), and merge into
                    // one punchy ~6.8s video instead of sluggish 10s+10s clips or static still intros!
                    const int totalBeats = walkingBeatFrames.size();
                    QStringList trimmedBeatClips;
                    const QDir takesBackupDir{slotStaging.absoluteFilePath(QStringLiteral("takes"))};
                    QDir{}.mkpath(takesBackupDir.absolutePath());

                    for (int bi = 0; bi < totalBeats && !m_batchCancelled && !hitHardStopError; ++bi)
                    {
                        const double beatTrimSec = (bi + 1 < totalBeats) ? 2.0 : 2.8;
                        const QString cachedTrimPath = slotStaging.absoluteFilePath(
                            QStringLiteral("walk_beat_%1_trimmed.mp4").arg(bi + 1));
                        if (QFileInfo::exists(cachedTrimPath) && QFileInfo{cachedTrimPath}.size() > 0)
                        {
                            _logProgress(tr("[%1 · Walk Beat %2/%3] Reusing checkpointed short clip (%4s).")
                                .arg(slotTag).arg(bi + 1).arg(totalBeats).arg(QString::number(beatTrimSec, 'f', 1)));
                            trimmedBeatClips << cachedTrimPath;
                            continue;
                        }

                        QString beatGenId = videoRouter.pickNext();
                        QString beatRawPath;
                        QString beatErr;
                        while (!beatGenId.isEmpty() && !m_batchCancelled)
                        {
                            VideoGeneratorRouter::releaseOtherWorkersIfNeeded(beatGenId, m_generationSettings);
                            _logProgress(tr("[%1 · Walk Beat %2/%3] Animating short live-motion walking clip with %4...")
                                .arg(slotTag).arg(bi + 1).arg(totalBeats).arg(generatorDisplayName(beatGenId)));

                            InspirationAdaptationMethod::PromptContext vCtx;
                            vCtx.productSummary = productSummary;
                            vCtx.seasonalGuidance = productSeasonRule;
                            const QString beatAction = walkingBeatActions.value(bi);

                            VideoGenerationWorkflow::Request beatReq;
                            beatReq.generatorId = beatGenId;
                            beatReq.prompt = InspirationAdaptationMethod::buildWalkingOutfitUpgradeVideoPrompt(
                                vCtx, bi + 1, totalBeats, beatAction, sl.prompt);
                            beatReq.imagePath = walkingBeatFrames[bi];
                            beatReq.imageInputMode = AbstractVideoGenerator::ImageInputMode::ComposedStartFrame;
                            beatReq.strictStartFrameContinuity = true;
                            beatReq.durationSec = 4; // Short live-motion beat; trimmed to 2.0-2.8s below
                            const QDir beatOutDir{slotStaging.absoluteFilePath(
                                QStringLiteral("walk_beat_%1").arg(bi + 1))};
                            QDir{}.mkpath(beatOutDir.absolutePath());
                            beatReq.outputDir = beatOutDir.absolutePath();
                            beatReq.contextSummary = QStringLiteral("%1 — Walk Beat %2/%3")
                                .arg(productSummary).arg(bi + 1).arg(totalBeats);
                            beatReq.videoFormatLabel = videoFormatLabel;
                            beatReq.settings = m_generationSettings->settingsFor(beatGenId);
                            beatReq.decisionCli = promptCli;
                            beatReq.imageCli = imgCli;
                            _configurePolicyFallback(beatReq, policyFallbackCliName, policyFallbackAfter,
                                                     imagePolicyFallbackExhausted ? nullptr : policyFallbackImgCli);
                            beatReq.knownPitfalls = m_promptLessons->asPromptSection();
                            beatReq.recordLesson = [this](const QString &lesson) {
                                m_promptLessons->addLesson(lesson);
                            };

                            auto beatWf = std::make_unique<VideoGenerationWorkflow>();
                            if (m_progress.cancelBtn)
                            {
                                connect(m_progress.cancelBtn, &QPushButton::clicked,
                                        beatWf.get(), &VideoGenerationWorkflow::cancel);
                            }
                            connect(beatWf.get(), &VideoGenerationWorkflow::progress,
                                    this, [this, slotTag, bi, totalBeats](const QString &msg) {
                                _logProgress(QStringLiteral("[%1 · Walk %2/%3] %4")
                                    .arg(slotTag).arg(bi + 1).arg(totalBeats).arg(msg));
                            });

                            bool beatDone = false;
                            beatRawPath.clear();
                            beatErr.clear();
                            connect(beatWf.get(), &VideoGenerationWorkflow::finished,
                                    this, [&beatRawPath, &beatErr, &beatDone](const QString &vp, const QString &err) {
                                beatRawPath = vp;
                                beatErr = err;
                                beatDone = true;
                            });

                            beatWf->start(beatReq);
                            while (!beatDone)
                            {
                                if (m_batchCancelled)
                                {
                                    beatWf->cancel();
                                }
                                co_await QCoro::sleepFor(std::chrono::milliseconds(50));
                            }

                            if (!beatRawPath.isEmpty() && QFileInfo::exists(beatRawPath))
                            {
                                slotUsedVideoGeneratorId = beatGenId;
                                break;
                            }
                            if (isVideoQuotaFailure(beatWf.get(), beatErr) && !m_batchCancelled)
                            {
                                const QString prevGenName = generatorDisplayName(beatGenId);
                                const QString nextGenId = videoRouter.failOverFrom(beatGenId);
                                if (!nextGenId.isEmpty())
                                {
                                    _logProgress(tr("[%1 · Walk %2/%3] ⚠ %4 quota reached — switching to %5!")
                                        .arg(slotTag).arg(bi + 1).arg(totalBeats).arg(prevGenName, generatorDisplayName(nextGenId)));
                                    beatGenId = nextGenId;
                                    continue;
                                }
                                hitHardStopError = true;
                                hardStopReason = beatErr.isEmpty()
                                    ? tr("%1 video limit reached.").arg(prevGenName)
                                    : beatErr;
                                pausedProductIdx = pIdx;
                                pausedSlotIdx = s;
                                break;
                            }
                            _logProgress(tr("[%1 · Walk %2/%3] Beat clip failed: %4")
                                .arg(slotTag).arg(bi + 1).arg(totalBeats)
                                .arg(beatErr.isEmpty() ? tr("no video produced") : beatErr));
                            break;
                        }

                        if (!beatRawPath.isEmpty() && QFileInfo::exists(beatRawPath) && !m_batchCancelled)
                        {
                            const auto trimRes = co_await VideoClipProcessing::trimHead(beatRawPath, beatTrimSec);
                            const QString chosenClip = (trimRes.error.isEmpty() && QFileInfo::exists(trimRes.path))
                                ? trimRes.path
                                : beatRawPath;
                            QFile::remove(cachedTrimPath);
                            QFile::copy(chosenClip, cachedTrimPath);
                            const QString takeBackup = takesBackupDir.absoluteFilePath(
                                QStringLiteral("%1_walk_beat%2.mp4").arg(bi + 1, 2, 10, QLatin1Char('0')).arg(bi + 1));
                            QFile::remove(takeBackup);
                            QFile::copy(chosenClip, takeBackup);
                            trimmedBeatClips << (QFileInfo::exists(cachedTrimPath) ? cachedTrimPath : chosenClip);
                        }
                    }

                    if (!hitHardStopError && !m_batchCancelled)
                    {
                        if (trimmedBeatClips.size() >= 2)
                        {
                            const QString finalVideoPath = slotStaging.absoluteFilePath(QStringLiteral("final_video.mp4"));
                            QFile::remove(finalVideoPath);
                            _logProgress(tr("[%1] Merging %2 short walking outfit-upgrade clips into quick-cut final_video.mp4...")
                                .arg(slotTag).arg(trimmedBeatClips.size()));
                            const std::function<bool()> alwaysCurrent{};
                            const auto mergeRes = co_await VideoClipProcessing::merge(
                                trimmedBeatClips, finalVideoPath, alwaysCurrent);
                            if (mergeRes.error.isEmpty() && QFileInfo::exists(mergeRes.path))
                            {
                                walkingMergedBeatCount = trimmedBeatClips.size();
                                producedOutputs << mergeRes.path;
                            }
                            else
                            {
                                _logProgress(tr("[%1] Could not merge walking upgrade clips (%2); falling back to hero beat.")
                                    .arg(slotTag, mergeRes.error));
                                producedOutputs << trimmedBeatClips.last();
                            }
                        }
                        else if (trimmedBeatClips.size() == 1)
                        {
                            producedOutputs << trimmedBeatClips.first();
                        }
                    }
                }
                else
                {
                    QString currentGenId = isMultiCameraViews10
                        ? videoRouter.pickNextPreferring(QStringLiteral("gemini-browser"))
                        : videoRouter.pickNext();
                    while (!currentGenId.isEmpty() && !m_batchCancelled)
                    {
                        VideoGeneratorRouter::releaseOtherWorkersIfNeeded(currentGenId, m_generationSettings);
                        _logProgress(tr("[%1] Step 2/2 — Animating frame into %2 with %3...")
                            .arg(slotTag,
                                 isMultiCameraViews10 ? tr("10-camera-views video") : tr("video"),
                                 generatorDisplayName(currentGenId)));

                        VideoGenerationWorkflow::Request req;
                        req.generatorId = currentGenId;
                        req.prompt = ensureImperativeVideoPrefix(sl.prompt);
                        req.imagePath = frameToAnimate;
                        req.imageInputMode = haveStartingFrame
                            ? AbstractVideoGenerator::ImageInputMode::ComposedStartFrame
                            : AbstractVideoGenerator::ImageInputMode::SubjectReference;
                        req.strictStartFrameContinuity = isOutfitUpgrade || isBeliefOpposition || !preHeroBeatImages.isEmpty();
                        // Format-matched duration (always pure live motion from frame 0,
                        // never prepending frozen still pre-beats that caused 1.88s swipe-aways):
                        // - 5s loopable clip for Inspiring Outfit + Quote (high female completion/re-watch!)
                        // - 8s clip for Multi-Camera-Views (10 rapid ~0.8s angles on Gemini)
                        // - 6s (or card target) for standard styling / upgrade hero clips
                        if (isInspiringQuote)
                        {
                            req.durationSec = 5;
                        }
                        else if (isMultiCameraViews10)
                        {
                            req.durationSec = 8;
                        }
                        else if (sl.useCardExecution && sl.strategyCard.targetDurationSec >= 3)
                        {
                            req.durationSec = qBound(3, sl.strategyCard.targetDurationSec, 15);
                        }
                        else
                        {
                            req.durationSec = 6;
                        }
                        req.outputDir = slotStaging.absolutePath();
                        req.contextSummary = QStringLiteral("%1 — %2").arg(productSummary, sl.hook);
                        req.videoFormatLabel = videoFormatLabel;
                        req.settings = m_generationSettings->settingsFor(currentGenId);
                        req.decisionCli = promptCli;
                        req.imageCli = imgCli;
                        _configurePolicyFallback(req, policyFallbackCliName, policyFallbackAfter,
                                                 imagePolicyFallbackExhausted ? nullptr : policyFallbackImgCli);
                        req.knownPitfalls = m_promptLessons->asPromptSection();
                        req.recordLesson = [this](const QString &lesson) {
                            m_promptLessons->addLesson(lesson);
                        };

                        auto workflow = std::make_unique<VideoGenerationWorkflow>();
                        if (m_progress.cancelBtn)
                        {
                            connect(m_progress.cancelBtn, &QPushButton::clicked,
                                    workflow.get(), &VideoGenerationWorkflow::cancel);
                        }
                        connect(workflow.get(), &VideoGenerationWorkflow::progress,
                                this, [this, slotTag](const QString &msg) {
                            _logProgress(QStringLiteral("[%1] %2").arg(slotTag, msg));
                        });

                        QString generatedVideoPath;
                        QString videoErr;
                        bool videoDone = false;
                        connect(workflow.get(), &VideoGenerationWorkflow::finished,
                                this, [&generatedVideoPath, &videoErr, &videoDone](const QString &vp, const QString &err) {
                            generatedVideoPath = vp;
                            videoErr = err;
                            videoDone = true;
                        });

                        workflow->start(req);
                        while (!videoDone)
                        {
                            if (m_batchCancelled)
                            {
                                workflow->cancel();
                            }
                            co_await QCoro::sleepFor(std::chrono::milliseconds(50));
                        }

                        if (!generatedVideoPath.isEmpty() && QFileInfo::exists(generatedVideoPath))
                        {
                            slotUsedVideoGeneratorId = currentGenId;
                            if (!preHeroBeatImages.isEmpty())
                            {
                                _logProgress(tr("[%1] Delivering pure frame-0 live-motion hero clip for %2 (static still-image pre-beats disabled — measured 0/24 wins vs 33% pure-motion wins).")
                                    .arg(slotTag, cardExecFormat));
                            }
                            producedOutputs << generatedVideoPath;
                            break;
                        }

                        if (isVideoQuotaFailure(workflow.get(), videoErr) && !m_batchCancelled)
                        {
                            const QString prevGenName = generatorDisplayName(currentGenId);
                            const QString nextGenId = videoRouter.failOverFrom(currentGenId);
                            if (!nextGenId.isEmpty())
                            {
                                _logProgress(tr("[%1] ⚠ %2 quota reached — switching to %3 automatically!")
                                    .arg(slotTag, prevGenName, generatorDisplayName(nextGenId)));
                                currentGenId = nextGenId;
                                continue;
                            }
                            hitHardStopError = true;
                            hardStopReason = videoErr.isEmpty()
                                ? tr("%1 video limit reached.").arg(prevGenName)
                                : videoErr;
                            pausedProductIdx = pIdx;
                            pausedSlotIdx = s;
                            _logProgress(tr("[%1] ⚠ Video limit reached across all active backends — pausing batch here (%2/%3 saved, resumable later): %4")
                                .arg(slotTag).arg(completedCreatives).arg(totalCreatives).arg(hardStopReason));
                            break;
                        }
                        _logProgress(tr("[%1] Video slot failed: %2")
                            .arg(slotTag, videoErr.isEmpty() ? tr("no video produced") : videoErr));
                        break;
                    }
                    if (hitHardStopError)
                    {
                        break;
                    }
                }
            }
            else
            {
                // Single Image or 4-slide Carousel
                AbstractImageGenerator *generator
                    = AbstractImageGenerator::ALL_IMAGE_GENERATORS().value(QStringLiteral("cli"));
                if (!generator)
                {
                    _logProgress(tr("[%1] Skipped: CLI image generator unavailable.").arg(slotTag));
                    continue;
                }
                QStringList refImages{stagedProdPath};
                QString effectiveImgPrompt = sl.prompt;
                QStringList slotPropFrags;
                if (!sl.method || sl.method->usesSceneProperties())
                {
                    for (const auto &sp : sl.sampledProps)
                    {
                        if (!sp.promptFragment.trimmed().isEmpty())
                        {
                            slotPropFrags << sp.promptFragment.trimmed();
                        }
                    }
                }
                InspirationAdaptationMethod::PromptContext imgCtx;
                imgCtx.productImageFile = stagedProdName;
                imgCtx.productSummary = productSummary;
                imgCtx.referenceSceneFile = refSceneName;
                imgCtx.referenceFrames = sl.stagedPlanRefFrames;
                imgCtx.referenceTitle = sl.reference.value(QStringLiteral("title")).toString();
                imgCtx.adaptationNotes = sl.reference.value(QStringLiteral("notes")).toString();
                if (!sl.creatorSearchMatch.visualDirective.isEmpty())
                {
                    imgCtx.adaptationNotes = imgCtx.adaptationNotes.isEmpty()
                        ? sl.creatorSearchMatch.visualDirective
                        : (imgCtx.adaptationNotes + QStringLiteral(". ") + sl.creatorSearchMatch.visualDirective);
                }
                imgCtx.videoFormatLabel = videoFormatLabel;
                imgCtx.propertyFragments = slotPropFrags.join(QStringLiteral(". "));
                imgCtx.seasonalGuidance = productSeasonRule;

                // Stage companion product photos when executing multi-product carousels or 4-pair comparison grids
                QStringList stagedPairFiles{stagedProdName};
                QStringList stagedPairPaths{stagedProdPath};
                QStringList stagedPairSummaries{productSummary};
                QStringList stagedPairShortTitles{productTitle};
                for (int ci = 0; ci < sl.companionProducts.size() && ci < 3; ++ci)
                {
                    const QJsonObject &cp = sl.companionProducts[ci];
                    const QString cpImg = resolveReadableProductImage(cp, WorkingDirectoryManager::instance()->workingDir().absolutePath());
                    if (cpImg.isEmpty())
                    {
                        continue;
                    }
                    const QString cpExt = QFileInfo{cpImg}.suffix().isEmpty()
                        ? QStringLiteral("jpg")
                        : QFileInfo{cpImg}.suffix().toLower();
                    const QString cpName = QStringLiteral("carousel_prod_%1.%2").arg(ci + 2).arg(cpExt);
                    const QString cpDest = slotStaging.absoluteFilePath(cpName);
                    QFile::remove(cpDest);
                    if (QFile::copy(cpImg, cpDest))
                    {
                        stagedPairFiles << cpName;
                        stagedPairPaths << cpDest;
                        const QString cpTitle = cp.value(QStringLiteral("title")).toString().trimmed();
                        const QString cpColor = cp.value(QStringLiteral("color")).toString().trimmed();
                        const QString cpBrand = cp.value(QStringLiteral("brand")).toString().trimmed();
                        QStringList parts;
                        if (!cpBrand.isEmpty()) parts << cpBrand;
                        if (!cpColor.isEmpty()) parts << cpColor;
                        if (!cpTitle.isEmpty()) parts << cpTitle;
                        stagedPairSummaries << parts.join(QStringLiteral(" · "));
                        stagedPairShortTitles << cpTitle;
                        const QString cpId = cp.value(QStringLiteral("id")).toString();
                        if (!cpId.isEmpty()) slotCompanionProductIds << cpId;
                    }
                }

                QVariantMap imgSettings;
                imgSettings.insert(QStringLiteral("formatLabel"), videoFormatLabel);
                const QString pitfalls = m_promptLessons->asPromptSection();
                if (!pitfalls.isEmpty())
                {
                    imgSettings.insert(QStringLiteral("knownPitfalls"), pitfalls);
                }
                if (policyFallbackImgCli && policyFallbackImgCli != imgCli
                    && policyFallbackImgCli->canGenImages() && !imagePolicyFallbackExhausted)
                {
                    imgSettings.insert(QStringLiteral("policyFallbackCli"), QVariant::fromValue(policyFallbackImgCli));
                    imgSettings.insert(QStringLiteral("policyFallbackAfter"), policyFallbackAfter);
                }

                int slideCount = (sl.kind == GenerationJob::Slideshow) ? 4 : 1;
                bool isMultiProductNumberedCarousel = false;
                bool usedStructuredSingleImageGrid = false;
                bool usedStructuredSingleImageQuote = false;

                if (sl.kind == GenerationJob::Slideshow && sl.useCardExecution)
                {
                    const bool hasCompanions = stagedPairFiles.size() >= 2;
                    if (sl.isMultiProductSameOutfitSwap() && hasCompanions)
                    {
                        slideCount = qMin(4, int(stagedPairFiles.size()));
                        isMultiProductNumberedCarousel = true;
                        QStringList slidePrompts;
                        QVariantList perSlideRefs;
                        for (int si = 0; si < slideCount; ++si)
                        {
                            slidePrompts << InspirationAdaptationMethod::buildMultiProductSameOutfitSlidePrompt(
                                imgCtx, si + 1, slideCount,
                                stagedPairSummaries[si], stagedPairFiles[si],
                                si > 0 ? QStringLiteral("image_01.png") : QString{});
                            perSlideRefs << QVariant(QStringList{stagedPairPaths[si]});
                        }
                        imgSettings.insert(QStringLiteral("slidePrompts"), slidePrompts);
                        imgSettings.insert(QStringLiteral("perSlideReferenceImagePaths"), perSlideRefs);
                        imgSettings.insert(QStringLiteral("chainFromFirstSlide"), true);
                        imgSettings.insert(QStringLiteral("enforceSlideDiversity"), false);
                        effectiveImgPrompt = slidePrompts.first();
                        if (sl.slideTexts.size() < slideCount)
                        {
                            sl.slideTexts.clear();
                            sl.slideTexts << (sl.hook.isEmpty() ? QStringLiteral("Same outfit, which pair wins?") : sl.hook);
                            for (int si = 1; si < slideCount - 1; ++si)
                            {
                                sl.slideTexts << QStringLiteral("Pair #%1 — keep swiping").arg(si + 1);
                            }
                            sl.slideTexts << QStringLiteral("Pair #%1 — comment 1-%2!").arg(slideCount).arg(slideCount);
                        }
                    }
                    else if ((sl.isMultiProductOccasionLineup() || sl.isMultiProduct2SlideBattle()) && hasCompanions)
                    {
                        slideCount = sl.isMultiProduct2SlideBattle() ? 2 : qMin(4, int(stagedPairFiles.size()));
                        isMultiProductNumberedCarousel = true;
                        const QStringList defaultScenes = sl.isMultiProduct2SlideBattle()
                            ? QStringList{
                                  QStringLiteral("Full-length confident stride in a tailored quiet-luxury winter coat and handbag inside a luxury light-colored hotel lobby."),
                                  QStringLiteral("Contrasting full-length evening-editorial silhouette (sleek slit midi dress or tailored statement coat) in a warm modern architectural lounge.")
                              }
                            : QStringList{
                                  QStringLiteral("Daytime Editorial: warm cashmere knit, tailored structured wool coat worn open, leather handbag striding along a bright upscale city avenue."),
                                  QStringLiteral("Chic Gallery Look: monochrome ivory-and-camel tailored outfit photographed three-quarter-to-floor inside a sunlit modern interior."),
                                  QStringLiteral("Candlelit Dinner: sleek black slit midi dress with delicate gold accents seated gracefully in a warm luxury lounge highlighting the heel profile."),
                                  QStringLiteral("Evening Statement: belted statement winter coat striding confidently through a marble luxury light-colored hotel lobby.")
                              };
                        const QStringList sceneBriefs = sl.strategyCard.stepActions.size() >= slideCount
                            ? sl.strategyCard.stepActions
                            : defaultScenes;
                        QStringList slidePrompts;
                        QVariantList perSlideRefs;
                        for (int si = 0; si < slideCount; ++si)
                        {
                            slidePrompts << InspirationAdaptationMethod::buildMultiProductLineupSlidePrompt(
                                imgCtx, si + 1, slideCount,
                                stagedPairSummaries[si], stagedPairFiles[si],
                                sceneBriefs.value(si));
                            perSlideRefs << QVariant(QStringList{stagedPairPaths[si]});
                        }
                        imgSettings.insert(QStringLiteral("slidePrompts"), slidePrompts);
                        imgSettings.insert(QStringLiteral("perSlideReferenceImagePaths"), perSlideRefs);
                        imgSettings.insert(QStringLiteral("chainFromFirstSlide"), false);
                        imgSettings.insert(QStringLiteral("enforceSlideDiversity"), true);
                        effectiveImgPrompt = slidePrompts.first();
                        if (sl.slideTexts.size() < slideCount)
                        {
                            sl.slideTexts.clear();
                            if (sl.isMultiProduct2SlideBattle())
                            {
                                sl.slideTexts << (sl.hook.isEmpty() ? QStringLiteral("Be honest: Pair #1...") : sl.hook)
                                              << QStringLiteral("...or Pair #2? Comment below!");
                            }
                            else
                            {
                                sl.slideTexts << (sl.hook.isEmpty() ? QStringLiteral("4 heels, 4 looks — save your #1") : sl.hook);
                                for (int si = 1; si < slideCount - 1; ++si)
                                {
                                    sl.slideTexts << QStringLiteral("Look #%1").arg(si + 1);
                                }
                                sl.slideTexts << QStringLiteral("Look #%1 — which wins? 1-%2").arg(slideCount).arg(slideCount);
                            }
                        }
                    }
                    else if (sl.isSingleProductFourOutfits()
                             || sl.isMultiProductSameOutfitSwap()
                             || sl.isMultiProductOccasionLineup()
                             || sl.isMultiProduct2SlideBattle())
                    {
                        // Single-product 4-outfits carousel (also clean fallback if 0 companion products exist)
                        slideCount = 4;
                        const QStringList outfitBriefs = sl.strategyCard.stepActions.size() >= 4
                            ? sl.strategyCard.stepActions
                            : QStringList{
                                  QStringLiteral("Outfit 1 (Quiet-Luxury Street): tailored long camel wool coat over dark straight-leg jeans and fitted knit walking forward on a crisp city avenue."),
                                  QStringLiteral("Outfit 2 (Monochrome Chic): all-black knit top, sleek tailored skirt/trousers, and structured leather bag photographed three-quarter-to-floor inside a warm modern gallery."),
                                  QStringLiteral("Outfit 3 (Dinner Elegance): sleek burgundy or espresso slit midi dress seated gracefully in a warm luxury hotel lounge showcasing the heel silhouette."),
                                  QStringLiteral("Outfit 4 (Confidence Finale): belted ivory luxury coat striding confidently through a marble light-colored hotel lobby with clean upper-margin breathing room.")
                              };
                        QStringList slidePrompts;
                        for (int si = 0; si < slideCount; ++si)
                        {
                            slidePrompts << InspirationAdaptationMethod::buildSingleProductFourOutfitsSlidePrompt(
                                imgCtx, si + 1, slideCount, outfitBriefs.value(si));
                        }
                        imgSettings.insert(QStringLiteral("slidePrompts"), slidePrompts);
                        imgSettings.insert(QStringLiteral("enforceSlideDiversity"), true);
                        effectiveImgPrompt = slidePrompts.first();
                        if (sl.slideTexts.size() < slideCount)
                        {
                            sl.slideTexts = {
                                sl.hook.isEmpty() ? QStringLiteral("1 pair, 4 outfits — which wins?") : sl.hook,
                                QStringLiteral("Look 2: Monochrome chic"),
                                QStringLiteral("Look 3: Dinner elegance"),
                                QStringLiteral("Look 4 — comment your favorite!")
                            };
                        }
                    }
                    else if (sl.strategyCard.executionFormat == QLatin1String("educational_styling_carousel")
                             && !sl.eduTopic.id.isEmpty())
                    {
                        effectiveImgPrompt = InspirationAdaptationMethod::buildEducationalCarouselPrompt(
                            imgCtx, sl.eduTopic.title, sl.eduTopic.visualGuidance);
                        imgSettings.insert(QStringLiteral("enforceSlideDiversity"), true);
                        if (sl.slideTexts.isEmpty())
                        {
                            sl.slideTexts = sl.eduTopic.slideCaptions;
                        }
                    }
                    else if (sl.method)
                    {
                        bool attachRef = false;
                        effectiveImgPrompt = sl.method->buildStillOrCarouselPrompt(sl.prompt, imgCtx, &attachRef);
                        imgSettings.insert(QStringLiteral("enforceSlideDiversity"), true);
                        if (attachRef && !refSceneName.isEmpty())
                        {
                            refImages << slotStaging.absoluteFilePath(refSceneName);
                        }
                    }
                }
                else if (sl.kind == GenerationJob::Image && sl.useCardExecution
                         && (sl.isSingleImageFourPairGrid() || sl.isSingleImageQuoteReel()))
                {
                    if (sl.isSingleImageFourPairGrid() && stagedPairFiles.size() >= 2)
                    {
                        usedStructuredSingleImageGrid = true;
                        effectiveImgPrompt = InspirationAdaptationMethod::buildSingleImageEditorialPrompt(
                            imgCtx, QStringLiteral("multi_product_comparison_grid"),
                            stagedPairFiles, stagedPairSummaries);
                        refImages = stagedPairPaths;
                    }
                    else
                    {
                        usedStructuredSingleImageQuote = true;
                        effectiveImgPrompt = InspirationAdaptationMethod::buildSingleImageEditorialPrompt(
                            imgCtx, QStringLiteral("women_quote_poster"));
                    }
                }
                else if (sl.method)
                {
                    bool attachRef = false;
                    effectiveImgPrompt = sl.method->buildStillOrCarouselPrompt(sl.prompt, imgCtx, &attachRef);
                    if (sl.kind == GenerationJob::Slideshow)
                    {
                        imgSettings.insert(QStringLiteral("enforceSlideDiversity"), true);
                    }
                    if (attachRef && !refSceneName.isEmpty())
                    {
                        refImages << slotStaging.absoluteFilePath(refSceneName);
                    }
                }

                _logProgress(tr("[%1] Generating %2...").arg(
                    slotTag,
                    slideCount > 1
                        ? (isMultiProductNumberedCarousel
                               ? tr("%1-slide multi-product carousel").arg(slideCount)
                               : tr("%1-slide carousel").arg(slideCount))
                        : tr("editorial image (+ 5s slow-zoom TikTok video)")));

                AbstractImageGenerator::Result imgRes;
                imgRes = co_await generator->generate(
                    effectiveImgPrompt,
                    refImages,
                    slideCount,
                    slotStaging.absolutePath(),
                    imgSettings,
                    imgCli,
                    [this, slotTag](const QString &msg) {
                        _logProgress(QStringLiteral("[%1] %2").arg(slotTag, msg));
                    },
                    [this](const QString &lesson) {
                        m_promptLessons->addLesson(lesson);
                    });

                if (imgRes.errorMessage.isEmpty() && !imgRes.imagePaths.isEmpty())
                {
                    const QString cardOverlayPolicy = !sl.strategyCard.overlayPolicy.isEmpty()
                        ? sl.strategyCard.overlayPolicy
                        : QStringLiteral("classic_black_pill");
                    if (sl.kind == GenerationJob::Slideshow && carouselHookOverlay)
                    {
                        if (!sl.slideTexts.isEmpty())
                        {
                            for (int si = 0; si < imgRes.imagePaths.size(); ++si)
                            {
                                const QString slideCaption = si < sl.slideTexts.size() ? sl.slideTexts[si] : QString{};
                                const int badgeNum = isMultiProductNumberedCarousel ? (si + 1) : 0;
                                overlayHookTextOnSlide(imgRes.imagePaths[si], slideCaption, cardOverlayPolicy, badgeNum);
                            }
                        }
                        else if (!sl.hook.isEmpty() || isMultiProductNumberedCarousel)
                        {
                            for (int si = 0; si < imgRes.imagePaths.size(); ++si)
                            {
                                const QString slideCaption = (si == 0) ? sl.hook : QString{};
                                const int badgeNum = isMultiProductNumberedCarousel ? (si + 1) : 0;
                                overlayHookTextOnSlide(imgRes.imagePaths[si], slideCaption, cardOverlayPolicy, badgeNum);
                            }
                        }
                    }
                    else if (sl.kind == GenerationJob::Image
                             && (usedStructuredSingleImageGrid || usedStructuredSingleImageQuote))
                    {
                        const QString heroImgPath = imgRes.imagePaths.first();
                        if (usedStructuredSingleImageGrid)
                        {
                            const QString gridHook = !sl.hook.isEmpty()
                                ? sl.hook
                                : QStringLiteral("Pick your signature heel: 1-%1?").arg(stagedPairFiles.size());
                            overlayFourPairGridBadges(heroImgPath, gridHook, stagedPairFiles.size(), cardOverlayPolicy);
                            hasBakedImageText = true;
                        }
                        else if (usedStructuredSingleImageQuote)
                        {
                            const QStringList quotes = StrategyEvolution::womenQuoteBank();
                            const QString quoteText = !sl.hook.isEmpty()
                                ? sl.hook
                                : quotes.value(s % qMax(1, int(quotes.size())));
                            overlayHookTextOnSlide(heroImgPath, quoteText, QStringLiteral("elegance_serif"), 0);
                            hasBakedImageText = true;
                        }

                        // Path 1: Wrap every single editorial image into a silky 5s Ken Burns slow-zoom MP4
                        // so it publishes directly to TikTok (zero Veo/Flow quota required) while preserving image.png!
                        int kbW = 720;
                        int kbH = 1280;
                        if (videoFormatLabel.contains(QLatin1String("16:9")))
                        {
                            kbW = 1280;
                            kbH = 720;
                        }
                        else if (videoFormatLabel.contains(QLatin1String("1:1")))
                        {
                            kbW = 1080;
                            kbH = 1080;
                        }
                        const QString kbDest = slotStaging.absoluteFilePath(QStringLiteral("final_video.mp4"));
                        VideoClipProcessing::Result kbRes;
                        kbRes = co_await VideoClipProcessing::createKenBurnsVideoFromImage(
                            heroImgPath, kbDest, 5.0, kbW, kbH, s + pIdx);
                        if (kbRes.error.isEmpty() && !kbRes.path.isEmpty() && QFileInfo::exists(kbRes.path))
                        {
                            producedOutputs << kbRes.path;
                            imageKenBurnsWrapped = true;
                            _logProgress(tr("[%1] Wrapped editorial image into 5s slow-zoom TikTok video (final_video.mp4).").arg(slotTag));
                        }
                        else if (!kbRes.error.isEmpty())
                        {
                            _logProgress(tr("[%1] ⚠ Could not render 5s Ken Burns video (%2); keeping image.png only.")
                                .arg(slotTag, kbRes.error.left(180)));
                        }
                    }
                    producedOutputs << imgRes.imagePaths;
                }
                else
                {
                    if (imgCli && imgCli->classifyError(imgRes.errorMessage) != CliErrorKind::Other && !m_batchCancelled)
                    {
                        hitHardStopError = true;
                        hardStopReason = imgRes.errorMessage;
                        pausedProductIdx = pIdx;
                        pausedSlotIdx = s;
                        _logProgress(tr("[%1] ⚠ Image/carousel limit reached — pausing batch here (%2/%3 saved): %4")
                            .arg(slotTag).arg(completedCreatives).arg(totalCreatives).arg(hardStopReason));
                        break;
                    }
                    _logProgress(tr("[%1] Image/carousel slot failed: %2")
                        .arg(slotTag, imgRes.errorMessage));
                }
            }

            if (producedOutputs.isEmpty())
            {
                continue;
            }

            // Persist generation_prompt.txt in staging before _finalizeGeneration moves it to temp/
            {
                QFile pf{slotStaging.absoluteFilePath(QStringLiteral("generation_prompt.txt"))};
                if (pf.open(QIODevice::WriteOnly))
                {
                    pf.write(sl.prompt.toUtf8());
                }
            }
            // Build the per-creative 10-hook candidate list (this creative's primary hook first,
            // followed by all alternative suggested hooks & optimized hashtags for "Hooks...")
            QList<QPair<QString, QString>> slotHooksList;
            slotHooksList << qMakePair(sl.hook, sl.description);
            for (const auto &hp : productHookPool)
            {
                if (hp.first.compare(sl.hook, Qt::CaseInsensitive) != 0)
                {
                    slotHooksList << hp;
                }
            }

            QString shortCode;
            const QDir genDir = _finalizeGeneration(
                row, projectId, producedOutputs, slotStaging, sl.keptValueIds, &shortCode,
                slotSourceVideoIds, slotDerivation);
            const QDir tempDir = m_projects->generationTempDir(row, shortCode);
            saveHooksFile(tempDir, slotHooksList, shortCode, sl.prompt);
            saveHooksFile(genDir, slotHooksList, shortCode, sl.prompt);
            _refreshHooksView(tempDir);

            m_runGenerations << qMakePair(genDir, shortCode);
            _saveChosenHookDescription(row, {{genDir, shortCode}}, sl.hook, sl.description);

            // Persist structured Creative DNA for closed-loop attribution & self-improvement
            VideoClipProcessing::MotionGrade motionGrade;
            if (sl.kind == GenerationJob::Video)
            {
                QString savedVideoPath;
                const QFileInfoList savedMp4s = genDir.entryInfoList(
                    {QStringLiteral("*.mp4"), QStringLiteral("*.mov"), QStringLiteral("*.webm")},
                    QDir::Files, QDir::Name);
                if (!savedMp4s.isEmpty())
                {
                    savedVideoPath = savedMp4s.first().absoluteFilePath();
                }
                if (!savedVideoPath.isEmpty())
                {
                    const bool expectsMultiAngles = (sl.method && sl.method->isTwoStepVideoStrategy())
                        || sl.isMultiCameraViews10();
                    motionGrade = co_await VideoClipProcessing::gradeClipMotion(savedVideoPath, expectsMultiAngles);
                }
            }

            QJsonArray propUuidArray;
            for (const QUuid &uid : sl.keptValueIds)
            {
                propUuidArray.append(uid.toString(QUuid::WithoutBraces));
            }
            QJsonObject dna;
            dna.insert(QStringLiteral("schemaVersion"), 1);
            dna.insert(QStringLiteral("shortCode"), shortCode);
            dna.insert(QStringLiteral("createdAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
            dna.insert(QStringLiteral("accountId"), accountId);
            dna.insert(QStringLiteral("productId"), productId);
            dna.insert(QStringLiteral("productTitle"), productTitle);
            dna.insert(QStringLiteral("productColor"), productColor);
            dna.insert(QStringLiteral("productCategory"), SocialStatistics::inferProductCategory(productTitle, productCategory));
            ProductVideoIndex::applyProductFieldsToDna(dna, product);
            const QString refIdStr = sl.reference.value(QStringLiteral("id")).toString();
            const QString refOriginStr = refIdStr.isEmpty()
                ? QStringLiteral("editorial_ab")
                : ((sl.reference.value(QStringLiteral("pickedBy")).toString() == QLatin1String("ai")
                    || sl.reference.value(QStringLiteral("status")).toString() == QLatin1String("ai_approved"))
                       ? QStringLiteral("ai")
                       : QStringLiteral("human"));
            dna.insert(QStringLiteral("referenceId"), refIdStr);
            dna.insert(QStringLiteral("referenceUrl"), sl.reference.value(QStringLiteral("url")).toString());
            dna.insert(QStringLiteral("referenceOrigin"), refOriginStr);
            dna.insert(QStringLiteral("format"), sl.formatName);
            if (!slotUsedVideoGeneratorId.isEmpty())
            {
                dna.insert(QStringLiteral("videoGeneratorId"), slotUsedVideoGeneratorId);
            }
            if (!slotStep1VideoGeneratorId.isEmpty() && slotStep1VideoGeneratorId != slotUsedVideoGeneratorId)
            {
                dna.insert(QStringLiteral("step1VideoGeneratorId"), slotStep1VideoGeneratorId);
            }
            dna.insert(QStringLiteral("strategy"), sl.strategy);
            if (!sl.strategyCard.id.isEmpty())
            {
                dna.insert(QStringLiteral("strategyCardId"), sl.strategyCard.id);
                dna.insert(QStringLiteral("executionFormat"), sl.strategyCard.executionFormat);
                if (!sl.strategyCard.overlayPolicy.isEmpty())
                {
                    dna.insert(QStringLiteral("overlayPolicy"), sl.strategyCard.overlayPolicy);
                }
                if (sl.strategyCard.targetDurationSec > 0)
                {
                    dna.insert(QStringLiteral("targetDurationSec"), sl.strategyCard.targetDurationSec);
                }
                const QString topicId = !sl.eduTopic.id.isEmpty()
                    ? sl.eduTopic.id
                    : sl.strategyCard.beliefTopicId;
                if (!topicId.isEmpty())
                {
                    dna.insert(QStringLiteral("beliefTopicId"), topicId);
                }
            }
            dna.insert(QStringLiteral("usedSceneProperties"), !sl.method || sl.method->usesSceneProperties());
            dna.insert(QStringLiteral("isExploration"), sl.isExploration);
            dna.insert(QStringLiteral("hookCategory"), sl.hookCategory);
            if (!sl.comparisonAxis.isEmpty())
            {
                dna.insert(QStringLiteral("comparisonAxis"), sl.comparisonAxis);
            }
            if (!sl.comparisonPair.isEmpty())
            {
                dna.insert(QStringLiteral("comparisonPair"), sl.comparisonPair);
            }
            if (!sl.creatorSearchMatch.keyword.isEmpty())
            {
                dna.insert(QStringLiteral("creatorSearchKeyword"), sl.creatorSearchMatch.keyword);
                if (!sl.creatorSearchMatch.strategyId.isEmpty())
                {
                    dna.insert(QStringLiteral("creatorSearchStrategy"), sl.creatorSearchMatch.strategyId);
                }
            }
            dna.insert(QStringLiteral("hook"), sl.hook);
            dna.insert(QStringLiteral("hasSlideTextOverlay"), sl.kind == GenerationJob::Slideshow && carouselHookOverlay);
            if (imageKenBurnsWrapped)
            {
                dna.insert(QStringLiteral("imageKenBurnsWrapped"), true);
            }
            if (hasBakedImageText)
            {
                dna.insert(QStringLiteral("hasBakedImageText"), true);
            }
            if (!slotCompanionProductIds.isEmpty())
            {
                dna.insert(QStringLiteral("companionProductIds"), QJsonArray::fromStringList(slotCompanionProductIds));
                dna.insert(QStringLiteral("multiProductCount"), slotCompanionProductIds.size() + 1);
            }
            if (!slotUsedMcpIds.isEmpty())
            {
                dna.insert(QStringLiteral("mcpProductId"), slotUsedMcpIds.first());
                QJsonArray mcpArr;
                for (int mid : slotUsedMcpIds) mcpArr.append(mid);
                dna.insert(QStringLiteral("mcpProductIds"), mcpArr);
            }
            if (!slotTwoWordProductTags.isEmpty())
            {
                dna.insert(QStringLiteral("twoWordProductTags"), QJsonArray::fromStringList(slotTwoWordProductTags));
            }
            if (!slotSourceWinnerShortCodes.isEmpty())
            {
                dna.insert(QStringLiteral("sourceWinnerShortCodes"), QJsonArray::fromStringList(slotSourceWinnerShortCodes));
                dna.insert(QStringLiteral("derivation"), slotDerivation);
            }
            if (!slotWinnerCombinationKey.isEmpty())
            {
                dna.insert(QStringLiteral("winnerCombinationKey"), slotWinnerCombinationKey);
            }
            if (!slotRemixMode.isEmpty())
            {
                dna.insert(QStringLiteral("remixMode"), slotRemixMode);
            }
            dna.insert(QStringLiteral("prompt"), sl.prompt);
            dna.insert(QStringLiteral("propertyValueIds"), propUuidArray);
            if (sl.kind == GenerationJob::Video && sl.method && sl.method->isTwoStepVideoStrategy())
            {
                dna.insert(QStringLiteral("multiStepCount"), 2);
                dna.insert(QStringLiteral("step2Prompt"), sl.step2Prompt);
            }
            else if (sl.kind == GenerationJob::Video && walkingMergedBeatCount >= 2)
            {
                dna.insert(QStringLiteral("multiStepCount"), walkingMergedBeatCount);
            }
            if (sl.isMultiCameraViews10())
            {
                dna.insert(QStringLiteral("cameraViewCount"), 10);
            }
            if (sl.kind == GenerationJob::Video && motionGrade.error.isEmpty() && motionGrade.durationSec > 0.0)
            {
                dna.insert(QStringLiteral("outcomeQualityScore"), motionGrade.qualityScore);
                dna.insert(QStringLiteral("openingFreezeSec"), motionGrade.openingFreezeSec);
                dna.insert(QStringLiteral("sceneCutCount"), motionGrade.sceneCutCount);
            }
            {
                QSaveFile dnaFile{genDir.filePath(QStringLiteral("creative_dna.json"))};
                if (dnaFile.open(QIODevice::WriteOnly))
                {
                    dnaFile.write(QJsonDocument{dna}.toJson(QJsonDocument::Indented));
                    dnaFile.commit();
                }
            }
            QFile::remove(slotCkptPath);

            ++completedCreatives;
            m_autoBatchCompleted = completedCreatives;
            if (m_progress.bar)
            {
                m_progress.bar->setValue(completedCreatives);
            }
            _logProgress(tr("[%1] Saved %2 (%3/%4 complete).")
                .arg(slotTag, shortCode).arg(completedCreatives).arg(totalCreatives));

            _refreshGenerationsView(row);
            for (int i = 0; i < ui->treeViewGenerations->topLevelItemCount(); ++i)
            {
                QTreeWidgetItem *item = ui->treeViewGenerations->topLevelItem(i);
                if (item->text(0) == shortCode)
                {
                    ui->treeViewGenerations->setCurrentItem(item);
                    break;
                }
            }
            emit creativeGenerated(shortCode);

            ++generatedThisCall;
            m_lastBatchGeneratedCount = generatedThisCall;
            if (maxThisRun > 0 && generatedThisCall >= targetThisWindow)
            {
                const int linearDone = startLinearSlot + generatedThisCall;
                const int nextProd = linearDone / qMax(1, generationsPerProduct);
                const int nextSlot = linearDone % qMax(1, generationsPerProduct);
                if (nextProd < products.size() && linearDone < totalCampaignSlots)
                {
                    reachedWindowCap = true;
                    m_lastBatchReachedWindowCap = true;
                    m_lastBatchNextProductIndex = nextProd;
                    m_lastBatchNextSlotIndex = nextSlot;
                }
                else
                {
                    reachedWindowCap = true;
                    m_lastBatchReachedWindowCap = false;
                    m_lastBatchNextProductIndex = 0;
                    m_lastBatchNextSlotIndex = 0;
                }
                break;
            }
        }

        if (!hitHardStopError)
        {
            m_projects->stagingDir(row).removeRecursively();
        }
        if (generatedThisCall > genBeforeProduct)
        {
            consecutiveProductNoProgress = 0;
        }
        else if (!m_batchCancelled && !hitHardStopError)
        {
            ++consecutiveProductNoProgress;
            if (wrappedFillPass && consecutiveProductNoProgress >= 3)
            {
                break;
            }
        }
    }

    if (!m_pendingVideoRegens.isEmpty() && !m_batchCancelled && !hitHardStopError)
    {
        bool hitRegenQuota = false;
        hitRegenQuota = co_await _drainPendingVideoRegenerations(&videoRouter, &hardStopReason);
        Q_UNUSED(hitRegenQuota);
    }

    if (hitHardStopError)
    {
        QJsonObject pausedSpec = batchSpec;
        if (maxThisRun > 0)
        {
            pausedSpec.insert(QStringLiteral("maxCreativesThisRun"), qMax(1, targetThisWindow - generatedThisCall));
        }
        m_pausedAutoBatch.active = true;
        m_pausedAutoBatch.inFlight = false;
        m_pausedAutoBatch.batchSpec = pausedSpec;
        m_pausedAutoBatch.nextProductIndex = qBound(0, pausedProductIdx, qMax(0, int(products.size()) - 1));
        m_pausedAutoBatch.nextSlotIndex = qBound(0, pausedSlotIdx, qMax(0, generationsPerProduct - 1));
        m_pausedAutoBatch.completedCreatives = completedCreatives;
        m_pausedAutoBatch.totalCreatives = totalCreatives;
        m_pausedAutoBatch.limitReason = hardStopReason;
        m_pausedAutoBatch.pausedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        _savePausedAutoBatch();
        _finishProgress(tr("Auto-Batch paused on limit (%1/%2 saved, %3 remaining): %4")
            .arg(completedCreatives).arg(totalCreatives).arg(pausedAutoBatchRemaining()).arg(hardStopReason));
    }
    else if (m_batchCancelled)
    {
        m_pausedAutoBatch = PausedAutoBatchState{};
        _savePausedAutoBatch();
        _finishProgress(tr("Auto-Batch cancelled. %1/%2 creative(s) saved.")
            .arg(completedCreatives).arg(totalCreatives));
    }
    else
    {
        m_pausedAutoBatch = PausedAutoBatchState{};
        _savePausedAutoBatch();
        _finishProgress(tr("Auto-Batch finished: %1/%2 creative(s) generated with hooks, captions, and tracking codes.")
            .arg(completedCreatives).arg(totalCreatives));
    }
    m_autoBatchRunning = false;
    _refreshPausedAutoBatchBanner();
    emit pausedAutoBatchChanged();
    if (hitHardStopError)
    {
        emit autoBatchPausedOnLimit(completedCreatives, totalCreatives, hardStopReason);
    }
    emit autoBatchFinished(
        completedCreatives,
        totalCreatives,
        m_batchCancelled,
        hitHardStopError ? hardStopReason : QString{});
    if (!m_pendingVideoRegens.isEmpty() && !m_batchCancelled && !hitHardStopError)
    {
        QTimer::singleShot(0, this, [this]() {
            _ensureVideoRegenerationRunner();
        });
    }
}
