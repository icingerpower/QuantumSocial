#include "DramaDirection.h"

#include <QRegularExpression>
#include <cmath>

namespace Storytelling::Direction
{
bool enabled(const StoryProductionState &state)
{
    return state.storyArc.value("directionVersion").toInt() >= 1;
}

QString rules()
{
    return QStringLiteral(R"RULES(
Production and emotional pacing, including every revision:
Keep the story purpose of each event and location. Protect the choice, joke, evidence or humiliation, never incidental choreography.
Hook us with an intimate action that reads on mute. Bring the disrupting person into a separate angle early.
One visible action, one speaker, at most TWO people total per shot including entrances. Static camera or one gentle push.
Choose isolated spaces against matte walls, fixed light, consistent geography. No extras, audience in view, transit, traffic,
moving scenery, mirrors, revolving doors, screens, playback images, UI or effects. Public pressure through off-camera sound
and one listener. Play memories or recordings as audio over a face. Imply transfers by cutting between prop states.
Cut to an embrace already settled. Add wardrobe graphics only in editing and leave first wears silent.
Use ordinary for first wear. If the same beat calls for a reaction, show it in a second angle after the card clears.
Budget enough story beats for each part and leave room for reaction shots. Keep speech under 10 seconds at 2.5 words/s.
On each turn name the cue, who perceives it and what observable change or choice follows. No anticipation.
Hold an ordinary change about 0.5s, surprise 1–1.5s, humiliation or romantic tension 1.5–3s, betrayal 2–4s,
a difficult decision 2–3s and a developing breakdown 3–5s. No frozen padding. Let the listener react under continued
off-camera speech AFTER the decisive word. Trim repeated exposition and travel first. Protect final words and cliffhangers.
)RULES");
}

// Inspect staging only. Dialogue, story summaries and the soundtrack are separate.
QString visualRisk(QString staging, bool controlledArrival)
{
    // Remove only the negated noun phrase, never an entire sentence that may
    // also contain a positive request for a moving background.
    static const QRegularExpression exclusions(
        R"(\b(?:no|never|avoid|exclude|excluding|without|zero|free of|do not|must not)\b[^,.;:\n]*?(?=[,.;:\n]|\b(?:but|while|instead|yet|then|as|with)\b|$))");
    // Parse the shape of an exclusion list. The nouns ("gestures", "props", ...)
    // are open-ended. A new clause, contrast or sentence must still be inspected.
    static const QString item = QStringLiteral(
        R"((?:(?:moving|visible|extra|busy|background|other|additional|new|door|camera|reflected|unwanted|unrelated|on-screen)\s+)*(?!(?:and|or|but|then|while|yet|instead|as|with|a|an|the)\b)[\p{L}-]+)");
    static const QRegularExpression lists(QStringLiteral(
        R"(\b(?:no|without|exclude|excluding|zero|avoid|free of)\s+%1(?:\s*(?:,\s*(?:and |or )?|\b(?:and|or)\s+)%1)+(?=[,.;:\n]|$))").arg(item));
    static const QRegularExpression sound(
        R"(\bon[- ]screen\b|\b(?:off[- ]?(?:screen|camera)|out of frame|unseen|distant sound of|sound of|audio only)\b[ :,-]*(?:an? |the )?(?:studio )?(?:audience|crowd|train|tram|traffic|subway|applause)?\b|\b(?:audience|crowd|train|tram|traffic|subway)\s+(?:(?:heard|cheers?|laughs?|applauds?|is|remains)\s+)*(?:off[- ]?(?:screen|camera)|audio only|unseen|out of frame)\b)");
    static const QRegularExpression hiddenDisplay(
        R"(\b(?:phone (?:display|screen)|screen) (?:is |stays |remains )?(?:hidden|out of view|face down)\b|\b(?:no|without|avoid|exclude) (?:an? )?[\w-]+,\s*screens?(?= (?:or|and)\b))");
    static const QRegularExpression unsafe(QStringLiteral(
        R"(\b(?:crowds?|crowded|commuters?|passengers?(?![- ](?:side|door|seat|window)\b)|passers[- ]?by|pedestrians?|extras|audience|background (?:people|faces|actors)|)"
        R"(busy (?:street|plaza|station)|traffic|subway|trams?|trains?|metro|moving (?:cars?|vehicles?|background)|)"
        R"((?:car|taxi|bus|vehicle) (?:pulls|draws|moves|passes|drives|arrives)|revolving doors?|mirrors?|moving reflections?|)"
        R"(recording plays overhead|recorded \w+ speaks directly to the lens|video[- ]in[- ]video|monitors?|televisions?|tv(?![- ]drama)|(?:giant |video |led |digital |wall |phone )displays?|)"
        R"(screens?(?![- ](?:left|right|direction|edge|center|centre))|billboards?|video wall|projection|)"
        R"(whip[- ]?pan|orbit|crane shot|tracking shot|handheld shake|time[- ]?lapse|montage|split[- ]screen|rapid cuts?|)"
        R"(group hug|(?:lifts?|spins?) (?:him|her(?! (?:eyes|eyeline|gaze|chin|head|eyebrows?|brows?|eyelids?|hands?|fingers?|arms?|wrists?|shoulders?|face|left (?:hand|arm|wrist)|right (?:hand|arm|wrist))\b)|the boy|the child)|(?:passes|hands|gives|slips|places|transfers) )"
        R"((?:him |her |\w+ )?(?:the |a |her |his )?ring|ring (?:handoff|exchange|transfer))\b)"));
    staging = staging.toLower().replace(hiddenDisplay, " ").replace(lists, " ").replace(exclusions, " ").replace(sound, " ");
    if (controlledArrival)
    {
        // Only a single, isolated approach. Other hazards still go through the normal checks.
        static const QRegularExpression arrival(R"(\b(?:car|vehicle|taxi) (?:arrives|pulls (?:up|in)|moves slowly|drives slowly)\b)");
        staging.replace(arrival, " ");
    }
    const auto match = unsafe.match(staging);
    return match.hasMatch() ? match.captured() : QString{};
}

void simplifyLocations(QJsonObject &treatment)
{
    auto bible = treatment.value("productionBible").toObject();
    auto locations = bible.value("locations").toArray();
    const QString light = "Steady soft light from camera left.";
    for (int i = 0; i < locations.size(); ++i)
    {
        auto loc = locations.at(i).toObject();
        const auto description = loc.value("name").toString() + ". " + loc.value("visualDescription").toString()
            + ". " + loc.value("description").toString();
        if (!visualRisk(description).isEmpty())
        {
            QString place = "Quiet stone entrance";
            if (description.contains("studio", Qt::CaseInsensitive)) place = "Isolated studio alcove";
            else if (description.contains("restaurant", Qt::CaseInsensitive)) place = "Private dining table";
            else if (description.contains("boutique", Qt::CaseInsensitive)) place = "Private fitting alcove";
            loc.insert("name", place);
            loc.insert("visualDescription", place + ", plain warm matte wall, clear space on the right, fixed background.");
        }
        if (!visualRisk(loc.value("lightingStyle").toString()).isEmpty()) loc.insert("lightingStyle", light);
        loc.remove("referenceImagePath");
        loc.remove("approved");
        locations.replace(i, loc);
    }
    bible.insert("locations", locations);
    for (const auto key : {"locationDescription", "lightingStyle", "continuityRules"})
        if (!visualRisk(bible.value(key).toString()).isEmpty())
            bible.insert(key, QStringLiteral("Use the matching quiet location reference. ") + light);
    treatment.insert("productionBible", bible);
}

double speechSeconds(const QString &line)
{
    const auto words = line.simplified().split(' ', Qt::SkipEmptyParts).size();
    return words ? 0.45 + words / 2.5 : 0.;
}

static double minimumHold(const QJsonObject &d)
{
    const auto kind = d.value("emotion").toString().toLower();
    if (kind == "breakdown") return 3.;
    if (kind == "betrayal" || kind == "decision") return 2.;
    if (kind == "humiliation" || kind == "romance") return 1.5;
    if (kind == "surprise") return 1.;
    return 0.5;
}

static double minimumDuration(const ShotContract &shot)
{
    const auto &d = shot.direction;
    const auto speech = speechSeconds(shot.spokenDialogue);
    const auto hold = qMax(minimumHold(d), d.value("holdSec").toDouble());
    if (d.value("timing") == "under" && speech > 0)
        return qMax(speech, d.value("cueSec").toDouble(speech) + hold);
    return speech + hold;
}

bool lite(const QString &model)
{
    return model.contains("Veo", Qt::CaseInsensitive) && model.contains("Lite", Qt::CaseInsensitive);
}

void budget(ShotContract &shot, const QString &model)
{
    auto &d = shot.direction;
    if (shot.cameraMotion.isEmpty()) shot.cameraMotion = "static";
    if (!d.contains("backgroundMotion")) d.insert("backgroundMotion", false);
    if (!d.contains("emotion")) d.insert("emotion", "ordinary");
    else d.insert("emotion", d.value("emotion").toString().trimmed().toLower());
    if (!d.contains("timing")) d.insert("timing", "after");
    d.insert("holdSec", qMax(minimumHold(d), d.value("holdSec").toDouble()));
    const auto needed = minimumDuration(shot);
    const double floor = shot.triggerUpgradeOverlay || !shot.spokenDialogue.isEmpty() ? 3. : 1.5;
    shot.targetEditDurationSec = qBound(floor, qMax(needed, shot.targetEditDurationSec), 10.);
    shot.generationDurationSec = qBound(shot.spokenDialogue.isEmpty() ? 4 : 6,
        qMax(shot.generationDurationSec, int(std::ceil(shot.targetEditDurationSec))), 10);
    if (lite(model))
    {
        // Flow maps odd requests down. Round up here and let validation
        // request another angle if even the longest take cannot fit.
        shot.generationDurationSec = qMin(8, shot.generationDurationSec + shot.generationDurationSec % 2);
        shot.targetEditDurationSec = qMin(shot.targetEditDurationSec, double(shot.generationDurationSec));
    }
}

QStringList issues(const ShotContract &shot)
{
    QStringList errors;
    const auto &d = shot.direction;
    static const QStringList emotions{"ordinary", "breakdown", "betrayal", "decision", "humiliation", "romance", "surprise"};
    if (!emotions.contains(d.value("emotion").toString("ordinary")))
        errors << "choose an acting category: " + emotions.join(", ");
    const auto timing = d.value("timing").toString("after");
    if (timing != "before" && timing != "under" && timing != "after")
        errors << "use timing before, under or after";
    const auto vehicle = d.value("vehicleAction").toString();
    if (!vehicle.isEmpty() && (shot.splitOrigin.isEmpty() || shot.cameraMotion != "static"
        || !d.value("enter").toArray().isEmpty() || shot.triggerUpgradeOverlay
        || (vehicle == "arrival" ? !shot.characterIds.isEmpty() || !shot.spokenDialogue.isEmpty()
                                 : vehicle != "exit" || shot.characterIds.size() != 1)))
        errors << "isolate the car stopping and the single actor stepping out in separate fixed shots";
    const auto motion = d.value("backgroundMotion");
    if (shot.characterIds.size() > 2 || d.value("atStart").toArray().size() + d.value("enter").toArray().size() > 2)
        errors << "split cast into angles with at most two people including entrances";
    if (motion.toBool() || (!motion.toString().isEmpty() && motion != "none" && motion != "static")
        || d.value("action").isArray() || d.value("actions").toArray().size() > 1 || d.value("speakers").toArray().size() > 1)
        errors << "use one action, one speaker and a still background";
    static const QRegularExpression camera(R"((?<!no )\b(?:pan|tilt|dolly out|slide|track|zoom out|handheld|swivel|rotate|pull back|crane|sweep)\b)");
    if (camera.match(shot.cameraMotion.toLower()).hasMatch())
        errors << "keep camera static or use one gentle push";
    const auto risk = visualRisk(QStringList{shot.startFramePrompt, shot.endFramePrompt, shot.videoPrompt,
        shot.cameraMotion, shot.mustPreserve, d.value("cause").toString(), d.value("action").toString(),
        d.value("change").toString(), d.value("actions").toArray().at(0).toString(),
        d.value("propStart").toString(), d.value("propEnd").toString()}.join('\n'), d.value("vehicleAction") == "arrival");
    if (!risk.isEmpty()) errors << "simplify visible staging (" + risk + "), use a quiet reverse angle";
    if (shot.generationDurationSec > 10 || shot.generationDurationSec < (shot.spokenDialogue.isEmpty() ? 4 : 6)
        || shot.targetEditDurationSec > shot.generationDurationSec
        || shot.targetEditDurationSec < (shot.triggerUpgradeOverlay || !shot.spokenDialogue.isEmpty() ? 3. : 1.5)
        || shot.targetEditDurationSec + 0.001 < minimumDuration(shot))
        errors << "reserve speech and reaction time, split off a silent reverse if necessary";
    if (!shot.spokenDialogue.isEmpty() && (shot.speakerMode == "off_camera" || shot.speakerMode == "speakerphone")
        && shot.characterIds.contains(shot.speakerId))
        errors << "keep the off-camera speaker out of the visible cast";
    if (minimumHold(d) > 0.5 && d.value("holdSec").toDouble() < minimumHold(d))
        errors << "protect the minimum reaction time for this emotional turn";
    if (minimumHold(d) > 0.5 && (!shot.characterIds.contains(d.value("listener").toString())
        || d.value("trigger").toString().trimmed().isEmpty() || d.value("change").toString().trimmed().isEmpty()))
        errors << "identify the visible listener, trigger and visible change";
    if (d.value("timing") == "under" && (d.value("cueSec").toDouble(-1) < 0
        || d.value("cueSec").toDouble() > speechSeconds(shot.spokenDialogue) || shot.spokenDialogue.isEmpty()))
        errors << "time the cue inside audible speech";
    if (shot.triggerUpgradeOverlay && (minimumHold(d) > 0.5 || !shot.spokenDialogue.isEmpty()))
        errors << "keep first wear silent and separate from emotional reveals";
    return errors;
}

QString performanceIssue(const ShotContract &shot, const QJsonObject &performance, double cut)
{
    if (minimumHold(shot.direction) <= 0.5) return {};
    const auto cue = performance.value("triggerSec").toDouble(-1);
    const auto reaction = performance.value("reactionSec").toDouble(-1);
    const auto end = performance.value("responseEndSec").toDouble(-1);
    // A speaker's smile may lead their own words slightly. Listeners still need a cause.
    const bool ownSmile = shot.direction.value("emotion") == "romance" && shot.direction.value("timing") == "under"
        && shot.speakerMode == "on_camera" && !shot.speakerId.isEmpty() && !shot.spokenDialogue.isEmpty()
        && shot.direction.value("listener") == shot.speakerId && performance.value("audioChecked").toBool();
    const double lead = ownSmile ? 0.45 : 0.12;
    if (cue >= 0 && reaction >= 0 && reaction + lead < cue)
        return QString("Reaction starts at %1s, before the cue at %2s. Keep the original expression until the cue.")
            .arg(reaction, 0, 'f', 2).arg(cue, 0, 'f', 2);
    if (!performance.value("visible").toBool() || !performance.value("complete").toBool()
        || cue < 0 || reaction < 0 || end < reaction)
        return "Show the listener's face and complete the change of expression.";
    const double hold = qMax(minimumHold(shot.direction), shot.direction.value("holdSec").toDouble());
    if (end > cut + 0.05 || end - reaction + 0.2 < hold)
        return "Leave time after the cue to see the response and decision before cutting.";
    return {};
}
}
