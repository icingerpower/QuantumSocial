#ifndef CREATIVECAPTIONSERVICE_H
#define CREATIVECAPTIONSERVICE_H

#include <QCoro/QCoroTask>

#include <QDir>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <memory>

class AbstractCli;
class FavoriteHooks;
class PreferredHashtags;

// Shared lazy caption, hook, and hashtag service used at PUBLISH TIME
// (both manual publishing via DialogHooks / Mark Published in PaneGeneration
// and automated publishing in PanePublishing), so video production never waits
// on pre-generation hook/description/hashtag LLM calls.
class CreativeCaptionService
{
public:
    struct StoryContext
    {
        QString title;
        QString partLabel;
        QString openingLine;
        QString beats;
        bool isWorld3d = false;
    };

    static StoryContext readStoryContext(const QDir &generationDir);
    static QString storyPartLabel(const QString &delivery);
    static QString storyHookForPart(const QString &hook, const StoryContext &story);

    struct Context
    {
        StoryContext story;
        QString shortCode;          // e.g. "QS-0001"
        QString keyword;            // Target SEO keyword
        QString hookIdea;           // Optional project hook idea
        QString productSummary;     // Product brand / color / title summary
        QString formatLabel;        // e.g. "vertical (9:16)", "video", "carousel"
        QString videoPrompt;        // Actual prompt that produced the creative
        QString videoIdea;          // Optional user override in DialogHooks
        QString workingDir;         // Scratch dir for CLI file output
        QString topPostsJsonPath;   // Optional <workingDir>/account_top_posts.json
        QStringList existingHooksToAvoid;
        PreferredHashtags *hashtagsModel = nullptr;
        QStringList preferredHashtags;
        const FavoriteHooks *favoriteHooksModel = nullptr;
        QString favoriteHooksPromptSection;
    };

    struct SingleCaptionResult
    {
        QString hook;
        QString description;     // Includes hashtags + qsXXXX tracking code
        QString combinedCaption; // Ready-to-post combined hook + description
        bool generatedByCli = false;
    };

    // "QS-0001" -> "qs0001"
    static QString codeTagFromShortCode(const QString &shortCode);

    // Appends the normalized tracking tag (e.g. "qs0001") if not already present.
    static QString ensureShortCodeTag(const QString &description,
                                      const QString &shortCodeOrTag);

    // True when `text` (after stripping any qsXXXX tracking tag) has a real
    // caption (>= 15 characters) and at least one #hashtag.
    static bool hasPublishableDescriptionAndHashtags(const QString &text);

    // Combines hook + description without duplicating hook text when the
    // description already opens with the same words, and ensures qsXXXX tag.
    static QString combineHookAndDescription(const QString &hook,
                                             const QString &description,
                                             const QString &shortCode);

    static bool readHookDescriptionFile(const QDir &genDir,
                                        QString *outHook,
                                        QString *outDescription);
    static bool writeHookDescriptionFile(const QDir &genDir,
                                         const QString &shortCode,
                                         const QString &hook,
                                         const QString &description);

    static QList<QPair<QString, QString>> loadHooksFile(const QDir &dir,
                                                        QString *outShortCode = nullptr,
                                                        QString *outVideoIdea = nullptr);
    static bool saveHooksFile(const QDir &dir,
                              const QList<QPair<QString, QString>> &hooks,
                              const QString &shortCode,
                              const QString &videoIdea = {});

    static QString buildHookCandidatesPrompt(const Context &ctx,
                                             int count = 10,
                                             const QString &replyFileName = {});
    static QList<QPair<QString, QString>> parseHooksJsonResponse(const QString &rawText,
                                                                 const Context &ctx);

    // Lazy single-caption generator for automated upload (PanePublishing):
    // returns immediately if genDir/hook-description.txt already has a full
    // description + #hashtags; otherwise generates one via `cli` (with safe
    // deterministic fallback) and writes genDir/hook-description.txt.
    static QCoro::Task<SingleCaptionResult> ensurePublishCaption(
        QDir genDir,
        Context ctx,
        AbstractCli *cli,
        std::shared_ptr<bool> cancelToken = nullptr);

    // Generates `count` (default 10) hook + SEO description + hashtag pairs.
    static QCoro::Task<QList<QPair<QString, QString>>> generateHookCandidates(
        Context ctx,
        AbstractCli *cli,
        int count = 10);
};

#endif // CREATIVECAPTIONSERVICE_H
