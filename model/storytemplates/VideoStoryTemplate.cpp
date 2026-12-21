#include "VideoStoryTemplate.h"

#include <QDateTime>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace StoryTemplates
{

namespace
{

QString combineTexts(const QString &a, const QString &b)
{
    const QString ta = a.trimmed();
    const QString tb = b.trimmed();
    if (ta.isEmpty()) return tb;
    if (tb.isEmpty()) return ta;
    if (ta.compare(tb, Qt::CaseInsensitive) == 0) return ta;
    return ta + QLatin1Char(' ') + tb;
}

} // namespace

QJsonObject StoryTemplateSubscene::toJson() const
{
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("startSec"), startSec},
        {QStringLiteral("endSec"), endSec},
        {QStringLiteral("transcript"), transcript},
        {QStringLiteral("emotionalGoal"), emotionalGoal},
        {QStringLiteral("emotionalGoalNote"), emotionalGoalNote},
        {QStringLiteral("speechKind"), speechKind},
        {QStringLiteral("speaker"), speaker},
        {QStringLiteral("speechTone"), speechTone},
        {QStringLiteral("sceneKind"), sceneKind},
        {QStringLiteral("actionSummary"), actionSummary},
        {QStringLiteral("viewKind"), viewKind},
        {QStringLiteral("cameraMotion"), cameraMotion},
        {QStringLiteral("subjectsDescription"), subjectsDescription},
        {QStringLiteral("backgroundDescription"), backgroundDescription},
        {QStringLiteral("clipRelPath"), clipRelPath},
        {QStringLiteral("startFrameRelPath"), startFrameRelPath},
        {QStringLiteral("midFrameRelPath"), midFrameRelPath},
        {QStringLiteral("endFrameRelPath"), endFrameRelPath},
    };
}

StoryTemplateSubscene StoryTemplateSubscene::fromJson(const QJsonObject &obj)
{
    StoryTemplateSubscene s;
    s.id = obj.value(QStringLiteral("id")).toString();
    s.startSec = obj.value(QStringLiteral("startSec")).toDouble();
    s.endSec = obj.value(QStringLiteral("endSec")).toDouble();
    s.transcript = obj.value(QStringLiteral("transcript")).toString();
    s.emotionalGoal = obj.value(QStringLiteral("emotionalGoal")).toString();
    s.emotionalGoalNote = obj.value(QStringLiteral("emotionalGoalNote")).toString();
    s.speechKind = obj.value(QStringLiteral("speechKind")).toString();
    s.speaker = obj.value(QStringLiteral("speaker")).toString();
    s.speechTone = obj.value(QStringLiteral("speechTone")).toString();
    s.sceneKind = obj.value(QStringLiteral("sceneKind")).toString();
    s.actionSummary = obj.value(QStringLiteral("actionSummary")).toString();
    s.viewKind = obj.value(QStringLiteral("viewKind")).toString();
    s.cameraMotion = obj.value(QStringLiteral("cameraMotion")).toString();
    s.subjectsDescription = obj.value(QStringLiteral("subjectsDescription")).toString();
    s.backgroundDescription = obj.value(QStringLiteral("backgroundDescription")).toString();
    s.clipRelPath = obj.value(QStringLiteral("clipRelPath")).toString();
    s.startFrameRelPath = obj.value(QStringLiteral("startFrameRelPath")).toString();
    s.midFrameRelPath = obj.value(QStringLiteral("midFrameRelPath")).toString();
    s.endFrameRelPath = obj.value(QStringLiteral("endFrameRelPath")).toString();
    return s;
}

QJsonObject StoryTemplateScene::toJson() const
{
    QJsonArray subArr;
    for (const auto &sub : subscenes)
    {
        subArr.append(sub.toJson());
    }
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("title"), title},
        {QStringLiteral("startSec"), startSec},
        {QStringLiteral("endSec"), endSec},
        {QStringLiteral("phraseTranscript"), phraseTranscript},
        {QStringLiteral("emotionalGoal"), emotionalGoal},
        {QStringLiteral("emotionalGoalNote"), emotionalGoalNote},
        {QStringLiteral("sceneKind"), sceneKind},
        {QStringLiteral("clipRelPath"), clipRelPath},
        {QStringLiteral("subscenes"), subArr},
    };
}

StoryTemplateScene StoryTemplateScene::fromJson(const QJsonObject &obj)
{
    StoryTemplateScene sc;
    sc.id = obj.value(QStringLiteral("id")).toString();
    sc.title = obj.value(QStringLiteral("title")).toString();
    sc.startSec = obj.value(QStringLiteral("startSec")).toDouble();
    sc.endSec = obj.value(QStringLiteral("endSec")).toDouble();
    sc.phraseTranscript = obj.value(QStringLiteral("phraseTranscript")).toString();
    sc.emotionalGoal = obj.value(QStringLiteral("emotionalGoal")).toString();
    sc.emotionalGoalNote = obj.value(QStringLiteral("emotionalGoalNote")).toString();
    sc.sceneKind = obj.value(QStringLiteral("sceneKind")).toString();
    sc.clipRelPath = obj.value(QStringLiteral("clipRelPath")).toString();
    for (const auto &v : obj.value(QStringLiteral("subscenes")).toArray())
    {
        if (v.isObject())
        {
            sc.subscenes.append(StoryTemplateSubscene::fromJson(v.toObject()));
        }
    }
    return sc;
}

QStringList VideoStoryTemplate::emotionalGoalPresets()
{
    return {
        QStringLiteral("Curiosity"),
        QStringLiteral("Shock / Hook"),
        QStringLiteral("Tension"),
        QStringLiteral("Humiliation / Shame"),
        QStringLiteral("Empathy / Vulnerability"),
        QStringLiteral("Frustration / Struggle"),
        QStringLiteral("Desire / Envy"),
        QStringLiteral("Suspense / Anticipation"),
        QStringLiteral("Discovery / Intrigue"),
        QStringLiteral("Surprise / Twist"),
        QStringLiteral("Relief"),
        QStringLiteral("Awe / Admiration"),
        QStringLiteral("Satisfaction / Payoff"),
        QStringLiteral("Triumph / Pride"),
        QStringLiteral("Humor / Amusement"),
        QStringLiteral("Urgency / CTA"),
        QStringLiteral("Neutral / Transition"),
    };
}

QStringList VideoStoryTemplate::speechKindPresets()
{
    return {
        QStringLiteral("On-camera dialogue"),
        QStringLiteral("Voice-over / Narration"),
        QStringLiteral("Off-camera / Speakerphone"),
        QStringLiteral("Reaction / Exclamation"),
        QStringLiteral("Whisper / Aside"),
        QStringLiteral("Direct-to-camera address"),
        QStringLiteral("On-screen text only"),
        QStringLiteral("Silent / Music only"),
    };
}

QStringList VideoStoryTemplate::sceneKindPresets()
{
    return {
        QStringLiteral("Hook"),
        QStringLiteral("Setup / Context"),
        QStringLiteral("Conflict / Confrontation"),
        QStringLiteral("Reaction"),
        QStringLiteral("Discovery / Realization"),
        QStringLiteral("Transformation / Reveal"),
        QStringLiteral("Product Showcase / Demo"),
        QStringLiteral("Social Proof / Climax"),
        QStringLiteral("Transition / B-roll"),
        QStringLiteral("Payoff / Resolution"),
        QStringLiteral("Call to Action"),
    };
}

QStringList VideoStoryTemplate::viewKindPresets()
{
    return {
        QStringLiteral("Extreme Close-Up (ECU)"),
        QStringLiteral("Close-Up (CU)"),
        QStringLiteral("Medium Close-Up (MCU)"),
        QStringLiteral("Medium Shot (MS)"),
        QStringLiteral("Medium Wide (MWS)"),
        QStringLiteral("Wide / Establishing (WS)"),
        QStringLiteral("Over-the-Shoulder (OTS)"),
        QStringLiteral("Two-Shot"),
        QStringLiteral("Point of View (POV)"),
        QStringLiteral("Low Angle"),
        QStringLiteral("High Angle"),
        QStringLiteral("Insert / Detail Shot"),
    };
}

QStringList VideoStoryTemplate::cameraMotionPresets()
{
    return {
        QStringLiteral("Static"),
        QStringLiteral("Handheld"),
        QStringLiteral("Push-in / Zoom in"),
        QStringLiteral("Pull-out / Zoom out"),
        QStringLiteral("Pan / Tilt"),
        QStringLiteral("Tracking / Follow"),
        QStringLiteral("Whip Cut / Fast Move"),
    };
}

QString VideoStoryTemplate::normalizePreset(const QString &value, const QStringList &presets)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty())
    {
        return {};
    }
    for (const QString &preset : presets)
    {
        if (preset.compare(trimmed, Qt::CaseInsensitive) == 0)
        {
            return preset;
        }
    }
    const QString lower = trimmed.toLower();
    for (const QString &preset : presets)
    {
        const QString pLower = preset.toLower();
        // Match against slash-separated synonyms or short parenthesized codes (e.g. "CU", "POV").
        const QStringList tokens = pLower.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (const QString &tok : tokens)
        {
            const QString cleanTok = tok.trimmed();
            if (cleanTok == lower)
            {
                return preset;
            }
        }
        if (pLower.contains(QStringLiteral("(%1)").arg(lower)))
        {
            return preset;
        }
    }
    return trimmed;
}

void VideoStoryTemplate::reindexAndSyncBounds(bool refreshScenePhrases)
{
    // Drop empty scenes first.
    scenes.erase(std::remove_if(scenes.begin(), scenes.end(),
                                [](const StoryTemplateScene &sc) { return sc.subscenes.isEmpty(); }),
                 scenes.end());

    for (int sIdx = 0; sIdx < scenes.size(); ++sIdx)
    {
        StoryTemplateScene &sc = scenes[sIdx];
        sc.id = QStringLiteral("S%1").arg(sIdx + 1, 2, 10, QLatin1Char('0'));
        sc.startSec = sc.subscenes.first().startSec;
        sc.endSec = sc.subscenes.last().endSec;

        QStringList phraseParts;
        for (int subIdx = 0; subIdx < sc.subscenes.size(); ++subIdx)
        {
            StoryTemplateSubscene &sub = sc.subscenes[subIdx];
            sub.id = QStringLiteral("%1.%2").arg(sc.id).arg(subIdx + 1);
            sc.startSec = qMin(sc.startSec, sub.startSec);
            sc.endSec = qMax(sc.endSec, sub.endSec);
            if (!sub.transcript.trimmed().isEmpty())
            {
                phraseParts << sub.transcript.trimmed();
            }
        }

        if (refreshScenePhrases || sc.phraseTranscript.trimmed().isEmpty())
        {
            sc.phraseTranscript = phraseParts.join(QLatin1Char(' ')).simplified();
        }
        if (sc.emotionalGoal.trimmed().isEmpty() && !sc.subscenes.isEmpty())
        {
            sc.emotionalGoal = sc.subscenes.first().emotionalGoal;
        }
        if (sc.sceneKind.trimmed().isEmpty() && !sc.subscenes.isEmpty())
        {
            sc.sceneKind = sc.subscenes.first().sceneKind;
        }
    }
}

void VideoStoryTemplate::applyTranscriptCues(const QList<SrtCue> &cues, const QString &sourceTag)
{
    transcriptCues = cues;
    if (!sourceTag.trimmed().isEmpty())
    {
        transcriptSource = sourceTag.trimmed();
    }
    for (StoryTemplateScene &sc : scenes)
    {
        QStringList phraseParts;
        for (StoryTemplateSubscene &sub : sc.subscenes)
        {
            sub.transcript = SrtParser::transcriptForRange(cues, sub.startSec, sub.endSec);
            if (!sub.transcript.isEmpty())
            {
                phraseParts << sub.transcript;
            }
        }
        sc.phraseTranscript = phraseParts.join(QLatin1Char(' ')).simplified();
    }
}

int VideoStoryTemplate::totalSubsceneCount() const
{
    int count = 0;
    for (const auto &sc : scenes)
    {
        count += sc.subscenes.size();
    }
    return count;
}

bool VideoStoryTemplate::mergeSubsceneWithPrevious(int sceneIdx, int subIdx,
                                                   int *outNewSceneIdx, int *outNewSubIdx)
{
    if (sceneIdx < 0 || sceneIdx >= scenes.size())
    {
        return false;
    }
    auto &scene = scenes[sceneIdx];
    if (subIdx < 0 || subIdx >= scene.subscenes.size())
    {
        return false;
    }

    int targetSceneIdx = sceneIdx;
    int targetSubIdx = subIdx - 1;
    if (targetSubIdx < 0)
    {
        // Merge first subscene of this scene into the last subscene of the previous scene.
        if (sceneIdx == 0 || scenes[sceneIdx - 1].subscenes.isEmpty())
        {
            return false;
        }
        targetSceneIdx = sceneIdx - 1;
        targetSubIdx = scenes[targetSceneIdx].subscenes.size() - 1;
    }

    StoryTemplateSubscene &prev = scenes[targetSceneIdx].subscenes[targetSubIdx];
    const StoryTemplateSubscene curr = scenes[sceneIdx].subscenes[subIdx];

    prev.endSec = qMax(prev.endSec, curr.endSec);
    prev.transcript = combineTexts(prev.transcript, curr.transcript);
    prev.actionSummary = combineTexts(prev.actionSummary, curr.actionSummary);
    prev.emotionalGoalNote = combineTexts(prev.emotionalGoalNote, curr.emotionalGoalNote);
    if (prev.emotionalGoal.isEmpty()) prev.emotionalGoal = curr.emotionalGoal;
    if (prev.speechKind.isEmpty()) prev.speechKind = curr.speechKind;
    if (prev.sceneKind.isEmpty()) prev.sceneKind = curr.sceneKind;
    if (prev.viewKind.isEmpty()) prev.viewKind = curr.viewKind;
    if (prev.subjectsDescription.isEmpty()) prev.subjectsDescription = curr.subjectsDescription;
    if (prev.backgroundDescription.isEmpty()) prev.backgroundDescription = curr.backgroundDescription;
    if (!curr.endFrameRelPath.isEmpty()) prev.endFrameRelPath = curr.endFrameRelPath;
    prev.clipRelPath.clear(); // Mark clip stale so background slicer refreshes it.

    scenes[sceneIdx].subscenes.removeAt(subIdx);
    scenes[sceneIdx].clipRelPath.clear();
    scenes[targetSceneIdx].clipRelPath.clear();

    reindexAndSyncBounds(true);

    if (outNewSceneIdx) *outNewSceneIdx = qBound(0, targetSceneIdx, qMax(0, scenes.size() - 1));
    if (outNewSubIdx)
    {
        const int s = qBound(0, targetSceneIdx, qMax(0, scenes.size() - 1));
        *outNewSubIdx = scenes.isEmpty() ? -1 : qBound(0, targetSubIdx, scenes[s].subscenes.size() - 1);
    }
    return true;
}

bool VideoStoryTemplate::splitSubsceneAt(int sceneIdx, int subIdx, double splitTimeSec,
                                         int *outNewSceneIdx, int *outNewSubIdx)
{
    if (sceneIdx < 0 || sceneIdx >= scenes.size())
    {
        return false;
    }
    auto &scene = scenes[sceneIdx];
    if (subIdx < 0 || subIdx >= scene.subscenes.size())
    {
        return false;
    }
    StoryTemplateSubscene &orig = scene.subscenes[subIdx];
    const double minEdge = 0.15;
    if (splitTimeSec <= orig.startSec + minEdge || splitTimeSec >= orig.endSec - minEdge)
    {
        return false;
    }

    StoryTemplateSubscene second = orig;
    second.startSec = splitTimeSec;
    second.endSec = orig.endSec;
    orig.endSec = splitTimeSec;

    // Split transcript cleanly using SRT cues if available, otherwise proportionally by words.
    if (!transcriptCues.isEmpty())
    {
        orig.transcript = SrtParser::transcriptForRange(transcriptCues, orig.startSec, orig.endSec);
        second.transcript = SrtParser::transcriptForRange(transcriptCues, second.startSec, second.endSec);
    }
    else if (!orig.transcript.trimmed().isEmpty())
    {
        const QStringList words = orig.transcript.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const double totalDur = qMax(0.05, second.endSec - orig.startSec);
        const double ratio = qBound(0.0, (splitTimeSec - orig.startSec) / totalDur, 1.0);
        const int cutWord = qBound(0, qRound(ratio * words.size()), words.size());
        orig.transcript = words.mid(0, cutWord).join(QLatin1Char(' '));
        second.transcript = words.mid(cutWord).join(QLatin1Char(' '));
    }

    orig.clipRelPath.clear();
    orig.endFrameRelPath.clear();
    second.clipRelPath.clear();
    second.startFrameRelPath.clear();
    second.midFrameRelPath.clear();
    scene.clipRelPath.clear();

    scene.subscenes.insert(subIdx + 1, second);
    reindexAndSyncBounds(true);

    if (outNewSceneIdx) *outNewSceneIdx = sceneIdx;
    if (outNewSubIdx) *outNewSubIdx = subIdx + 1;
    return true;
}

bool VideoStoryTemplate::promoteSubsceneToNewScene(int sceneIdx, int subIdx,
                                                   int *outNewSceneIdx, int *outNewSubIdx)
{
    if (sceneIdx < 0 || sceneIdx >= scenes.size())
    {
        return false;
    }
    auto &scene = scenes[sceneIdx];
    if (subIdx <= 0 || subIdx >= scene.subscenes.size())
    {
        // Already the first subscene of its scene.
        return false;
    }

    StoryTemplateScene newScene;
    newScene.subscenes = scene.subscenes.mid(subIdx);
    scene.subscenes = scene.subscenes.mid(0, subIdx);
    scene.clipRelPath.clear();

    newScene.emotionalGoal = newScene.subscenes.first().emotionalGoal;
    newScene.sceneKind = newScene.subscenes.first().sceneKind;

    scenes.insert(sceneIdx + 1, newScene);
    reindexAndSyncBounds(true);

    if (outNewSceneIdx) *outNewSceneIdx = sceneIdx + 1;
    if (outNewSubIdx) *outNewSubIdx = 0;
    return true;
}

bool VideoStoryTemplate::joinSubsceneWithPreviousScene(int sceneIdx, int subIdx,
                                                       int *outNewSceneIdx, int *outNewSubIdx)
{
    if (sceneIdx <= 0 || sceneIdx >= scenes.size())
    {
        return false;
    }
    auto &currScene = scenes[sceneIdx];
    if (subIdx < 0 || subIdx >= currScene.subscenes.size())
    {
        return false;
    }

    auto &prevScene = scenes[sceneIdx - 1];
    const int newSubIdx = prevScene.subscenes.size();
    // Move this subscene (and any preceding ones in currScene if subIdx > 0, or just this one when subIdx == 0)
    // to preserve chronological order cleanly.
    const QList<StoryTemplateSubscene> moved = currScene.subscenes.mid(0, subIdx + 1);
    currScene.subscenes = currScene.subscenes.mid(subIdx + 1);
    for (const auto &m : moved)
    {
        prevScene.subscenes.append(m);
    }
    prevScene.clipRelPath.clear();
    currScene.clipRelPath.clear();

    reindexAndSyncBounds(true);

    if (outNewSceneIdx) *outNewSceneIdx = sceneIdx - 1;
    if (outNewSubIdx) *outNewSubIdx = newSubIdx + subIdx;
    return true;
}

bool VideoStoryTemplate::deleteSubscene(int sceneIdx, int subIdx,
                                        int *outNewSceneIdx, int *outNewSubIdx)
{
    if (sceneIdx < 0 || sceneIdx >= scenes.size())
    {
        return false;
    }
    auto &scene = scenes[sceneIdx];
    if (subIdx < 0 || subIdx >= scene.subscenes.size())
    {
        return false;
    }

    scene.subscenes.removeAt(subIdx);
    scene.clipRelPath.clear();
    reindexAndSyncBounds(true);

    if (scenes.isEmpty())
    {
        if (outNewSceneIdx) *outNewSceneIdx = -1;
        if (outNewSubIdx) *outNewSubIdx = -1;
        return true;
    }
    const int s = qBound(0, sceneIdx, scenes.size() - 1);
    const int sub = qBound(0, subIdx, scenes[s].subscenes.size() - 1);
    if (outNewSceneIdx) *outNewSceneIdx = s;
    if (outNewSubIdx) *outNewSubIdx = sub;
    return true;
}

QJsonObject VideoStoryTemplate::toJson() const
{
    QJsonArray cuesArr;
    for (const auto &c : transcriptCues)
    {
        cuesArr.append(c.toJson());
    }
    QJsonArray scenesArr;
    for (const auto &sc : scenes)
    {
        scenesArr.append(sc.toJson());
    }
    return QJsonObject{
        {QStringLiteral("schemaVersion"), schemaVersion},
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("createdAtIso"), createdAtIso},
        {QStringLiteral("updatedAtIso"), updatedAtIso},
        {QStringLiteral("sourceVideoPath"), sourceVideoPath},
        {QStringLiteral("durationSec"), durationSec},
        {QStringLiteral("width"), width},
        {QStringLiteral("height"), height},
        {QStringLiteral("fps"), fps},
        {QStringLiteral("hasAudio"), hasAudio},
        {QStringLiteral("language"), language},
        {QStringLiteral("extractorCli"), extractorCli},
        {QStringLiteral("srtRelPath"), srtRelPath},
        {QStringLiteral("transcriptSource"), transcriptSource},
        {QStringLiteral("overallSummary"), overallSummary},
        {QStringLiteral("emotionalArcSummary"), emotionalArcSummary},
        {QStringLiteral("transcriptCues"), cuesArr},
        {QStringLiteral("scenes"), scenesArr},
    };
}

VideoStoryTemplate VideoStoryTemplate::fromJson(const QJsonObject &obj)
{
    VideoStoryTemplate tpl;
    tpl.schemaVersion = obj.value(QStringLiteral("schemaVersion")).toInt(1);
    tpl.id = obj.value(QStringLiteral("id")).toString();
    tpl.name = obj.value(QStringLiteral("name")).toString();
    tpl.createdAtIso = obj.value(QStringLiteral("createdAtIso")).toString();
    tpl.updatedAtIso = obj.value(QStringLiteral("updatedAtIso")).toString();
    tpl.sourceVideoPath = obj.value(QStringLiteral("sourceVideoPath")).toString();
    tpl.durationSec = obj.value(QStringLiteral("durationSec")).toDouble();
    tpl.width = obj.value(QStringLiteral("width")).toInt();
    tpl.height = obj.value(QStringLiteral("height")).toInt();
    tpl.fps = obj.value(QStringLiteral("fps")).toDouble();
    tpl.hasAudio = obj.value(QStringLiteral("hasAudio")).toBool();
    tpl.language = obj.value(QStringLiteral("language")).toString();
    tpl.extractorCli = obj.value(QStringLiteral("extractorCli")).toString();
    tpl.srtRelPath = obj.value(QStringLiteral("srtRelPath")).toString();
    tpl.transcriptSource = obj.value(QStringLiteral("transcriptSource")).toString();
    tpl.overallSummary = obj.value(QStringLiteral("overallSummary")).toString();
    tpl.emotionalArcSummary = obj.value(QStringLiteral("emotionalArcSummary")).toString();
    for (const auto &v : obj.value(QStringLiteral("transcriptCues")).toArray())
    {
        if (v.isObject())
        {
            tpl.transcriptCues.append(SrtCue::fromJson(v.toObject()));
        }
    }
    for (const auto &v : obj.value(QStringLiteral("scenes")).toArray())
    {
        if (v.isObject())
        {
            tpl.scenes.append(StoryTemplateScene::fromJson(v.toObject()));
        }
    }
    return tpl;
}

} // namespace StoryTemplates
