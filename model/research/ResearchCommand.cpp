#include "ResearchCommand.h"
#include "ResearchStore.h"
#include "ProductSource.h"
#include "ProductVideoIndex.h"
#include "ResearchProject.h"
#include "model/TableAccounts.h"
#include "model/TableProjects.h"
#include "model/accounts/AbstractSocialAccount.h"
#include <QCommandLineParser>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTextStream>

int ResearchCommand::run(const QStringList &arguments)
{
    QCommandLineParser parser;
    parser.setApplicationDescription("QuantumSocial research commands (no GUI or browser required).");
    parser.addHelpOption();
    parser.addPositionalArgument("research", "Research command group.");
    parser.addPositionalArgument("action", "accounts, products, references, influencers, add-influencer, remove-influencer, import-products, add-reference, scroll-and-save, delete-references, link-product, review, create-project, or sync-product-videos");
    parser.addOption({"workspace", "Existing QuantumSocial working directory.", "directory"});
    parser.addOption({"source", "AmazonTemplate3 directory to import.", "directory"});
    parser.addOption({"account", "Stable account ID (see accounts).", "id"});
    parser.addOption({"platform", "Social platform ID for scroll-and-save / influencers (pinterest, tiktok, youtube, instagram).", "platform", "pinterest"});
    parser.addOption({"influencer", "Favorite influencer ID or @handle for scroll-and-save / add-influencer / remove-influencer.", "influencer"});
    parser.addOption({"notes", "Optional notes for add-influencer.", "text"});
    parser.addOption({"query", "Search query or URL for scroll-and-save.", "query"});
    parser.addOption({"max-posts", "Maximum posts to save during scroll-and-save.", "count", "24"});
    parser.addOption({"min-engagement", "Minimum engagement threshold (saves+likes or views) for scroll-and-save.", "score", "0"});
    parser.addOption({"max-days-old", "Maximum post age in days (0 = no limit) for scroll-and-save.", "days", "0"});
    parser.addOption({"mode", "Scroll mode for scroll-and-save: auto, manual, or pick.", "mode", "auto"});
    parser.addOption({"reference", "Reference ID.", "id"});
    parser.addOption({"all", "Apply action (such as delete-references) to all references of the account."});
    parser.addOption({"product", "Imported product group ID.", "id"});
    parser.addOption({"url", "Post URL.", "url"});
    parser.addOption({"media", "Local reference image/video to copy.", "file"});
    parser.addOption({"title", "Reference title.", "text"});
    parser.addOption({"status", "Review decision: approved, rejected, or pending.", "status"});
    parser.addOption({"reason", "Human review reason.", "text"});
    parser.addOption({"image", "Product photo for project creation (defaults to catalog image).", "file"});
    const auto output = [](const QJsonObject &result, int code = 0) {
        QTextStream(stdout) << QJsonDocument(result).toJson(QJsonDocument::Compact) << '\n';
        return code;
    };
    const auto error = [&](const QString &message) { return output({{"ok", false}, {"error", message}}, 1); };
    if (!parser.parse(arguments)) return error(parser.errorText());
    if (parser.isSet("help")) { QTextStream(stdout) << parser.helpText(); return 0; }
    const auto positional = parser.positionalArguments();
    if (positional.size() != 2 || positional[0] != "research") return error("Usage: QuantumSocial research <action> --workspace <directory>. See research --help.");
    const QString action = positional[1];
    if (!QStringList{"accounts", "products", "references", "influencers", "add-influencer", "remove-influencer", "import-products", "add-reference", "scroll-and-save", "delete-references", " link-product", "link-product", "review", "create-project", "sync-product-videos"}.contains(action))
        return error("Unknown research action.");
    const QString workspace = QFileInfo(parser.value("workspace")).canonicalFilePath();
    if (!parser.isSet("workspace") || workspace.isEmpty() || !QFileInfo(workspace).isDir()) return error("--workspace must name an existing directory.");
    if (action == "sync-product-videos")
    {
        const auto res = ProductVideoIndex::syncWorkingDirectory(workspace);
        if (!res.error.isEmpty()) return error(res.error);
        return output({
            {"ok", true},
            {"generationsScanned", res.generationsScanned},
            {"productMetadataWritten", res.productMetadataWritten},
            {"creativeDnaUpdated", res.creativeDnaUpdated},
            {"indexedVideos", res.indexedVideos},
            {"indexedSkus", res.indexedSkus},
            {"indexedAsins", res.indexedAsins},
            {"indexWritten", res.indexWritten}
        });
    }
    TableAccounts accounts(workspace);
    if (!accounts.lastError().isEmpty()) return error(accounts.lastError());
    if (action == "accounts")
    {
        QJsonArray rows;
        for (int row = 0; row < accounts.rowCount(); ++row)
            rows.append(QJsonObject{{"id", accounts.accountId(row).toString(QUuid::WithoutBraces)},
                {"platform", accounts.data(accounts.index(row, TableAccounts::IND_TYPE)).toString()},
                {"url", accounts.data(accounts.index(row, TableAccounts::IND_URL)).toString()}});
        return output({{"ok", true}, {"accounts", rows}});
    }
    ResearchStore store(workspace);
    if (!store.lastError().isEmpty()) return error(store.lastError());
    if (action == "import-products")
    {
        if (!parser.isSet("source")) return error("--source is required.");
        ProductSource::ScopeFilter scope;
        scope.brand = store.workspaceBrand();
        scope.allowedCategories = store.workspaceCategories();
        const auto result = ProductSource::all().value("amazon-template3")->read(parser.value("source"), scope);
        if (!result.error.isEmpty()) return error(result.error);
        if (!store.replaceProducts(result.products, QFileInfo(parser.value("source")).canonicalFilePath())) return error(store.lastError());
        return output({{"ok", true}, {"productGroups", result.products.size()}, {"archivedRecordsExcluded", result.archivedRecords}, {"skippedByWorkspaceScope", result.skippedByWorkspaceScope}});
    }
    const QString accountId = QUuid(parser.value("account")).toString(QUuid::WithoutBraces);
    if (accounts.rowOfId(QUuid(accountId)) < 0) return error("--account must identify an existing account (see research accounts).");
    if (action == "products" || action == "references")
    {
        QJsonArray rows;
        const auto values = action == "products" ? store.products() : store.references();
        for (const auto &v : values)
        {
            const auto object = v.toObject();
            if (action == "products" ? ResearchStore::productRestriction(object, store.profile(accountId)).isEmpty()
                                     : object.value("accountId").toString() == accountId) rows.append(object);
        }
        return output({{"ok", true}, {action, rows}});
    }
    if (action == "influencers")
    {
        const QString platFilter = parser.isSet("platform") ? parser.value("platform").trimmed().toLower() : QString{};
        return output({{"ok", true}, {"influencers", store.influencers(accountId, platFilter)}});
    }
    if (action == "add-influencer")
    {
        const QString handleOrUrl = parser.isSet("influencer") ? parser.value("influencer").trimmed() : parser.value("url").trimmed();
        const QString id = store.addInfluencer(accountId, parser.value("platform").trimmed().toLower(), handleOrUrl, parser.value("notes"));
        return id.isEmpty() ? error(store.lastError()) : output({{"ok", true}, {"influencerId", id}, {"influencer", store.influencer(id)}});
    }
    if (action == "remove-influencer")
    {
        const QString id = parser.value("influencer").trimmed();
        return store.removeInfluencer(id) ? output({{"ok", true}}) : error(store.lastError());
    }
    if (action == "add-reference")
    {
        const QString id = store.addReference(accountId, parser.value("url"), parser.value("title"), parser.value("media"));
        return id.isEmpty() ? error(store.lastError()) : output({{"ok", true}, {"referenceId", id}});
    }
    if (action == "delete-references")
    {
        QStringList ids;
        if (parser.isSet("all"))
        {
            for (const auto &v : store.references())
            {
                const auto r = v.toObject();
                if (r.value("accountId").toString() == accountId)
                {
                    ids << r.value("id").toString();
                }
            }
            if (ids.isEmpty())
            {
                return output({{"ok", true}, {"deletedCount", 0}});
            }
        }
        else if (parser.isSet("reference"))
        {
            for (const QString &part : parser.value("reference").split(',', Qt::SkipEmptyParts))
            {
                const QString id = part.trimmed();
                const auto r = store.reference(id);
                if (r.isEmpty() || r.value("accountId").toString() != accountId)
                {
                    return error("Reference not found for this account: " + id);
                }
                ids << id;
            }
        }
        if (ids.isEmpty())
        {
            return error("Specify --reference <id[,id...]> or --all for delete-references.");
        }
        if (!store.removeReferences(ids))
        {
            return error(store.lastError());
        }
        return output({{"ok", true}, {"deletedCount", ids.size()}});
    }
    if (action == "scroll-and-save")
    {
        QString platformId = parser.value("platform").trimmed().toLower();
        QString influencerId;
        QString queryOrUrl = parser.isSet("query") ? parser.value("query").trimmed() : parser.value("url").trimmed();
        if (parser.isSet("influencer"))
        {
            const QString infArg = parser.value("influencer").trimmed();
            QJsonObject chosenInf = store.influencer(infArg);
            if (chosenInf.isEmpty())
            {
                const QString normH = ResearchStore::normalizeInfluencerHandle(infArg, platformId);
                for (const auto &v : store.influencers(accountId, platformId))
                {
                    if (v.toObject().value("handle").toString().compare(normH, Qt::CaseInsensitive) == 0)
                    {
                        chosenInf = v.toObject();
                        break;
                    }
                }
            }
            if (chosenInf.isEmpty() || chosenInf.value("accountId").toString() != accountId)
            {
                return error("Influencer not found for this account: " + infArg);
            }
            influencerId = chosenInf.value("id").toString();
            platformId = chosenInf.value("platform").toString().trimmed().toLower();
            queryOrUrl = chosenInf.value("url").toString();
        }
        const auto *platform = AbstractSocialAccount::ALL_SOCIAL_ACCOUNTS().value(platformId);
        if (!platform || !platform->supportsSpyScrollAndSave())
            return error("Unsupported platform for scroll-and-save.");
        const auto spyMode = AbstractSocialAccount::spyModeFromKey(parser.value("mode"));
        const bool isHumanPick = (spyMode == AbstractSocialAccount::SpyMode::HumanPick);
        if (queryOrUrl.isEmpty() && !isHumanPick)
            return error("--query, --url, or --influencer is required for scroll-and-save.");
        const int maxPosts = qMax(1, parser.value("max-posts").toInt());
        const int minEngagement = qMax(0, parser.value("min-engagement").toInt());
        const int maxDaysOld = qMax(0, parser.value("max-days-old").toInt());
        const QString downloadDir = store.directory().filePath(QStringLiteral("spy_downloads"));
        QDir().mkpath(downloadDir);
        const QJsonObject spyContext = store.spyContextPayload(accountId, platformId);
        QEventLoop loop;
        AbstractSocialAccount::SpyResult spyRes;
        QCoro::connect(
            platform->spyScrollAndSaveMode(queryOrUrl, downloadDir, maxPosts, spyMode, minEngagement, spyContext, maxDaysOld),
            &loop,
            [&spyRes, &loop](AbstractSocialAccount::SpyResult r) {
                spyRes = std::move(r);
                loop.quit();
            });
        loop.exec();
        if (!spyRes.errorMessage.isEmpty() && spyRes.posts.isEmpty())
            return error(spyRes.errorMessage);
        for (const QString &starred : spyRes.starredInfluencers)
        {
            store.addInfluencer(accountId, platformId, starred);
        }
        const QString productId = parser.value("product").trimmed();
        QJsonArray referenceIds;
        int matchedTargetInfPicks = 0;
        for (const auto &post : spyRes.posts)
        {
            if (!isHumanPick && !post.postUrl.isEmpty() && store.isRejectedUrl(accountId, post.postUrl))
            {
                continue;
            }
            const QString id = store.addReference(accountId, post.postUrl, post.title.isEmpty() ? post.postUrl : post.title, post.localMediaPath);
            if (id.isEmpty()) continue;
            const QString existingStatus = store.reference(id).value("status").toString();
            if (!isHumanPick && (existingStatus == QLatin1String("rejected") || existingStatus == QLatin1String("approved")))
            {
                continue;
            }
            if (!post.localMediaPath.isEmpty() && QFileInfo::exists(post.localMediaPath)
                && store.mediaPath(store.reference(id)).isEmpty())
            {
                store.attachMedia(id, post.localMediaPath, !isHumanPick);
            }
            QJsonObject patch;
            if (!productId.isEmpty() && !store.product(productId).isEmpty())
                patch.insert("productId", productId);
            QJsonObject stats = store.reference(id).value("stats").toObject();
            if (post.views >= 0) stats.insert("views", post.views);
            if (post.likes >= 0) stats.insert("likes", post.likes);
            if (post.comments >= 0) stats.insert("comments", post.comments);
            if (post.shares >= 0)
            {
                stats.insert("shares", post.shares);
                if (platformId == QLatin1String("pinterest")) stats.insert("saves", post.shares);
            }
            if (!post.author.isEmpty()) stats.insert("author", post.author);
            if (!post.publishedAt.isEmpty()) stats.insert("publishedAt", post.publishedAt);
            if (post.isAd) stats.insert("isAd", true);
            if (!stats.isEmpty()) patch.insert("stats", stats);
            if (!patch.isEmpty()) store.updateReference(id, patch);
            if (isHumanPick && store.reference(id).value("status").toString() != QLatin1String("approved"))
            {
                store.review({id}, QStringLiteral("approved"), QStringLiteral("Picked in browser"));
            }
            matchedTargetInfPicks += store.recordInfluencerPickByAuthorOrUrl(accountId, platformId, post.author, post.postUrl);
            referenceIds.append(id);
        }
        if (!influencerId.isEmpty())
        {
            const int extraCount = (matchedTargetInfPicks > 0) ? 0 : int(referenceIds.size());
            store.recordInfluencerActivity(influencerId, true, !referenceIds.isEmpty(), extraCount);
        }
        if (spyRes.browsedCount > 0)
        {
            store.recordSpySession(accountId, QJsonObject{
                {"platform", platform->getName()},
                {"platformId", platformId},
                {"query", queryOrUrl},
                {"mode", AbstractSocialAccount::spyModeKey(spyMode)},
                {"browsedCount", spyRes.browsedCount},
                {"savedCount", int(referenceIds.size())},
                {"rejectedCount", spyRes.rejectedCount},
                {"minEngagement", spyRes.minEngagement},
                {"maxDaysOld", spyRes.maxDaysOld}
            });
        }
        const double rejectRate = spyRes.browsedCount > 0
            ? (100.0 * double(spyRes.rejectedCount) / double(spyRes.browsedCount))
            : 0.0;
        return output({
            {"ok", true},
            {"browsedCount", spyRes.browsedCount},
            {"savedCount", referenceIds.size()},
            {"rejectedCount", spyRes.rejectedCount},
            {"rejectRatePercent", qRound(rejectRate * 10.0) / 10.0},
            {"referenceIds", referenceIds}
        });
    }
    const auto reference = store.reference(parser.value("reference"));
    if (reference.isEmpty() || reference.value("accountId").toString() != accountId) return error("Reference not found for this account.");
    if (action == "link-product")
    {
        if (store.product(parser.value("product")).isEmpty()) return error("--product must identify an imported product group.");
        const bool ok = store.updateReference(parser.value("reference"), {{"productId", parser.value("product")}});
        return ok ? output({{"ok", true}}) : error(store.lastError());
    }
    if (action == "review")
    {
        if (!QStringList{"pending", "approved", "rejected"}.contains(parser.value("status"))) return error("--status must be pending, approved, or rejected.");
        const bool ok = store.review({parser.value("reference")}, parser.value("status"), parser.value("reason"));
        return ok ? output({{"ok", true}}) : error(store.lastError());
    }
    const QString chosenProductId = parser.isSet("product")
        ? parser.value("product").trimmed()
        : reference.value("productId").toString();
    const auto product = store.product(chosenProductId);
    QJsonObject context{{"schemaVersion", 1}, {"accountId", accountId}, {"profile", store.profile(accountId)},
                        {"product", product}, {"reference", reference}, {"referenceMediaPath", store.mediaPath(reference)}};
    TableProjects projects(workspace);
    QString message;
    const QString image = parser.isSet("image") ? parser.value("image") : product.value("localImage").toString();
    const int row = ResearchProject::create(projects, context, image, &message);
    if (row < 0) return error(message);
    return output({{"ok", true}, {"projectId", projects.projectId(row).toString(QUuid::WithoutBraces)}});
}
