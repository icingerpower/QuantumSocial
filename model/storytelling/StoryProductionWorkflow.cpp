// GCC 13 miscompiles some coroutine call shapes at -O2/-O3 — force -O1 for
// this translation unit, same workaround used elsewhere for QCoro-based code.
#pragma GCC optimize("O1")

#include "StoryProductionWorkflow.h"
#include "StoryDevelopment.h"
#include "DramaDirection.h"
#include "StoryRoughCut.h"
#include <QUuid>

#include "AbstractCli.h"
#include "model/PromptLessons.h"
#include "model/imagegen/AbstractImageGenerator.h"
#include "model/videogen/AbstractVideoGenerator.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videogen/UpgradeOverlayComposer.h"
#include "model/videogen/VideoClipProcessing.h"
#include "model/videogen/VideoGenerationWorkflow.h"

#include <QCoro/QCoroTimer>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QScopedValueRollback>

#include <chrono>
#include <cmath>
#include <utility>

namespace Storytelling
{

namespace {

QString vehicleRule(const QString &step);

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

// Retry an unreadable review on the same evidence. A valid negative verdict
// must go through repair, never a loop asking for a more favorable opinion.
using MediaCheck = bool (*)(const QJsonObject &);
QCoro::Task<QJsonObject> mediaReview(AbstractCli *cli, QString folder, QString prompt, QString output,
                                     MediaCheck valid, const bool &cancelled, int attempts = 3)
{
    for (int pass = 1; pass <= attempts && !cancelled; ++pass)
    {
        if (!output.isEmpty() && QFile::exists(output) && !QFile::remove(output)) break;
        const auto reply = co_await cli->runPrompt(prompt, folder);
        if (cancelled) break;
        if (reply.exitCode == 0)
        {
            QJsonObject obj;
            if (!output.isEmpty())
            {
                QFile file(output);
                if (file.open(QIODevice::ReadOnly)) obj = QJsonDocument::fromJson(file.readAll()).object();
            }
            if (!valid(obj)) obj = parseFirstJson(reply.output);
            if (valid(obj)) co_return obj;
        }
        const auto kind = cli->classifyError(reply.errorOutput + "\n" + reply.output);
        if (kind == CliErrorKind::QuotaExceeded || kind == CliErrorKind::AuthRequired) break;
        prompt += "\nYour response could not be verified. Inspect the same files again and return ALL required "
                  "JSON fields. Keep real defects and specify the concrete correction for each.";
    }
    co_return QJsonObject{};
}

bool verifiedCorrection(const QJsonObject &obj)
{
    return obj.value("correctionVerified").isBool()
        && !obj.value("correctionEvidence").toString().trimmed().isEmpty();
}

QString correctionCheck(const QString &note)
{
    return "\nHuman correction to verify independently: " + note
        + "\nInspect the affected detail at full size. For anatomy trace shoulder, elbow, wrist, hand and "
          "contact on the correct side. Include boolean correctionVerified and a specific visual observation "
          "in correctionEvidence. Set false if unresolved, ambiguous or hidden. An unresolved defect is "
          "critical even if the rest is excellent. Give a concrete alternative pose or angle.";
}

QCoro::Task<bool> reframeCorrection(ShotContract &shot, AbstractCli *reviewer, QString folder,
                                    QString note, QString failure, const bool &cancelled)
{
    if (!reviewer) co_return false;
    const auto request = QStringLiteral(
        "HUMAN FRAME CORRECTION. Inspect the old frame if available. Replace conflicting staging in both "
        "prompts and prop positions. Choose a materially different, physically natural pose or angle for "
        "the affected detail. For bent arms keep both elbows visible and contact at a comfortable height. "
        "Preserve the exact starting cast, wardrobe, location, emotional cue, action, prop ownership, "
        "timing and adjacent continuity. No dialogue in prompts. Do not write files. Return JSON with "
        "complete nonempty startFramePrompt and videoPrompt, plus updated propStart and propEnd strings "
        "where present. Avoid the failed staging.\n")
        + Development::compact({{"request", note}, {"failure", failure}, {"oldFrame", shot.startFramePath},
            {"startFramePrompt", shot.startFramePrompt}, {"videoPrompt", shot.videoPrompt},
            {"direction", shot.direction}, {"preserve", shot.mustPreserve}, {"line", shot.spokenDialogue}});
    const auto change = co_await mediaReview(reviewer, folder, request, {},
        [](const QJsonObject &o) {
            return !o.value("startFramePrompt").toString().trimmed().isEmpty()
                && !o.value("videoPrompt").toString().trimmed().isEmpty();
        }, cancelled, 2);
    auto revised = shot;
    revised.startFramePrompt = change.value("startFramePrompt").toString().trimmed();
    revised.videoPrompt = change.value("videoPrompt").toString().trimmed();
    if (revised.startFramePrompt.isEmpty() || revised.startFramePrompt == shot.startFramePrompt
        || revised.videoPrompt.isEmpty() || revised.videoPrompt == shot.videoPrompt) co_return false;
    for (const auto key : {"propStart", "propEnd"})
    {
        if (shot.direction.value(key).toString().isEmpty()) continue;
        const auto position = change.value(key).toString().trimmed();
        if (position.isEmpty()) co_return false;
        revised.direction.insert(key, position);
    }
    auto issues = Direction::issues(revised);
    for (const auto &existing : Direction::issues(shot)) issues.removeOne(existing);
    if (!issues.isEmpty()) co_return false;
    shot = revised;
    co_return true;
}

// Keep speech and its timing on the original beat. A provider-incompatible
// reference can be replaced by a listener angle, never by disguising the image.
QCoro::Task<bool> referenceAlternative(StoryProductionState &state, int index, AbstractCli *director,
                                       QString folder, QString reason, const bool &cancelled)
{
    auto &source = state.shots[index];
    if (!director || source.triggerUpgradeOverlay || source.generationMode != "frames_to_video"
        || source.direction.contains("referenceFallback")) co_return false;
    QJsonObject cast;
    for (const auto &actor : state.bible.cast)
        cast.insert(actor.characterId, actor.name + " " + actor.appearanceDescription);
    const auto request = QStringLiteral(
        "DIRECTOR REFERENCE RECOVERY. The provider failed at the indicated step. Choose ONE compatible "
        "alternative composition. Never resubmit or disguise an unsupported reference. For minors use only "
        "an adult listener already in this scene and play the original speaker off camera. Keep dialogue, "
        "timing, location, look and emotional cause exactly. For audio failure show only a silent listener "
        "and keep the speaker off camera. Give the listener a distinct reaction before "
        "the reply. No new people or words. Return {} if the event cannot be preserved. Otherwise return "
        "JSON with strings actorId, expression (before -> after), sceneSummary, startFramePrompt, "
        "videoPrompt (visual action only), action, change, propStart, propEnd. No files.\n")
        + Development::compact({{"reason", reason}, {"cast", cast}, {"line", source.spokenDialogue},
            {"speaker", source.speakerId}, {"direction", source.direction}, {"scene", source.sceneSummary},
            {"previous", index ? state.shots.at(index - 1).sceneSummary : QString{}},
            {"next", index + 1 < state.shots.size() ? state.shots.at(index + 1).sceneSummary : QString{}}});
    const auto reply = co_await director->runPrompt(request, folder);
    if (reply.exitCode != 0 || cancelled) co_return false;
    const auto plan = parseFirstJson(reply.output);
    const auto text = [&](const char *key) { return plan.value(key).toString().trimmed(); };
    const auto actor = text("actorId");
    if (!cast.contains(actor) || !text("expression").contains("->") || text("action").isEmpty()
        || text("change").isEmpty() || text("sceneSummary").isEmpty() || text("videoPrompt").isEmpty()
        || text("startFramePrompt").isEmpty() || text("startFramePrompt") == source.startFramePrompt
        || (reason == "audio" && actor == source.speakerId)
        || (reason == "unsupported_reference" && source.characterIds.contains(actor))) co_return false;
    auto angle = source;
    angle.characterIds = QStringList{actor};
    angle.sceneSummary = text("sceneSummary");
    angle.startFramePrompt = text("startFramePrompt");
    angle.videoPrompt = text("videoPrompt");
    angle.cameraMotion = "static";
    auto &d = angle.direction;
    d.insert("referenceFallback", reason);
    if (d.value("emotion") == "ordinary") d.insert("listener", actor);
    d.insert("atStart", QJsonArray{actor});
    d.insert("enter", QJsonArray{});
    d.insert("emotions", QJsonObject{{actor, text("expression")}});
    for (const auto key : {"action", "change", "propStart", "propEnd"}) d.insert(key, text(key));
    if (!angle.spokenDialogue.isEmpty() && angle.speakerId != actor && angle.speakerMode == "on_camera")
        angle.speakerMode = "off_camera";
    if (!Direction::issues(angle).isEmpty()) co_return false;
    const int part = state.shotPartNumber(index);
    const auto original = source;
    const auto prior = Development::validatePart(state, part);
    source = angle;
    auto issues = Development::validatePart(state, part);
    for (const auto &existing : prior) issues.removeOne(existing);
    if (!issues.isEmpty())
    {
        source = original;
        co_return false;
    }
    source.startFrameApproved = false;
    source.startFramePath.clear();
    co_return true;
}

QCoro::Task<QJsonObject> localDialogue(QString action, QString folder, QJsonObject request, const bool &cancelled)
{
    if (cancelled) co_return QJsonObject{{"error", "Cancelled."}};
    QProcess process;
    process.setWorkingDirectory(folder);
    const auto script = QDir(QStringLiteral(VIDEO_GEN_SCRIPT_DIR)).filePath("story_dialogue.py");
    process.start("python3", {script, action});
    process.write(QJsonDocument(request).toJson(QJsonDocument::Compact));
    process.closeWriteChannel();
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning && !cancelled && timer.elapsed() < 120000)
        co_await QCoro::sleepFor(std::chrono::milliseconds(100));
    if (process.state() != QProcess::NotRunning)
    {
        process.kill();
        process.waitForFinished(1000);
    }
    const auto result = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
    if (!cancelled && process.exitCode() == 0 && QFileInfo(result.value("path").toString()).size() > 0)
        co_return result;
    QString error = result.value("error").toString();
    if (error.isEmpty()) error = cancelled ? "Cancelled." : "Check the local voice installation and FFmpeg.";
    co_return QJsonObject{{"error", error}};
}

// Move only verified off-camera speech. A different visual defect needs a new take.
QJsonObject timingRepair(const ShotContract &shot, const ShotReview &review)
{
    const auto &p = review.performance;
    if (review.status != "REJECTED" || shot.speakerMode != "off_camera"
        || shot.characterIds.contains(shot.speakerId) || shot.spokenDialogue.isEmpty()
        || shot.direction.value("timing") != "after" || !p.value("audioChecked").toBool()
        || !p.value("complete").toBool() || !p.value("visible").toBool()
        || shot.videoPath.endsWith(".retimed.mp4") || !shot.trimmedVideoPath.isEmpty()) return {};
    const double trigger = p.value("triggerSec").toDouble(-1);
    const double reaction = p.value("reactionSec").toDouble(-1);
    const double advance = trigger - reaction + .12;
    if (reaction < 0 || reaction >= trigger || advance > 1 || reaction >= shot.targetEditDurationSec) return {};
    for (const auto &d : review.defects)
        if (d.severity != "MINOR" && d.code != "DIALOGUE_SYNC" && d.code != "INCOMPLETE_ACTION") return {};
    auto measured = shot;
    measured.reviews.append(review);
    const auto cues = Development::timedSubtitles(measured, shot.spokenDialogue, shot.targetEditDurationSec, 0.);
    if (cues.isEmpty() || cues.first().startSec < advance + .16
        || std::abs(cues.last().endSec - trigger) > .12) return {};
    return {{"source", shot.videoPath}, {"speechStart", cues.first().startSec},
            {"speechEnd", cues.last().endSec}, {"advance", advance}};
}

QString normalizedMotion(QString text)
{
    static const QRegularExpression punctuation(R"([^\p{L}\p{N}]+)");
    return text.toCaseFolded().replace(punctuation, " ").simplified();
}

QCoro::Task<QString> correctedMotion(StoryProductionWorkflow *workflow, const ShotContract &shot,
                                      const ShotReview &review, AbstractCli *decisionCli, QDir shotDir,
                                      QString candidateClip, QString note, const bool &cancelled)
{
    if (!decisionCli) co_return QString{};
    emit workflow->progress(StoryProductionWorkflow::tr("[%1] Requesting a corrected motion prompt.").arg(shot.shotId));
    QString request = "MOTION REPAIR EDITOR. Inspect the failed take and review frames. "
        "Replace the visual motion prompt with a materially different solution to the failure. "
        "Keep the approved image, cast, off-camera speakers, cue, outfit, required action and ending. "
        "One action, static camera and background. No extra people, dialogue, text or screens. "
        "Speech is supplied separately. Use the edit length for all timing. Describe only the action to film. "
        "Omit lists of forbidden things and negative instructions about unrelated objects. "
        "Return JSON {\"videoPrompt\":\"...\"}.\n"
        + Development::compact({{"take", shotDir.relativeFilePath(candidateClip)}, {"direction", shot.direction},
            {"editSec", shot.targetEditDurationSec}, {"original", shot.videoPrompt}, {"request", note},
            {"dialogue", shot.spokenDialogue}, {"review", review.toJson()}});
    for (int pass = 0; pass < 2 && !cancelled; ++pass)
    {
        const auto repair = co_await mediaReview(decisionCli, shotDir.absolutePath(), request, {},
            [](const QJsonObject &o) { return o.value("videoPrompt").isString(); }, cancelled, 1);
        if (repair.isEmpty()) continue;
        auto corrected = shot;
        corrected.videoPrompt = repair.value("videoPrompt").toString().trimmed();
        auto issues = Direction::issues(corrected);
        if (normalizedMotion(corrected.videoPrompt).isEmpty()
            || normalizedMotion(corrected.videoPrompt) == normalizedMotion(shot.videoPrompt))
            issues << "Supply a different, nonempty action or timing.";
        if (!shot.spokenDialogue.isEmpty() && corrected.videoPrompt.contains(shot.spokenDialogue, Qt::CaseInsensitive))
            issues << "Omit the line. The application adds it once.";
        if (issues.isEmpty())
        {
            co_return corrected.videoPrompt;
        }
        emit workflow->progress(StoryProductionWorkflow::tr("[%1] Motion rewrite needs revision. %2").arg(shot.shotId, issues.join(" / ")));
        request += "\nRejected rewrite: " + corrected.videoPrompt + "\nFix: " + issues.join(" / ");
    }
    co_return QString{};
}

// Rejected prompt drafts do not consume a take. Try both strategies before
// stopping, including when reopening a previously escalated replacement.
QCoro::Task<bool> repairRejectedTake(StoryProductionWorkflow *workflow, ShotContract &shot,
    ShotReview &review, AbstractCli *director, AbstractCli *reviewer, bool canGenerateFrame,
    QDir folder, QString clip, QString note, const bool &cancelled)
{
    const bool canReframe = canGenerateFrame && shot.generationMode == "frames_to_video" && !shot.triggerUpgradeOverlay;
    const bool preferReframe = canReframe && (shot.attemptsUsed >= 2 || review.repairAction == "REDESIGN_SHOT");
    for (int pass = 0; pass < 2 && !cancelled; ++pass)
    {
        if ((pass == 0) == preferReframe)
        {
            if (!canReframe) continue;
            emit workflow->progress(StoryProductionWorkflow::tr("[%1] Trying a different camera angle for the same action.").arg(shot.shotId));
            const bool restaged = co_await reframeCorrection(shot, director, folder.absolutePath(),
                note + "\nChange the framing to remove the failure. Preserve off-camera speakers, "
                "entrances, required vehicle action, listener and screen direction.", review.summary, cancelled);
            if (!restaged) continue;
            review.repairAction = "REBUILD_START_FRAME";
            review.repairInstruction = shot.startFramePrompt;
        }
        else
        {
            const QString motion = co_await correctedMotion(workflow, shot, review, reviewer, folder, clip, note, cancelled);
            if (motion.isEmpty()) continue;
            review.repairInstruction = motion;
            review.repairAction = "SIMPLIFY_SHOT";
        }
        co_return !cancelled;
    }
    co_return false;
}

// Exclude volatile browser/session settings. Image contents matter even when the path is reused.
QString takeSignature(const QString &prompt, const QStringList &images, const QVariantMap &settings)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(normalizedMotion(prompt).toUtf8());
    for (const auto key : {"durationSec", "veoModel", "resolution", "imageInputMode"})
        hash.addData(("|" + settings.value(key).toString()).toUtf8());
    for (const auto &path : images)
    {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) hash.addData(&file);
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool imageVerdict(const QJsonObject &obj)
{
    return obj.value("ok").isBool();
}

bool basicMotionVerdict(const QJsonObject &obj)
{
    return (obj.value("status") == "APPROVED" || obj.value("status") == "REJECTED")
        && obj.value("defects").isArray() && obj.value("narrativeExecution").isDouble();
}

bool motionVerdict(const QJsonObject &obj)
{
    if (!basicMotionVerdict(obj)) return false;
    for (const auto key : {"productAccuracy", "characterConsistency", "motionQuality", "narrativeExecution"})
    {
        const int value = obj.value(key).toInt(-1);
        if (value < 0 || value > 100) return false;
    }
    return true;
}

// An incomplete action can mean the director asked for an extra beat. A second
// editor must see the requested action in the actual cut before we can use it.
// Never use this exception for dialogue, reactions, vehicle actions or other defects.
bool disputedAction(const ShotContract &shot, const ShotReview &review)
{
    if (!shot.spokenDialogue.isEmpty() || shot.triggerUpgradeOverlay
        || shot.direction.value("emotion") != "ordinary" || shot.direction.contains("vehicleAction")
        || review.status != "REJECTED" || review.defects.isEmpty()
        || review.motionQuality < 70 || review.characterConsistency < 70 || review.productAccuracy < 70)
        return false;
    bool incomplete = false;
    for (const auto &d : review.defects)
    {
        if (d.code == "INCOMPLETE_ACTION") incomplete = true;
        else if (d.severity != "MINOR") return false;
    }
    return incomplete;
}

QCoro::Task<ShotReview> arbitrateAction(AbstractCli *editor, const QDir &folder, const ShotContract &shot,
    const ShotReview &prior, const QString &path, const QString &note, int position, int count, const bool &cancelled)
{
    const QJsonObject context{{"file", folder.relativeFilePath(path)}, {"seconds", shot.targetEditDurationSec},
        {"angle", position}, {"count", count}, {"request", note}, {"planned", shot.sceneSummary},
        {"mustPreserve", shot.mustPreserve}, {"objection", prior.summary}};
    const auto prompt = QStringLiteral(R"(ACTION ARBITRATION. Inspect the actual silent angle through its edit time.
Judge the part of the user's request assigned to this angle. Distinguish the requested outcome from
extra choreography in the plan. For example, entering a room requires a visible threshold crossing.
A fully empty doorway or specific hold is mandatory only if requested or necessary for clarity.
Reject an implied or missing action, wrong order, early reveal, speech, broken anatomy, identity drift,
bad continuity or other material defect. Never invent what happens later. Report the observed time and
explain why the disputed detail is necessary or optional. Approve only if every required action is clear.
Return JSON {"status":"APPROVED|REJECTED","repairAction":"APPROVE|SIMPLIFY_SHOT","silent":true,
"correctionVerified":true,"eventSec":1.5,"correctionEvidence":"observed evidence and reasoning",
"productAccuracy":90,"characterConsistency":90,"motionQuality":90,"narrativeExecution":90,"defects":[]}.
Context JSON follows.
)") + Development::compact(context);
    const auto answer = co_await mediaReview(editor, folder.absolutePath(), prompt, {}, [](const QJsonObject &o) {
        return motionVerdict(o) && verifiedCorrection(o) && o.value("eventSec").isDouble() && o.value("silent").isBool();
    }, cancelled, 2);
    auto result = prior;
    if (answer.isEmpty())
    {
        result.repairAction = "REVIEW_PENDING";
        result.summary = "Action review unavailable. Saved the take without buying a retry.";
        co_return result;
    }
    auto fresh = ShotReview::fromJson(answer);
    const double event = answer.value("eventSec").toDouble(-1);
    const auto evidence = answer.value("correctionEvidence").toString();
    if (fresh.status != "APPROVED" || fresh.repairAction != "APPROVE" || !answer.value("silent").toBool()
        || !answer.value("correctionVerified").toBool() || event <= 0 || event >= shot.targetEditDurationSec
        || fresh.narrativeExecution < 70 || fresh.averageScore() < 68 || !fresh.defects.isEmpty())
    {
        result.summary = evidence;
        co_return result;
    }
    fresh.attempt = prior.attempt;
    fresh.subtitleSource = prior.subtitleSource;
    fresh.summary = evidence;
    co_return fresh;
}

bool audienceVerdict(const QJsonObject &obj)
{
    if (!obj.value("passed").isBool()) return false;
    for (const auto key : {"alignmentScore", "productClarityScore", "brandRecallScore", "emotionalImpactScore"})
    {
        const int value = obj.value(key).toInt(-1);
        if (value < 0 || value > 100) return false;
    }
    return true;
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

bool isAuthOnlyMessage(const QString &msg)
{
    return msg.contains(QLatin1String("authentication required"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("refresh_token_expired"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("sign in"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("se connecter"), Qt::CaseInsensitive);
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
        || msg.contains(QLatin1String("daily credit limit"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("monthly credit limit"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("daily generation limit"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("out of credits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("no credits remaining"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("not enough credits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("insufficient credits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("no more credits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("no credits left"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("0 credits remaining"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("crédits insuffisants"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("plus de crédits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("limite d'utilisation"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("limite quotidienne"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("aucun crédit restant"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("top up credits"), Qt::CaseInsensitive)
        || msg.contains(QLatin1String("upgrade to get more credits"), Qt::CaseInsensitive)
        || isAuthOnlyMessage(msg);
}

QString formatWaitDurationHuman(int totalSec)
{
    const int sec = qMax(1, totalSec);
    if (sec < 60)
    {
        return QStringLiteral("%1s").arg(sec);
    }
    const int totalMin = (sec + 59) / 60;
    const int hours = totalMin / 60;
    const int mins = totalMin % 60;
    if (hours > 0 && mins > 0)
    {
        return QStringLiteral("%1h %2m").arg(hours).arg(mins);
    }
    if (hours > 0)
    {
        return QStringLiteral("%1h").arg(hours);
    }
    return QStringLiteral("%1 min").arg(mins);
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
    if (m_replacement) m_replacement->cancel();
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

int StoryProductionWorkflow::computeVideoQuotaWaitSeconds(const QString &errorMsg, int waitRound)
{
    const QString text = errorMsg.trimmed();

    // 1. Explicit relative duration ("in 2 hours", "in 45 minutes", "dans 30 minutes", "in 1h 20m")
    {
        static const QRegularExpression reRel(
            QStringLiteral(R"(\b(?:in|after|dans)\s+(?:(\d+)\s*(?:h|hr|hrs|hour|hours|heure|heures)\b(?:\s*(?:and\s+|et\s+)?(\d+)\s*(?:m|min|mins|minute|minutes)\b)?|(\d+)\s*(?:m|min|mins|minute|minutes)\b))"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = reRel.match(text);
        if (m.hasMatch())
        {
            const int hrs = m.captured(1).toInt();
            const int mins = !m.captured(2).isEmpty() ? m.captured(2).toInt() : m.captured(3).toInt();
            const int secs = hrs * 3600 + mins * 60 + 60; // +60s safety margin
            if (secs >= 120)
            {
                return qBound(120, secs, 24 * 3600);
            }
        }
    }

    // 2. Explicit clock time ("at 14:30", "à 15:00", "at 3:00 PM")
    {
        static const QRegularExpression reClock(
            QStringLiteral(R"(\b(?:at|à|until|jusqu'à)\s+(\d{1,2})(?::(\d{2}))?\s*(am|pm)?\b)"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = reClock.match(text);
        if (m.hasMatch())
        {
            int hh = m.captured(1).toInt();
            const int mm = m.captured(2).isEmpty() ? 0 : m.captured(2).toInt();
            const QString ampm = m.captured(3).toLower();
            if (ampm == QLatin1String("pm") && hh >= 1 && hh <= 11) hh += 12;
            if (ampm == QLatin1String("am") && hh == 12) hh = 0;
            if (hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59)
            {
                const QDateTime now = QDateTime::currentDateTime();
                QDateTime target(now.date(), QTime(hh, mm, 0));
                if (target <= now.addSecs(60))
                {
                    target = target.addDays(1);
                }
                const qint64 delta = now.secsTo(target) + 60;
                if (delta >= 120 && delta <= 24 * 3600)
                {
                    return int(delta);
                }
            }
        }
    }

    // 3. Daily/credit exhaustion hints: check after 30m first (in case credits are topped up or rolling reset), then every 60m.
    const bool isDailyOrCredit = text.contains(QLatin1String("daily"), Qt::CaseInsensitive)
        || text.contains(QLatin1String("quotidienne"), Qt::CaseInsensitive)
        || text.contains(QLatin1String("tomorrow"), Qt::CaseInsensitive)
        || text.contains(QLatin1String("demain"), Qt::CaseInsensitive)
        || text.contains(QLatin1String("credit"), Qt::CaseInsensitive)
        || text.contains(QLatin1String("crédit"), Qt::CaseInsensitive);
    if (isDailyOrCredit)
    {
        return (waitRound <= 1) ? (30 * 60) : (60 * 60);
    }

    // 4. Rolling usage / rate limit: progressive polite backoff (15m -> 30m -> 60m -> 60m).
    if (waitRound <= 1) return 15 * 60;
    if (waitRound == 2) return 30 * 60;
    return 60 * 60;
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
                                                                 QString *outError,
                                                                 AbstractCli *reviewer)
{
    if (outQuotaExceeded) *outQuotaExceeded = false;
    if (outError) outError->clear();
    if (!imageCli)
    {
        if (outError) *outError = tr("No image-capable CLI selected.");
        co_return false;
    }
    const QString targetPath = QDir(workingDir).absoluteFilePath(expectedFileName);
    for (int attempt = 1; attempt <= (reviewer ? 3 : 2) && !m_cancelled; ++attempt)
    {
        if (attempt == 3)
        {
            emit progress(tr("Reviewer — simplifying the failed image request for %1").arg(expectedFileName));
            const auto response = co_await mediaReview(reviewer, workingDir,
                "Two image requests produced no usable file. Return JSON with field prompt containing a complete "
                "simpler visual description. Keep the same subject, product, references, cast, look and starting "
                "expression. Do not generate any files. Original request:\n" + prompt, {},
                [](const QJsonObject &o) { return o.value("prompt").isString(); }, m_cancelled, 2);
            const auto revised = response.value("prompt").toString().trimmed();
            if (revised.isEmpty() || m_cancelled || !Direction::visualRisk(revised).isEmpty()) break;
            prompt = revised + "\nSave the image in the current working directory as exactly '" + expectedFileName + "'.";
        }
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
                                                          int onlyShotIndex,
                                                          int onlyPartNumber,
                                                          bool continueOnEscalation)
{
    if (!imageCli)
    {
        emit progress(tr("Cannot generate Production Bible keyframes: no image-capable CLI selected."));
        co_return false;
    }
    const auto durationIssue = Development::runtimeIssue(m_state);
    if (!durationIssue.isEmpty())
    {
        emit paused(durationIssue);
        co_return false;
    }
    m_running = true;
    m_cancelled = false;

    const QDir assetsDir(Development::productionDir(projectDir, m_state).absoluteFilePath(QStringLiteral("story_assets")));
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
        // Filter to products relevant to this shot's outfitLookId (multi-day wardrobe isolation!)
        QStringList lookProductFilter;
        if (!shot.outfitLookId.trimmed().isEmpty())
        {
            const StoryOutfitLook lk = m_state.bible.findOutfitLookById(shot.outfitLookId);
            if (!lk.productIds.isEmpty())
            {
                lookProductFilter = lk.productIds;
            }
        }
        const QString targetKey = !shot.featuredProductId.trimmed().isEmpty()
            ? shot.featuredProductId.trimmed()
            : shot.featuredProductName.trimmed();
        if (!lookProductFilter.isEmpty() || !shot.direction.isEmpty())
        {
            QList<StagedProductRef> filtered;
            for (const auto &sr : ordered)
            {
                bool inLook = false;
                for (const QString &lid : lookProductFilter)
                {
                    if (sr.productId.compare(lid, Qt::CaseInsensitive) == 0
                        || sr.displayName.compare(lid, Qt::CaseInsensitive) == 0)
                    {
                        inLook = true;
                        break;
                    }
                }
                const bool isSpot = !targetKey.isEmpty()
                    && (sr.productId.compare(targetKey, Qt::CaseInsensitive) == 0
                        || sr.displayName.compare(targetKey, Qt::CaseInsensitive) == 0);
                if (inLook || isSpot)
                {
                    filtered.append(sr);
                }
            }
            if (!filtered.isEmpty() || !shot.direction.isEmpty())
            {
                ordered = filtered;
            }
        }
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

    // Compute target shot range: single shot, single chapter/part (1..3), or all shots
    int startIdx = 0;
    int endIdx = int(m_state.shots.size());
    if (onlyShotIndex >= 0)
    {
        startIdx = qBound(0, onlyShotIndex, qMax(0, int(m_state.shots.size()) - 1));
        endIdx = qMin<int>(startIdx + 1, m_state.shots.size());
    }
    else if (onlyPartNumber >= 1 && onlyPartNumber <= m_state.effectiveDeliveryParts())
    {
        const auto pr = m_state.shotRangeForPart(onlyPartNumber);
        startIdx = pr.first;
        endIdx = pr.second;
    }

    const bool strict = Direction::enabled(m_state);
    if (strict)
    {
        if (!decisionCli)
        {
            m_running = false;
            emit paused(tr("Select a visual reviewer before creating drama assets."));
            co_return false;
        }
        for (int i = startIdx; i < endIdx; ++i)
        {
            const auto &shot = m_state.shots.at(i);
            const auto problems = Direction::issues(shot);
            if (!problems.isEmpty())
            {
                m_running = false;
                emit paused(tr("%1 needs simpler direction before images. %2").arg(shot.shotId, problems.join(" / ")));
                co_return false;
            }
        }
    }

    // Collect cast IDs, location IDs, and product keys actually used in [startIdx, endIdx)
    QSet<QString> usedCastIds;
    QSet<QString> usedLocationIds;
    QSet<QString> usedProductKeys;
    for (int sIdx = startIdx; sIdx < endIdx; ++sIdx)
    {
        const auto &sh = m_state.shots[sIdx];
        for (const QString &cid : sh.characterIds)
        {
            if (!cid.trimmed().isEmpty()) usedCastIds.insert(cid.trimmed().toLower());
        }
        if (!sh.locationId.trimmed().isEmpty())
        {
            usedLocationIds.insert(sh.locationId.trimmed().toLower());
        }
        if (!sh.featuredProductId.trimmed().isEmpty())
        {
            usedProductKeys.insert(sh.featuredProductId.trimmed().toLower());
        }
        if (!sh.featuredProductName.trimmed().isEmpty())
        {
            usedProductKeys.insert(sh.featuredProductName.trimmed().toLower());
        }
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
            if (onlyPartNumber >= 1 && !usedProductKeys.isEmpty())
            {
                const bool inPart = usedProductKeys.contains(fp.productId.trimmed().toLower())
                    || usedProductKeys.contains(fp.displayName.trimmed().toLower());
                if (!inPart) continue;
            }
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

    // Determine which supporting cast portraits (beyond the main heroine & off-screen phone callers) need generating
    QList<int> supportingCastIndices;
    if (onlyShotIndex < 0)
    {
        for (int cIdx = 0; cIdx < m_state.bible.cast.size(); ++cIdx)
        {
            const auto &ch = m_state.bible.cast[cIdx];
            const bool isHeroine = (ch.role == QLatin1String("protagonist")
                                    || ch.characterId.compare(QLatin1String("heroine"), Qt::CaseInsensitive) == 0);
            const bool isOffscreenCaller = (ch.role.compare(QLatin1String("caller"), Qt::CaseInsensitive) == 0);
            if (isHeroine || isOffscreenCaller) continue;
            if (onlyPartNumber >= 1 && !usedCastIds.isEmpty()
                && !usedCastIds.contains(ch.characterId.trimmed().toLower())
                && !usedCastIds.contains(ch.name.trimmed().toLower()))
            {
                continue;
            }
            if (forceRegenerate || ch.referenceImagePath.isEmpty() || !QFileInfo::exists(ch.referenceImagePath))
            {
                supportingCastIndices.append(cIdx);
            }
        }
    }

    // Determine which named StoryLocations need establishing reference stills (loc_<id>.png)
    QList<int> locationIndices;
    if (onlyShotIndex < 0)
    {
        for (int lIdx = 0; lIdx < m_state.bible.locations.size(); ++lIdx)
        {
            const auto &loc = m_state.bible.locations[lIdx];
            if (loc.visualDescription.trimmed().isEmpty()) continue;
            if (onlyPartNumber >= 1 && !usedLocationIds.isEmpty()
                && !usedLocationIds.contains(loc.locationId.trimmed().toLower())
                && !usedLocationIds.contains(loc.name.trimmed().toLower()))
            {
                continue;
            }
            if (forceRegenerate || (strict && !loc.approved) || loc.referenceImagePath.isEmpty() || !QFileInfo::exists(loc.referenceImagePath))
            {
                locationIndices.append(lIdx);
            }
        }
    }

    // Optional recurring Series Star portrait reuse (same beloved heroine across daily episodes!)
    if (onlyShotIndex < 0 && !forceRegenerate
        && (m_state.bible.characterImagePath.isEmpty() || !QFileInfo::exists(m_state.bible.characterImagePath))
        && !m_state.seriesStarImagePath.isEmpty() && QFileInfo::exists(m_state.seriesStarImagePath))
    {
        const QString charPath = assetsDir.absoluteFilePath(QStringLiteral("bible_character.png"));
        if (stageFileIntoDir(m_state.seriesStarImagePath, assetsDir, QStringLiteral("bible_character.png")))
        {
            m_state.bible.characterImagePath = charPath;
            m_state.bible.characterApproved = true;
            _saveManifest();
            emit progress(tr("Production Bible — Reused Recurring Series Star portrait (%1).").arg(QFileInfo(m_state.seriesStarImagePath).fileName()));
        }
    }

    // Count exact asset steps upfront so the UI progress bar tracks real % across Bible + Cast + Locations + Card Icons + Keyframes
    const bool needCharStep = (onlyShotIndex < 0)
        && (forceRegenerate || m_state.bible.characterImagePath.isEmpty()
            || !QFileInfo::exists(m_state.bible.characterImagePath));
    int totalAssetSteps = (needCharStep ? 1 : 0)
        + int(supportingCastIndices.size())
        + int(locationIndices.size())
        + int(cardThumbIndices.size());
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
            const bool ok = co_await _generateImageWithCli(charPrompt, assetsDir.absolutePath(), charFile, imageCli, &quotaHit, &imgErr, strict ? decisionCli : nullptr);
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
        const bool okCast = co_await _generateImageWithCli(castPrompt, assetsDir.absolutePath(), castFile, imageCli, &quotaHit, &imgErr, strict ? decisionCli : nullptr);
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

    // 1a-bis. Multi-location visual reference stills (e.g. Plaza, Boutique, Restaurant) so returns to a setting match 100%
    for (int lIdx : locationIndices)
    {
        if (m_cancelled || lIdx < 0 || lIdx >= m_state.bible.locations.size())
        {
            break;
        }
        auto &loc = m_state.bible.locations[lIdx];
        const QString locLabel = loc.name.isEmpty() ? loc.locationId : loc.name;
        const QString locFile = QStringLiteral("loc_%1.png").arg(sanitizeIdForFile(loc.locationId));
        const QString locPath = assetsDir.absoluteFilePath(locFile);

        emit progressChanged(doneAssetSteps, safeTotalAssets,
                             tr("Asset %1/%2 — Generating location reference for %3...")
                                 .arg(doneAssetSteps + 1).arg(safeTotalAssets).arg(locLabel));
        emit progress(tr("Location Bible — Generating establishing reference still for %1 (%2)...").arg(locLabel, locFile));
        const QString locPrompt = QStringLiteral(
            "Generate a crisp high-resolution cinematic TV-drama establishing location reference photo (empty/ambient background, NO main actors) "
            "to lock architectural & lighting continuity across multiple shots in this setting:\n"
            "- Location name: %1\n"
            "- Visual architecture & decor: %2\n"
            "- Lighting & color grade: %3\n"
            "- Format: %4, clean cinematic film frame, zero text, logos, watermarks, or UI.\n"
            "Save the image in the current working directory as exactly '%5'. Reply with just the file name.")
            .arg(locLabel,
                 loc.visualDescription,
                 loc.lightingStyle.isEmpty() ? m_state.bible.lightingStyle : loc.lightingStyle,
                 m_state.videoFormatLabel,
                 locFile);
        bool quotaHit = false;
        QString imgErr;
        bool okLoc = false;
        QString request = locPrompt;
        if (strict)
        {
            loc.approved = false;
            loc.referenceImagePath.clear();
            request += "\nEmpty still set with fixed light and plain matte walls. No people, faces, vehicles, reflections, displays or text.";
        }
        for (int pass = 0; pass < 2 && !m_cancelled; ++pass)
        {
            okLoc = co_await _generateImageWithCli(request, assetsDir.absolutePath(), locFile, imageCli, &quotaHit, &imgErr, strict ? decisionCli : nullptr);
            if (!strict || !okLoc || quotaHit || m_cancelled) break;
            const auto review = co_await mediaReview(decisionCli, assetsDir.absolutePath(),
                "Inspect the empty location reference " + locFile + ". Reject any people, faces, screens, traffic, transit, "
                "mirrors or background activity. Return JSON with boolean ok and a complete replacement description "
                "in fix if rejected.", {}, imageVerdict, m_cancelled);
            okLoc = review.value("ok").toBool();
            if (okLoc) break;
            imgErr = tr("Location reference could not be verified as an empty, still set.");
            if (review.isEmpty()) break;
            const auto revised = review.value("fix").toString().trimmed();
            const auto backdrop = !revised.isEmpty() && Direction::visualRisk(revised).isEmpty()
                ? revised : "Plain matte wall, side light, stationary floor.";
            request = "Generate an empty quiet architectural detail for " + locLabel + ". " + backdrop
                + " No props, people, screens, transit, windows or text. "
                  "Save the image in the current working directory as exactly '" + locFile + "'.";
        }
        if (strict && !okLoc && !quotaHit)
        {
            // Omit an unsafe reference. The same minimal setting still applies to every angle.
            loc.visualDescription = "Plain matte wall, clear foreground, steady side light.";
            emit progress(tr("Using a plain backdrop for %1. %2").arg(locLabel, imgErr));
            _saveManifest();
            ++doneAssetSteps;
            continue;
        }
        if (quotaHit)
        {
            m_running = false;
            emit paused(tr("Image CLI (%1) quota/limit reached while generating location reference for %2: %3")
                            .arg(imageCli->getName(), locLabel, imgErr));
            emit imageCliQuotaReached(imageCli->getName(), imgErr);
            co_return false;
        }
        if (okLoc)
        {
            loc.referenceImagePath = locPath;
            loc.approved = true;
            ++generatedAssetCount;
            _saveManifest();
            emit progress(tr("Location Bible — ✓ Location reference ready for %1 (%2).").arg(locLabel, locFile));
        }
        else
        {
            ++failedAssetCount;
            lastAssetError = imgErr;
            emit progress(tr("Location Bible — Warning: location reference failed for %1: %2").arg(locLabel, imgErr));
        }
        ++doneAssetSteps;
        emit progressChanged(doneAssetSteps, safeTotalAssets,
                             okLoc ? tr("Location reference ready (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets)
                                   : tr("Location reference failed (%1/%2)").arg(doneAssetSteps).arg(safeTotalAssets));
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
        const bool okThumb = co_await _generateImageWithCli(thumbPrompt, assetsDir.absolutePath(), thumbFile, imageCli, &quotaHit, &imgErr, strict ? decisionCli : nullptr);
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

        const int version = shot.flowRecovery.value("frameVersion").toInt();
        const QString startFile = shot.shotId + (version ? QString("_v%1").arg(version) : QString{}) + "_start.png";
        const QString startPath = assetsDir.absoluteFilePath(startFile);
        const bool needStart = forceRegenerate || !shot.startFrameApproved || shot.startFramePath.isEmpty() || !QFileInfo::exists(shot.startFramePath);

        if (needStart && !shot.startFramePrompt.trimmed().isEmpty())
        {
            emit progressChanged(doneAssetSteps, safeTotalAssets,
                                 tr("Asset %1/%2 — [%3] Generating start keyframe...")
                                     .arg(doneAssetSteps + 1).arg(safeTotalAssets).arg(shot.shotId));
            emit progress(tr("[%1] Generating starting keyframe (%2)...").arg(shot.shotId, shot.narrativeFunction));
            shot.startFrameApproved = false;
            QString refClause;
            const bool hasMultiCastShot = !m_state.bible.cast.isEmpty() && !shot.characterIds.isEmpty();
            if (hasMultiCastShot)
            {
                for (const QString &cid : shot.characterIds)
                {
                    if (!shot.direction.isEmpty() && !shot.direction.value("atStart").toArray().contains(cid)) continue;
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
            if (shot.direction.isEmpty() && refClause.isEmpty() && !charRefFile.isEmpty())
            {
                refClause += QStringLiteral("- Character reference file in working directory: '%1' — preserve this EXACT same woman (face, hair, build).\n").arg(charRefFile);
            }
            // Multi-location setting lock (if shot references a named StoryLocation)
            QString shotLighting = m_state.bible.lightingStyle;
            if (!shot.locationId.trimmed().isEmpty())
            {
                const StoryLocation loc = m_state.bible.findLocationById(shot.locationId);
                if (!loc.lightingStyle.trimmed().isEmpty())
                {
                    shotLighting = loc.lightingStyle.trimmed();
                }
                if (!loc.referenceImagePath.isEmpty() && QFileInfo::exists(loc.referenceImagePath))
                {
                    refClause += QStringLiteral(
                        "- Location continuity reference file '%1' (%2): %3 — match this EXACT architecture, background, and atmosphere!\n")
                        .arg(QFileInfo(loc.referenceImagePath).fileName(),
                             loc.name.isEmpty() ? loc.locationId : loc.name,
                             loc.visualDescription);
                }
                else if (!loc.visualDescription.trimmed().isEmpty())
                {
                    refClause += QStringLiteral("- Setting (%1): %2\n")
                        .arg(loc.name.isEmpty() ? loc.locationId : loc.name, loc.visualDescription);
                }
            }
            const bool heroineVisible = shot.direction.isEmpty() || shot.direction.value("atStart").toArray().contains("heroine");
            const bool explicitBeforeLook = (shot.outfitLookId.compare(QLatin1String("before"), Qt::CaseInsensitive) == 0);
            const bool isPreUpgradeScene = explicitBeforeLook
                || (shot.outfitLookId.trimmed().isEmpty()
                    && firstUpgradeShotIdx > 0 && i < firstUpgradeShotIdx
                    && shot.featuredProductId.trimmed().isEmpty()
                    && shot.narrativeFunction != QLatin1String("discovery"));
            const auto vehicle = shot.direction.value("vehicleAction").toString();
            if (!heroineVisible)
            {
                if (vehicle.isEmpty() && shot.direction.value("atStart").toArray().isEmpty())
                    refClause += buildProductRefLines(shot, false);
            }
            else if (isPreUpgradeScene)
            {
                refClause += QStringLiteral(
                    "- PRE-UPGRADE STORY SCENE: The protagonist is still wearing her plain everyday BEFORE outfit (%1) — "
                    "do NOT show the upgraded Pradize pieces yet!\n")
                    .arg(m_state.bible.beforeOutfitDescription);
            }
            else
            {
                if (!shot.outfitLookId.trimmed().isEmpty())
                {
                    const StoryOutfitLook lk = m_state.bible.findOutfitLookById(shot.outfitLookId);
                    if (!lk.outfitDescription.trimmed().isEmpty())
                    {
                        refClause += QStringLiteral("- Protagonist wardrobe for %1: %2\n")
                            .arg(lk.dayLabel.isEmpty() ? lk.lookId : lk.dayLabel, lk.outfitDescription);
                    }
                }
                refClause += buildProductRefLines(shot, false);
            }

            // Same-scene emotional & spatial continuity from the immediately preceding shot
            // so keyframes never reset a stunned/hurt character back to a smiling reference portrait!
            QString prevSceneContinuityClause;
            if (i > 0)
            {
                const ShotContract &prevShot = m_state.shots[i - 1];
                const bool sameLocation = prevShot.locationId.trimmed().compare(
                    shot.locationId.trimmed(), Qt::CaseInsensitive) == 0;
                if (sameLocation)
                {
                    QString prevLine = prevShot.spokenDialogue.trimmed().isEmpty()
                        ? QStringLiteral("(silent beat)")
                        : QStringLiteral("\"%1\"").arg(prevShot.spokenDialogue.trimmed());
                    QString prevFileHint;
                    if (!prevShot.startFramePath.isEmpty() && QFileInfo::exists(prevShot.startFramePath)
                        && QFileInfo(prevShot.startFramePath).absolutePath() == assetsDir.absolutePath())
                    {
                        prevFileHint = QStringLiteral(" (see lighting/set continuity in '%1')")
                            .arg(QFileInfo(prevShot.startFramePath).fileName());
                    }
                    prevSceneContinuityClause = QStringLiteral(
                        "- Previous shot %1%2 showed %3 (dialogue %4). Continue the actors' last expressions, "
                        "positions and knowledge. Ignore the musical mood. A person unaware of a threat can be happy. "
                        "Draw the instant before this shot begins. Never anticipate an arrival or reaction.\n")
                        .arg(prevShot.shotId, prevFileHint, prevShot.sceneSummary, prevLine);
                    if (m_splitStart >= 0 && i > m_splitStart && prevShot.state == "APPROVED")
                    {
                        const auto ref = shot.shotId + "_previous_end.png";
                        if (stageFileIntoDir(prevShot.lastFrameImagePath, assetsDir, ref))
                            prevSceneContinuityClause += QStringLiteral(
                                "Inspect '%1' for continuity. Match shared furniture height relative to the actors, "
                                "place settings, clothing and hand positions across the cut. Keep the assigned framing "
                                "and starting cast. Do not copy people outside this angle.\n").arg(ref);
                    }
                }
            }

            const QString continuity = prevSceneContinuityClause;
            const QString originalFrame = shot.startFramePath;
            const bool correcting = !m_frameCorrection.isEmpty();
            if (!vehicle.isEmpty())
                refClause += "Only one car. Static background. No text, additional people or reflections. "
                    + (vehicle == "arrival" ? QString("No visible actors. Show the start of the approach.\n")
                                            : QString("Keep the actor inside the car, with the door already open.\n"));
            else if (strict)
                refClause += "Only the listed starting cast, fixed matte background, no extras, screens, transit, vehicles, moving reflections, text or effects.\n";
            constexpr int kMaxKeyframeQaRounds = 4;
            QString fixNote;
            QString lastQaSeverity = QStringLiteral("minor");
            for (int qaRound = 1; qaRound <= kMaxKeyframeQaRounds && !m_cancelled; ++qaRound)
            {
                if (correcting && (qaRound == 1 || lastQaSeverity == "critical"))
                {
                    emit progress(tr("[%1] Rewriting the pose and motion for your correction.").arg(shot.shotId));
                    const bool changed = co_await reframeCorrection(shot, decisionCli, assetsDir.absolutePath(),
                                                                    m_frameCorrection, fixNote, m_cancelled);
                    if (!changed)
                    {
                        lastQaSeverity = "critical";
                        fixNote = tr("Could not verify a new staging for the requested correction.");
                        break;
                    }
                }
                prevSceneContinuityClause = continuity;
                if (!shot.direction.isEmpty())
                {
                    auto d = shot.direction;
                    if (strict)
                        d = QJsonObject{{"atStart", d.value("atStart")}, {"enter", d.value("enter")},
                                        {"emotions", d.value("emotions")}, {"propStart", d.value("propStart")}};
                    d.remove("cause");
                    QJsonObject expressions;
                    for (const auto &actor : d.value("atStart").toArray())
                    {
                        const auto id = actor.toString();
                        expressions.insert(id, d.value("emotions").toObject().value(id).toString().section("->", 0, 0));
                    }
                    d.insert("emotions", expressions);
                    prevSceneContinuityClause += "Frame zero contract. Only atStart actors are in frame. "
                        "Every enter actor is still OFF SCREEN. Expression comes from this contract, never the music.\n"
                        + Development::compact(d) + "\n";
                }
                const QString kfPrompt = QStringLiteral(
                    "Generate a high-resolution %1 starting keyframe for shot %2 (%3) of a luxury fashion story:\n"
                    "%4"
                    "%10"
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
                         shotLighting,
                         shot.mustPreserve.isEmpty() ? m_state.bible.continuityRules : shot.mustPreserve,
                         fixNote.isEmpty() ? QString{} : QStringLiteral("- QA refinement fix (attempt %1/%2): %3\n").arg(qaRound).arg(kMaxKeyframeQaRounds).arg(fixNote),
                         startFile,
                         prevSceneContinuityClause);
                bool quotaHit = false;
                QString imgErr;
                const bool ok = co_await _generateImageWithCli(kfPrompt, assetsDir.absolutePath(), startFile, imageCli, &quotaHit, &imgErr, strict ? decisionCli : nullptr);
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
                    if (!(strict && continueOnEscalation) && !QFileInfo::exists(startPath))
                    {
                        ++failedAssetCount;
                    }
                    lastAssetError = imgErr;
                    lastQaSeverity = QStringLiteral("critical");
                    emit progress(tr("[%1] Warning: starting frame generation failed: %2").arg(shot.shotId, imgErr));
                    break;
                }
                ++generatedAssetCount;
                shot.startFramePath = startPath;

                // Validate starting keyframe via Vision QA before spending video credits
                if (decisionCli)
                {
                    const QString prodQaRef = allStagedNames.isEmpty()
                        ? QString{}
                        : QStringLiteral(" against exact featured product reference(s): %1").arg(allStagedNames.join(QStringLiteral(", ")));
                    const QString invQaNote = inventedSummary.isEmpty()
                        ? QString{}
                        : QStringLiteral("\nIntentional non-Pradize supporting props (verify consistent styling, do NOT reject for appearing): %1").arg(inventedSummary);
                    const QString qaPrompt = QStringLiteral(
                        "Inspect generated keyframe '%1'%2%3.\n"
                        "Brief: %4%5\n%6"
                        "Check: (1) exact featured product accuracy for every selected item shown, (2) character & room continuity, "
                        "(3) clean frame without text/watermarks/garbled anatomy, "
                        "(4) expressions match only what each actor knows before movement. Reject premature sadness or surprise, unmotivated smiles, unexpected arrivals and stiff lineups.\n"
                        "Classify defect severity honestly:\n"
                        "- \"critical\": wrong actor face/ethnicity, wrong FEATURED product silhouette/color/details, broken anatomy/extra limbs, baked text/watermarks, wrong characters present/missing, or blatantly wrong emotional state.\n"
                        "- \"minor\": subtle non-featured prop/jewelry details (e.g. ring stone shape, small sleeve gap, minor framing polish).\n"
                        "Reply STRICT JSON: {\"ok\": true|false, \"severity\": \"critical|minor\", \"fix\": \"concise fix if false\"}")
                        .arg(startFile,
                             prodQaRef,
                             charRefFile.isEmpty() ? QString{} : QStringLiteral(" and character bible '%1'").arg(charRefFile),
                             shot.startFramePrompt,
                             invQaNote,
                             prevSceneContinuityClause);
                    const QString checks = !vehicle.isEmpty()
                        ? "\nCheck only the START of this action. Require exactly one car, fixed background and correct starting pose. "
                          "Do not require the later action yet. " + vehicleRule(vehicle)
                        : strict ? QStringLiteral(
                        "\nCritical failures include ANY additional people, screen, transit, vehicles, crowd, busy reflection, "
                        "or background that would need animation. Suggest a clean static reverse angle preserving the exact starting cast.") : QString{};
                    const QString verification = correcting
                        ? correctionCheck(m_frameCorrection) + "\nCompare to the original if available: " + originalFrame
                        : QString{};
                    const MediaCheck verdict = correcting
                        ? +[](const QJsonObject &o) { return imageVerdict(o) && verifiedCorrection(o); }
                        : imageVerdict;
                    const auto qaObj = co_await mediaReview(decisionCli, assetsDir.absolutePath(),
                        qaPrompt + checks + verification, {}, verdict, m_cancelled, strict || correcting ? 3 : 1);
                    if (qaObj.isEmpty())
                    {
                        if (strict || correcting)
                        {
                            lastQaSeverity = "critical";
                            fixNote = tr("Keyframe review unavailable.");
                            break;
                        }
                        if (continueOnEscalation && !shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath))
                        {
                            emit progress(tr("⚠ [%1] Keyframe QA returned an unavailable response — keeping generated keyframe so continuous pipeline proceeds.").arg(shot.shotId));
                            shot.startFrameApproved = true;
                            break;
                        }
                        m_running = false;
                        emit paused(tr("%1 keyframe review unavailable. Retry the review before production.").arg(shot.shotId));
                        _saveManifest();
                        co_return false;
                    }
                    const bool unresolved = correcting && !qaObj.value("correctionVerified").toBool();
                    if (correcting)
                        emit progress(tr("[%1] Correction check — %2").arg(shot.shotId, qaObj.value("correctionEvidence").toString()));
                    if (!unresolved && qaObj.value("ok").toBool())
                    {
                        shot.startFrameApproved = true;
                        break;
                    }
                    fixNote = qaObj.value(QStringLiteral("fix")).toString().trimmed();
                    const QString sev = qaObj.value(QStringLiteral("severity")).toString().trimmed().toLower();
                    if (unresolved) fixNote = qaObj.value("correctionEvidence").toString() + " " + fixNote;
                    lastQaSeverity = (unresolved || sev == QLatin1String("critical") || ((strict || correcting) && sev != "minor")) ? QStringLiteral("critical") : QStringLiteral("minor");
                    emit progress(tr("[%1] Keyframe QA (attempt %2/%3, %4) requested fix: %5")
                                      .arg(shot.shotId).arg(qaRound).arg(kMaxKeyframeQaRounds).arg(lastQaSeverity, fixNote));

                    // Do NOT waste 4 attempts (10+ minutes) on purely cosmetic "minor" nitpicks
                    // (e.g. ring stone cut, tiny headroom/sleeve tweaks): give 1 polish retry, then
                    // accept the clean image on attempt 2 so overnight continuous runs move briskly!
                    if (lastQaSeverity != QLatin1String("critical") && qaRound >= 2)
                    {
                        shot.startFrameApproved = true;
                        shot.lastError = fixNote;
                        emit progress(tr("✓ [%1] Keeping clean keyframe after %2 attempt(s) (minor polish note only: %3).")
                                          .arg(shot.shotId).arg(qaRound).arg(fixNote));
                        break;
                    }

                    // On repeated critical defects (attempts 2 or 3), automatically simplify the scene's
                    // visual blocking/framing while STRICTLY preserving all Frame-0 atStart cast members!
                    if (!correcting && lastQaSeverity == QLatin1String("critical") && (qaRound == 2 || qaRound == 3) && !m_cancelled)
                    {
                        QStringList requiredVisibleActors;
                        if (shot.direction.value(QStringLiteral("atStart")).isArray())
                        {
                            for (const auto &v : shot.direction.value(QStringLiteral("atStart")).toArray())
                            {
                                const QString id = v.toString().trimmed();
                                if (!id.isEmpty())
                                {
                                    const StoryCharacter ch = m_state.bible.findCharacterById(id);
                                    requiredVisibleActors << (ch.name.isEmpty() ? id : QStringLiteral("%1 (%2)").arg(ch.name, id));
                                }
                            }
                        }
                        const bool emptyEntrance = shot.direction.value("atStart").isArray()
                            && !shot.direction.value("enter").toArray().isEmpty() && requiredVisibleActors.isEmpty();
                        if (requiredVisibleActors.isEmpty() && !emptyEntrance)
                        {
                            for (const QString &id : shot.characterIds)
                            {
                                const StoryCharacter ch = m_state.bible.findCharacterById(id);
                                requiredVisibleActors << (ch.name.isEmpty() ? id : QStringLiteral("%1 (%2)").arg(ch.name, id));
                            }
                        }
                        const QString castLockStr = emptyEntrance ? QStringLiteral("Empty opening. All entrants are still outside the frame.")
                            : requiredVisibleActors.isEmpty()
                            ? QStringLiteral("(keep all actors already in startFramePrompt)")
                            : requiredVisibleActors.join(QStringLiteral(", "));

                        emit progress(tr("🪄 [%1] Simplifying scene blocking & framing (preserving exact cast: %2) for attempt %3/%4...")
                                          .arg(shot.shotId, castLockStr,
                                               QString::number(qaRound + 1),
                                               QString::number(kMaxKeyframeQaRounds)));
                        const QString simplifyPrompt = QStringLiteral(
                            "The image generator hit a critical QA issue %1 times on this 9:16 vertical drama keyframe.\n"
                            "QA failure: %2\n\n"
                            "SIMPLIFY ONLY THE VISUAL BLOCKING & FRAMING so an AI image generator renders it cleanly on the next try, "
                            "while strictly preserving ALL story constraints:\n"
                            "1. MANDATORY FRAME-ZERO CAST LOCK (NEVER VIOLATE): Keep EVERY ONE of these required visible actors inside the frame: [%3]. "
                            "NEVER drop a required actor offscreen or turn a multi-actor shot into a solo close-up!\n"
                            "2. Remove fussy micro-prop geometry (tiny ring stone cuts, tricky overlapping hands, exact millimeter sleeve gaps, complex reflections).\n"
                            "3. Use a clean, straightforward waist-up or medium prestige-TV composition with natural relaxed posture and clear separation between actors.\n"
                            "4. Keep the exact location, outfits, emotional expressions from Frame-0 contract, and spoken dialogue (\"%4\").\n"
                            "5. Keep any featured Pradize product accurate ONLY if this shot explicitly showcases one (%5).\n"
                            "6. Update videoPrompt ONLY if needed so motion starts smoothly from your simpler Frame 0.\n\n"
                            "Current startFramePrompt: %6\n"
                            "Current videoPrompt: %7\n\n"
                            "Reply STRICT JSON ONLY: {\"startFramePrompt\": \"...\", \"videoPrompt\": \"...\"}")
                            .arg(qaRound)
                            .arg(fixNote,
                                 castLockStr,
                                 shot.spokenDialogue,
                                 shot.featuredProductName.isEmpty() ? QStringLiteral("none") : shot.featuredProductName,
                                 shot.startFramePrompt,
                                 shot.videoPrompt);
                        const auto simpObj = co_await mediaReview(decisionCli, assetsDir.absolutePath(), simplifyPrompt,
                            {}, [](const QJsonObject &o) { return !o.value("startFramePrompt").toString().trimmed().isEmpty(); },
                            m_cancelled, strict ? 2 : 1);
                        const QString simpSf = simpObj.value(QStringLiteral("startFramePrompt")).toString().trimmed();
                        const QString simpVp = simpObj.value(QStringLiteral("videoPrompt")).toString().trimmed();
                        if (!simpSf.isEmpty() && (!strict || Direction::visualRisk(simpSf + "\n" + simpVp).isEmpty()))
                        {
                            shot.startFramePrompt = simpSf;
                            if (!simpVp.isEmpty())
                            {
                                shot.videoPrompt = simpVp;
                            }
                            fixNote.clear();
                            _saveManifest();
                            emit shotUpdated(i);
                        }
                    }
                }
                else
                {
                    shot.startFrameApproved = true;
                    break;
                }
            }
            if (!shot.startFrameApproved)
            {
                const bool hasValidImage = !shot.startFramePath.isEmpty() && QFileInfo::exists(shot.startFramePath);
                if (strict && continueOnEscalation && !m_cancelled)
                {
                    shot.lastError = fixNote.isEmpty() ? tr("Missing verified starting image.") : fixNote;
                    shot.state = "ESCALATED";
                    emit progress(tr("[%1] Skipping motion until the frame is verified. %2").arg(shot.shotId, shot.lastError));
                    _saveManifest();
                    emit shotUpdated(i);
                    ++doneAssetSteps;
                    continue;
                }
                if (!correcting && !strict && hasValidImage && (lastQaSeverity != QLatin1String("critical") || continueOnEscalation) && !m_cancelled)
                {
                    shot.startFrameApproved = true;
                    shot.lastError = fixNote;
                    emit progress(tr("⚠ [%1] Keyframe QA still noted an issue after %2 attempts (%3: %4) — keeping best generated keyframe so your continuous run proceeds uninterrupted (you can rebuild in Tab 4 after preview).")
                                      .arg(shot.shotId).arg(kMaxKeyframeQaRounds).arg(lastQaSeverity, fixNote));
                }
                else
                {
                    m_running = false;
                    shot.lastError = fixNote.isEmpty() ? lastAssetError : fixNote;
                    _saveManifest();
                    emit paused(tr("%1 has no approved starting image (%2). %3").arg(shot.shotId, lastQaSeverity, shot.lastError));
                    co_return false;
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
            const bool needEnd = forceRegenerate || !shot.endFrameApproved || shot.endFramePath.isEmpty() || !QFileInfo::exists(shot.endFramePath);
            if (needEnd && !shot.endFramePrompt.trimmed().isEmpty())
            {
                shot.endFrameApproved = false;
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
                bool okEnd = false;
                QString request = endPrompt;
                for (int pass = 1; pass <= 3 && !m_cancelled; ++pass)
                {
                    okEnd = co_await _generateImageWithCli(request, assetsDir.absolutePath(), endFile,
                                                           imageCli, &quotaHit, &imgErr, strict ? decisionCli : nullptr);
                    if (!strict || !okEnd || quotaHit || m_cancelled) break;
                    const auto result = co_await mediaReview(decisionCli, assetsDir.absolutePath(),
                        "Inspect the final keyframe " + endFile + " against " + startFile
                        + ". Reject extra people, screens, moving backgrounds, traffic or broken continuity. "
                        "Target: " + shot.endFramePrompt + ". Return JSON with boolean ok and a complete corrected "
                        "end-frame description in fix on rejection. Preserve the target and use simpler staging.",
                        {}, imageVerdict, m_cancelled);
                    okEnd = result.value("ok").toBool();
                    if (okEnd) break;
                    imgErr = tr("End image did not pass visual review.");
                    const auto fix = result.value("fix").toString().trimmed();
                    if (result.isEmpty() || pass == 3) break;
                    if (fix.isEmpty() || !Direction::visualRisk(fix).isEmpty())
                    {
                        if (pass == 2) break;
                        continue;
                    }
                    request = endPrompt;
                    request.replace(shot.endFramePrompt, fix);
                    emit progress(tr("[%1] Retrying ending frame with the reviewer's correction.").arg(shot.shotId));
                }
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
                else if (strict && continueOnEscalation)
                {
                    shot.state = "ESCALATED";
                    shot.lastError = imgErr;
                    emit progress(tr("[%1] Motion withheld. %2").arg(shot.shotId, imgErr));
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
                                                                       QString *outError,
                                                                       double sampleRate)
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

    // Spread samples across the entire cut, even on multi-minute videos.
    const auto motion = co_await VideoClipProcessing::gradeClipMotion(videoPath, false);
    if (motion.durationSec <= 0.2)
    {
        if (outError) *outError = tr("Could not measure the duration of this cut.");
        co_return QStringList{};
    }
    const double dur = motion.durationSec;
    const int targetCount = qBound(4, qMin(maxFrames, qRound(dur * sampleRate)), 96);
    const double fps = double(targetCount) / dur;

    QProcess proc;
    proc.start(ffmpeg, {
        QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), videoPath,
        QStringLiteral("-vf"), QStringLiteral("fps=%1").arg(QString::number(fps, 'f', 8)),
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
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
    {
        if (outError) *outError = QString::fromUtf8(proc.readAllStandardError());
        co_return QStringList{};
    }
    co_return dir.entryList({"frame_*.jpg"}, QDir::Files, QDir::Name);
}

QCoro::Task<ShotReview> StoryProductionWorkflow::_reviewShot(int shotIndex,
                                                             const ShotContract &shot,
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
    const bool acting = Direction::enabled(m_state) && shot.direction.value("emotion").toString("ordinary") != "ordinary";
    const bool timed = acting || !m_motionCorrection.isEmpty();
    const QStringList frames = co_await _extractReviewFrames(clipPath, framesDir, timed ? 40 : 12, &extractErr, timed ? 4.0 : 2.0);
    if (frames.isEmpty())
    {
        rev.status = "REJECTED";
        rev.repairAction = Direction::enabled(m_state) ? "REVIEW_PENDING" : "ESCALATE";
        rev.summary = tr("Review unavailable. Frame extraction failed (%1).").arg(extractErr);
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
    if (!shot.locationId.trimmed().isEmpty())
    {
        const StoryLocation loc = m_state.bible.findLocationById(shot.locationId);
        if (!loc.referenceImagePath.isEmpty() && QFileInfo::exists(loc.referenceImagePath)
            && stageFileIntoDir(loc.referenceImagePath, sDir, QStringLiteral("ref_location.png")))
        {
            refFilesNote << QStringLiteral("- Location continuity reference (%1): 'ref_location.png' (%2)")
                .arg(loc.name.isEmpty() ? loc.locationId : loc.name, loc.visualDescription);
        }
    }
    if (!shot.spokenDialogue.trimmed().isEmpty())
    {
        const QString modeNote = (shot.speakerMode == QLatin1String("speakerphone"))
            ? QStringLiteral(" (SPEAKERPHONE BEAT: caller is intentionally OFF-SCREEN speaking through the phone — do NOT reject for the caller not appearing physically!)")
            : shot.speakerMode == "off_camera" ? QStringLiteral(" (OFF-CAMERA: the speaker need not appear)") : QString{};
        refFilesNote << QStringLiteral(
            "- SPOKEN DIALOGUE BEAT%2: Do NOT suggest aggressive TRIM_END below 3.8s unless severe visual warping occurs, "
            "so the actor's spoken line (\"%1\") finishes cleanly.")
            .arg(shot.spokenDialogue.trimmed(), modeNote);
    }
    if (!shot.startFramePath.isEmpty()
        && stageFileIntoDir(shot.startFramePath, sDir, QStringLiteral("ref_start_frame.png")))
    {
        refFilesNote << QStringLiteral("- Approved starting frame: 'ref_start_frame.png'");
    }
    // Inter-shot continuity check: stage previous shot's ending frame when in the same location
    // so Vision QA catches teleporting characters and sudden mood resets across cuts!
    if (shotIndex > 0 && shotIndex < m_state.shots.size())
    {
        const ShotContract &prevShot = m_state.shots[shotIndex - 1];
        const bool sameLocation = prevShot.locationId.trimmed().compare(
            shot.locationId.trimmed(), Qt::CaseInsensitive) == 0;
        if (sameLocation && !prevShot.lastFrameImagePath.isEmpty()
            && QFileInfo::exists(prevShot.lastFrameImagePath)
            && stageFileIntoDir(prevShot.lastFrameImagePath, sDir, QStringLiteral("ref_prev_shot_last_frame.png")))
        {
            refFilesNote << QStringLiteral(
                "- INTER-SHOT CONTINUITY REFERENCE — Previous shot %1 ending frame: 'ref_prev_shot_last_frame.png' "
                "(previous beat: \"%2\", previous dialogue: \"%3\"). "
                "Verify smooth dramatic & emotional continuity from 'ref_prev_shot_last_frame.png' into frame_01 of %4: "
                "flag REBUILD_START_FRAME if extra actors abruptly teleport into an identical wide framing without an entrance/angle cut, "
                "or if a character's emotion resets absurdly (e.g. devastated/hurt in %1 -> cheerful smiling in %4, or crying before any betrayal line).")
                .arg(prevShot.shotId,
                     prevShot.sceneSummary,
                     prevShot.spokenDialogue,
                     shot.shotId);
        }
    }
    if (!shot.direction.isEmpty())
    {
        refFilesNote << "Direction contract " + Development::compact(shot.direction);
        refFilesNote << "Inspect " + sDir.relativeFilePath(clipPath)
            + " including sound if supported. Check the speaker and the final words. Never cut into speech.";
        if (shotIndex > 0)
        {
            const auto &prev = m_state.shots.at(shotIndex - 1);
            refFilesNote << "Check the cut after: " + prev.sceneSummary + " / " + prev.spokenDialogue;
            if (stageFileIntoDir(prev.effectiveClipPath(), sDir, "previous.mp4"))
                refFilesNote << "Compare the last two seconds of previous.mp4 to the opening two seconds of "
                    + sDir.relativeFilePath(clipPath) + ". Check gaze, entrances, dialogue timing and reactions across cuts.";
        }
        refFilesNote << "Missing speech, unmotivated entry or a reaction before its cause is CRITICAL. "
                        "A supporting prop leaving a close-up by framing alone is not a defect.";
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

    const bool retimed = clipPath.endsWith(".retimed.mp4");
    const QString reviewFile = sDir.absoluteFilePath(QStringLiteral("review_attempt_%1%2.json")
        .arg(attemptNum).arg(retimed ? "_retimed" : clipPath == shot.trimmedVideoPath ? "_trimmed" : ""));
    QFile::remove(reviewFile);

    QString reviewPrompt = QStringLiteral(
        "You are an independent QA & Continuity Reviewer inspecting attempt #%1 of shot %2 (%3).\n"
        "Extracted frames (total duration %4s, openingFreeze=%5s): %6\n"
        "%7\n"
        "Shot contract:\n"
        "- Narrative function: %3\n"
        "- Scene: %8\n"
        "- Video prompt: %9\n"
        "- Must preserve: %10\n\n"
        "Evaluate strictly:\n"
        "1. Featured product critical attributes (for every real featured product shown): exact silhouette, color, material, proportions, and signature details.\n"
        "2. Character, room, inter-shot emotional/spatial continuity against references (including ref_prev_shot_last_frame.png when provided).\n"
        "3. Motion naturalness (unnatural walking, morphing, hard mid-clip jump-cuts, end-of-clip deformation, frozen frames).\n"
        "4. Narrative execution (does this clip fulfill its narrative function and emotional progression?).\n"
        "Judge the actual audience experience. Require the right speaker, complete words, essential entrances, "
        "comprehensible causes before reactions, accurate products and believable people. Distinguish those "
        "from incidental blocking. A different hand, an extra's path, a tiny prop or timing deviation is minor "
        "when the action and its consequence still read. Do not retry for minor polish alone. "
        "A previous shot's faults belong to that shot. Flag this cut only if it creates a new problem.\n"
        "CRITICAL RULE: Any CRITICAL defect (wrong featured product, geometry morphing, wrong character, hard mid-clip jump-cut, severe anatomy warp, or blatant inter-shot emotional/teleport continuity break) MUST set status=\"REJECTED\" even if average score is high.\n"
        "NON-PEDANTIC PROP RULE: Do NOT mark a clip CRITICAL/REJECTED solely because a casual non-featured everyday prop (e.g. a plain canvas tote bag, small ring, or purse) naturally dips below the bottom edge of a tight medium close-up during a hand gesture when the acting, face, and dialogue are strong.\n"
        "If ONLY the end of the clip deforms (e.g. after 2.8s of a 4-6s clip) and the story beat is already complete before it, set repairAction=\"TRIM_END\" and trimToSec=<safe timestamp>.\n"
        "If you verified audible dialogue, split the exact supplied subtitle into short phrases with local "
        "startSec/endSec aligned to speech. Preserve all words and punctuation. Avoid revealing a twist before "
        "it is spoken. Use an empty subtitleCues array if silent or timing is uncertain.\n"
        "Write ONE strict JSON object to '%11' (or reply directly):\n"
        "{\n"
        "  \"status\": \"APPROVED|REJECTED\",\n"
        "  \"subtitleCues\": [{\"text\":\"...\", \"startSec\":0.0, \"endSec\":1.5}],\n"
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

    if (Direction::enabled(m_state))
    {
        reviewPrompt += "\nInspect the actual clip around the cue and adjacent cut. Reject visible extras, busy scenery, screens, "
            "early reactions, clipped words, a hidden decision or frozen padding. On rejection give repairInstruction as a COMPLETE "
            "replacement for the faulty staging, keeping cast and dialogue fixed. For each non-ordinary emotion include performance "
            "with numeric triggerSec (0 for a cue from the previous shot), reactionSec (first visible response), "
            "responseEndSec (last visible instant of the developed response), boolean visible and complete. All times local. "
            "Use what you see and hear, never the planned times. Acting contract: " + Development::compact(shot.direction);
        if (!shot.spokenDialogue.isEmpty())
            reviewPrompt += "\nThe planned edit is " + QString::number(shot.targetEditDurationSec)
                + " seconds. Inspect the WHOLE take. For every spoken shot including ordinary ones, include in performance "
                  "audioChecked (true only if you verified the actual spoken line) and actionEndSec (last needed action, "
                  "reaction or intentional silence, -1 if unsure). Provide complete verbatim subtitleCues timed through the "
                  "final consonant. Report late endings accurately so the editor can extend the cut without reshooting.";
    }
    const bool strict = Direction::enabled(m_state);
    if (shot.direction.value("emotion") == "romance" && shot.direction.value("timing") == "under"
        && shot.speakerMode == "on_camera" && shot.direction.value("listener") == shot.speakerId)
        reviewPrompt += "\nA speaker may naturally begin smiling up to 0.45s before their own romantic words. "
            "Still measure the exact onset and verify the full hold. This never applies to a listener.";
    if (shot.direction.value("editedSpeech").toBool() && m_state.enableSpokenDialogue)
        reviewPrompt += "\nVerify the actual revised dialogue and correct speaker. Reject wrong or missing words. "
            "For approval supply performance.audioChecked=true and exact subtitleCues covering the spoken line.";
    if (shot.flowRecovery.value("audio") == "separate")
        reviewPrompt += "\nThis is a locally voiced listener angle. Verify the complete audible line against: "
            + shot.spokenDialogue + ". Reject if the listener mouths it, the voice is implausible for the speaker "
              "or the reaction is mistimed. Report performance.audioChecked and verbatim timed subtitleCues.";
    if (retimed)
        reviewPrompt += "\nRE-TIMED AUDIO. Inspect the new .retimed.mp4 and its actual sound. Verify the full line, "
            "natural ambience and the visible response AFTER the last word. Report fresh subtitleCues and "
            "performance.audioChecked, triggerSec (last sound), reactionSec, complete and visible. "
            "Reject clipped audio, early reactions or missing eye contact.";
    else if (shot.speakerMode == "off_camera" && shot.direction.value("timing") == "after")
        reviewPrompt += "\nFor early responses give measured performance.triggerSec (last sound), reactionSec, "
            "complete and visible even for ordinary acting. Report all other visual defects separately.";
    MediaCheck check = strict ? motionVerdict : basicMotionVerdict;
    if (!m_frameCorrection.isEmpty())
    {
        reviewPrompt += correctionCheck(m_frameCorrection) + " Check the whole take, including the final frame.";
        check = [](const QJsonObject &o) { return motionVerdict(o) && verifiedCorrection(o); };
    }
    if (!m_motionCorrection.isEmpty())
    {
        if (m_splitStart >= 0)
        {
            const int position = shotIndex - m_splitStart + 1;
            reviewPrompt += QString("\nREPLACEMENT SEQUENCE. This is clip %1 of %2. Judge the requested action "
                "assigned to THIS angle only. Even on the last angle, report status, correctionVerified, eventSec "
                "and repairs for this angle alone. Use earlier clips only for continuity across the cut. "
                "A separate review checks the whole sequence and fixes omissions in earlier angles. "
                "Require the visible action and its story consequence. Optional staging details such as incidental "
                "breaths, exact gestures or holding an empty doorway are not required unless expressly requested "
                "or needed for comprehension. A visible threshold crossing establishes entry. "
                "Do not give credit for what is only implied. Planned angles:\n").arg(position).arg(m_splitCount);
            for (int i = m_splitStart; i < m_splitStart + m_splitCount; ++i)
            {
                const auto &angle = m_state.shots.at(i);
                reviewPrompt += QString("%1 (%2s) %3\n").arg(angle.shotId)
                    .arg(angle.targetEditDurationSec).arg(angle.sceneSummary);
                if (i >= shotIndex) continue;
                const auto name = QString("earlier_%1.mp4").arg(i - m_splitStart + 1);
                if (!stageFileIntoDir(angle.effectiveClipPath(), sDir, name))
                {
                    rev.status = "REJECTED";
                    rev.repairAction = "REVIEW_PENDING";
                    rev.summary = tr("Missing earlier clip for replacement review.");
                    co_return rev;
                }
                reviewPrompt += "Inspect earlier angle " + name + " only up to the above edit length.\n";
            }
        }
        const auto vehicle = shot.direction.value("vehicleAction").toString();
        if (!vehicle.isEmpty())
            reviewPrompt += "\nMandatory vehicle action. " + vehicleRule(vehicle)
                + " Report eventSec at the completed stop or completed exit. Reject an already parked substitute, "
                  "an actor already outside, or an exit that overlaps the line. Never infer travel from a later pose.";
        if (vehicle == "exit" && shot.spokenDialogue.isEmpty())
            reviewPrompt += "\nVerify the exit is free of speech. Return top-level silent (boolean).";
        reviewPrompt += "\nHuman request for the VIDEO: " + m_motionCorrection
            + "\nInspect the actual movement in the first " + QString::number(shot.targetEditDurationSec)
            + " seconds. A person in enter starts off screen and must become visible during the cut. "
              "Give top-level correctionVerified (boolean), correctionEvidence (observed action and timing), "
              "and eventSec (numeric time when the requested event is clearly visible, -1 if absent). "
              "For a split, eventSec is local to this angle, including an angle preserving the original reply. "
              "A clear path, implied arrival or off-camera voice alone cannot prove a visible entrance. "
              "If only the tail is defective, report TRIM_END with trimToSec after the completed event, words "
              "and reaction. Include performance.complete, actionEndSec and each defect's exact startSec and endSec. "
              "On failure give a complete corrected motion prompt in repairInstruction.";
        check = [](const QJsonObject &o) {
            return motionVerdict(o) && verifiedCorrection(o) && o.value("eventSec").isDouble();
        };
        if (m_silentLeadIn)
        {
            if (shotIndex + 1 >= m_state.shots.size()
                || !stageFileIntoDir(m_state.shots.at(shotIndex + 1).effectiveClipPath(), sDir, "following.mp4"))
            {
                rev.status = "REJECTED";
                rev.repairAction = "REVIEW_PENDING";
                rev.summary = tr("Missing approved dialogue clip for the continuity check.");
                co_return rev;
            }
            reviewPrompt += "\nSILENT LEAD-IN. The dialogue already exists in following.mp4. Check the cut into "
                "its opening, including gaze, geography and props. Reject a duplicated arrival or early speech. "
                "Listen to the new clip. Include top-level silent=true only if you verified there is no speech. "
                "Ambient sound is allowed. Check the requested action before the first word of following.mp4.";
            check = [](const QJsonObject &o) {
                return motionVerdict(o) && verifiedCorrection(o) && o.value("eventSec").isDouble()
                    && o.value("silent").isBool();
            };
        }
    }
    const auto obj = co_await mediaReview(decisionCli, sDir.absolutePath(), reviewPrompt, reviewFile,
                                          check, m_cancelled, strict || !m_frameCorrection.isEmpty() || timed ? 3 : 1);
    if (obj.isEmpty())
    {
        rev.status = "REJECTED";
        rev.repairAction = "ESCALATE";
        rev.summary = tr("No usable review for the saved take.");
        if (strict || timed || shot.flowRecovery.value("audio") == "separate")
            rev.repairAction = "REVIEW_PENDING";
        co_return rev;
    }

    ShotReview parsed = ShotReview::fromJson(obj);
    parsed.attempt = attemptNum;
    parsed.subtitleSource = QFileInfo(clipPath).fileName();
    if (!m_motionCorrection.isEmpty())
    {
        const double event = obj.value("eventSec").toDouble(-1);
        const auto vehicle = shot.direction.value("vehicleAction").toString();
        const bool entrance = !shot.direction.value("enter").toArray().isEmpty() || !vehicle.isEmpty();
        const auto speechStart = parsed.subtitleCues.at(0).toObject().value("startSec").toDouble(-1);
        const bool exitOverlaps = vehicle == "exit" && !shot.spokenDialogue.isEmpty() && m_state.enableSpokenDialogue
            && (!parsed.performance.value("audioChecked").toBool() || speechStart < event);
        if (exitOverlaps || !obj.value("correctionVerified").toBool() || event < 0 || (entrance && event == 0)
            || event >= qMin(shot.targetEditDurationSec, motion.durationSec)
            || (parsed.repairAction == "TRIM_END" && event >= parsed.trimToSec)
            || ((m_silentLeadIn || (vehicle == "exit" && shot.spokenDialogue.isEmpty()))
                && !obj.value("silent").toBool()))
        {
            parsed.status = "REJECTED";
            parsed.summary = tr("Requested action or timing failed verification. %1").arg(obj.value("correctionEvidence").toString());
            parsed.repairAction = "SIMPLIFY_SHOT";
            if (parsed.repairInstruction.isEmpty()) parsed.repairInstruction = shot.videoPrompt;
            co_return parsed;
        }
    }
    if (!m_frameCorrection.isEmpty() && !obj.value("correctionVerified").toBool())
    {
        parsed.status = "REJECTED";
        parsed.summary = obj.value("correctionEvidence").toString();
        parsed.repairAction = "REBUILD_START_FRAME";
        parsed.repairInstruction.clear();
        co_return parsed;
    }
    if (Direction::enabled(m_state))
    {
        if (acting && parsed.status == "APPROVED" && parsed.performance.isEmpty() && !m_cancelled)
        {
            // Recover an omitted timing report on the existing take, without buying a retry.
            const auto response = co_await mediaReview(decisionCli, sDir.absolutePath(),
                "Review only the listener in " + sDir.relativeFilePath(clipPath) +
                ". Check the last cue from previous.mp4 if present. " + Development::compact(shot.direction)
                + " Return JSON {\"performance\":{\"triggerSec\":0,\"reactionSec\":0,\"responseEndSec\":0,"
                  "\"visible\":true,\"complete\":true}} using measured local seconds. A prior cue is 0. "
                  "Use complete=false for frozen or missing reactions.", {},
                [](const QJsonObject &o) { return !o.value("performance").toObject().isEmpty(); }, m_cancelled, 2);
            parsed.performance = response.value("performance").toObject();
            if (parsed.performance.isEmpty())
            {
                parsed.status = "REJECTED";
                parsed.repairAction = "REVIEW_PENDING";
                parsed.summary = tr("Reaction timing unverified. Keeping the saved take for review.");
                co_return parsed;
            }
        }
        // Keep usable reaction footage even when it outlasts the proposed silent edit.
        const double cut = qMin(motion.durationSec, double(shot.generationDurationSec));
        const auto failure = Direction::performanceIssue(shot, parsed.performance, cut);
        if (!failure.isEmpty())
        {
            parsed.status = "REJECTED";
            parsed.summary = failure + (parsed.summary.isEmpty() ? QString{} : " " + parsed.summary);
            parsed.repairAction = parsed.performance.isEmpty() ? "ESCALATE" : "SIMPLIFY_SHOT";
            if (parsed.repairInstruction.isEmpty())
                parsed.repairInstruction = "Locked angle on the starting cast. " + shot.direction.value("action").toString()
                    + " " + failure;
        }
    }
    // Enforce PDF rule: Critical defects ALWAYS override average score!
    if (parsed.hasCriticalDefect())
    {
        parsed.status = QStringLiteral("REJECTED");
        if (parsed.repairAction == QLatin1String("APPROVE") || parsed.repairAction.isEmpty())
        {
            parsed.repairAction = QStringLiteral("SIMPLIFY_SHOT");
        }
    }
    else if (parsed.averageScore() < 68 || parsed.narrativeExecution < 70)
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
    m_flowFailure.clear();

    ShotContract &shot = m_state.shots[shotIndex];
    const bool strict = Direction::enabled(m_state);
    if (strict)
    {
        auto problems = Direction::issues(shot);
        const auto durationIssue = Development::runtimeIssue(m_state);
        if (!durationIssue.isEmpty()) problems << durationIssue;
        if (!problems.isEmpty() || !shot.startFrameApproved || !QFileInfo(shot.startFramePath).isFile()
            || (shot.generationMode == "start_end_frames" && (!shot.endFrameApproved || !QFileInfo(shot.endFramePath).isFile())))
        {
            if (!problems.isEmpty()) shot.lastError = problems.join(" / ");
            if (shot.lastError.isEmpty()) shot.lastError = tr("Missing approved frame.");
            m_running = false;
            _saveManifest();
            emit progress(tr("[%1] Motion withheld. %2").arg(shot.shotId, shot.lastError));
            co_return false;
        }
    }
    if (!m_state.storyArc.isEmpty() && (!decisionCli || !shot.startFrameApproved || !QFileInfo(shot.startFramePath).isFile()))
    {
        m_running = false;
        emit paused(tr("%1 requires an approved keyframe and reviewer.").arg(shot.shotId));
        co_return false;
    }
    if (resetExisting)
    {
        shot.state = (!shot.startFramePath.isEmpty() || !shot.isExecutableVideoMode())
            ? QStringLiteral("ASSETS_APPROVED")
            : QStringLiteral("PLANNED");
        shot.attemptsUsed = 0;
        shot.flowRecovery = {};
        shot.videoPath.clear();
        shot.trimmedVideoPath.clear();
        shot.humanApproved = false;
        shot.lastFrameImagePath.clear();
        shot.lastError.clear();
        shot.reviews.clear();
        _saveManifest();
    }

    const QDir shotDir(Development::productionDir(projectDir, m_state).absoluteFilePath(QStringLiteral("story_shots/%1").arg(shot.shotId)));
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

    int quotaWaitRound = 0;
    QString previewPath;
    ShotReview previewReview;
    const auto previewRank = [](const ShotReview &review) {
        int critical = 0;
        for (const auto &d : review.defects)
            if (d.severity == "CRITICAL") ++critical;
        // Prefer playable takes, then fewer critical defects, then better execution.
        return std::make_tuple(review.motionQuality >= 30 && review.narrativeExecution > 0,
                               -critical, review.averageScore(), review.narrativeExecution);
    };
    auto &recovery = shot.flowRecovery;
    if (!recovery.contains("audio") && shot.lastError == "Google Flow audio generation failed."
        && m_state.enableSpokenDialogue && !shot.spokenDialogue.isEmpty())
        recovery.insert("audio", "simple"); // Also recognize pre-recovery checkpoints.
    // A shutdown during QA leaves a paid clip and an outstanding review.
    // Review that same attempt even if it used the last generation credit.
    bool resumeReview = shot.state == "UNDER_REVIEW" && shot.attemptsUsed > 0
        && QFileInfo(shot.videoPath).isFile() && QFileInfo(shot.videoPath).size() > 0;
    while ((resumeReview || recovery.contains("pendingVideo") || shot.attemptsUsed < shot.maxAttempts) && !m_cancelled)
    {
        const bool resumeMix = recovery.contains("pendingVideo");
        if (m_splitCreditsRemaining == 0 && !resumeMix && !resumeReview)
        {
            shot.lastError = tr("Flow credit limit reached for this fix. Saved progress.");
            _saveManifest();
            m_running = false;
            co_return false;
        }
        const bool separate = recovery.value("audio") == "separate";
        const bool simple = recovery.value("audio") == "simple";
        const int attemptNum = shot.attemptsUsed + (resumeReview || resumeMix ? 0 : 1);
        QString speech;
        if (separate && !resumeReview)
        {
            if (!decisionCli || !m_state.enableSpokenDialogue || shot.characterIds.contains(shot.speakerId)
                || (shot.speakerMode != "off_camera" && shot.speakerMode != "speakerphone"))
            {
                shot.lastError = tr("Separate dialogue requires a reviewed listener angle with the speaker off camera.");
                _saveManifest();
                m_running = false;
                co_return false;
            }
            emit progress(tr("[%1] Preparing the original off-camera line with a local synthetic voice.").arg(shot.shotId));
            const auto speaker = m_state.bible.findCharacterById(shot.speakerId);
            const QJsonObject request{
                {"line", shot.spokenDialogue}, {"speaker", shot.speakerId},
                {"profile", speaker.voiceProfile + " " + speaker.appearanceDescription},
                {"language", m_state.dialogueLanguage.isEmpty() ? "English" : m_state.dialogueLanguage},
                {"edit", shot.targetEditDurationSec}, {"timing", shot.direction.value("timing")},
                {"cue", shot.direction.value("cueSec").toDouble()}, {"hold", shot.direction.value("holdSec").toDouble()}};
            const auto prepared = co_await localDialogue("prepare", shotDir.absolutePath(), request, m_cancelled);
            speech = prepared.value("path").toString();
            if (speech.isEmpty() || m_cancelled)
            {
                shot.lastError = prepared.value("error").toString();
                emit progress(tr("[%1] Local dialogue paused. %2").arg(shot.shotId, shot.lastError));
                _saveManifest();
                m_running = false;
                co_return false;
            }
        }
        QString candidateClip;
        if (resumeMix)
        {
            candidateClip = recovery.value("pendingVideo").toString();
            emit progress(tr("[%1] Resuming the local mix with the downloaded take.").arg(shot.shotId));
        }
        else if (resumeReview)
        {
            resumeReview = false;
            candidateClip = shot.videoPath;
            emit progress(tr("[%1] Resuming review of saved take %2.").arg(shot.shotId).arg(attemptNum));
        }
        else
        {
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

            if (strict && Direction::lite(settings.value("veoModel").toString()))
            {
                if (shot.generationDurationSec > 8)
                {
                    shot.state = "ESCALATED";
                    shot.lastError = tr("This take exceeds the selected Lite model's eight-second limit.");
                    _saveManifest();
                    m_running = false;
                    co_return false;
                }
                settings.insert("durationSec", shot.generationDurationSec + shot.generationDurationSec % 2);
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
            const auto vehicle = shot.direction.value("vehicleAction").toString();
            if (!vehicle.isEmpty())
            {
                composedVideoPrompt += " " + vehicleRule(vehicle);
                if (vehicle == "exit" && !shot.spokenDialogue.isEmpty())
                    composedVideoPrompt += " Complete the exit before the line begins. Then listen and react.";
            }
            if (!shot.direction.isEmpty())
            {
                composedVideoPrompt += " Respect the starting frame. Do not anticipate the emotional change. "
                    "Only change expressions after this cause is perceived: " + shot.direction.value("cause").toString() + ".";
                const auto expressions = shot.direction.value("emotions").toObject();
                for (const auto &id : shot.characterIds)
                {
                    const auto actor = m_state.bible.findCharacterById(id);
                    composedVideoPrompt += " " + (actor.name.isEmpty() ? id : actor.name) + ": "
                        + expressions.value(id).toString() + ".";
                }
            }
            for (const auto &id : shot.direction.value("enter").toArray())
            {
                const auto actor = m_state.bible.findCharacterById(id.toString());
                composedVideoPrompt += " " + actor.name + " (" + actor.appearanceDescription
                    + ") starts off screen and only enters during the action.";
            }
            if (strict)
            {
                const auto &d = shot.direction;
                composedVideoPrompt += " Only the named cast. Still background. Camera: " + shot.cameraMotion
                    + ". " + d.value("change").toString();
                if (d.value("emotion").toString("ordinary") != "ordinary")
                {
                    const QString timing = d.value("timing") == "before" ? "before replying, after the previous cue"
                        : d.value("timing") == "under" ? "under the continuing voice after the cue" : "after the cue or final word";
                    composedVideoPrompt += QString(" Let %1 visibly respond for %2 seconds %3. Cue: %4.")
                        .arg(d.value("listener").toString()).arg(d.value("holdSec").toDouble()).arg(timing, d.value("trigger").toString());
                }
            }
            // Validate what the camera must show before adding voice profiles,
            // spoken words and delivery notes such as "an audience of one".
            if (strict)
            {
                QString staging = composedVideoPrompt;
                if (!shot.spokenDialogue.trimmed().isEmpty())
                    staging.replace("\"" + shot.spokenDialogue.trimmed() + "\"", "");
                const auto risk = Direction::visualRisk(staging, vehicle == "arrival");
                if (!risk.isEmpty() || !shot.startFrameApproved || !Direction::issues(shot).isEmpty())
                {
                    shot.state = "ESCALATED";
                    shot.lastError = tr("Final staging needs a verified simple angle. %1").arg(risk);
                    _saveManifest();
                    m_running = false;
                    co_return false;
                }
            }
            if (separate)
            {
                // Leave out dialogue, vocal cues and sound design, including quoted words in the cause.
                composedVideoPrompt = "Silent reaction shot. No speech or lip movements. Keep only the people "
                    "in the starting frame. Still background. Camera: " + shot.cameraMotion + ". " + shot.videoPrompt;
                composedVideoPrompt.replace(shot.spokenDialogue, "");
                composedVideoPrompt += " Silent video only. Hold the final expression.";
            }
            else if (simple)
            {
                emit progress(tr("[%1] Retrying with one clear voice and the original words.").arg(shot.shotId));
                const auto actor = m_state.bible.findCharacterById(shot.speakerId);
                const auto who = actor.name.isEmpty() ? shot.speakerId : actor.name;
                const auto mode = shot.speakerMode == "speakerphone" ? "on the phone"
                    : shot.speakerMode == "off_camera" ? "off camera" : "on camera";
                composedVideoPrompt.replace(shot.spokenDialogue, "");
                composedVideoPrompt += QString(" One clear voice, %1 %2, says exactly once in %3: \"%4\" "
                    "Finish by %5s. Everyone else stays silent. No music or sound effects.")
                    .arg(who, mode, m_state.dialogueLanguage.isEmpty() ? "English" : m_state.dialogueLanguage,
                         shot.spokenDialogue).arg(shot.targetEditDurationSec);
            }
            else if (m_state.enableSpokenDialogue)
            {
                const QString spoken = shot.spokenDialogue.trimmed();
                const QString lang = m_state.dialogueLanguage.isEmpty()
                    ? QStringLiteral("English (US)")
                    : m_state.dialogueLanguage;
                if (!spoken.isEmpty())
                {
                    if (strict && shot.targetEditDurationSec < shot.generationDurationSec)
                        composedVideoPrompt += QString(" Finish the full line and required action naturally by %1s. "
                            "Keep the remaining tail quiet with no new business.").arg(shot.targetEditDurationSec);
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
                    if (shot.speakerMode == QLatin1String("speakerphone"))
                    {
                        composedVideoPrompt += QStringLiteral(
                            " Spoken speakerphone dialogue (%1): %2%3 is OFF-SCREEN (NOT physically in the room) — "
                            "their voice plays loudly and clearly through the smartphone on speakerphone%4, saying verbatim: \"%5\" "
                            "Keep the camera strictly on the visible on-screen characters reacting to the phone (do NOT spawn %2 in the room); "
                            "subtle phone-speaker timbre, crystal-clear intelligible words.")
                            .arg(lang, speakerLabel, voiceClause, dirClause, spoken);
                    }
                    else if (shot.speakerMode == QLatin1String("off_camera"))
                    {
                        composedVideoPrompt += QStringLiteral(
                            " Off-camera spoken dialogue (%1): %2%3 speaks clearly from off-screen%4, saying verbatim: \"%5\" "
                            "Keep the camera focused on the visible on-screen reaction; crisp intelligible TV-drama audio.")
                            .arg(lang, speakerLabel, voiceClause, dirClause, spoken);
                    }
                    else
                    {
                        composedVideoPrompt += QStringLiteral(
                            " Spoken dialogue & natural synchronized lip-sync (%1): %2%3 speaks clearly on camera%4, "
                            "saying verbatim: \"%5\" Clean prestige TV-drama dialogue audio; keep background ambiance subtle so every word is crisp and intelligible.")
                            .arg(lang, speakerLabel, voiceClause, dirClause, spoken);
                    }
                }
                else
                {
                    composedVideoPrompt += QStringLiteral(
                        " Ambient cinematic sound only (soft room acoustics, footsteps, subtle dramatic atmosphere) — zero spoken dialogue or voice murmur.");
                }
            }
            const QString promptToSend = ensureVideoPrompt(composedVideoPrompt, m_state.videoFormatLabel);
            m_usedVideoGeneratorInSession = true;
            const auto signature = strict ? takeSignature(promptToSend, inputImages, settings) : QString{};
            auto previousTakes = recovery.value("generatedTakes").toArray();
            if (strict && previousTakes.contains(signature))
            {
                shot.lastError = tr("Skipped a duplicate generation. A different motion or starting image is needed.");
                emit progress(tr("[%1] %2").arg(shot.shotId, shot.lastError));
                shot.state = "ESCALATED";
                _saveManifest();
                m_running = false;
                co_return false;
            }
            AbstractVideoGenerator::Result genRes;
            if (genId == "google-flow-browser")
            {
                AbstractVideoGenerator::WorkerObserver notify = [this, id = shot.shotId](const QString &message) {
                    if (!message.isEmpty())
                    {
                        const auto label = "[" + id + "] " + message;
                        emit progress(label);
                        emit progressChanged(0, 1, label);
                    }
                    return !m_cancelled;
                };
                settings.insert("_workerObserver", QVariant::fromValue(notify));
            }
            if (m_splitCreditsRemaining >= 0)
                settings.insert("splitCreditLimit", m_splitCreditsRemaining);
            genRes = co_await generator->generate(promptToSend, inputImages, attemptDir.absolutePath(), settings);
            if (m_splitCreditsRemaining >= 0 && (genRes.promptSubmitted || !genRes.videoPath.isEmpty()))
            {
                // Count quoted costs conservatively even if a failed submission is later refunded.
                m_splitCreditsRemaining = genRes.creditsUsed < 0 ? 0 : qMax(0, m_splitCreditsRemaining - genRes.creditsUsed);
                emit progress(tr("[%1] Flow allowance remaining for this fix: %2 credits.")
                    .arg(shot.shotId).arg(m_splitCreditsRemaining));
            }

            const bool audioFailed = genRes.failureKind == "audio" && genRes.videoPath.isEmpty()
                && genRes.promptSubmitted && !genRes.quotaExceeded && !genRes.rejected;
            if (genRes.failureKind.isEmpty() || audioFailed)
            {
                ++m_state.totalGenerationAttempts;
                if (genRes.creditsUsed >= 0)
                {
                    shot.creditsUsed += genRes.creditsUsed;
                    m_state.totalCreditsUsed += genRes.creditsUsed;
                }
                if (!genRes.conversationUrl.isEmpty()) shot.conversationUrl = genRes.conversationUrl;
            }
            if (genRes.videoPath.isEmpty() && !genRes.failureKind.isEmpty())
            {
                // Transport retries stay inside the worker. Confirmed audio failures
                // have two bounded changes of strategy, independent of visual QA.
                m_flowFailure = genRes.failureKind;
                shot.lastError = genRes.errorMessage;
                shot.state = "ASSETS_APPROVED";
                emit progress(tr("[%1] %2").arg(shot.shotId, shot.lastError));
                const bool canSpeak = audioFailed && m_state.enableSpokenDialogue
                    && !shot.spokenDialogue.trimmed().isEmpty() && !separate;
                if (canSpeak && !simple)
                {
                    recovery.insert("audio", "simple");
                    _saveManifest();
                    m_flowFailure.clear();
                    continue;
                }
                const bool listener = (shot.speakerMode == "off_camera" || shot.speakerMode == "speakerphone")
                    && !shot.characterIds.contains(shot.speakerId);
                if (canSpeak && listener)
                {
                    recovery.insert("audio", "separate");
                    _saveManifest();
                    m_flowFailure.clear();
                    continue;
                }
                const bool upload = !genRes.promptSubmitted
                    && (m_flowFailure == "attachment" || m_flowFailure == "unsupported_reference");
                if (!m_cancelled && (upload || canSpeak) && imageCli && decisionCli
                    && !shot.triggerUpgradeOverlay && shot.generationMode == "frames_to_video"
                    && m_frameCorrection.isEmpty() && (m_motionCorrection.isEmpty()
                        || (m_splitStart >= 0 && !shot.direction.contains("vehicleAction"))))
                {
                    bool changed = false;
                    // A technical timeout permits a new composition with the same cast.
                    // An explicit unsupported reference goes straight to the listener.
                    if (m_flowFailure == "attachment" && !recovery.value("varied").toBool())
                    {
                        emit progress(tr("[%1] Trying a different composition with the same cast.").arg(shot.shotId));
                        recovery.insert("varied", true);
                        changed = co_await reframeCorrection(shot, decisionCli, shotDir.absolutePath(),
                            "The upload timed out. Use a simpler composition of the same event, with a quiet background.",
                            shot.lastError, m_cancelled);
                    }
                    if (!changed && !m_cancelled && !shot.direction.contains("referenceFallback"))
                    {
                        emit progress(tr("[%1] Asking the director for a compatible alternative angle.").arg(shot.shotId));
                        changed = co_await referenceAlternative(m_state, shotIndex, decisionCli,
                            shotDir.absolutePath(), m_flowFailure, m_cancelled);
                    }
                    if (changed && !m_cancelled)
                    {
                        if (canSpeak) recovery.insert("audio", "separate");
                        recovery.insert("frameVersion", recovery.value("frameVersion").toInt() + 1);
                        shot.startFrameApproved = false;
                        shot.startFramePath.clear();
                        _saveManifest();
                        emit progress(tr("[%1] New framing — %2%3").arg(shot.shotId, shot.sceneSummary,
                            shot.speakerMode == "off_camera" ? tr(" (original line off camera)") : QString{}));
                        m_running = false;
                        const bool ok = co_await generateAssets(projectDir, imageCli, decisionCli, false, shotIndex);
                        m_running = true;
                        if (ok && shot.startFrameApproved && !m_cancelled)
                        {
                            m_flowFailure.clear();
                            continue;
                        }
                    }
                }
                if (m_flowFailure == "submission_uncertain")
                    shot.lastError = tr("Check the existing Flow project before submitting again. %1").arg(shot.lastError);
                _saveManifest();
                m_running = false;
                co_return false;
            }
            shot.attemptsUsed = attemptNum;

            if (m_cancelled && (!separate || !QFileInfo(genRes.videoPath).isFile()))
            {
                shot.state = QStringLiteral("ASSETS_APPROVED");
                _saveManifest();
                m_running = false;
                co_return false;
            }

            if (genRes.quotaExceeded || isQuotaMessage(genRes.errorMessage))
            {
                const bool isAuthError = !genRes.quotaExceeded && isAuthOnlyMessage(genRes.errorMessage);
                // Never consume a creative retry attempt on a quota/auth pause.
                shot.attemptsUsed = qMax(0, attemptNum - 1);
                shot.lastError = genRes.errorMessage.isEmpty()
                    ? tr("Google Flow quota or credit limit reached.")
                    : genRes.errorMessage;
                shot.state = QStringLiteral("ASSETS_APPROVED");
                _saveManifest();
                emit shotUpdated(shotIndex);

                if (!isAuthError && m_autoWaitOnVideoQuota)
                {
                    // Close idle browser during the wait so Chrome doesn't hold memory for hours.
                    if (m_usedVideoGeneratorInSession)
                    {
                        m_usedVideoGeneratorInSession = false;
                        _closeGeneratorBrowserIfConfigured(generationSettings);
                    }

                    ++quotaWaitRound;
                    const int waitMs = (m_quotaRetryDelayMsOverride >= 0)
                        ? m_quotaRetryDelayMsOverride
                        : (computeVideoQuotaWaitSeconds(shot.lastError, quotaWaitRound) * 1000);
                    const int waitSec = qMax(1, (waitMs + 999) / 1000);
                    const QDateTime resumeAt = QDateTime::currentDateTime().addMSecs(waitMs);
                    const QString resumeClock = resumeAt.toString(QStringLiteral("HH:mm"));
                    const QString waitLabel = formatWaitDurationHuman(waitSec);

                    emit progress(tr("⏸ GOOGLE FLOW QUOTA REACHED at %1 (wait #%2): %3")
                                      .arg(shot.shotId).arg(quotaWaitRound).arg(shot.lastError));
                    emit progress(tr("⏳ Pausing automatically until Google Flow quota returns — retrying %1 in %2 (at %3). All completed shots are saved; click Stop anytime to cancel.")
                                      .arg(shot.shotId, waitLabel, resumeClock));
                    _emitShotSubProgress(1, tr("⏳ Google Flow quota reached at %1 — paused until %2 (%3 left)")
                                                .arg(shot.shotId, resumeClock, waitLabel));

                    int remainingMs = waitMs;
                    int sinceProgressMs = 0;
                    int sinceLogMs = 0;
                    while (remainingMs > 0 && !m_cancelled)
                    {
                        const int sliceMs = qMin(500, remainingMs);
                        co_await QCoro::sleepFor(std::chrono::milliseconds(sliceMs));
                        remainingMs -= sliceMs;
                        sinceProgressMs += sliceMs;
                        sinceLogMs += sliceMs;
                        if (remainingMs > 0 && !m_cancelled)
                        {
                            if (sinceProgressMs >= 60'000)
                            {
                                sinceProgressMs = 0;
                                const QString leftStr = formatWaitDurationHuman((remainingMs + 999) / 1000);
                                _emitShotSubProgress(1, tr("⏳ Waiting for Google Flow quota at %1 — %2 left (retry at %3)")
                                                            .arg(shot.shotId, leftStr, resumeClock));
                            }
                            if (sinceLogMs >= 300'000)
                            {
                                sinceLogMs = 0;
                                const QString leftStr = formatWaitDurationHuman((remainingMs + 999) / 1000);
                                emit progress(tr("⏳ Still paused waiting for Google Flow quota at %1 — %2 remaining until retry at %3...")
                                                  .arg(shot.shotId, leftStr, resumeClock));
                            }
                        }
                    }

                    if (m_cancelled)
                    {
                        emit progress(tr("⏹ Google Flow quota wait cancelled by user at %1.").arg(shot.shotId));
                        m_running = false;
                        co_return false;
                    }

                    emit progress(tr("🔄 Google Flow quota wait #%1 finished — checking if quota is back and retrying %2...")
                                      .arg(quotaWaitRound).arg(shot.shotId));
                    continue;
                }

                m_lastShotQuotaPaused = true;
                m_running = false;
                emit paused(tr("Paused at %1: %2").arg(shot.shotId, shot.lastError));
                co_return false;
            }

            if (quotaWaitRound > 0 && !genRes.videoPath.isEmpty() && QFileInfo::exists(genRes.videoPath))
            {
                emit progress(tr("✓ Google Flow quota is back! Resumed cleanly on %1 after %2 wait cycle(s).")
                                  .arg(shot.shotId).arg(quotaWaitRound));
                quotaWaitRound = 0;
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
                const bool isPolicyRefusal = genRes.rejected
                    || shot.lastError.contains(QLatin1String("enfreindre"), Qt::CaseInsensitive)
                    || shot.lastError.contains(QLatin1String("policy"), Qt::CaseInsensitive)
                    || shot.lastError.contains(QLatin1String("refused"), Qt::CaseInsensitive)
                    || shot.lastError.contains(QLatin1String("règles"), Qt::CaseInsensitive)
                    || shot.lastError.contains(QLatin1String("safety"), Qt::CaseInsensitive);
                if (isPolicyRefusal && attemptNum < shot.maxAttempts)
                {
                    // Re-stage the scene. The reason for a provider rejection is unknown.
                    // Keep dialogue outside the generated visual description.
                    QString revised;
                    if (decisionCli)
                    {
                        const QString request = "Design a new, non-contact, fully clothed dialogue shot consistent with provider rules. "
                            "Use a neutral reaction close-up or a reverse angle. Preserve the narrative event and speaker. "
                            "If it cannot be staged appropriately return {}. Return JSON with startFramePrompt and videoPrompt only. "
                            "Do not repeat dialogue or reuse the rejected blocking.\n" + shot.sceneSummary + "\n" + shot.spokenDialogue;
                        const auto reply = co_await decisionCli->runPrompt(request, shotDir.absolutePath());
                        const auto design = parseFirstJson(reply.output);
                        const auto start = design.value("startFramePrompt").toString().trimmed();
                        revised = design.value("videoPrompt").toString().trimmed();
                        if (reply.exitCode != 0 || start.isEmpty() || !imageCli || revised == shot.videoPrompt) revised.clear();
                        if (!revised.isEmpty())
                        {
                            shot.startFramePrompt = start;
                            shot.videoPrompt = revised;
                            m_running = false;
                            const bool ok = co_await generateAssets(projectDir, imageCli, decisionCli, true, shotIndex, 0, m_batchProgressTotal > 0);
                            m_running = true;
                            if (!ok) revised.clear();
                        }
                    }
                    if (revised.isEmpty())
                    {
                        shot.state = "ESCALATED";
                        m_running = false;
                        _saveManifest();
                        emit shotUpdated(shotIndex);
                        co_return false;
                    }
                }
                _saveManifest();
                continue;
            }

            // If native Flow Extend returned a combined timeline, isolate the new segment cleanly
            if (strict)
            {
                previousTakes.append(signature);
                recovery.insert("generatedTakes", previousTakes);
            }
            candidateClip = genRes.videoPath;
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

            if (separate)
            {
                recovery.insert("pendingVideo", candidateClip);
                _saveManifest();
            }
        }
        if (recovery.contains("pendingVideo"))
        {
            const QJsonObject request{{"source", candidateClip}, {"speech", speech}};
            const auto mix = co_await localDialogue("mux", shotDir.absolutePath(), request, m_cancelled);
            candidateClip = mix.value("path").toString();
            if (candidateClip.isEmpty() || m_cancelled)
            {
                shot.lastError = mix.value("error").toString();
                emit progress(tr("[%1] Keeping the downloaded take for audio recovery. %2").arg(shot.shotId, shot.lastError));
                _saveManifest();
                m_running = false;
                co_return false;
            }
            recovery.remove("pendingVideo");
            emit progress(tr("[%1] Local dialogue synchronized. Checking the finished clip.").arg(shot.shotId));
        }
        shot.videoPath = candidateClip;
        shot.state = QStringLiteral("UNDER_REVIEW");
        shot.lastError.clear();
        _saveManifest();
        emit shotUpdated(shotIndex);

        emit progress(tr("[%1] Running structured Vision QA & continuity review (attempt %2/%3)...")
                          .arg(shot.shotId).arg(attemptNum).arg(shot.maxAttempts));
        _emitShotSubProgress(2, tr("[%1] Vision QA reviewing clip (attempt %2/%3)...")
                                    .arg(shot.shotId).arg(attemptNum).arg(shot.maxAttempts));

        ShotReview review = co_await _reviewShot(shotIndex, shot, attemptNum, candidateClip, shotDir.absolutePath(), decisionCli);
        if (decisionCli && m_splitStart >= 0 && !m_cancelled && disputedAction(shot, review))
        {
            emit progress(tr("[%1] Checking the disputed action against your request before spending more credits. %2")
                .arg(shot.shotId, review.summary));
            review = co_await arbitrateAction(decisionCli, shotDir, shot, review, candidateClip, m_motionCorrection,
                shotIndex - m_splitStart + 1, m_splitCount, m_cancelled);
            emit progress(tr("[%1] Action editor — %2").arg(shot.shotId, review.summary));
        }
        if (strict && !m_cancelled && review.repairAction != "REVIEW_PENDING")
        {
            const auto edit = timingRepair(shot, review);
            if (!edit.isEmpty())
            {
                emit progress(tr("[%1] Testing the original off-camera voice %2s earlier before another generation.")
                    .arg(shot.shotId, QString::number(edit.value("advance").toDouble(), 'f', 2)));
                const auto fixed = co_await localDialogue("advance", shotDir.absolutePath(), edit, m_cancelled);
                const auto path = fixed.value("path").toString();
                if (!path.isEmpty() && !m_cancelled)
                {
                    candidateClip = shot.videoPath = path;
                    _saveManifest();
                    review = co_await _reviewShot(shotIndex, shot, attemptNum, path, shotDir.absolutePath(), decisionCli);
                }
                else emit progress(tr("[%1] Local timing edit unavailable. %2").arg(shot.shotId, fixed.value("error").toString()));
            }
        }
        const bool retimed = candidateClip.endsWith(".retimed.mp4");
        const bool editedSpeech = m_state.enableSpokenDialogue && shot.direction.value("editedSpeech").toBool();
        if ((separate || retimed || editedSpeech) && review.status == "APPROVED")
        {
            auto checked = shot;
            checked.reviews.append(review);
            const double duration = editedSpeech && !retimed && !separate
                ? shot.generationDurationSec : shot.targetEditDurationSec;
            auto cues = Development::timedSubtitles(checked, shot.spokenDialogue, duration, 0.);
            if (editedSpeech && decisionCli && !m_cancelled
                && (cues.isEmpty() || !review.performance.value("audioChecked").toBool()))
            {
                emit progress(tr("[%1] Checking missing or inconsistent dialogue timing on the saved take.").arg(shot.shotId));
                const auto prompt = QStringLiteral(
                    "DIALOGUE TIMING CHECK. Listen to %1. Verify the actual speaker (%2) and line %3. "
                    "Return JSON with audioChecked=true only if you heard the exact words from that speaker, "
                    "and subtitleCues=[{\"startSec\":0.1,\"endSec\":1.5,\"text\":\"...\"}] with measured clip-local "
                    "times and verbatim text including punctuation. Never infer speech from the script. "
                    "If uncertain or different return audioChecked=false and an empty array.")
                    .arg(shotDir.relativeFilePath(candidateClip), shot.speakerId, shot.spokenDialogue);
                const auto audio = co_await mediaReview(decisionCli, shotDir.absolutePath(), prompt, {},
                    [](const QJsonObject &o) { return o.value("audioChecked").isBool() && o.value("subtitleCues").isArray(); },
                    m_cancelled, 1);
                if (audio.value("audioChecked").toBool())
                {
                    review.performance.insert("audioChecked", true);
                    review.subtitleCues = audio.value("subtitleCues").toArray();
                    checked.reviews.last() = review;
                    cues = Development::timedSubtitles(checked, shot.spokenDialogue, duration, 0.);
                }
            }
            const auto reaction = review.performance.value("reactionSec").toDouble(-1);
            if (retimed && !cues.isEmpty() && reaction >= 0 && reaction < cues.last().endSec)
            {
                review.status = "REJECTED";
                review.repairAction = "SIMPLIFY_SHOT";
                review.summary = tr("The listener still responds before the last word.");
            }
            else if (!review.performance.value("audioChecked").toBool() || cues.isEmpty()
                     || (retimed && (!review.performance.value("complete").toBool()
                         || !review.performance.value("visible").toBool() || reaction < 0 || reaction >= shot.targetEditDurationSec)))
            {
                review.repairAction = "REVIEW_PENDING";
                review.summary = editedSpeech ? tr("Verify the revised line and subtitle timestamps on the saved take.")
                                              : tr("Verify the complete off-camera line and its timing on the saved mix.");
                emit progress(review.summary);
            }
        }
        if ((strict || separate || retimed || editedSpeech || !m_motionCorrection.isEmpty()) && (m_cancelled || review.repairAction == "REVIEW_PENDING"))
        {
            shot.state = "UNDER_REVIEW";
            shot.lastError = review.summary;
            _saveManifest();
            m_running = false;
            co_return false;
        }
        shot.reviews.append(review);
        for (const auto &d : review.defects)
        {
            m_state.defectCounts[d.code] = m_state.defectCounts.value(d.code, 0) + 1;
        }

        if (review.status == QLatin1String("APPROVED"))
        {
            if (strict && shot.spokenDialogue.isEmpty() && !shot.triggerUpgradeOverlay)
            {
                const double responseEnd = review.performance.value("responseEndSec").toDouble();
                if (responseEnd > shot.targetEditDurationSec)
                {
                    shot.targetEditDurationSec = qMin(double(shot.generationDurationSec), responseEnd + 0.15);
                    emit progress(tr("[%1] Keeping the full reaction through %2s using this take.")
                                      .arg(shot.shotId).arg(shot.targetEditDurationSec));
                }
            }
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

        // A shorter clip must still satisfy the same shot and combined runtime checks.
        const auto canTrim = [&]() {
            for (const auto &defect : review.defects)
                if (defect.severity != "MINOR" && defect.startSec < review.trimToSec) return false;
            if (!strict) return true;
            auto shortened = shot;
            shortened.targetEditDurationSec = qMin(shot.targetEditDurationSec, review.trimToSec);
            const auto lost = shot.targetEditDurationSec - shortened.targetEditDurationSec;
            return !shot.triggerUpgradeOverlay && Direction::issues(shortened).isEmpty()
                && Development::plannedSeconds(m_state) - lost + 1e-6 >= m_state.storyArc.value("minimumDurationSec").toInt()
                && Direction::performanceIssue(shortened, review.performance, shortened.targetEditDurationSec).isEmpty();
        };
        // _reviewShot has already checked the requested action inside the proposed cut.
        if (!separate && review.repairAction == QLatin1String("TRIM_END") && review.trimToSec >= 1.8
            && review.averageScore() >= 68 && review.trimToSec < shot.generationDurationSec
            && (m_motionCorrection.isEmpty() || (review.performance.value("complete").toBool()
                && review.performance.value("actionEndSec").toDouble(-1) >= 0
                && review.performance.value("actionEndSec").toDouble() <= qMin(shot.targetEditDurationSec, review.trimToSec)))
            && canTrim()
            && (shot.spokenDialogue.isEmpty() || (strict && Development::canTrimSpokenTake(shot)))
            && (!review.hasCriticalDefect() || (decisionCli && !shot.spokenDialogue.isEmpty()))
            && review.narrativeExecution >= 70)
        {
            const QString trimmedCopy = shotDir.absoluteFilePath(QStringLiteral("%1_trimmed_a%2.mp4").arg(shot.shotId).arg(attemptNum));
            QFile::remove(trimmedCopy);
            if (QFile::copy(candidateClip, trimmedCopy))
            {
                const auto trimRes = co_await VideoClipProcessing::trimHead(trimmedCopy, review.trimToSec);
                const auto metadata = co_await VideoClipProcessing::probeMetadata(trimmedCopy);
                bool usable = trimRes.error.isEmpty() && metadata.error.isEmpty()
                    && qAbs(metadata.durationSec - review.trimToSec) <= 0.05
                    && (shot.spokenDialogue.isEmpty() || metadata.hasAudio);
                if (usable && review.hasCriticalDefect())
                {
                    // A critical finding still vetoes the original. Require a new verdict
                    // on the actual shortened file before using any part of that take.
                    emit progress(tr("[%1] Checking the trimmed copy for remaining defects.").arg(shot.shotId));
                    auto shortened = shot;
                    shortened.targetEditDurationSec = qMin(shot.targetEditDurationSec, review.trimToSec);
                    shortened.trimmedVideoPath = trimRes.path;
                    const auto fresh = co_await _reviewShot(shotIndex, shortened, attemptNum,
                        trimRes.path, shotDir.absolutePath(), decisionCli);
                    shortened.reviews.append(fresh);
                    usable = !m_cancelled && fresh.status == "APPROVED" && fresh.repairAction == "APPROVE"
                        && fresh.performance.value("audioChecked").toBool()
                        && !Development::timedSubtitles(shortened, shot.spokenDialogue, shortened.targetEditDurationSec, 0.).isEmpty()
                        && Direction::performanceIssue(shortened, fresh.performance, shortened.targetEditDurationSec).isEmpty();
                    if (usable) shot.reviews.append(fresh);
                }
                if (usable)
                {
                    shot.trimmedVideoPath = trimRes.path;
                    if (!shot.spokenDialogue.isEmpty())
                        shot.reviews.last().subtitleSource = QFileInfo(trimRes.path).fileName();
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

        // A critique is not a changed request. Validate the actual rewrite, and change
        // composition after repeated visual failures, within the original take budget.
        if (strict && attemptNum < shot.maxAttempts && !m_cancelled
            && review.repairAction != "REBUILD_START_FRAME")
        {
            const QString note = m_motionCorrection.isEmpty() ? m_frameCorrection : m_motionCorrection;
            const bool changed = co_await repairRejectedTake(this, shot, review, decisionCli, decisionCli,
                imageCli != nullptr, shotDir, candidateClip, note, m_cancelled);
            if (!changed)
            {
                review.repairAction = "ESCALATE";
                review.summary += tr(" No validated change to motion or framing. Skipped duplicate generation.");
            }
            shot.reviews.last() = review;
        }

        // Preserve the best fallback during retries. A weaker result must not
        // replace it in the preview or become the next shot's visual anchor.
        if (previewPath.isEmpty() || !QFileInfo::exists(previewPath) || previewRank(review) > previewRank(previewReview))
        {
            previewPath = candidateClip;
            previewReview = review;
        }
        shot.videoPath = previewPath;
        // Otherwise repair according to contract if attempts remain
        shot.lastError = review.summary.isEmpty() ? review.repairInstruction : review.summary;
        emit progress(tr("[%1] REJECTED (%2) — repair=%3: %4")
                          .arg(shot.shotId,
                               review.summary,
                               review.repairAction,
                               review.repairInstruction));

        if (m_cancelled || attemptNum >= shot.maxAttempts || review.repairAction == QLatin1String("ESCALATE"))
        {
            shot.state = QStringLiteral("ESCALATED");
            if (previewPath != candidateClip)
            {
                shot.lastError = previewReview.summary;
                emit progress(tr("[%1] Keeping take %2 for preview. It still needs review.")
                                  .arg(shot.shotId).arg(previewReview.attempt));
            }
            if (!previewPath.isEmpty() && QFileInfo::exists(previewPath))
            {
                const QString lfPath = shotDir.absoluteFilePath(QStringLiteral("last_frame.png"));
                const QString extracted = co_await extractLastFrame(previewPath, lfPath);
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
                shot.startFramePrompt = strict ? review.repairInstruction : shot.startFramePrompt.trimmed()
                    + QStringLiteral(" Repair requirement: %1").arg(review.repairInstruction);
            }
            if (strict)
            {
                recovery.insert("frameVersion", recovery.value("frameVersion").toInt() + 1);
                shot.startFrameApproved = false;
                shot.startFramePath.clear();
            }
            emit progress(tr("[%1] Rebuilding starting frame from exact SKU & Production Bible...").arg(shot.shotId));
            // Temporarily clear m_running for nested asset rebuild
            m_running = false;
            const bool rebuilt = co_await generateAssets(projectDir, imageCli, decisionCli, true, shotIndex, 0, m_batchProgressTotal > 0);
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
            shot.videoPrompt = strict ? fix : QStringLiteral("%1 Simplified motion guidance: %2").arg(shot.videoPrompt.trimmed(), fix);
        }
        // Legacy workflows can still request an unchanged retry.
        _saveManifest();
    }

    shot.state = QStringLiteral("ESCALATED");
    _saveManifest();
    emit shotUpdated(shotIndex);
    m_running = false;
    co_return false;
}

QCoro::Task<bool> StoryProductionWorkflow::_reviewStoryboard(QString projectDir, int part,
                                                              AbstractCli *critic, AbstractCli *imageCli,
                                                              bool continueOnEscalation)
{
    if (m_state.storyArc.isEmpty()) co_return true;
    const auto durationIssue = Development::runtimeIssue(m_state);
    if (!durationIssue.isEmpty())
    {
        emit paused(durationIssue);
        co_return false;
    }
    const bool strict = Direction::enabled(m_state);
    if (!critic)
    {
        emit paused(tr("Select a reviewer before producing the storyboard."));
        co_return false;
    }
    const QDir folder(Development::productionDir(projectDir, m_state).filePath("story_assets"));
    for (int p = part ? part : 1; p <= (part ? part : 3); ++p)
    {
        const auto issues = Development::validateArc(m_state.storyArc) + Development::validatePart(m_state, p);
        if (!issues.isEmpty() || !Development::passes(m_state.scriptScore))
        {
            emit paused(tr("Revise the screenplay before production. %1").arg(issues.join(" / ")));
            co_return false;
        }
        const auto range = m_state.shotRangeForPart(p);
        if (continueOnEscalation)
        {
            bool complete = range.second > range.first;
            for (int i = range.first; complete && i < range.second; ++i)
            {
                const auto &shot = m_state.shots.at(i);
                complete = shot.state == "APPROVED" && QFileInfo(shot.effectiveClipPath()).isFile();
            }
            if (complete) continue;
        }
        // An interrupted video request must not restart paid storyboard
        // revisions. Still inspect the current sequence on the final pass.
        bool resumeMotion = false;
        if (continueOnEscalation && folder.exists(QStringLiteral("board_%1_2.json").arg(p)))
        {
            for (int i = range.first; i < range.second; ++i)
            {
                const auto &s = m_state.shots.at(i);
                if (s.attemptsUsed || s.state == "GENERATING")
                {
                    resumeMotion = true;
                    break;
                }
            }
        }
        const int lastPass = strict ? 3 : 2;
        QJsonObject previous;
        for (int pass = resumeMotion ? lastPass : 1; pass <= lastPass; ++pass)
        {
            QJsonArray rows;
            for (int i = range.first; i < range.second; ++i)
            {
                const auto &s = m_state.shots.at(i);
                if (!s.startFrameApproved || !QFileInfo(s.startFramePath).isFile()
                    || (s.generationMode == "start_end_frames" && (!s.endFrameApproved || !QFileInfo(s.endFramePath).isFile())))
                {
                    if (strict && continueOnEscalation)
                    {
                        emit progress(tr("[%1] Unverified shot excluded from the motion queue.").arg(s.shotId));
                        continue;
                    }
                    emit paused(tr("%1 needs approved frames before motion.").arg(s.shotId));
                    co_return false;
                }
                rows.append(QJsonObject{{"id", s.shotId}, {"frame", folder.relativeFilePath(s.startFramePath)},
                    {"end", s.endFramePath.isEmpty() ? QString{} : folder.relativeFilePath(s.endFramePath)},
                    {"blocking", s.direction}, {"start", s.startFramePrompt}, {"action", s.videoPrompt}, {"line", s.spokenDialogue},
                    {"speaker", s.speakerId}, {"speakerMode", s.speakerMode},
                    {"look", s.outfitLookId}, {"seconds", s.targetEditDurationSec}});
            }
            const auto key = QStringLiteral("board_%1_%2.json").arg(p).arg(pass);
            QFile::remove(folder.filePath(key));
            emit progress(tr("Reviewing part %1 storyboard as a sequence before generating clips…").arg(p));
            QString preview;
            if (strict)
            {
                if (rows.isEmpty())
                {
                    emit paused(tr("No verified frames for Part %1. No motion submitted.").arg(p));
                    co_return false;
                }
                preview = co_await renderRoughCut(folder, p, rows, m_state.dialogueLanguage, m_cancelled);
                if (preview.isEmpty() && !m_cancelled)
                {
                    emit progress(tr("Retrying the local storyboard render for Part %1.").arg(p));
                    preview = co_await renderRoughCut(folder, p, rows, m_state.dialogueLanguage, m_cancelled);
                }
                if (m_cancelled) co_return false;
                if (preview.isEmpty())
                {
                    emit paused(tr("Could not render the local storyboard. Check FFmpeg and the staged frames."));
                    co_return false;
                }
                emit progress(tr("Timed storyboard ready at %1").arg(folder.absoluteFilePath(preview)));
            }
            const QJsonObject board{{"chapter", Development::chapter(m_state, p)}, {"shots", rows}};
            const QString pacing = strict ? "Watch " + preview + " muted first for the opening, then with scratch speech. "
                "Check the actual timing and all listed start and end frames. Zero scratchSpeechSec means no local reading, "
                "use the line and seconds. A scratchSpeed above 1.2 indicates possible rushed speech. Stills cannot show acting. "
                "Check the time for the word, breath, reaction and decision. Reject visible transit, vehicles, mirrors, "
                "screens, extra people, anticipation or complex action. Report ONLY blockers in fixes, with a complete simple "
                "replacement frame or motion prompt that preserves exact cast, cause and look.\n" : QString{};
            const QString correction = strict && !previous.isEmpty()
                ? "The first pass reported these problems: " + Development::compact(previous)
                  + ". Check the revised assets. For unresolved blockers, act as the director. Return a complete "
                    "replacement for each failing shot in fixes, with its exact ID. Never just repeat the rejection. "
                : QString{};
            const QString prompt = "STORYBOARD SEQUENCE REVIEW. " + pacing + correction + " Inspect every listed image in order. "
                "Check the cut from each action to the next image. Reject premature knowledge, missed entrances, "
                "continuity breaks, spoiled reveals and distracting upgrade timing. Explain the first likely viewer exit. "
                "Each still is the instant BEFORE motion. Only atStart actors belong in it. Actors listed in enter "
                "must still be absent. Judge against start and blocking. A frame fix triggers a paid image rebuild. "
                "Use type frame ONLY for a consequential defect visible in that image, including a changed outfit "
                "within a scene. Describe the starting picture only, with no later actions, timing or audio. "
                "Use type motion for an essential movement correction missing from action. Do not repeat directions "
                "already present. Leave minor polish and audio notes in summary. Return or write to '" + key
                + "' strict JSON { \"ok\":true, \"fixes\":[{\"id\":\"S02\",\"type\":\"frame|motion\",\"fix\":\"...\"}], \"summary\":\"...\" }. "
                "An approved sequence has empty fixes.\n" + Development::compact(board);
            const auto result = co_await mediaReview(critic, folder.absolutePath(), prompt, folder.filePath(key),
                [](const QJsonObject &o) { return o.value("ok").isBool() && o.value("fixes").isArray(); },
                m_cancelled, strict && resumeMotion ? 3 : 1);
            if (m_cancelled) co_return false;
            const auto fixes = result.value("fixes").toArray();
            if (result.isEmpty())
            {
                if (strict && pass < lastPass) continue;
                if (!strict && continueOnEscalation)
                {
                    emit progress(tr("⚠ Storyboard review returned an unavailable response for Part %1 — continuing into video generation so your continuous run finishes.").arg(p));
                    break;
                }
                emit paused(tr("No valid storyboard review. Resume with a working reviewer."));
                co_return false;
            }
            previous = result;
            Development::writeObject(folder.filePath(key), result);
            if (result.value("ok").toBool() && fixes.isEmpty()) break;
            emit progress(result.value("summary").toString());
            if (strict)
            {
                QSet<QString> ids;
                for (const auto &row : rows) ids.insert(row.toObject().value("id").toString());
                bool valid = !fixes.isEmpty();
                for (const auto &v : fixes)
                {
                    const auto fix = v.toObject();
                    valid &= ids.contains(fix.value("id").toString())
                        && (fix.value("type") == "frame" || fix.value("type") == "motion")
                        && !fix.value("fix").toString().trimmed().isEmpty();
                }
                if (!valid)
                {
                    if (pass < lastPass) continue;
                    emit paused(tr("Storyboard review did not identify which shots are safe. %1").arg(result.value("summary").toString()));
                    co_return false;
                }
            }
            if (pass == lastPass || (!strict && !imageCli) || fixes.isEmpty())
            {
                if (strict && continueOnEscalation)
                {
                    for (const auto &v : fixes)
                    {
                        const auto fix = v.toObject();
                        for (int i = range.first; i < range.second; ++i)
                        {
                            auto &shot = m_state.shots[i];
                            if (shot.shotId != fix.value("id").toString()) continue;
                            if (shot.state == "APPROVED" && QFileInfo(shot.effectiveClipPath()).isFile()) continue;
                            shot.startFrameApproved = false;
                            shot.lastError = fix.value("fix").toString();
                            shot.state = "ESCALATED";
                            emit progress(tr("[%1] Unresolved storyboard issue. Motion withheld. %2")
                                              .arg(shot.shotId, shot.lastError));
                            emit shotUpdated(i);
                        }
                    }
                    _saveManifest();
                    break;
                }
                if (continueOnEscalation)
                {
                    emit progress(tr("⚠ Storyboard review pass %1 noted remaining tweaks for Part %2 — continuing into Google Flow video generation so your continuous run completes uninterrupted.").arg(pass).arg(p));
                    break;
                }
                emit paused(tr("Storyboard needs revision. %1").arg(Development::compact(result)));
                co_return false;
            }
            QSet<QString> rebuiltFrames;
            for (const auto &v : fixes)
            {
                const auto fix = v.toObject();
                for (int i = range.first; i < range.second; ++i)
                {
                    auto &s = m_state.shots[i];
                    if (s.shotId != fix.value("id").toString() || fix.value("fix").toString().isEmpty()) continue;
                    if (!s.effectiveClipPath().isEmpty())
                    {
                        if (continueOnEscalation) continue;
                        emit paused(tr("Patch existing clip %1. %2").arg(s.shotId, fix.value("fix").toString()));
                        co_return false;
                    }
                    const QString note = (strict ? QString{} : QStringLiteral("\nStoryboard correction: "))
                        + fix.value("fix").toString().trimmed();
                    if (strict && !Direction::visualRisk(note).isEmpty()) continue;
                    if (fix.value("type") == "motion")
                    {
                        if (strict) s.videoPrompt = note;
                        else if (!s.videoPrompt.contains(note)) s.videoPrompt += note;
                        _saveManifest();
                        continue;
                    }
                    if (!imageCli || fix.value("type") != "frame" || rebuiltFrames.contains(s.shotId)
                        || s.startFramePrompt.contains(note)) continue;
                    rebuiltFrames.insert(s.shotId);
                    if (strict) s.startFramePrompt = note;
                    else s.startFramePrompt += note;
                    // Keep the approved reference portraits, product icon and end frame.
                    s.startFrameApproved = false;
                    const bool fixed = co_await generateAssets(projectDir, imageCli, critic, false, i, 0, continueOnEscalation);
                    if (!fixed) co_return false;
                }
            }
        }
    }
    co_return true;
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
    m_cancelled = false;
    const bool ready = co_await _reviewStoryboard(projectDir, teaserOnly ? 1 : 0, decisionCli, imageCli, continueOnEscalation);
    if (!ready) co_return false;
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
    if (continueOnEscalation && !respectHumanGate && Direction::enabled(m_state))
    {
        const bool ok = co_await _retryPendingReviews(0, limit, projectDir, generationSettings, decisionCli, imageCli);
        if (!ok) co_return false;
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

QCoro::Task<bool> StoryProductionWorkflow::runPartProduction(int partNumber,
                                                             QString projectDir,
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
    const int clampedPart = qBound(1, partNumber, 3);
    const auto range = m_state.shotRangeForPart(clampedPart);
    const int startIdx = range.first;
    const int endIdx = range.second;
    if (startIdx >= endIdx || startIdx >= m_state.shots.size())
    {
        emit progress(tr("No shots found for Part %1.").arg(clampedPart));
        co_return false;
    }

    m_cancelled = false;
    const bool ready = co_await _reviewStoryboard(projectDir, clampedPart, decisionCli, imageCli, continueOnEscalation);
    if (!ready) co_return false;

    // Seamlessly anchor Part N's opening shot to Part N-1's last frame ONLY when they share the SAME location!
    if (!Direction::enabled(m_state) && clampedPart >= 2 && startIdx > 0 && startIdx < m_state.shots.size())
    {
        auto &prevLast = m_state.shots[startIdx - 1];
        auto &curFirst = m_state.shots[startIdx];
        const bool sameLocation = prevLast.locationId.trimmed().isEmpty()
            || curFirst.locationId.trimmed().isEmpty()
            || prevLast.locationId.compare(curFirst.locationId, Qt::CaseInsensitive) == 0;
        if (sameLocation)
        {
            if ((prevLast.lastFrameImagePath.isEmpty() || !QFileInfo::exists(prevLast.lastFrameImagePath))
                && !prevLast.effectiveClipPath().isEmpty() && QFileInfo::exists(prevLast.effectiveClipPath()))
            {
                const QString lf = QFileInfo(prevLast.effectiveClipPath()).absolutePath() + QStringLiteral("/last_frame.png");
                const QString ext = co_await extractLastFrame(prevLast.effectiveClipPath(), lf);
                if (!ext.isEmpty())
                {
                    prevLast.lastFrameImagePath = ext;
                }
            }
            if ((curFirst.startFramePath.isEmpty() || !QFileInfo::exists(curFirst.startFramePath))
                && !prevLast.lastFrameImagePath.isEmpty() && QFileInfo::exists(prevLast.lastFrameImagePath))
            {
                curFirst.startFramePath = prevLast.lastFrameImagePath;
                curFirst.startFrameApproved = true;
                if (curFirst.state == QLatin1String("PLANNED"))
                {
                    curFirst.state = QStringLiteral("ASSETS_APPROVED");
                }
                emit progress(tr("[%1] Anchored Part %2 opening frame directly to Part %3 ending frame (%4) for seamless continuity.")
                                  .arg(curFirst.shotId).arg(clampedPart).arg(clampedPart - 1).arg(prevLast.shotId));
                _saveManifest();
                emit shotUpdated(startIdx);
            }
        }
    }

    const bool hitlActive = respectHumanGate
        && (m_state.humanInTheLoop || m_state.humanReviewMode == QLatin1String("per_clip"));
    int generatedCount = 0;
    int escalatedCount = 0;
    struct BatchGuardPart
    {
        StoryProductionWorkflow *wf;
        TableGenerationSettings *settings;
        explicit BatchGuardPart(StoryProductionWorkflow *w, TableGenerationSettings *s)
            : wf(w), settings(s) { ++wf->m_videoSessionDepth; }
        ~BatchGuardPart()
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
    } batchGuardPart(this, generationSettings);
    const int partCount = qMax(1, endIdx - startIdx);
    m_batchProgressTotal = partCount;

    for (int i = startIdx; i < endIdx; ++i)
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
                emit paused(tr("Human review required for Part %1 shot %2.").arg(clampedPart).arg(cur.shotId));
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
            emit progress(tr("⚠ [%1] Flagged for your feedback (%2) — continuing remaining Part %3 clips!")
                              .arg(m_state.shots[i].shotId, m_state.shots[i].lastError).arg(clampedPart));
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
            emit paused(tr("Paused after Part %1 shot %2 for Dev/Practice continuity review.").arg(clampedPart).arg(m_state.shots[i].shotId));
            co_return false;
        }
    }
    if (continueOnEscalation && !respectHumanGate && Direction::enabled(m_state))
    {
        const bool ok = co_await _retryPendingReviews(startIdx, endIdx, projectDir, generationSettings, decisionCli, imageCli);
        if (!ok) co_return false;
    }
    if (clampedPart == 1)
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

QCoro::Task<bool> StoryProductionWorkflow::_retryPendingReviews(int first, int end, QString projectDir,
    TableGenerationSettings *settings, AbstractCli *critic, AbstractCli *imageCli)
{
    // One deferred pass after the rest of the batch. Never reset an attempt counter.
    for (int i = first; i < end && !m_cancelled; ++i)
    {
        auto &shot = m_state.shots[i];
        if (shot.attemptsUsed < 1 || QFileInfo(shot.videoPath).size() <= 0) continue;
        // A rejected take can still have unused attempts if the repair editor
        // returned invalid instructions. Retry its review once, never the same request.
        if (shot.state == "ESCALATED" && shot.attemptsUsed < shot.maxAttempts
            && shot.startFrameApproved && shot.humanFeedbackAction.isEmpty() && !shot.humanApproved
            && !shot.reviews.isEmpty() && shot.reviews.last().status == "REJECTED"
            && shot.flowRecovery.contains("generatedTakes") && !shot.flowRecovery.value("deferredReview").toBool())
        {
            shot.flowRecovery.insert("deferredReview", true);
            shot.state = "UNDER_REVIEW";
            _saveManifest();
        }
        if (shot.state != "UNDER_REVIEW") continue;
        m_batchProgressBase = i - first;
        emit progress(tr("[%1] Retrying the pending review on the saved take.").arg(shot.shotId));
        co_await produceSingleShot(i, projectDir, settings, critic, imageCli, false);
        if (m_lastShotQuotaPaused) co_return false;
    }
    co_return !m_cancelled;
}

QCoro::Task<bool> StoryProductionWorkflow::runPart2Production(QString projectDir,
                                                              TableGenerationSettings *generationSettings,
                                                              AbstractCli *decisionCli,
                                                              AbstractCli *imageCli,
                                                              bool respectHumanGate,
                                                              bool continueOnEscalation)
{
    co_return co_await runPartProduction(2, projectDir, generationSettings, decisionCli, imageCli,
                                         respectHumanGate, continueOnEscalation);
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
    QScopedValueRollback<QString> correction(m_frameCorrection, rebuildStartFrame || !shot.direction.isEmpty() ? cleanFix : QString{});
    if (rebuildStartFrame && (!decisionCli || !imageCli))
    {
        shot.lastError = tr("Rebuilding the start frame requires an image generator and a reviewer.");
        co_return false;
    }
    if (!cleanFix.isEmpty())
    {
        if (!rebuildStartFrame)
            shot.videoPrompt = shot.videoPrompt.trimmed()
                + QStringLiteral(" Human surgical fix instruction: %1").arg(cleanFix);
        if (recordHumanStoryLesson(projectDir.isEmpty() ? m_manifestPath : projectDir, cleanFix))
        {
            emit progress(tr("📚 Saved human feedback into workspace prompt_lessons.md for future Story Videos & Vision QA."));
        }
    }
    shot.attemptsUsed = 0;
    shot.flowRecovery = {};
    shot.state = "PLANNED";
    if (rebuildStartFrame) shot.startFrameApproved = false;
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
        if (!okKf || !shot.startFrameApproved)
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
    emit progressChanged(0, 4, tr("Step 1/4 — Preparing and trimming available clips..."));
    const QDir asmDir(Development::productionDir(projectDir, m_state).absoluteFilePath(QStringLiteral("story_assembly")));
    asmDir.mkpath(QStringLiteral("."));

    int startIdx = 0;
    int endIdxExclusive = int(m_state.shots.size());
    if (scope == AssemblyScope::Part1Only)
    {
        const auto r = m_state.shotRangeForPart(1);
        startIdx = r.first;
        endIdxExclusive = r.second;
    }
    else if (scope == AssemblyScope::Part2Only)
    {
        const auto r = m_state.shotRangeForPart(2);
        startIdx = r.first;
        endIdxExclusive = r.second;
    }
    else if (scope == AssemblyScope::Part3Only)
    {
        const auto r = m_state.shotRangeForPart(3);
        startIdx = r.first;
        endIdxExclusive = r.second;
    }

    QStringList clipPaths;
    QJsonArray timeline;
    QStringList missingShotSummaries;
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
            const QString linePreview = shot.spokenDialogue.trimmed().isEmpty()
                ? shot.sceneSummary.left(48)
                : QStringLiteral("\"%1\"").arg(shot.spokenDialogue.trimmed().left(48));
            missingShotSummaries << QStringLiteral("%1 (%2)").arg(shot.shotId, linePreview);
            continue;
        }
        const bool hasSpokenDialogue = !shot.spokenDialogue.trimmed().isEmpty();
        const bool alreadyExplicitlyTrimmed = !shot.trimmedVideoPath.isEmpty() && QFileInfo::exists(shot.trimmedVideoPath);
        const double cut = !hasSpokenDialogue ? shot.targetEditDurationSec
            : Direction::enabled(m_state) ? Development::verifiedSpokenCut(shot) : 0.;
        QString editClip = asmDir.absoluteFilePath(QStringLiteral("%1_edit.mp4").arg(shot.shotId));
        QFile::remove(editClip);
        if (!QFile::copy(src, editClip))
        {
            editClip = src;
        }
        else if (!alreadyExplicitlyTrimmed && cut >= 0.8)
        {
            // Trim a copy only, preserving late words and measured acting.
            const auto trimRes = co_await VideoClipProcessing::trimHead(editClip, cut);
            if (trimRes.error.isEmpty() && QFileInfo::exists(trimRes.path))
            {
                editClip = trimRes.path;
            }
        }
        const auto clipInfo = co_await VideoClipProcessing::gradeClipMotion(editClip, false);
        const double clipDur = clipInfo.durationSec > 0.2 ? clipInfo.durationSec : shot.targetEditDurationSec;

        timeline.append(QJsonObject{{"shotId", shot.shotId}, {"start", timelineCursor}, {"end", timelineCursor + clipDur},
                                    {"line", shot.spokenDialogue}, {"beat", shot.direction.value("beat")},
                                    {"upgrade", shot.triggerUpgradeOverlay}, {"product", shot.featuredProductId}});
        if (m_state.upgradeOverlay.enabled && shot.triggerUpgradeOverlay)
        {
            bool isInventedProp = false;
            UpgradeOverlayComposer::UpgradeOverlaySpec card = buildUpgradeOverlayForShot(m_state, shot, &isInventedProp);
            if (!isInventedProp && card.enabled)
            {
                card.triggerTimeSec = timelineCursor + 0.25;
                card.durationSec = qMin(card.durationSec, qMax(0.5, clipDur - 0.3));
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
            const auto timed = Development::timedSubtitles(shot, captionText, clipDur, timelineCursor);
            if (!timed.isEmpty()) textCues.append(timed);
            else if (Direction::enabled(m_state) && hasSpokenDialogue
                     && shot.direction.value("emotion").toString("ordinary") != "ordinary")
            {
                // A missing timestamp must never put the entire twist on frame zero.
                emit progress(tr("[%1] No verified caption timing. Omitting this subtitle to protect the reveal.").arg(shot.shotId));
            }
            else textCues.append(cue);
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
        emit progress(tr("Cannot assemble this part because no clips were found."));
        m_running = false;
        co_return QString{};
    }

    if (!missingShotSummaries.isEmpty())
    {
        emit progress(tr("⚠ INCOMPLETE DRAFT WARNING: %1 shot(s) have NO video clip and were omitted from assembly: %2 — regenerate these shots before publishing!")
                          .arg(missingShotSummaries.size())
                          .arg(missingShotSummaries.join(QStringLiteral(", "))));
    }

    // A card can only appear on its explicitly directed reveal.
    const QString mergedRaw = asmDir.absoluteFilePath(QStringLiteral("merged_raw.mp4"));
    emit progressChanged(1, 4, tr("Step 2/4 — Merging %1 clip(s) via FFmpeg...").arg(clipPaths.size()));
    emit progress(tr("Merging %1 of %2 planned clips via FFmpeg...").arg(clipPaths.size()).arg(endIdxExclusive - startIdx));
    VideoClipProcessing::Result mergeRes;
    if (clipPaths.size() > 16)
    {
        // Chunked chapter merge for long episodes (keeps FFmpeg filtergraph lean & low-RAM)
        QStringList chunkFiles;
        constexpr int kChunkSize = 12;
        int chunkIdx = 0;
        for (int off = 0; off < clipPaths.size(); off += kChunkSize)
        {
            ++chunkIdx;
            const QStringList sub = clipPaths.mid(off, kChunkSize);
            const QString chunkOut = asmDir.absoluteFilePath(QStringLiteral("merged_chunk_%1.mp4").arg(chunkIdx));
            emit progress(tr("Merging chunk %1 (%2 clip(s))...").arg(chunkIdx).arg(sub.size()));
            const auto subRes = co_await VideoClipProcessing::merge(sub, chunkOut);
            if (!subRes.error.isEmpty() || !QFileInfo::exists(subRes.path))
            {
                emit progress(tr("Chunk %1 merge failed: %2").arg(chunkIdx).arg(subRes.error));
                m_running = false;
                co_return QString{};
            }
            chunkFiles << subRes.path;
        }
        mergeRes = co_await VideoClipProcessing::merge(chunkFiles, mergedRaw);
    }
    else
    {
        mergeRes = co_await VideoClipProcessing::merge(clipPaths, mergedRaw);
    }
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
    else if (scope == AssemblyScope::Part3Only)
    {
        m_state.part3VideoPath = compRes.outputPath;
    }
    else
    {
        m_state.assembledVideoPath = compRes.outputPath;
    }
    const int part = scope == AssemblyScope::Part1Only ? 1 : scope == AssemblyScope::Part2Only ? 2
        : scope == AssemblyScope::Part3Only ? 3 : 0;
    const QFileInfo output(compRes.outputPath);
    const auto key = Development::deliveryKey(part);
    QJsonObject record{{"path", output.absoluteFilePath()},
        {"stamp", output.lastModified().toMSecsSinceEpoch()}, {"timeline", timeline},
        {"fingerprint", Development::fingerprint(m_state, part)}};
    if (!part && m_state.storyArc.value("minimumDurationSec").toInt() > 0)
    {
        const double seconds = co_await VideoClipProcessing::durationSeconds(compRes.outputPath);
        record.insert("durationSec", seconds);
        emit progress(tr("Combined export measured %1 seconds. Minimum %2 seconds.")
                          .arg(seconds, 0, 'f', 3).arg(m_state.storyArc.value("minimumDurationSec").toInt()));
    }
    m_state.assemblyRecords.insert(key, record);
    m_state.audienceReviews.remove(key);
    m_state.finalReview = {};
    m_state.humanConfirmedFinalVideo = false;
    _saveManifest();
    const auto issues = Development::deliveryIssues(m_state, part);
    emit progressChanged(4, 4, issues.isEmpty() ? tr("Assembled story ready for review.")
                                               : tr("Draft only. Resolve these issues before saving. %1").arg(issues.join(", ")));
    emit progress(tr("Assembled story video: %1").arg(compRes.outputPath));
    co_return compRes.outputPath;
}

QCoro::Task<ColdAudienceReview> StoryProductionWorkflow::runColdAudienceReview(QString projectDir,
                                                                              AbstractCli *visualQa,
                                                                              int partNumber,
                                                                              AbstractCli *storyJury)
{
    if (!storyJury) storyJury = visualQa;
    ColdAudienceReview review;
    const auto key = Development::deliveryKey(partNumber);
    const auto record = m_state.assemblyRecords.value(key).toObject();
    const QString videoPath = record.value("path").toString(partNumber ? m_state.partVideoPath(partNumber) : m_state.assembledVideoPath);
    if (!visualQa || videoPath.isEmpty() || !QFileInfo::exists(videoPath))
    {
        review.summary = tr("Cannot run Cold-Audience Review: assemble the video and select a CLI first.");
        co_return review;
    }

    m_running = true;
    emit progressChanged(0, 3, tr("Step 1/3 — Extracting frames for Cold-Audience Jury..."));
    emit progress(tr("Extracting frames from assembled film for blind Cold-Audience Jury..."));
    const QDir reviewDir(Development::productionDir(projectDir, m_state).filePath("cold_audience_review/" + key));
    // Keep an earlier comparison from spoiling a new blind viewing.
    QFile::remove(reviewDir.filePath("comparison.json"));
    reviewDir.mkpath(QStringLiteral("."));
    const QString framesDir = reviewDir.absoluteFilePath(QStringLiteral("frames"));
    QString err;
    const auto timeline = record.value("timeline").toArray();
    const int samples = qBound(12, int(timeline.size()) * 2, 72);
    const QStringList frames = co_await _extractReviewFrames(videoPath, framesDir, samples, &err);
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

    if (!stageFileIntoDir(videoPath, reviewDir, "film.mp4"))
    {
        review.summary = tr("Cannot stage video for audience review.");
        m_running = false;
        co_return review;
    }
    // Step 1: BLIND reconstruction — reviewer does NOT see script, brief, or intended emotion!
    emit progressChanged(1, 3, tr("Step 2/3 — Cold-Audience Jury blind viewing pass..."));
    const QString blindFile = reviewDir.absoluteFilePath(QStringLiteral("blind_pass.json"));
    QFile::remove(blindFile);
    const QString blindPrompt = QStringLiteral(
        "You are a COLD AUDIENCE viewer scrolling social media. You have NOT seen any script or brief.\n"
        "Watch local film.mp4 from start through the final line, including sound if supported. "
        "Check each cut especially the two seconds either side, dialogue accuracy, clarity, clipping and sync. "
        "Inspect these full-duration samples too: %1\n"
        "If unable to play audio say audioChecked=false. Never infer audible speech from subtitles. "
        "Describe each change of intention, whether the listener has time to react, and what you expect next. "
        "Identify first likely swipe time, expectation, unresolved questions, surprise, emotional cause and payoff.\n"
        "Write STRICT JSON to '%2' (or output directly):\n"
        "{\"audioChecked\":false,\"heardDialogue\":[],\"firstExit\":\"...\",\"questions\":[],"
        "\"perceivedStory\": \"...\", \"perceivedDesire\": \"...\", \"perceivedTransformation\": \"...\", "
        "\"perceivedProduct\": \"...\", \"perceivedBrand\": \"...\", \"weakPoints\": [\"...\"]}")
        .arg(refs.join(QStringLiteral(", ")), QFileInfo(blindFile).fileName());

    const auto blindObj = co_await mediaReview(visualQa, reviewDir.absolutePath(), blindPrompt, blindFile,
        [](const QJsonObject &obj) { return !obj.value("perceivedStory").toString().trimmed().isEmpty(); },
        m_cancelled, Direction::enabled(m_state) ? 3 : 1);
    if (blindObj.isEmpty())
    {
        review.summary = tr("No usable blind review.");
        m_running = false;
        co_return review;
    }
    review.perceivedStory = blindObj.value(QStringLiteral("perceivedStory")).toString();
    review.perceivedDesire = blindObj.value(QStringLiteral("perceivedDesire")).toString();
    review.perceivedTransformation = blindObj.value(QStringLiteral("perceivedTransformation")).toString();
    review.perceivedProduct = blindObj.value(QStringLiteral("perceivedProduct")).toString();
    review.perceivedBrand = blindObj.value(QStringLiteral("perceivedBrand")).toString();

    // Step 2: Compare cold perception against intended brief & suggest targeted edits
    emit progressChanged(2, 3, tr("Step 3/3 — Comparing cold perception against brief..."));
    const QString cmpFile = reviewDir.absoluteFilePath(QStringLiteral("comparison.json"));
    QFile::remove(cmpFile);
    const auto chapter = partNumber ? Development::chapter(m_state, partNumber) : m_state.storyArc;
    QString cmpPrompt = QStringLiteral(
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
             chapter.value("hook").toString(m_state.hookText) + "\nCheck every cause, line, cut, unlock timing and payoff "
                 "against this actual timeline and intended chapter. Flag missing setup and likely drop-off timestamps. "
                 "A teaser can leave the central question open.\n"
                 + Development::compact({{"timeline", timeline}, {"chapter", chapter}}),
             QString::fromUtf8(QJsonDocument(blindObj).toJson(QJsonDocument::Compact)),
             QFileInfo(cmpFile).fileName());

    if (Direction::enabled(m_state))
        cmpPrompt += "\nOn rejection give precise fixes by shot ID in suggestedEdits. If pacing alone can fix "
                     "the cut, include timingEdits:[{\"shotId\":\"S02\",\"endSec\":3.5}] using local seconds "
                     "from the start of that take. Only change silent shots without an upgrade. Protect full reactions.";
    const auto cmpObj = co_await mediaReview(storyJury, reviewDir.absolutePath(), cmpPrompt, cmpFile,
                                             audienceVerdict, m_cancelled, Direction::enabled(m_state) ? 3 : 1);
    if (cmpObj.isEmpty())
    {
        m_running = false;
        review.summary = tr("Incomplete final jury. Review pending.");
        co_return review;
    }
    review.completed = true;
    review.alignmentScore = cmpObj.value("alignmentScore").toInt();
    review.productClarityScore = cmpObj.value("productClarityScore").toInt();
    review.brandRecallScore = cmpObj.value("brandRecallScore").toInt();
    review.emotionalImpactScore = cmpObj.value("emotionalImpactScore").toInt();
    review.passed = cmpObj.value("passed").toBool();
    review.summary = cmpObj.value("summary").toString();
    if (m_state.enableSpokenDialogue && !blindObj.value("audioChecked").toBool())
        review.suggestedEdits << tr("Reviewer could not verify sound. Listen to the dialogue before saving.");
    for (const QJsonValue &ev : cmpObj.value(QStringLiteral("suggestedEdits")).toArray())
    {
        const QString s = ev.toString().trimmed();
        if (!s.isEmpty()) review.suggestedEdits.append(s);
    }

    m_state.finalReview = review;
    auto detail = review.toJson();
    detail.insert("blind", blindObj);
    if (!review.passed) detail.insert("timingEdits", cmpObj.value("timingEdits").toArray());
    detail.insert("visualQa", visualQa->getName());
    detail.insert("storyJury", storyJury->getName());
    m_state.audienceReviews.insert(key, detail);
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

QCoro::Task<ColdAudienceReview> StoryProductionWorkflow::reviewAndRepairCut(
    QString projectDir, AbstractCli *visualQa, int partNumber, AbstractCli *storyJury)
{
    if (!storyJury) storyJury = visualQa;
    auto review = co_await runColdAudienceReview(projectDir, visualQa, partNumber, storyJury);
    if (!Direction::enabled(m_state) || !review.completed || review.passed || m_cancelled
        || !Development::deliveryIssues(m_state, partNumber).isEmpty()) co_return review;

    m_running = true;
    const auto key = Development::deliveryKey(partNumber);
    const auto scope = partNumber == 1 ? AssemblyScope::Part1Only : partNumber == 2 ? AssemblyScope::Part2Only
        : partNumber == 3 ? AssemblyScope::Part3Only : AssemblyScope::FullCombined;
    const auto folder = Development::productionDir(projectDir, m_state);
    const auto range = partNumber ? m_state.shotRangeForPart(partNumber) : qMakePair(0, int(m_state.shots.size()));
    QHash<QString, int> eligible;
    QJsonArray options;
    for (int i = range.first; i < range.second; ++i)
    {
        const auto &shot = m_state.shots.at(i);
        if (!shot.spokenDialogue.isEmpty() || !shot.trimmedVideoPath.isEmpty() || shot.triggerUpgradeOverlay
            || shot.humanApproved || !shot.humanFeedbackAction.isEmpty()) continue;
        eligible.insert(shot.shotId, i);
        options.append(QJsonObject{{"shotId", shot.shotId}, {"currentSec", shot.targetEditDurationSec},
            {"maxSec", shot.generationDurationSec}, {"acting", shot.direction}});
    }

    // Try the jury's edit, then give an editor one chance to solve any remaining problem.
    // Trial cuts have their own state and file. Only a fresh blind pass can replace the preview.
    auto draft = m_state;
    auto notes = draft.audienceReviews.value(key).toObject();
    auto edits = notes.value("timingEdits").toArray();
    for (int pass = 1; pass <= 2 && !m_cancelled; ++pass)
    {
        if (pass == 2)
        {
            emit progress(tr("Final editor checking the rejected cut for repairs using existing footage."));
            const auto request = "FINAL CUT REPAIR EDITOR. Review film.mp4 and the verdict. Supply an executable "
                "solution for pacing using only the listed silent shots. Keep full reactions and never pad. "
                "Use local seconds from each take's start. If timing cannot fix it, return empty timingEdits "
                "and specify exactly which shots need what change. Return JSON "
                "{\"timingEdits\":[{\"shotId\":\"S02\",\"endSec\":3.5}],\"suggestedEdits\":[\"...\"]}.\n"
                + Development::compact({{"review", notes}, {"eligible", options},
                    {"timeline", draft.assemblyRecords.value(key).toObject().value("timeline")}});
            const auto answer = co_await mediaReview(storyJury, folder.filePath("cold_audience_review/" + key),
                request, {}, [](const QJsonObject &o) { return o.value("timingEdits").isArray(); }, m_cancelled, 2);
            edits = answer.value("timingEdits").toArray();
            for (const auto &v : answer.value("suggestedEdits").toArray())
                if (!v.toString().trimmed().isEmpty()) review.suggestedEdits << v.toString();
        }
        bool changed = false;
        auto candidate = draft;
        QSet<QString> seen;
        for (const auto &v : edits)
        {
            const auto id = v.toObject().value("shotId").toString();
            if (m_cancelled || !eligible.contains(id) || seen.contains(id)) continue;
            seen.insert(id);
            auto &shot = candidate.shots[eligible.value(id)];
            const double seconds = v.toObject().value("endSec").toDouble();
            if (seconds < 1.5 || seconds > shot.generationDurationSec || qAbs(seconds - shot.targetEditDurationSec) < 0.05)
                continue;
            auto updated = shot;
            updated.targetEditDurationSec = seconds;
            const auto performance = shot.reviews.isEmpty() ? QJsonObject{} : shot.reviews.last().performance;
            if (!Direction::issues(updated).isEmpty() || !Direction::performanceIssue(updated, performance, seconds).isEmpty())
                continue;
            const double available = co_await VideoClipProcessing::durationSeconds(shot.effectiveClipPath());
            if (available < seconds) continue;
            shot = updated;
            changed = true;
        }
        if (!changed || m_cancelled || !Development::runtimeIssue(candidate).isEmpty()
            || !Development::deliveryIssues(candidate, partNumber).isEmpty()) continue;
        StoryProductionWorkflow trial;
        trial.setState(candidate);
        const auto path = folder.filePath(key + "_recut_" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".mp4");
        emit progress(tr("Reassembling the proposed edit for another blind viewing."));
        const auto output = co_await trial.assembleVideoScope(projectDir, path, scope);
        if (!m_cancelled && !output.isEmpty() && Development::deliveryIssues(trial.state(), partNumber).isEmpty())
        {
            const auto verdict = co_await trial.runColdAudienceReview(projectDir, visualQa, partNumber, storyJury);
            if (!m_cancelled && verdict.completed && verdict.passed)
            {
                m_state = trial.state();
                _saveManifest();
                m_running = false;
                emit progress(tr("Revised cut passed the blind review. The previous preview is still available."));
                co_return verdict;
            }
            if (verdict.completed)
            {
                draft = trial.state();
                notes = draft.audienceReviews.value(key).toObject();
            }
        }
        QFile::remove(path);
    }
    m_running = false;
    m_state.finalReview = review;
    auto saved = m_state.audienceReviews.value(key).toObject();
    saved.insert("suggestedEdits", QJsonArray::fromStringList(review.suggestedEdits));
    m_state.audienceReviews.insert(key, saved);
    _saveManifest();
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
    shot.flowRecovery = {};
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
                                                   bool rechainNextClip,
                                                   int replacementCount)
{
    if (replacementCount < 0 || replacementCount > 3) return false;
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
    shot.humanReplacementCount = cleanAction == "regenerate" ? replacementCount : 1;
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

namespace {

QJsonObject angleContext(const ShotContract &shot)
{
    return {{"id", shot.shotId}, {"scene", shot.sceneSummary}, {"direction", shot.direction},
            {"location", shot.locationId}, {"look", shot.outfitLookId}, {"frame", shot.startFramePrompt},
            {"motion", shot.videoPrompt}, {"cast", QJsonArray::fromStringList(shot.characterIds)},
            {"speaker", shot.speakerId}, {"speakerMode", shot.speakerMode}, {"line", shot.spokenDialogue},
            {"upgrade", shot.triggerUpgradeOverlay}, {"seconds", shot.targetEditDurationSec}};
}

// Reserve the moving-car exception for explicit human requests. Incidental cars
// in the location or in a preceding shot do not relax the ordinary staging rules.
QStringList vehicleSteps(const QString &note)
{
    static const QRegularExpression vehicle(R"(\b(?:car|vehicle|taxi|sedan|saloon|suv|limousine|voiture)\b)");
    static const QRegularExpression arrival(R"(\b(?:arriv(?:e|es|ing|al|er)|pull(?:s|ing)? (?:up|in)|driv(?:e|es|ing) (?:up|in)|roll(?:s|ing)? (?:up|in)|comes? to a stop)\b)");
    static const QRegularExpression exit(R"(\b(?:(?:get|step|climb|come)(?:s|ting|ing)? out|exits?|exiting|sort(?:ir)? de|descend(?:re)? de)\b)");
    static const QRegularExpression negated(R"(\b(?:no|never|avoid|without|do not|don't)\b[^,.;\n]*)");
    const auto request = note.toLower().replace(negated, " ");
    if (!vehicle.match(request).hasMatch()) return {};
    QStringList steps;
    if (arrival.match(request).hasMatch()) steps << "arrival";
    if (exit.match(request).hasMatch()) steps << "exit";
    return steps;
}

QString vehicleRule(const QString &step)
{
    if (step == "arrival")
        return "Fixed camera. One car on a clear private approach. Start short of its final position. "
               "Show it roll slowly to a visible stop. No visible people, traffic or door movement.";
    if (step == "exit")
        return "Fixed camera. Same car fully stopped, near door already open and stationary. "
               "One actor starts seated inside and visibly steps out, then settles. No other people in view.";
    return {};
}

// Only the director writes new words. Shot contracts, timestamps and captions
// are derived locally and checked against the approved sequence.
QString dialogueInstructions(const StoryProductionState &state)
{
    return QStringLiteral(R"WORDS(
Read the user's meaning in any language, including typos. Choose top-level dialogueIntent:
- preserve (default): visual repairs, entrances, acting, timing, split angles or silence alone do
  not authorize new words. Keep the existing line exactly once, with its speaker, on lineClip.
- expand: when the user asks for an extra story moment that benefits from speech, WRITE the brief
  new dialogue yourself. No verbatim wording is required from the user. For example, an entrance,
  discovery of someone alone, then an extra humiliation calls for a silent entrance, recognition,
  then a pointed new insult on clip 3 with time for the listener's reaction. Don't repeat a prior insult.
  Keep the original line once on lineClip. A new line can come before OR after it, including from the
  same speaker. If the source was silent keep lineClip=0 and put new dialogue on the requested angle.
- rewrite: ONLY if the user explicitly asks to change the original words. Give the same speaker the
  revised words on lineClip. Respect exact requested wording. Other lines still require an expansion request.
For expand or rewrite, include top-level requestQuote copied exactly from the user's request justifying it.
Add "dialogue":{"speakerId":"cast ID","text":"words only"} inside EACH shot with new or rewritten words.
Omit dialogue on unchanged or silent shots. Use at most one speaker per angle. For new lines show the
speaker, or set dialogue.speakerMode="off_camera" with a visible listener. Keep adjacent lines untouched.
Never put words in the visual prompts. Use the same language, voice and character knowledge as the scene.
Respect an explicit request for silence. Keep wardrobe reveals silent. Budget speech AND the emotional
response in editSec. Give a humiliation a visible listener, trigger, change and a hold after the insult.
Dialogue language: %1
)WORDS").arg(state.dialogueLanguage);
}

QString replacementPrompt(const StoryProductionState &state, int index, bool legacySignature = false,
                          const QJsonObject &previous = {})
{
    const auto &source = state.shots.at(index);
    QJsonObject cast;
    for (const auto &actor : state.bible.cast) cast.insert(actor.characterId, actor.name);
    QJsonObject context{{"cast", cast}, {"replace", angleContext(source)}, {"request", source.humanNote},
                        {"rebuildFirstFrame", source.humanRebuildStartFrame}};
    if (index > 0) context.insert("previous", previous.isEmpty() ? angleContext(state.shots.at(index - 1)) : previous);
    if (index + 1 < state.shots.size()) context.insert("next", angleContext(state.shots.at(index + 1)));
    const QString count = source.humanReplacementCount
        ? QString::number(source.humanReplacementCount)
        : QStringLiteral("1 to 3 (choose the fewest that tell the moment clearly, one for a simple defect)");
    // Pending paid takes from the original opening-line planner use its exact prompt in their digest.
    const auto speech = legacySignature ? QStringLiteral(R"OLD(Default to no additional dialogue. ONLY when the request explicitly asks another character to talk first,
supply top-level "openingLine":{"speakerId":"their cast ID","text":"short spoken question or line",
"requestQuote":"the exact part of the user's note requesting speech"}. Put that speaker on camera in
shot 1 and the original speaker in the later lineClip. Keep the requested line in the original language.
)OLD") : dialogueInstructions(state);
    if (!legacySignature)
    {
        for (const auto &actor : state.bible.cast)
            cast.insert(actor.characterId, actor.name + " " + actor.role);
        context.insert("cast", cast);
    }
    QString instructions = QStringLiteral(R"PLAN(Direct a clip replacement. Return exactly %1 shots for the selected moment only.
Use previous and next only for continuity. Keep the same event, location, look, screen direction and prop hands.
Keep the original emotional turn and its listener. Do not steal words or actions from adjacent clips.
Honor a request to show someone else first. Put that person in the opening angle and move the original
line to the reply angle. The app can reuse the original frame on that later angle if the opening cast matches.
Unless specifically requested, keep any car parked with doors still. No extras.
Keep the chronology of previous and next. Do not have a person arrive twice.
Give each clip one action, such as a reveal, a silent reaction, then a choice. Avoid repeating actions.
Carry the original direction.emotion and listener on the angle that plays the turn. Respect its holdSec.
If the original reaction is under or after a line, it cannot precede that line. Keep prop positions across cuts.
Use only named character IDs from this scene. The application adds the original line and subtitles once.
lineClip is the 1-based index for the complete original line, 0 if silent. Preserve speaker visibility and mode.
No dialogue in motion prompts. Only the first angle may carry the original silent upgrade.
%4Use timing "after" for silent angles. Use timing "under" ONLY during a spoken line and include numeric
cueSec in local seconds inside that line. Use "before" for a reaction preceding the reply.
%2
Return only JSON without markdown. Do not write files. Schema (repeat the object for each angle):
{"lineClip":1,"shots":[{"sceneSummary":"...","startFramePrompt":"...","videoPrompt":"...","editSec":4,
"direction":{"atStart":["actorId"],"enter":[],"emotions":{"actorId":"before -> after"},"cause":"...",
"action":"...","propStart":"...","propEnd":"...","emotion":"ordinary","listener":"actorId",
"trigger":"...","change":"...","holdSec":1,"timing":"after"}}]}
Allowed emotion values are ordinary, surprise, betrayal, decision, humiliation, romance, breakdown.
Use 3 to 10 seconds per edit, enough to hear the full line plus the reaction.
Context JSON follows.
%3)PLAN").arg(count, Direction::rules(), Development::compact(context), speech);
    if (!legacySignature)
        instructions.replace("Context JSON follows.",
            "Describe the visible outcome the viewer needs. Do not add mandatory empty holds, off-camera "
            "breaths or secondary gestures unless requested. For a requested entrance, leave entrants out "
            "of atStart, list them in enter and show them crossing "
            "the threshold during the cut. For a discovery, show the discoverer and the person noticed in the "
            "discovery angle itself. Show an empty place if solitude matters. Keep companions off camera.\n"
            "Context JSON follows.");
    const auto steps = vehicleSteps(source.humanNote);
    if (!steps.isEmpty())
    {
        instructions += "\nThe requested vehicle actions are mandatory. Never substitute someone already outside. "
            "Use one shot per action in this order, identified by direction.vehicleAction. "
            "For arrival use atStart=[], enter=[], emotions={}, ordinary, no line. For exit use only the "
            "exiting actor in atStart. Cut over the door opening. Keep any existing line on the last suitable angle. "
            "Allow time for the exit BEFORE the off-camera line and reaction (use 7-8s for this combined shot). "
            "No other vehicle motion or visible people. ";
        for (const auto &step : steps) instructions += "\n" + step + " — " + vehicleRule(step);
    }
    return instructions;
}

// A request for one new clip may add an action before an existing performance.
// Keep the routing prompt separate from the saved replacement signature.
QString correctionPrompt(const StoryProductionState &state, int index)
{
    const auto &s = state.shots.at(index);
    QJsonObject cast;
    for (const auto &actor : state.bible.cast)
        cast.insert(actor.characterId, actor.name + " " + actor.role);
    QJsonObject context{{"cast", cast}, {"selected", angleContext(s)}, {"request", s.humanNote},
                        {"rebuildStart", s.humanRebuildStartFrame},
                        {"canKeepTake", s.state == "APPROVED" && QFileInfo(s.effectiveClipPath()).isFile()}};
    if (index > 0) context.insert("previous", angleContext(state.shots.at(index - 1)));
    if (index + 1 < state.shots.size()) context.insert("next", angleContext(state.shots.at(index + 1)));
    return QStringLiteral(R"FIX(CORRECTION DIRECTOR. Plan one new clip. Return only JSON. Do not write files.
Read the request in its own language. Choose the correction by what must change, independently of rebuildStart.
1. A still-image defect (anatomy, clothing, identity, pose, or composition) only: return {"kind":"frame"}.
2. Changed motion, timing or acting with the same cast: kind "motion". An entrance or changed cast
requires kind "restage". For a spoken rewrite choose motion or restage, never frame or insert_before.
Keep the reaction. lineClip=1 if the source is spoken, else 0.
3. If the requested action should happen BEFORE the existing dialogue and that take can be kept,
use kind "insert_before". Plan ONLY the missing silent action. lineClip=0. The approved clip and
its following reply play unchanged afterwards. An off-camera speaker can be visible in this silent
angle. For a requested arrival, put the arriving ID in arrivalId and enter, NEVER in atStart.
If the request says the child should arrive before speaking, show the child approaching in distress
while the listener stays seated. Finish before anyone talks. Never add, mime or repeat a line.
Keep the established location, wardrobe, props and gaze. End ready to cut to the preserved take.
For all timed corrections, startFramePrompt describes only the initial still with space for later action.
videoPrompt describes the action. Keep dialogue out of both prompts. Preserve the existing emotional
turn in a replacement. For an insert use ordinary, timing after, 3-5 seconds, and a single visible action.
Return {"kind":"motion|restage|insert_before","arrivalId":"ID for an entrance, otherwise empty","lineClip":0,
"shots":[{"sceneSummary":"...","startFramePrompt":"...","videoPrompt":"...","editSec":4,
"direction":{"atStart":["id"],"enter":[],"emotions":{"id":"before -> after"},"cause":"...",
"action":"...","propStart":"...","propEnd":"...","emotion":"ordinary","listener":"id",
"trigger":"...","change":"...","holdSec":0.5,"timing":"after"}}]}.
Include a transition for every starting and entering actor. For timing under provide numeric cueSec.
)FIX") + Direction::rules() + dialogueInstructions(state) + "\n" + Development::compact(context);
}

// A failed exit with off-camera speech is two independent tasks. Keep the
// approved arrival and isolate the listener after the physical movement.
bool separateVehicleReaction(QJsonObject &plan, const ShotContract &source,
                              const ShotContract &arrival, const ShotContract &failed)
{
    auto angles = plan.value("shots").toArray();
    if (angles.size() != 2 || plan.value("lineClip") != 2 || source.speakerMode != "off_camera"
        || source.spokenDialogue.isEmpty() || source.triggerUpgradeOverlay
        || arrival.direction.value("vehicleAction") != "arrival" || arrival.state != "APPROVED"
        || !arrival.startFrameApproved || !QFileInfo(arrival.startFramePath).isFile()
        || !QFileInfo(arrival.effectiveClipPath()).isFile()
        || failed.direction.value("vehicleAction") != "exit" || failed.characterIds.size() != 1
        || failed.state != "ESCALATED" || failed.attemptsUsed < 1 || failed.reviews.isEmpty()
        || !failed.flowRecovery.contains("generatedTakes")) return false;

    const auto actor = failed.characterIds.first();
    auto exit = angles.at(1).toObject();
    auto reaction = exit.value("direction").toObject();
    if (reaction.value("atStart").toArray() != QJsonArray{actor} || actor == source.speakerId) return false;
    const auto change = reaction.value("change").toString().trimmed();
    if (change.isEmpty()) return false;
    QJsonObject movement{
        {"vehicleAction", "exit"}, {"atStart", QJsonArray{actor}}, {"enter", QJsonArray{}},
        {"cause", "The car has stopped."}, {"action", "Step out and settle beside the car."},
        {"emotion", "ordinary"}, {"timing", "after"},
        {"emotions", QJsonObject{{actor, "Concerned -> still concerned, looking down."}}}
    };
    exit.insert("direction", movement);
    exit.insert("editSec", 4.);
    exit.insert("sceneSummary", actor + " steps out silently and stands looking down.");
    exit.insert("startFramePrompt", exit.value("startFramePrompt").toString()
        + " Align the camera with the clear opening. Keep the door panel at the edge, with headroom to stand.");
    exit.insert("videoPrompt", "One silent action. Rise through the clear opening and plant both feet on "
        "the paving. Stay beside the seat, on the same side of the rigid open door throughout. "
        "Settle upright looking down, concerned, lips closed. Hold. Static camera. Ambient sound only.");
    angles.replace(1, exit);

    reaction.remove("vehicleAction");
    reaction.remove("propStart");
    reaction.remove("propEnd");
    reaction.insert("action", change);
    reaction.insert("timing", "after");
    reaction.insert("holdSec", qMax(.5, reaction.value("holdSec").toDouble()));
    angles.append(QJsonObject{
        {"direction", reaction}, {"editSec", qMax(5., source.targetEditDurationSec)},
        {"sceneSummary", actor + " listens to the complete off-camera line. " + change},
        {"startFramePrompt", "Isolated head-and-shoulders portrait of " + actor
            + " alone, standing beside the stopped car, matching the previous angle's wardrobe, location "
              "and light. Concerned gaze lowered, lips together. Keep the car door and hands below crop."},
        {"videoPrompt", "Locked close-up. The listener remains alone, lips closed, eyes lowered through "
            "the last sound of the off-camera line. Only after a brief beat: " + change
            + " Sustain the final expression and eyeline through the cut."}
    });
    plan.insert("shots", angles);
    plan.insert("lineClip", 3);
    plan.insert("separatedExit", true);
    return true;
}

// Keep the beat ID, story promises and original prose. The edited screenplay
// records the entire ordered exchange, including other angles of this beat.
QString recordDialogueEdit(StoryProductionState &trial, int part, const ShotContract &source,
                           const QString &rewrite)
{
    if (trial.storyArc.isEmpty()) return {};
    auto chapters = trial.storyArc.value("chapters").toArray();
    auto chapter = Development::chapter(trial, part);
    auto beats = chapter.value("beats").toArray();
    const auto id = source.direction.value("beat").toString();
    if (id.isEmpty() || chapter.value("firstWearBeat") == id)
        return "Choose a dialogue beat outside the silent first wear.";
    for (int i = 0; i < beats.size(); ++i)
    {
        auto beat = beats.at(i).toObject();
        if (beat.value("id") != id) continue;
        QJsonArray exchange;
        for (const auto &shot : trial.shots)
        {
            if (shot.partNumber != part || shot.direction.value("beat") != id || shot.spokenDialogue.isEmpty()) continue;
            exchange.append(QJsonObject{{"speakerId", shot.speakerId}, {"text", shot.spokenDialogue}});
        }
        if (!rewrite.isEmpty() && beat.value("speakerId") == source.speakerId
            && beat.value("line").toString().simplified() == source.spokenDialogue.simplified())
        {
            beat.insert("line", rewrite);
            auto protectedLines = trial.storyArc.value("keepLines").toArray();
            for (int k = 0; k < protectedLines.size(); ++k)
                if (protectedLines.at(k).toString().simplified() == source.spokenDialogue.simplified())
                    protectedLines.replace(k, rewrite);
            if (!protectedLines.isEmpty()) trial.storyArc.insert("keepLines", protectedLines);
        }
        beat.insert("editedDialogue", exchange);
        beats.replace(i, beat);
        chapter.insert("beats", beats);
        chapters.replace(part - 1, chapter);
        trial.storyArc.insert("chapters", chapters);
        return {};
    }
    return "Missing screenplay beat for the dialogue change.";
}

// Build new contracts from creative fields only. Paths, approvals, cast references,
// credits and the screenplay are never supplied by the director's reply.
QString planReplacement(StoryProductionState &trial, int index, const QJsonObject &plan, const QDir &root)
{
    const auto source = trial.shots.at(index);
    const auto angles = plan.value("shots").toArray();
    const int count = int(angles.size());
    if (count < 1 || count > 3 || (source.humanReplacementCount && count != source.humanReplacementCount))
        return "Return the requested number of shots.";
    const auto vehicle = vehicleSteps(source.humanNote);
    if (vehicle.size() > count) return "Show the car stopping, then the person stepping out in a second shot.";
    const bool directedFix = source.humanReplacementCount == 1;
    const auto kind = plan.value("kind").toString();
    const bool insert = directedFix && kind == "insert_before";
    if (directedFix && !insert && kind != "motion" && kind != "restage")
        return "Choose frame, motion, restage or insert_before.";
    if (insert && (source.state != "APPROVED" || !QFileInfo(source.effectiveClipPath()).isFile()
                   || source.triggerUpgradeOverlay || source.spokenDialogue.isEmpty()))
        return "This take cannot be kept as a dialogue shot. Restage it in one clip.";
    const bool spoken = !insert && !source.spokenDialogue.isEmpty();
    const int line = plan.value("lineClip").toInt(-1);
    if (spoken ? (line < 1 || line > count) : line != 0)
        return "Set lineClip to the original line's index, or zero for silence.";

    const auto opening = plan.value("openingLine").toObject();
    const auto openingSpeaker = opening.value("speakerId").toString().trimmed();
    const auto openingText = opening.value("text").toString().trimmed();
    if (!opening.isEmpty())
    {
        const auto quote = opening.value("requestQuote").toString().trimmed();
        if (quote.isEmpty() || !source.humanNote.contains(quote, Qt::CaseInsensitive)
            || line < 2 || source.triggerUpgradeOverlay || source.direction.contains("feedbackOpening")
            || openingSpeaker.isEmpty() || openingSpeaker == source.speakerId
            || openingText.isEmpty() || openingText.simplified() == source.spokenDialogue.simplified())
            return "Only add a requested new speaker before the original reply. Quote the request exactly.";
    }
    const auto intent = plan.value("dialogueIntent").toString("preserve");
    const bool editWords = intent == "expand" || intent == "rewrite";
    if (editWords)
    {
        const auto quote = plan.value("requestQuote").toString().trimmed();
        if (insert || source.triggerUpgradeOverlay || !opening.isEmpty() || quote.isEmpty()
            || !source.humanNote.contains(quote, Qt::CaseInsensitive))
            return "Quote the user's exact expansion or rewrite request. Leave preserved takes and first wears silent.";
        if (intent == "rewrite" && !spoken) return "Use expand to give a silent shot a new line.";
    }
    QString rewrite;
    QStringList added;
    const int parts = trial.effectiveDeliveryParts();
    const int part = trial.shotPartNumber(index);
    const auto originalIssues = trial.storyArc.isEmpty() ? QStringList{} : Development::validatePart(trial, part);
    const auto origin = source.splitOrigin.isEmpty() ? source.shotId : source.splitOrigin;
    const auto turn = insert ? QStringLiteral("ordinary") : source.direction.value("emotion").toString("ordinary");
    bool preserved = turn == "ordinary";
    QSet<QString> ids;
    for (const auto &s : trial.shots) ids.insert(s.shotId);
    // Materialize implicit delivery boundaries before inserting extra angles.
    if ((insert || count > 1) && parts > 1)
    {
        for (int p = 1; p <= parts; ++p)
        {
            const auto range = trial.shotRangeForPart(p);
            for (int i = range.first; i < range.second; ++i)
                if (trial.shots.at(i).partNumber == 0) trial.shots[i].partNumber = p;
        }
    }
    if (trial.teaserStopAfterShotIndex >= index) trial.teaserStopAfterShotIndex += insert ? 1 : count - 1;
    if (insert)
    {
        auto &kept = trial.shots[index];
        kept.splitOrigin = origin;
        kept.humanFeedbackAction.clear();
        kept.humanNote.clear();
        kept.humanRebuildStartFrame = kept.humanRechainNextClip = false;
    }
    else trial.shots.removeAt(index);
    for (int n = 0; n < count; ++n)
    {
        const auto angle = angles.at(n).toObject();
        ShotContract s;
        const QString base = source.shotId + QChar('A' + n);
        s.shotId = base;
        for (int retry = 2; ids.contains(s.shotId) || root.exists("story_shots/" + s.shotId)
             || root.exists("story_assets/" + s.shotId + "_start.png"); ++retry)
            s.shotId = base + QString::number(retry);
        s.splitOrigin = insert || count > 1 ? origin : source.splitOrigin;
        s.partNumber = parts > 1 ? part : source.partNumber;
        s.narrativeFunction = source.narrativeFunction;
        s.locationId = source.locationId;
        s.outfitLookId = source.outfitLookId;
        s.featuredProductId = source.featuredProductId;
        s.featuredProductName = source.featuredProductName;
        s.triggerUpgradeOverlay = n == 0 && source.triggerUpgradeOverlay;
        s.audioMood = source.audioMood;
        s.aspectRatio = source.aspectRatio;
        s.maxAttempts = source.maxAttempts;
        const bool originalAngle = !insert && n == (spoken ? line - 1 : 0);
        if (originalAngle) s.mustPreserve = source.mustPreserve;
        s.sceneSummary = angle.value("sceneSummary").toString().trimmed();
        s.startFramePrompt = angle.value("startFramePrompt").toString().trimmed();
        s.videoPrompt = angle.value("videoPrompt").toString().trimmed();
        s.targetEditDurationSec = angle.value("editSec").toDouble();
        if (s.sceneSummary.isEmpty() || s.startFramePrompt.isEmpty() || s.videoPrompt.isEmpty()
            || s.targetEditDurationSec <= 0 || !angle.value("spokenDialogue").toString().isEmpty())
            return "Each shot needs a sceneSummary, frame and motion prompts and editSec. Leave out spokenDialogue.";
        s.direction = angle.value("direction").toObject();
        s.direction.insert("beat", source.direction.value("beat"));
        s.direction.remove("feedbackOpening");
        s.direction.remove("editedSpeech");
        if (originalAngle && source.direction.value("editedSpeech").toBool())
            s.direction.insert("editedSpeech", true);
        s.direction.remove("referenceFallback");
        if (originalAngle && source.direction.contains("feedbackOpening"))
            s.direction.insert("feedbackOpening", source.direction.value("feedbackOpening"));
        s.direction.insert("playsLine", n == line - 1);
        if (originalAngle && source.direction.contains("propStart"))
            s.direction.insert("propStart", source.direction.value("propStart"));
        if (!insert && n == count - 1 && source.direction.contains("propEnd"))
            s.direction.insert("propEnd", source.direction.value("propEnd"));
        const auto initial = s.direction.value("atStart").toArray();
        const auto arrivals = s.direction.value("enter").toArray();
        if (!s.direction.value("atStart").isArray() || !s.direction.value("enter").isArray()
            || s.direction.value("cause").toString().trimmed().isEmpty())
            return "Give each angle atStart, enter and cause.";
        const auto step = vehicle.value(n);
        if (s.direction.value("vehicleAction").toString() != step)
            return "Use direction.vehicleAction only for the requested steps, in order: " + vehicle.join(", ");
        if (!step.isEmpty())
        {
            if (source.triggerUpgradeOverlay || !arrivals.isEmpty() || (step == "arrival"
                ? (!initial.isEmpty() || n == line - 1 || !opening.isEmpty()) : initial.size() != 1))
                return vehicleRule(step);
            s.splitOrigin = origin;
            s.startFramePrompt += step == "arrival"
                ? " One car still short of its stopping point. Clear approach with no visible people."
                : " The actor is still seated inside the stopped car with the near door already open.";
            if (step == "exit" && n == line - 1)
            {
                s.targetEditDurationSec = qMax(7., s.targetEditDurationSec);
                s.direction.insert("timing", "after");
            }
        }
        if (directedFix)
        {
            const auto arrival = plan.value("arrivalId").toString().trimmed();
            if (!arrival.isEmpty() && (!arrivals.contains(arrival) || initial.contains(arrival)))
                return "Put the arriving person in enter and leave them out of atStart.";
            if (insert && (initial.isEmpty() || s.targetEditDurationSec < 3 || s.targetEditDurationSec > 5))
                return "Give the silent lead-in a starting cast and 3 to 5 seconds.";
            if (kind == "motion" && (initial != source.direction.value("atStart").toArray()
                || arrivals != source.direction.value("enter").toArray()))
                return "For a new entrance use restage or insert_before. Motion keeps the existing cast.";
        }
        for (const auto &actors : {initial, arrivals})
        {
            for (const auto &actor : actors)
            {
                const auto id = actor.toString();
                if (id.isEmpty() || s.characterIds.contains(id)
                    || (!source.characterIds.contains(id) && trial.bible.findCharacterById(id).characterId.isEmpty()))
                    return "Use known actor IDs once per shot.";
                s.characterIds << id;
            }
        }
        const bool matchingCast = source.direction.contains("atStart")
            ? initial == source.direction.value("atStart").toArray()
            : initial == QJsonArray::fromStringList(source.characterIds);
        if (step.isEmpty() && !plan.value("separatedExit").toBool() && originalAngle && matchingCast && !source.humanRebuildStartFrame && !(directedFix && kind == "restage")
            && source.startFrameApproved && QFileInfo(source.startFramePath).isFile())
        {
            s.startFramePrompt = source.startFramePrompt;
            s.startFramePath = source.startFramePath;
            s.startFrameApproved = true;
        }
        if (originalAngle)
        {
            s.speakerId = source.speakerId;
            s.speakerMode = source.speakerMode;
            if (directedFix && kind == "restage" && s.speakerMode == "off_camera" && s.characterIds.contains(s.speakerId))
                s.speakerMode = "on_camera";
            if (s.speakerMode == "off_camera" && source.direction.contains("referenceFallback"))
                s.direction.insert("referenceFallback", source.direction.value("referenceFallback"));
            if (directedFix && s.speakerMode == "off_camera" && source.flowRecovery.value("audio") == "separate")
                s.flowRecovery.insert("audio", "separate");
            s.spokenDialogue = source.spokenDialogue;
            s.subtitleText = source.subtitleText;
            s.voiceOverLine = source.voiceOverLine;
            s.voiceDirection = source.voiceDirection;
            if (spoken && s.speakerMode == "on_camera" && !s.speakerId.isEmpty() && !s.characterIds.contains(s.speakerId))
                return "Show the original speaker in the talking angle.";
        }
        else if (!n && !opening.isEmpty())
        {
            if (!initial.contains(openingSpeaker))
                return "Show the requested opening speaker at frame zero.";
            s.speakerId = openingSpeaker;
            s.spokenDialogue = s.subtitleText = openingText;
            s.direction.insert("feedbackOpening", QJsonObject{{"text", openingText}, {"speakerId", openingSpeaker}});
        }

        const auto dialogue = angle.value("dialogue").toObject();
        if (angle.contains("dialogue") && !angle.value("dialogue").isNull() && !angle.value("dialogue").isObject())
            return "Use a dialogue object with speakerId and text, or omit it.";
        if (!dialogue.isEmpty())
        {
            const auto speaker = dialogue.value("speakerId").toString().trimmed();
            const auto text = dialogue.value("text").toString().trimmed();
            if (!editWords || text.isEmpty() || speaker.isEmpty() || !step.isEmpty()
                || (trial.bible.findCharacterById(speaker).characterId.isEmpty() && !source.characterIds.contains(speaker)))
                return "Only requested story changes may add speech. Use a known speaker on a non-vehicle angle.";
            if (text.simplified() == source.spokenDialogue.simplified() || added.contains(text.simplified())
                || text.simplified() == rewrite.simplified())
                return "Never repeat the original or another added line. Omit dialogue on unchanged shots.";
            if (n == line - 1)
            {
                if (intent != "rewrite" || speaker != source.speakerId)
                    return "An expansion must keep lineClip verbatim. Only an explicit rewrite can change its words.";
                rewrite = text;
                if (s.direction.contains("feedbackOpening"))
                    s.direction.insert("feedbackOpening", QJsonObject{{"speakerId", speaker}, {"text", text}});
                if (s.voiceOverLine == source.spokenDialogue) s.voiceOverLine = text;
            }
            else
            {
                const auto mode = dialogue.value("speakerMode").toString("on_camera");
                if (mode == "on_camera" ? !s.characterIds.contains(speaker)
                    : mode != "off_camera" || s.characterIds.isEmpty() || s.characterIds.contains(speaker))
                    return "Show the speaker on camera or a listener alone for an off-camera voice.";
                s.speakerId = speaker;
                s.speakerMode = mode;
                added << text.simplified();
            }
            s.spokenDialogue = s.subtitleText = text;
            s.direction.insert("editedSpeech", true);
            s.direction.insert("playsLine", true);
            s.voiceDirection = dialogue.value("voiceDirection").toString().trimmed();
        }

        // Copying a direction across a split does not copy its audio. Keep a
        // valid local cue, recover the original cue only on its own line, and
        // otherwise budget the entire reaction outside the spoken interval.
        if (s.direction.value("timing") == "under")
        {
            const double speech = Direction::speechSeconds(s.spokenDialogue);
            double cue = s.direction.value("cueSec").toDouble(-1);
            if ((cue < 0 || cue > speech) && originalAngle && source.direction.value("timing") == "under")
                cue = source.direction.value("cueSec").toDouble(-1);
            if (speech > 0 && cue >= 0 && cue <= speech)
                s.direction.insert("cueSec", cue);
            else
                s.direction.insert("timing", originalAngle && source.direction.value("timing") == "before"
                                   ? "before" : "after");
        }
        if (s.direction.value("timing") != "under") s.direction.remove("cueSec");
        if (turn != "ordinary" && s.direction.value("emotion") == turn
            && s.direction.value("listener") == source.direction.value("listener"))
        {
            if (n < line - 1 && source.direction.value("timing") != "before")
                return "Show the emotional change only after its spoken cue.";
            s.direction.insert("holdSec", qMax(s.direction.value("holdSec").toDouble(),
                                               source.direction.value("holdSec").toDouble()));
            preserved = true;
        }
        Direction::budget(s, trial.flowModel);
        const auto problems = Direction::issues(s);
        if (!problems.isEmpty()) return QString("Angle %1: ").arg(n + 1) + problems.join(" / ");
        trial.shots.insert(index + n, s);
    }
    if (!preserved) return "Keep the original " + turn + " reaction and listener.";
    if (editWords)
    {
        if (intent == "rewrite" ? rewrite.isEmpty() : added.isEmpty())
            return "Supply the requested dialogue on the relevant shot.";
        const auto error = recordDialogueEdit(trial, part, source, rewrite);
        if (!error.isEmpty()) return error;
    }
    if (!trial.storyArc.isEmpty())
    {
        auto issues = Development::validatePart(trial, part);
        for (const auto &existing : originalIssues) issues.removeOne(existing);
        if (!issues.isEmpty()) return issues.join(" / ");
    }
    return Development::runtimeIssue(trial);
}

// Older split reviews combined the whole request with the final angle's verdict.
// Reconsider only an independently scored take with matching saved timing and media.
// This is provisional inside the trial. The actual edited sequence must pass again.
bool recoverSplitTake(ShotContract &shot, const ShotContract &planned, const QDir &root, bool last)
{
    if (shot.spokenDialogue.isEmpty() || shot.spokenDialogue != planned.spokenDialogue
        || shot.speakerId != planned.speakerId || shot.speakerMode != planned.speakerMode
        || !shot.direction.value("vehicleAction").toString().isEmpty()
        || shot.flowRecovery.value("audio") == "separate") return false;

    const QDir folder(root.filePath("story_shots/" + shot.shotId));
    ShotContract best;
    int score = -1;
    for (const auto &old : std::as_const(shot.reviews))
    {
        if (old.attempt < 1 || old.status != "REJECTED" || old.subtitleSource.isEmpty()
            || QFileInfo(old.subtitleSource).fileName() != old.subtitleSource) continue;
        QFile file(folder.filePath(QString("review_attempt_%1.json").arg(old.attempt)));
        if (!file.open(QIODevice::ReadOnly)) continue;
        const auto raw = QJsonDocument::fromJson(file.readAll()).object();
        if (!motionVerdict(raw) || !verifiedCorrection(raw) || raw.value("status") != "APPROVED"
            || raw.value("repairAction") != "APPROVE" || (!last && !raw.value("correctionVerified").toBool()))
            continue;
        const double event = raw.value("eventSec").toDouble(-1);
        if (event < 0 || event >= shot.targetEditDurationSec
            || (event == 0 && !shot.direction.value("enter").toArray().isEmpty())) continue;
        auto review = ShotReview::fromJson(raw);
        review.attempt = old.attempt;
        review.subtitleSource = old.subtitleSource;
        if (review.performance != old.performance || review.subtitleCues != old.subtitleCues
            || !review.performance.value("audioChecked").toBool() || !review.performance.value("complete").toBool()
            || review.hasCriticalDefect() || review.averageScore() < 68 || review.narrativeExecution < 70
            || !Direction::performanceIssue(shot, review.performance, shot.generationDurationSec).isEmpty()) continue;
        const auto path = folder.absoluteFilePath(QString("attempt_%1/").arg(old.attempt) + old.subtitleSource);
        if (!QFileInfo(path).isFile() || QFileInfo(path).size() <= 0) continue;
        auto candidate = shot;
        candidate.videoPath = path;
        candidate.trimmedVideoPath.clear();
        candidate.reviews.append(review);
        candidate.state = "APPROVED";
        candidate.lastError.clear();
        const auto cues = Development::timedSubtitles(candidate, shot.spokenDialogue, shot.targetEditDurationSec, 0.);
        if (cues.isEmpty() || cues.last().endSec > shot.targetEditDurationSec) continue;
        // A later repair may have replaced the opening still after this take.
        if (old.attempt < shot.attemptsUsed)
        {
            const auto initial = root.absoluteFilePath("story_assets/" + shot.shotId + "_start.png");
            candidate.startFramePath = QFileInfo(initial).isFile() ? initial : planned.startFramePath;
            candidate.startFramePrompt = planned.startFramePrompt;
            candidate.startFrameApproved = QFileInfo(candidate.startFramePath).isFile();
        }
        const int quality = review.averageScore() + (review.defects.isEmpty() ? 5 : 0);
        if (quality > score)
        {
            best = candidate;
            score = quality;
        }
    }
    if (score < 0) return false;
    shot = best;
    return true;
}

QCoro::Task<QJsonObject> reviewReplacementCut(AbstractCli *reviewer, const QDir &root,
    const StoryProductionState &trial, int index, int count, const ShotContract &source, const bool &cancelled)
{
    if (!reviewer) co_return QJsonObject{};
    QTemporaryDir tmp(root.filePath("story_shots/cut-XXXXXX"));
    if (!tmp.isValid()) co_return QJsonObject{};
    const QDir folder(tmp.path());
    QJsonObject context{{"request", source.humanNote}};
    if (index > 0)
    {
        const auto &previous = trial.shots.at(index - 1);
        auto before = angleContext(previous);
        if (!previous.effectiveClipPath().isEmpty())
        {
            if (!stageFileIntoDir(previous.effectiveClipPath(), folder, "previous.mp4")) co_return QJsonObject{};
            before.insert("file", "previous.mp4");
        }
        context.insert("previous", before);
    }
    if (index + count < trial.shots.size()) context.insert("next", angleContext(trial.shots.at(index + count)));
    QJsonArray rows;
    for (int n = 0; n < count; ++n)
    {
        const auto &shot = trial.shots.at(index + n);
        const auto name = QString("angle_%1.mp4").arg(n + 1);
        if (!stageFileIntoDir(shot.effectiveClipPath(), folder, name)) co_return QJsonObject{};
        auto row = angleContext(shot);
        row.insert("file", name);
        rows.append(row);
    }
    context.insert("angles", rows);
    const auto prompt = QStringLiteral(R"CUT(REPLACEMENT CUT REVIEW. Inspect each supplied video and its audio in order, only through its
edited seconds. Check continuity with the previous edit. Verify each part of the human request in its assigned
angle, the actual words and reactions, and their order. A speaker may smile up to 0.45s before their own
romantic words during speech. Never allow a listener to anticipate a reveal. Plans are not evidence. A requested entry must show
the crossing, not just people already inside. If a character must notice someone alone, show that person alone
in the recognition angle, not first in a later clip. A visible crossing establishes entry even if a shoulder
remains in view. Ignore incidental breaths, precise gestures and staging details unless the viewer needs them
or the user requested them. Check for distracting geometry changes between cuts. Report only blocking
omissions or continuity errors, against the ID of the angle that needs to change. Never blame a correct later
angle for an earlier omission. Previous and next are context only. Return JSON with an observation for each
clip in evidence: {"ok":true,"evidence":"...","fixes":[]} or {"ok":false,"evidence":"...",
"fixes":[{"shotId":"exact angle id","problem":"specific missed action and how to show it"}]}.
Context JSON follows.
)CUT") + Development::compact(context);
    auto verdict = co_await mediaReview(reviewer, tmp.path(), prompt, {}, [](const QJsonObject &o) {
        return o.value("ok").isBool() && !o.value("evidence").toString().trimmed().isEmpty()
            && o.value("fixes").isArray() && o.value("fixes").toArray().isEmpty() == o.value("ok").toBool();
    }, cancelled, 2);
    if (verdict.isEmpty() || verdict.value("ok").toBool()) co_return verdict;

    // Arbitrate the specific findings once, on exactly the same files. No
    // unaccounted objection (including malformed output) may silently pass.
    const auto fixes = verdict.value("fixes").toArray();
    QStringList report;
    QSet<QString> ids;
    for (const auto &row : rows) ids.insert(row.toObject().value("id").toString());
    bool valid = true;
    for (const auto &v : fixes)
    {
        const auto id = v.toObject().value("shotId").toString();
        const auto problem = v.toObject().value("problem").toString().trimmed();
        if (!ids.contains(id) || problem.isEmpty()) valid = false;
        report << id + " — " + problem;
    }
    verdict.insert("report", report.join("\n"));
    if (!valid) co_return verdict;
    context.insert("fixes", fixes);
    const auto arbitration = QStringLiteral(R"EDIT(EDITORIAL ARBITRATION. Inspect the provided media at the planned
cuts and decide each disputed finding from the viewer's perspective. Use the user's exact request and the
approved spoken lines as requirements. The scene, motion and direction describe proposed staging.
Blocking: a missing requested action, wrong order, early reveal, inaudible or altered words, missing emotional
payoff, wrong actor or outfit, broken anatomy or a distracting visible discontinuity. A table jumping from
waist to knee height matters. Judge actual spatial consistency across angles. A harmless camera change is fine.
Optional unless explicitly requested or necessary to understand the scene: incidental breaths, small gestures,
exact stride timing, empty doorway holds after a clear crossing. Never require off-camera business just because
it was in a plan. Do not waive a real defect to save credits. Inspect each objection exactly once.
Return JSON {"decisions":[{"index":0,"blocking":true,"reason":"specific observed evidence"}]} with one
decision per zero-based index of fixes. Include no other text.
Context JSON follows.
)EDIT") + Development::compact(context);
    const auto ruling = co_await mediaReview(reviewer, tmp.path(), arbitration, {}, [](const QJsonObject &o) {
        return !o.value("decisions").toArray().isEmpty();
    }, cancelled, 2);
    const auto decisions = ruling.value("decisions").toArray();
    QSet<int> seen;
    QJsonArray blocking;
    if (decisions.size() != fixes.size()) co_return verdict;
    for (const auto &v : decisions)
    {
        const auto decision = v.toObject();
        const int i = decision.value("index").toInt(-1);
        const auto reason = decision.value("reason").toString().trimmed();
        if (i < 0 || i >= fixes.size() || seen.contains(i) || reason.isEmpty()
            || !decision.value("blocking").isBool()) co_return verdict;
        seen.insert(i);
        const bool required = decision.value("blocking").toBool();
        report[i] += (required ? " (repair) " : " (optional) ") + reason;
        if (required) blocking.append(fixes.at(i));
    }
    verdict.insert("report", report.join("\n"));
    verdict.insert("fixes", blocking);
    verdict.insert("ok", blocking.isEmpty());
    verdict.insert("arbitrated", true);
    co_return verdict;
}

QCoro::Task<QString> repairReplacementCut(AbstractCli *director, const QDir &root,
    const StoryProductionState &live, StoryProductionState &trial, int index, QJsonObject &plan,
    const QJsonArray &fixes, const bool &cancelled)
{
    const auto angles = plan.value("shots").toArray();
    QHash<QString, int> positions;
    QJsonArray rows;
    for (int n = 0; n < angles.size(); ++n)
    {
        const auto &shot = trial.shots.at(index + n);
        rows.append(angleContext(shot));
        positions.insert(shot.shotId, n);
    }
    QSet<QString> targets;
    QStringList problems;
    for (const auto &fix : fixes)
    {
        const auto id = fix.toObject().value("shotId").toString();
        const auto problem = fix.toObject().value("problem").toString().trimmed();
        if (!positions.contains(id) || problem.isEmpty()) co_return QStringLiteral("Invalid angle in replacement review.");
        targets.insert(id);
        problems << id + " " + problem;
    }
    if (!director) co_return problems.join(" / ");
    const QJsonObject context{{"request", live.shots.at(index).humanNote}, {"angles", rows}, {"fixes", fixes}};
    const auto prompt = QStringLiteral(R"FIX(REPAIR FLAGGED ANGLES. Restage only the IDs in fixes. Return JSON
{"shots":[{"shotId":"exact id","sceneSummary":"...","startFramePrompt":"...","videoPrompt":"...",
"direction":{...}}]}. Supply full direction, preserving the original emotional turn, timing and speaker.
Keep dialogue and durations unchanged. No dialogue in visual prompts. Use at most two people. For entrances
use an empty starting path and direction.enter for the people who cross the threshold. For recognition show
the observer and the person noticed in the same angle. Keep companions outside the frame. Match both cuts.
Describe the exact position and height of shared furniture, objects and hands relative to the actors in the
new starting frame. Preserve the required action without adding incidental audio or an extra hold.
)FIX") + Direction::rules() + "\nContext JSON follows.\n" + Development::compact(context);
    QString error;
    for (int pass = 0; pass < 3 && !cancelled; ++pass)
    {
        const auto reply = co_await director->runPrompt(prompt + (pass ? "\nCorrect this plan error: " + error : QString{}),
                                                       root.absolutePath());
        if (cancelled || reply.exitCode != 0) break;
        auto revised = angles;
        auto pending = targets;
        error = "Change the staging for every flagged angle exactly once.";
        const auto changes = parseFirstJson(reply.output).value("shots").toArray();
        if (changes.size() != targets.size()) continue;
        for (const auto &value : changes)
        {
            const auto change = value.toObject();
            const auto id = change.value("shotId").toString();
            if (!pending.contains(id)) break;
            const int n = positions.value(id);
            auto row = angles.at(n).toObject();
            if (change.value("startFramePrompt") == row.value("startFramePrompt")
                && change.value("videoPrompt") == row.value("videoPrompt")) break;
            for (const auto key : {"sceneSummary", "startFramePrompt", "videoPrompt", "direction"})
                row.insert(key, change.value(key));
            revised[n] = row;
            pending.remove(id);
        }
        if (!pending.isEmpty()) continue;
        auto updatedPlan = plan;
        updatedPlan.insert("shots", revised);
        auto updated = live;
        updated.shots[index].humanReplacementCount = int(angles.size());
        updated.shots[index].humanRebuildStartFrame = true;
        error = planReplacement(updated, index, updatedPlan, root);
        if (!error.isEmpty()) continue;
        for (int n = 0; n < angles.size(); ++n)
        {
            const auto &prior = trial.shots.at(index + n);
            if (!targets.contains(prior.shotId)) updated.shots[index + n] = prior;
        }
        error = Development::runtimeIssue(updated);
        if (!error.isEmpty()) continue;
        trial = updated;
        plan = updatedPlan;
        co_return QString{};
    }
    co_return problems.join(" / ") + " " + error;
}

} // namespace

QCoro::Task<QString> StoryProductionWorkflow::_replaceClip(int index, QString projectDir,
    TableGenerationSettings *settings, AbstractCli *director, AbstractCli *reviewer, AbstractCli *imageCli,
    QJsonObject previousAtBatchStart)
{
    QScopedValueRollback<bool> running(m_running, true);
    const auto source = m_state.shots.at(index);
    const auto root = Development::productionDir(projectDir, m_state);
    if (!root.mkpath(".")) co_return tr("Cannot open the production folder.");
    StoryProductionWorkflow trial;
    QString error;
    const bool single = source.humanReplacementCount == 1;
    const auto vehicle = vehicleSteps(source.humanNote);
    if (single && vehicle.size() > 1) co_return tr("Choose two clips to show the car stopping and the driver getting out.");
    const bool routeNote = single && !source.humanNote.trimmed().isEmpty() && !source.direction.isEmpty()
        && !source.triggerUpgradeOverlay && source.generationMode == "frames_to_video";
    // Persist only the pending angles. Reload them into the CURRENT timeline so
    // fixes to unrelated shots made since a stop cannot be rolled back.
    const auto digest = [](const QByteArray &bytes) {
        return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    };
    if (!root.mkpath("story_shots")) co_return tr("Cannot save replacement progress.");
    const auto checkpoint = root.filePath("story_shots/pending_" + digest(source.shotId.toUtf8()) + ".json");
    // Keep unrelated paid checkpoints compatible with the earlier planner wording.
    const auto signatureFor = [&](const QJsonObject &previous) {
        auto checkpointContext = replacementPrompt(m_state, index, true, previous);
        if (vehicle.isEmpty())
            checkpointContext.replace("Unless specifically requested, keep any car parked with doors still. No extras.",
                                      "For a vehicle arrival, cut to one actor beside a just-parked car, doors still. No moving car or extras.");
        return digest(Development::compact({
            {"source", source.toJson()}, {"context", checkpointContext},
            {"model", m_state.flowModel}, {"resolution", m_state.flowResolution},
            {"provider", m_state.generatorId}, {"bible", m_state.bible.toJson()},
            {"language", m_state.dialogueLanguage}, {"format", m_state.videoFormatLabel}
        }).toUtf8());
    };
    const auto signature = signatureFor({});
    QFile saved(checkpoint);
    QJsonObject draft;
    if (saved.open(QIODevice::ReadOnly))
    {
        draft = QJsonDocument::fromJson(saved.readAll()).object();
        saved.close();
    }
    const auto angles = draft.value("angles").toArray();
    QJsonObject plan = draft.value("plan").toObject();
    const auto patchOnly = [&]() {
        return single && (plan.isEmpty() || plan.value("kind") == "frame");
    };
    const auto insertBefore = [&]() { return single && plan.value("kind") == "insert_before"; };
    // A neighbouring replacement may just have changed the preceding cut. Match all
    // other inputs exactly and require a fresh sequence review against that new cut.
    const bool matchingBatch = angles.size() > 1 && !single && !source.humanNote.trimmed().isEmpty()
        && !previousAtBatchStart.isEmpty() && draft.value("signature") == signatureFor(previousAtBatchStart);
    bool resume = (draft.value("signature") == signature || matchingBatch) && !angles.isEmpty() && angles.size() <= 3;
    if (resume)
    {
        trial.setState(m_state);
        const bool vehiclePair = !single && vehicle == QStringList{"arrival", "exit"};
        const bool split = vehiclePair && angles.size() == 2 && separateVehicleReaction(plan, source,
            ShotContract::fromJson(angles.first().toObject()), ShotContract::fromJson(angles.last().toObject()));
        if (vehiclePair && plan.value("separatedExit").toBool())
        {
            trial.state().shots[index].humanReplacementCount = 3;
            if (split) emit progress(tr("[%1] Keeping the approved arrival. Separating the silent exit from the reaction.").arg(source.shotId));
        }
        if (!patchOnly()) error = planReplacement(trial.state(), index, plan, root);
        if (!error.isEmpty() && vehiclePair && plan.value("separatedExit").toBool()) co_return error;
        if (!error.isEmpty() || trial.state().shots.size() != m_state.shots.size()
            + (split ? 3 : angles.size()) - (insertBefore() ? 0 : 1)) resume = false;
        for (int n = 0; resume && n < (split ? 1 : angles.size()); ++n)
        {
            auto shot = ShotContract::fromJson(angles.at(n).toObject());
            if (!shot.shotId.startsWith(source.shotId) || shot.shotId == source.shotId
                || shot.shotId.contains('/') || shot.shotId.contains('\\')
                || (patchOnly() && !shot.startFrameApproved))
            {
                resume = false;
                break;
            }
            if (!QFileInfo(shot.startFramePath).isFile()) shot.startFrameApproved = false;
            if (shot.state == "ESCALATED" && !single && !split && angles.size() > 1
                && !source.humanNote.trimmed().isEmpty()
                && recoverSplitTake(shot, trial.state().shots.at(index + n), root, n == angles.size() - 1))
            {
                emit progress(tr("[%1] Rechecking saved take %2 in the full edit before accepting it.")
                    .arg(shot.shotId).arg(shot.reviews.last().attempt));
                shot.lastFrameImagePath = co_await extractLastFrame(shot.videoPath,
                    root.filePath("story_shots/" + shot.shotId + "/recovered_last.png"));
            }
            if (reviewer && shot.state == "ESCALATED" && !single && !split && angles.size() > 1
                && !source.humanNote.trimmed().isEmpty() && !shot.reviews.isEmpty()
                && disputedAction(shot, shot.reviews.last()))
            {
                // The selected preview can be an earlier take. Use the actual file
                // paired with the latest review and its current opening image.
                const QDir folder(root.filePath("story_shots/" + shot.shotId));
                const auto prior = shot.reviews.last();
                const auto path = folder.absoluteFilePath(QString("attempt_%1/").arg(prior.attempt) + prior.subtitleSource);
                if (prior.attempt == shot.attemptsUsed && QFileInfo(prior.subtitleSource).fileName() == prior.subtitleSource
                    && QFileInfo(path).isFile() && QFileInfo(path).size() > 0)
                {
                    emit progress(tr("[%1] Checking saved take %2 against your original request.").arg(shot.shotId).arg(prior.attempt));
                    const auto verdict = co_await arbitrateAction(reviewer, folder, shot, prior, path,
                        source.humanNote, n + 1, int(angles.size()), m_cancelled);
                    emit progress(tr("[%1] Action editor — %2").arg(shot.shotId, verdict.summary));
                    if (m_cancelled || verdict.repairAction == "REVIEW_PENDING") co_return verdict.summary;
                    if (verdict.status == "APPROVED")
                    {
                        shot.videoPath = path;
                        shot.trimmedVideoPath.clear();
                        shot.lastFrameImagePath = co_await extractLastFrame(path, folder.filePath("recovered_last.png"));
                        shot.reviews.append(verdict);
                        shot.lastError.clear();
                        shot.state = "APPROVED";
                    }
                }
            }
            if (shot.state == "ESCALATED")
            {
                // A new explicit Apply permits another take, never a failed preview.
                // Keep rejected request signatures and re-stage before resubmitting.
                if (shot.flowRecovery.contains("generatedTakes"))
                {
                    const QDir folder(root.filePath("story_shots/" + shot.shotId));
                    auto review = shot.reviews.value(shot.reviews.size() - 1);
                    if (review.summary.isEmpty()) review.summary = shot.lastError;
                    const bool changed = co_await repairRejectedTake(this, shot, review, director, reviewer,
                        imageCli != nullptr, folder, shot.videoPath, source.humanNote, m_cancelled);
                    if (!changed) co_return tr("A different motion or frame could not be verified. No duplicate take submitted.");
                    if (review.repairAction == "REBUILD_START_FRAME")
                    {
                        shot.flowRecovery.insert("frameVersion", shot.flowRecovery.value("frameVersion").toInt() + 1);
                        shot.startFrameApproved = false;
                        shot.startFramePath.clear();
                    }
                    else shot.videoPrompt = review.repairInstruction;
                }
                shot.state = "ASSETS_APPROVED";
                shot.attemptsUsed = 0;
                shot.videoPath.clear();
                shot.trimmedVideoPath.clear();
                shot.reviews.clear();
            }
            trial.state().shots[index + n] = shot;
        }
    }
    if (resume)
        emit progress(tr("[%1] Resuming saved replacement angles and approved takes.").arg(source.shotId));
    else if (!single || routeNote)
    {
        if (!director || !reviewer) co_return tr("Select a director and a visual reviewer.");
        emit progress(single ? tr("[%1] Checking whether your fix needs a still, motion or a new angle.").arg(source.shotId)
                             : tr("[%1] Planning replacement angles.").arg(source.shotId));
        auto instructions = single ? correctionPrompt(m_state, index) : replacementPrompt(m_state, index);
        if (single && !vehicle.isEmpty())
            instructions += "\nUse restage, direction.vehicleAction=" + vehicle.first() + ". " + vehicleRule(vehicle.first());
        auto prompt = instructions;
        for (int pass = 0; pass < 3; ++pass)
        {
            const auto reply = co_await director->runPrompt(prompt, root.absolutePath());
            if (m_cancelled) co_return tr("Cancelled.");
            if (reply.exitCode != 0) co_return tr("The director could not plan this replacement.");
            trial.setState(m_state);
            plan = parseFirstJson(reply.output);
            plan.remove("separatedExit"); // Only the local recovery path may expand a saved pair.
            if (single && vehicle.isEmpty() && plan.value("kind") == "frame")
            {
                error.clear();
                break;
            }
            error = planReplacement(trial.state(), index, plan, root);
            if (error.isEmpty() && (plan.value("dialogueIntent") == "expand" || plan.value("dialogueIntent") == "rewrite"))
            {
                emit progress(tr("[%1] Checking the new dialogue against your request before generation.").arg(source.shotId));
                QJsonObject context{{"request", source.humanNote}, {"original", angleContext(source)},
                    {"language", m_state.dialogueLanguage}, {"proposal", plan}};
                if (index > 0) context.insert("previous", angleContext(m_state.shots.at(index - 1)));
                if (index + 1 < m_state.shots.size()) context.insert("next", angleContext(m_state.shots.at(index + 1)));
                const auto check = QStringLiteral(
                    "DIALOGUE EDIT REVIEW. Compare the user's request with the original clip and the proposed sequence. "
                    "Reject new dialogue for visual-only fixes or a silent request. An extra story moment such as "
                    "a fresh humiliation can imply a new line even when the user gave no wording. "
                    "Only an explicit request to change existing words authorizes a rewrite. Check who says what, "
                    "the requested language, neighboring lines, timing, emotional response and any quoted wording. "
                    "Return JSON {\"ok\":true,\"fix\":\"\"} or ok=false with a precise correction.\n")
                    + Development::compact(context);
                const auto verdict = co_await mediaReview(reviewer, root.absolutePath(), check, {},
                    [](const QJsonObject &o) { return o.value("ok").isBool(); }, m_cancelled, 2);
                if (m_cancelled) co_return tr("Cancelled.");
                if (verdict.isEmpty()) co_return tr("Could not verify the dialogue edit. No video submitted.");
                if (!verdict.value("ok").toBool())
                    error = "Revise the dialogue proposal. " + verdict.value("fix").toString();
            }
            if (error.isEmpty()) break;
            emit progress(tr("[%1] Replacement plan needs revision. %2").arg(source.shotId, error));
            prompt = instructions + "\nPrevious plan: " + Development::compact(plan)
                + "\nCorrect the plan and return the entire JSON again. " + error;
        }
        if (!error.isEmpty()) co_return error;
    }
    else plan = {};

    if (!resume && patchOnly())
    {
        if (source.humanRebuildStartFrame && !imageCli)
            co_return tr("Select an image CLI to rebuild the starting frame.");
        trial.setState(m_state);
        // Keep all attempts and regenerated frame files away from the original.
        trial.state().shots[index].shotId += "_fix_" + QUuid::createUuid().toString(QUuid::Id128).left(12);
    }
    if (single && !patchOnly())
    {
        trial.m_motionCorrection = source.humanNote;
        trial.m_silentLeadIn = insertBefore();
        emit progress(insertBefore()
            ? tr("[%1] Adding one silent clip before the approved dialogue. Keeping the existing take.").arg(source.shotId)
            : tr("[%1] Checking your requested action on the video after staging the opening frame.").arg(source.shotId));
    }

    // Keep the live timeline and its manifest intact until all new takes pass.
    // Forward actual spend even if the second or third take fails.
    QScopedValueRollback<StoryProductionWorkflow *> active(m_replacement, &trial);
    trial.m_autoWaitOnVideoQuota = m_autoWaitOnVideoQuota;
    trial.m_quotaRetryDelayMsOverride = m_quotaRetryDelayMsOverride;
    trial.m_videoSessionDepth = 1;
    connect(&trial, &StoryProductionWorkflow::progress, this, &StoryProductionWorkflow::progress);
    connect(&trial, &StoryProductionWorkflow::progressChanged, this, &StoryProductionWorkflow::progressChanged);
    connect(&trial, &StoryProductionWorkflow::imageCliQuotaReached, this, &StoryProductionWorkflow::imageCliQuotaReached);
    connect(&trial, &StoryProductionWorkflow::paused, this, &StoryProductionWorkflow::progress);
    auto &next = trial.state();
    // A preserved take stays on the live timeline. Only new angles belong in the checkpoint.
    int count = single ? 1 : int(plan.value("shots").toArray().size());
    const auto saveDraft = [&]() {
        QJsonArray rows;
        for (int n = index; n < index + count; ++n) rows.append(next.shots.at(n).toJson());
        const auto data = QJsonDocument(QJsonObject{
            {"signature", signature}, {"plan", plan}, {"angles", rows}}).toJson(QJsonDocument::Compact);
        QSaveFile file(checkpoint);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
            emit progress(tr("[%1] Could not save pending angles. %2").arg(source.shotId, file.errorString()));
    };
    if (!single && !source.humanNote.trimmed().isEmpty())
    {
        trial.m_motionCorrection = source.humanNote;
        trial.m_splitStart = index;
        trial.m_splitCount = count;
        if (count > 1 && (m_state.generatorId.isEmpty() || m_state.generatorId == "google-flow-browser"))
        {
            trial.m_splitCreditsRemaining = 120;
            emit progress(tr("[%1] Up to %2 Flow credits for this split during this Apply.")
                .arg(source.shotId).arg(trial.m_splitCreditsRemaining));
        }
    }
    if (!patchOnly()) saveDraft();
    connect(&trial, &StoryProductionWorkflow::stateUpdated, this, [this, &trial, &saveDraft]() {
        saveDraft();
        const auto &st = trial.state();
        m_usedVideoGeneratorInSession |= trial.m_usedVideoGeneratorInSession;
        if (m_state.totalGenerationAttempts == st.totalGenerationAttempts && m_state.totalCreditsUsed == st.totalCreditsUsed
            && m_state.firstAttemptApprovedShots == st.firstAttemptApprovedShots && m_state.defectCounts == st.defectCounts)
            return;
        m_state.totalGenerationAttempts = st.totalGenerationAttempts;
        m_state.totalCreditsUsed = st.totalCreditsUsed;
        m_state.firstAttemptApprovedShots = st.firstAttemptApprovedShots;
        m_state.defectCounts = st.defectCounts;
        _saveManifest();
    });
    if (patchOnly() && !resume)
    {
        emit progress(tr("[%1] Regenerating one clip. Keeping the current edit until approval.").arg(source.shotId));
        const bool ok = co_await trial.patchFailedShot(index, projectDir, settings, reviewer, imageCli,
                                                        source.humanNote, source.humanRebuildStartFrame);
        auto &replacement = next.shots[index];
        if (!ok || replacement.state != "APPROVED" || !QFileInfo(replacement.effectiveClipPath()).isFile())
            co_return tr("Regeneration failed. %1").arg(replacement.lastError);
    }
    else
    {
        if (patchOnly() && (source.humanRebuildStartFrame || !source.direction.isEmpty())) trial.m_frameCorrection = source.humanNote;
        emit progress(tr("[%1] Preparing %2 replacement clip(s).").arg(source.shotId).arg(count));
        // A two-angle plan can expand once. Revalidate the whole sequence and
        // checkpoint it before generating either new angle.
        constexpr int maxCutRepairs = 3;
        int cutRepairs = 0;
        int first = index;
        while (first < index + count)
        {
            for (int n = first; n < index + count; ++n)
            {
                if (m_cancelled) co_return tr("Cancelled.");
                const auto &pending = next.shots.at(n);
                if (pending.startFrameApproved || (pending.state == "APPROVED"
                    && QFileInfo(pending.effectiveClipPath()).isFile())) continue;
                if (!imageCli) co_return tr("Select an image CLI to make the new angles.");
                const bool ok = co_await trial.generateAssets(projectDir, imageCli, reviewer, false, n);
                if (!ok || !next.shots.at(n).startFrameApproved)
                    co_return tr("Keyframe %1 did not pass review.").arg(next.shots.at(n).shotId);
            }
            int n = first;
            for (; n < index + count; ++n)
            {
                if (m_cancelled) co_return tr("Cancelled.");
                if (next.shots.at(n).state == "APPROVED" && QFileInfo(next.shots.at(n).effectiveClipPath()).isFile())
                    continue;
                const bool ok = co_await trial.produceSingleShot(n, projectDir, settings, reviewer, imageCli);
                const auto &shot = next.shots.at(n);
                if (ok && shot.state == "APPROVED" && QFileInfo(shot.effectiveClipPath()).isFile()) continue;
                if (m_cancelled) co_return tr("Cancelled.");
                auto splitPlan = plan;
                if (count != 2 || n != index + 1 || trial.m_lastShotQuotaPaused
                    || !separateVehicleReaction(splitPlan, source, next.shots.at(index), shot))
                    co_return tr("Clip %1 failed. %2").arg(shot.shotId, shot.lastError);
                auto revised = m_state;
                revised.shots[index].humanReplacementCount = 3;
                error = planReplacement(revised, index, splitPlan, root);
                if (!error.isEmpty()) co_return error;
                revised.shots[index] = next.shots.at(index);
                next = revised;
                plan = splitPlan;
                count = trial.m_splitCount = 3;
                emit progress(tr("[%1] Keeping the approved arrival. Separating the silent exit from the reaction.").arg(source.shotId));
                saveDraft();
                break;
            }
            first = n;
            if (first < index + count || count < 2 || trial.m_motionCorrection.isEmpty()) continue;
            emit progress(tr("[%1] Checking the replacement clips together against your request.").arg(source.shotId));
            const auto verdict = co_await reviewReplacementCut(reviewer, root, next, index, count, source, m_cancelled);
            if (m_cancelled) co_return tr("Cancelled.");
            if (verdict.isEmpty()) co_return tr("Could not verify the replacement sequence. Saved the takes for review.");
            const auto report = verdict.value("report").toString();
            if (!report.isEmpty())
            {
                emit progress(tr("[%1] Sequence findings\n%2").arg(source.shotId, report));
                if (!verdict.value("arbitrated").toBool())
                    co_return tr("Editorial decision incomplete. Saved the takes. %1").arg(report);
            }
            if (verdict.value("ok").toBool()) break;
            const auto fixes = verdict.value("fixes").toArray();
            if (cutRepairs >= maxCutRepairs || trial.m_splitCreditsRemaining == 0)
                co_return tr("Repair limit reached. Saved the takes. %1").arg(report);
            emit progress(tr("[%1] Repair pass %2/%3. Keeping unflagged takes.")
                .arg(source.shotId).arg(++cutRepairs).arg(maxCutRepairs));
            error = co_await repairReplacementCut(director, root, m_state, next, index, plan, fixes, m_cancelled);
            if (!error.isEmpty()) co_return error;
            saveDraft();
            first = index;
        }
    }
    if (m_cancelled) co_return tr("Cancelled.");
    if (single && !insertBefore())
    {
        auto &replacement = next.shots[index];
        replacement.shotId = source.shotId;
        replacement.humanFeedbackAction.clear();
        replacement.humanRebuildStartFrame = false;
        replacement.humanRechainNextClip = false;
    }
    const int part = m_state.shotPartNumber(index);
    for (int key : {0, part})
    {
        next.assemblyRecords.remove(Development::deliveryKey(key));
        next.audienceReviews.remove(Development::deliveryKey(key));
    }
    next.humanConfirmedFinalVideo = false;
    next.finalReview = {};
    if (!m_manifestPath.isEmpty() && !next.saveToFile(m_manifestPath, &error))
        co_return tr("Could not save the replacement. %1").arg(error);
    m_state = next;
    QFile::remove(checkpoint);
    emit stateUpdated();
    emit progress(insertBefore() ? tr("[%1] Inserted the approved silent action. Kept the original dialogue.").arg(source.shotId)
                                 : tr("[%1] Replaced by %2 approved clip(s).").arg(source.shotId).arg(count));
    co_return QString{};
}

QCoro::Task<StoryProductionWorkflow::BatchFeedbackResult> StoryProductionWorkflow::applyAllClipFeedback(
    QString projectDir,
    TableGenerationSettings *generationSettings,
    AbstractCli *decisionCli,
    AbstractCli *imageCli,
    int startIdx,
    int endIdxExclusive,
    AbstractCli *directorCli)
{
    BatchFeedbackResult res;
    if (m_state.shots.isEmpty())
    {
        co_return res;
    }
    const int from = qMax(0, startIdx);
    int to = (endIdxExclusive < 0 || endIdxExclusive > m_state.shots.size())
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

    QHash<QString, QJsonObject> previousAngles;
    int queuedActions = 0;
    for (int i = from; i < to; ++i)
    {
        const auto &shot = m_state.shots.at(i);
        if (!shot.humanFeedbackAction.trimmed().isEmpty()) ++queuedActions;
        if (i > 0 && shot.humanFeedbackAction == "regenerate" && shot.humanReplacementCount != 1)
            previousAngles.insert(shot.shotId, angleContext(m_state.shots.at(i - 1)));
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
            const bool rechainNext = m_state.shots[i].humanRechainNextClip;
            const QString shotId = m_state.shots[i].shotId;
            const int before = int(m_state.shots.size());
            const auto error = co_await _replaceClip(i, projectDir, generationSettings,
                directorCli ? directorCli : decisionCli, decisionCli, imageCli, previousAngles.value(shotId));
            if (!error.isEmpty())
            {
                ++res.failedCount;
                res.errors << tr("%1 kept the original clip. %2").arg(shotId, error);
                continue;
            }
            // Continue at the last new angle so chaining targets the original
            // successor, and subsequent queued requests are processed once.
            const int added = int(m_state.shots.size()) - before;
            i += added;
            to += added;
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
