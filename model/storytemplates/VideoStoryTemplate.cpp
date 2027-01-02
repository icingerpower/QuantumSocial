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
        {QStringLiteral("partNumber"), qMax(1, partNumber)},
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
    sc.partNumber = qMax(1, obj.value(QStringLiteral("partNumber")).toInt(1));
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

QStringList VideoStoryTemplate::socialNeedIds()
{
    return {
        QStringLiteral("significance"),
        QStringLiteral("approval"),
        QStringLiteral("acceptance"),
        QStringLiteral("intelligence"),
        QStringLiteral("pity"),
        QStringLiteral("strength"),
    };
}

QStringList VideoStoryTemplate::narrativeMechanismIds()
{
    return {
        QStringLiteral("revenge"),
        QStringLiteral("hidden_identity"),
        QStringLiteral("status_reversal"),
        QStringLiteral("injustice"),
        QStringLiteral("forbidden_desire"),
        QStringLiteral("secret_revelation"),
        QStringLiteral("social_recognition"),
        QStringLiteral("cliffhanger"),
    };
}

QString VideoStoryTemplate::normalizeSocialNeedId(const QString &value)
{
    const QString low = value.trimmed().toLower().replace(QLatin1Char(' '), QLatin1Char('_'));
    if (low.isEmpty()) return {};
    for (const QString &id : socialNeedIds())
    {
        if (low == id || low.contains(id))
        {
            return id;
        }
    }
    if (low.contains(QLatin1String("status")) || low.contains(QLatin1String("humiliat")) || low.contains(QLatin1String("respect")))
        return QStringLiteral("significance");
    if (low.contains(QLatin1String("belong")) || low.contains(QLatin1String("exclus")))
        return QStringLiteral("acceptance");
    if (low.contains(QLatin1String("validat")) || low.contains(QLatin1String("reject")))
        return QStringLiteral("approval");
    if (low.contains(QLatin1String("smart")) || low.contains(QLatin1String("clever")) || low.contains(QLatin1String("compet")))
        return QStringLiteral("intelligence");
    if (low.contains(QLatin1String("suffer")) || low.contains(QLatin1String("sympath")) || low.contains(QLatin1String("injust")))
        return QStringLiteral("pity");
    if (low.contains(QLatin1String("power")) || low.contains(QLatin1String("comeback")))
        return QStringLiteral("strength");
    return {};
}

QString VideoStoryTemplate::normalizeNarrativeMechanismId(const QString &value)
{
    const QString low = value.trimmed().toLower().replace(QLatin1Char(' '), QLatin1Char('_'))
                            .replace(QLatin1Char('-'), QLatin1Char('_'));
    if (low.isEmpty()) return {};
    for (const QString &id : narrativeMechanismIds())
    {
        if (low == id || low.contains(id))
        {
            return id;
        }
    }
    if (low.contains(QLatin1String("reversal")) || low.contains(QLatin1String("underestim")))
        return QStringLiteral("status_reversal");
    if (low.contains(QLatin1String("secret")) || low.contains(QLatin1String("twist")) || low.contains(QLatin1String("reveal")))
        return QStringLiteral("secret_revelation");
    if (low.contains(QLatin1String("identity")) || low.contains(QLatin1String("hidden")))
        return QStringLiteral("hidden_identity");
    if (low.contains(QLatin1String("recog")) || low.contains(QLatin1String("merit")))
        return QStringLiteral("social_recognition");
    if (low.contains(QLatin1String("unfair")) || low.contains(QLatin1String("betray")))
        return QStringLiteral("injustice");
    if (low.contains(QLatin1String("forbid")) || low.contains(QLatin1String("desire")))
        return QStringLiteral("forbidden_desire");
    if (low.contains(QLatin1String("cliff")))
        return QStringLiteral("cliffhanger");
    if (low.contains(QLatin1String("reveng")) || low.contains(QLatin1String("justic")))
        return QStringLiteral("revenge");
    return {};
}

VideoStoryTemplate::TemplateClipProportions VideoStoryTemplate::computeWorld3dProportions() const
{
    TemplateClipProportions out;
    double dialSec = 0.0;
    double silentEmoSec = 0.0;
    double envDetailSec = 0.0;
    double otherActSec = 0.0;

    for (const auto &sc : scenes)
    {
        for (const auto &sub : sc.subscenes)
        {
            const double d = qMax(0.1, sub.durationSec());
            const bool isSilent = sub.transcript.trimmed().isEmpty()
                || sub.speechKind.compare(QStringLiteral("Silent / Music only"), Qt::CaseInsensitive) == 0;
            if (!isSilent)
            {
                dialSec += d;
            }
            else
            {
                const QString vk = sub.viewKind.toLower();
                const QString sk = sub.sceneKind.toLower();
                if (vk.contains(QLatin1String("insert")) || vk.contains(QLatin1String("detail"))
                    || vk.contains(QLatin1String("wide")) || vk.contains(QLatin1String("establish"))
                    || sk.contains(QLatin1String("product")) || sk.contains(QLatin1String("b-roll")))
                {
                    envDetailSec += d;
                }
                else if (sk.contains(QLatin1String("reaction")) || vk.contains(QLatin1String("close")))
                {
                    silentEmoSec += d;
                }
                else
                {
                    otherActSec += d;
                }
            }
        }
    }

    const double total = dialSec + silentEmoSec + envDetailSec + otherActSec;
    if (total <= 0.1)
    {
        return out;
    }

    // Round cleanly to integer percentages summing to 100.
    int vals[4] = {
        int(std::lround(100.0 * dialSec / total)),
        int(std::lround(100.0 * silentEmoSec / total)),
        int(std::lround(100.0 * envDetailSec / total)),
        int(std::lround(100.0 * otherActSec / total))
    };
    int sum = vals[0] + vals[1] + vals[2] + vals[3];
    while (sum != 100)
    {
        int bestIdx = 0;
        for (int i = 1; i < 4; ++i)
        {
            if (sum > 100 ? (vals[i] > vals[bestIdx]) : (vals[i] < vals[bestIdx]))
            {
                bestIdx = i;
            }
        }
        vals[bestIdx] += (sum > 100) ? -1 : 1;
        sum = vals[0] + vals[1] + vals[2] + vals[3];
    }
    out.dialoguePct = qMax(0, vals[0]);
    out.silentEmotionPct = qMax(0, vals[1]);
    out.environmentDetailPct = qMax(0, vals[2]);
    out.otherActionPct = qMax(0, vals[3]);
    const int fixSum = out.dialoguePct + out.silentEmotionPct + out.environmentDetailPct + out.otherActionPct;
    if (fixSum != 100)
    {
        out.dialoguePct += (100 - fixSum);
    }
    // Continuous subtitle-only transcripts (e.g. YouTube transcript panels with back-to-back cues)
    // report 0s of silent gaps; fall back to a balanced visual mix instead of 100%/0%/0%/0%.
    if (inputMode == QLatin1String("subtitles_only") && out.dialoguePct >= 95)
    {
        out.dialoguePct = 75;
        out.silentEmotionPct = 10;
        out.environmentDetailPct = 10;
        out.otherActionPct = 5;
    }
    return out;
}

int VideoStoryTemplate::effectiveSuggestedPartCount() const
{
    int maxScenePart = 1;
    for (const auto &sc : scenes)
    {
        maxScenePart = qMax(maxScenePart, sc.partNumber);
    }
    if (suggestedPartCount > 1)
    {
        return qBound(1, qMax(suggestedPartCount, maxScenePart), 60);
    }
    if (maxScenePart > 1)
    {
        return qBound(1, maxScenePart, 60);
    }
    if (durationSec >= 180.0)
    {
        return qBound(1, int(std::lround(durationSec / 90.0)), 60);
    }
    return 1;
}

QString VideoStoryTemplate::buildWorld3dStoryDnaBrief(int overridePartCount, int overrideTargetSec) const
{
    const int sourceSec = qMax(15, int(std::lround(durationSec)));
    const int totalSec = overrideTargetSec >= 15 ? overrideTargetSec : sourceSec;
    const int parts = overridePartCount > 0 ? qBound(1, overridePartCount, 60) : effectiveSuggestedPartCount();
    const TemplateClipProportions props = computeWorld3dProportions();
    const double timeScale = double(totalSec) / double(qMax(1, sourceSec));
    const bool compressed = (totalSec < int(std::lround(sourceSec * 0.72)));

    QStringList lines;
    lines << QStringLiteral("STORY DNA TEMPLATE (PRIMARY STRUCTURAL BLUEPRINT — FOLLOW THIS OPENING STYLE, EMOTIONAL ARC & PACING FOR THE NEW USER IDEA; NEVER COPY CONCRETE SOURCE PROPS/PLOTS/NAMES/TIMES):");
    if (compressed)
    {
        lines << QStringLiteral("- Target total length: ~%1 seconds (%2), structured into %3 part(s) (proportionally distilled from a %4s source arc — let the core dramatic beats breathe in full scenes instead of cramming every micro-beat into rushed summaries).")
                     .arg(totalSec)
                     .arg(SrtParser::formatCompactTimestamp(totalSec))
                     .arg(parts)
                     .arg(sourceSec);
    }
    else
    {
        lines << QStringLiteral("- Target total length: ~%1 seconds (%2), structured into %3 part(s).")
                     .arg(totalSec)
                     .arg(SrtParser::formatCompactTimestamp(totalSec))
                     .arg(parts);
    }
    lines << QStringLiteral("- ZERO SOURCE-PROP LEAKAGE (CRITICAL): Treat every noun, event, or example in the DNA notes below as a PURELY ABSTRACT emotional function. NEVER borrow concrete source objects, venues, clock times, or incidents (such as a stolen seat/chair/place card, missed birthdays, given-away heirloom, courthouse oath, black card, five-o'clock deadline, or boarding pass) unless the USER IDEA itself explicitly asks for them.");
    const QString need = normalizeSocialNeedId(socialNeedId);
    const QString mech = normalizeNarrativeMechanismId(narrativeMechanismId);
    if (!need.isEmpty() || !mech.isEmpty())
    {
        lines << QStringLiteral("- Psychological core: Social Need=%1 | Narrative Mechanism=%2.")
                     .arg(need.isEmpty() ? QStringLiteral("significance") : need,
                          mech.isEmpty() ? QStringLiteral("status_reversal") : mech);
    }
    if (!emotionalArcSummary.trimmed().isEmpty())
    {
        lines << QStringLiteral("- Emotional arc: %1").arg(emotionalArcSummary.trimmed());
    }
    if (!hookMechanic.trimmed().isEmpty())
    {
        lines << QStringLiteral("- Opening hook mechanic (0-15s): %1").arg(hookMechanic.trimmed());
    }
    if (!escalationPattern.trimmed().isEmpty())
    {
        lines << QStringLiteral("- Cost & hope escalation cadence: %1").arg(escalationPattern.trimmed());
    }
    if (!cliffhangerPattern.trimmed().isEmpty())
    {
        lines << QStringLiteral("- Turning point / part-ending mechanic: %1").arg(cliffhangerPattern.trimmed());
    }
    if (hasColdOpenPreview || !coldOpenPreviewPattern.trimmed().isEmpty())
    {
        lines << QStringLiteral("- Flash-forward cold-open preview: YES (opens with a later intense scene%1; true chronological beginning at %2s).")
                     .arg(coldOpenReplayEndSec > coldOpenReplayStartSec
                              ? QStringLiteral(" replaying at %1s-%2s")
                                    .arg(coldOpenReplayStartSec, 0, 'f', 1)
                                    .arg(coldOpenReplayEndSec, 0, 'f', 1)
                              : QString{},
                          QString::number(trueBeginSec, 'f', 1));
        if (!coldOpenPreviewPattern.trimmed().isEmpty())
        {
            lines << QStringLiteral("- Cold-open preview formula: %1").arg(coldOpenPreviewPattern.trimmed());
        }
    }
    if (!intensePreviewCandidates.isEmpty())
    {
        lines << QStringLiteral("- Intense preview begin candidates: %1").arg(intensePreviewCandidates.join(QStringLiteral(" | ")));
    }
    lines << QStringLiteral("- Measured shot mix: %1% dialogue, %2% silent emotion, %3% environment/detail, %4% silent action.")
                 .arg(props.dialoguePct)
                 .arg(props.silentEmotionPct)
                 .arg(props.environmentDetailPct)
                 .arg(props.otherActionPct);

    if (!scenes.isEmpty())
    {
        lines << QStringLiteral("- Abstract beat skeleton (%1 macro scenes — adapt every beat to the NEW user idea):").arg(scenes.size());
        const int maxListed = qMin(scenes.size(), 24);
        for (int i = 0; i < maxListed; ++i)
        {
            const auto &sc = scenes[i];
            int speechBeats = 0;
            int silentBeats = 0;
            QStringList shotKinds;
            for (const auto &sub : sc.subscenes)
            {
                const bool isSilent = sub.transcript.trimmed().isEmpty()
                    || sub.speechKind.compare(QStringLiteral("Silent / Music only"), Qt::CaseInsensitive) == 0;
                if (isSilent) ++silentBeats;
                else ++speechBeats;
                if (!sub.viewKind.isEmpty() && !shotKinds.contains(sub.viewKind) && shotKinds.size() < 3)
                {
                    shotKinds << sub.viewKind;
                }
            }
            const double scaledStart = sc.startSec * timeScale;
            const double scaledEnd = sc.endSec * timeScale;
            const int mappedPart = (parts <= 1)
                ? 1
                : qBound(1,
                         (!compressed && sc.partNumber > 1 && sc.partNumber <= parts)
                             ? sc.partNumber
                             : (1 + int(std::floor((sc.startSec / qMax(1.0, durationSec)) * parts))),
                         parts);
            QString beatLine = QStringLiteral("  %1 [Part %2 | %3-%4 (%5s)] %6 | Goal: %7 | %8 spoken + %9 silent beat(s)")
                .arg(sc.id.isEmpty() ? QStringLiteral("S%1").arg(i + 1, 2, 10, QLatin1Char('0')) : sc.id)
                .arg(mappedPart)
                .arg(SrtParser::formatCompactTimestamp(scaledStart),
                     SrtParser::formatCompactTimestamp(scaledEnd),
                     QString::number(qMax(1.0, scaledEnd - scaledStart), 'f', 1),
                     sc.sceneKind.isEmpty() ? QStringLiteral("Beat") : sc.sceneKind,
                     sc.emotionalGoal.isEmpty() ? QStringLiteral("Tension") : sc.emotionalGoal)
                .arg(speechBeats)
                .arg(silentBeats);
            if (!shotKinds.isEmpty())
            {
                beatLine += QStringLiteral(" | Shots: %1").arg(shotKinds.join(QStringLiteral(", ")));
            }
            if (!sc.emotionalGoalNote.trimmed().isEmpty())
            {
                beatLine += QStringLiteral(" | Why it works: %1").arg(sc.emotionalGoalNote.trimmed());
            }
            lines << beatLine;
        }
        if (scenes.size() > maxListed)
        {
            lines << QStringLiteral("  … (%1 additional beats following the same escalating cadence to %2s)")
                         .arg(scenes.size() - maxListed)
                         .arg(totalSec);
        }
    }

    return lines.join(QLatin1Char('\n'));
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
    const QString resolvedMode = !inputMode.trimmed().isEmpty()
        ? inputMode.trimmed()
        : (sourceVideoPath.trimmed().isEmpty() ? QStringLiteral("subtitles_only") : QStringLiteral("video"));
    return QJsonObject{
        {QStringLiteral("schemaVersion"), schemaVersion},
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("createdAtIso"), createdAtIso},
        {QStringLiteral("updatedAtIso"), updatedAtIso},
        {QStringLiteral("sourceVideoPath"), sourceVideoPath},
        {QStringLiteral("sourceUrl"), sourceUrl},
        {QStringLiteral("inputMode"), resolvedMode},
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
        {QStringLiteral("socialNeedId"), socialNeedId},
        {QStringLiteral("narrativeMechanismId"), narrativeMechanismId},
        {QStringLiteral("hookMechanic"), hookMechanic},
        {QStringLiteral("escalationPattern"), escalationPattern},
        {QStringLiteral("cliffhangerPattern"), cliffhangerPattern},
        {QStringLiteral("suggestedPartCount"), qMax(1, suggestedPartCount)},
        {QStringLiteral("hasColdOpenPreview"), hasColdOpenPreview},
        {QStringLiteral("trueBeginSec"), trueBeginSec},
        {QStringLiteral("coldOpenReplayStartSec"), coldOpenReplayStartSec},
        {QStringLiteral("coldOpenReplayEndSec"), coldOpenReplayEndSec},
        {QStringLiteral("coldOpenPreviewPattern"), coldOpenPreviewPattern},
        {QStringLiteral("intensePreviewCandidates"), QJsonArray::fromStringList(intensePreviewCandidates)},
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
    tpl.sourceUrl = obj.value(QStringLiteral("sourceUrl")).toString().trimmed();
    tpl.inputMode = obj.value(QStringLiteral("inputMode")).toString().trimmed();
    if (tpl.inputMode.isEmpty())
    {
        tpl.inputMode = tpl.sourceVideoPath.trimmed().isEmpty()
            ? QStringLiteral("subtitles_only")
            : QStringLiteral("video");
    }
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
    tpl.socialNeedId = normalizeSocialNeedId(obj.value(QStringLiteral("socialNeedId")).toString());
    tpl.narrativeMechanismId = normalizeNarrativeMechanismId(obj.value(QStringLiteral("narrativeMechanismId")).toString());
    tpl.hookMechanic = obj.value(QStringLiteral("hookMechanic")).toString().trimmed();
    tpl.escalationPattern = obj.value(QStringLiteral("escalationPattern")).toString().trimmed();
    tpl.cliffhangerPattern = obj.value(QStringLiteral("cliffhangerPattern")).toString().trimmed();
    tpl.suggestedPartCount = qBound(1, obj.value(QStringLiteral("suggestedPartCount")).toInt(1), 60);
    tpl.hasColdOpenPreview = obj.value(QStringLiteral("hasColdOpenPreview")).toBool(false);
    tpl.trueBeginSec = qMax(0.0, obj.value(QStringLiteral("trueBeginSec")).toDouble(0.0));
    tpl.coldOpenReplayStartSec = qMax(0.0, obj.value(QStringLiteral("coldOpenReplayStartSec")).toDouble(0.0));
    tpl.coldOpenReplayEndSec = qMax(0.0, obj.value(QStringLiteral("coldOpenReplayEndSec")).toDouble(0.0));
    tpl.coldOpenPreviewPattern = obj.value(QStringLiteral("coldOpenPreviewPattern")).toString().trimmed();
    for (const auto &v : obj.value(QStringLiteral("intensePreviewCandidates")).toArray())
    {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty()) tpl.intensePreviewCandidates.append(s);
    }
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
