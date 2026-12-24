#include "World3dStage.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <utility>

namespace World3d
{
namespace
{
bool matches(const QString &text, const QString &pattern)
{
    return text.contains(QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption));
}

QJsonObject buildSet(const World3dLocation &location, const QJsonObject &spec)
{
    const QString text = location.id + ' ' + location.name + ' ' + location.description;
    const QByteArray hash = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256);
    const int seed = hash.left(3).toHex().toInt(nullptr, 16);
    const bool warm = matches(location.lightingMood + spec["lightingStyle"].toString(), "golden|warm|sunset");
    QString type = "residence";
    if (matches(text, "courtroom|hearing room|judge.s|chambers"))
        type = "court";
    else if (matches(text, "office|firm|library|conference"))
        type = "office";
    else if (matches(text, "hallway|corridor"))
        type = "hall";
    const auto layout = spec["layouts"].toObject().value(location.id).toObject();
    const auto kind = layout["type"].toString();
    if (QStringList{"court", "office", "residence", "hall"}.contains(kind)) type = kind;
    QString wood = matches(spec["worldPalette"].toString(), "dark|cool|slate") ? "#513025" : "#805037";
    if (matches(layout["wood"].toString(), "^#[0-9a-f]{6}$")) wood = layout["wood"].toString();
    const double tableX = qBound(-1., layout["tableX"].toDouble(), 1.);
    const double depth = qBound(1., layout["depth"].toDouble(1.12), 2.);
    const double doorX = qBound(1.3, layout["doorX"].toDouble(1.65 + (seed % 8) * .1), 2.8);
    QJsonObject result{{"seed", seed}, {"type", type}, {"warm", warm}, {"wood", wood},
                       {"doorX", doorX}, {"table", QJsonArray{tableX, .82, -depth}},
                       {"document", type == "court" ? "SWORN AFFIDAVIT" : "AGREEMENT"}};
    for (const QString &field : {"document", "phoneTitle", "phoneText"})
        if (!layout[field].toString().isEmpty()) result.insert(field, layout[field]);
    if (layout["lines"].isArray()) result.insert("lines", layout["lines"]);
    QJsonArray furnishings = layout["furnishings"].toArray();
    if (furnishings.isEmpty())
    {
        const auto description = text + ' ' + location.keyProps.join(' ');
        if (matches(description, "sofa|bench|couch|seating"))
            furnishings.append(QJsonObject{{"item", "bench"}, {"x", -1.35}, {"z", -2.46}});
        if (matches(description, "plant|fern|greenery"))
            furnishings.append(QJsonObject{{"item", "plant"}, {"x", 3.15}, {"z", -1.9}});
        if (matches(description, "rug|carpet"))
            furnishings.append(QJsonObject{{"item", "rug"}, {"x", 0}, {"z", 0}});
    }
    if (!furnishings.isEmpty()) result.insert("furnishings", furnishings);
    return result;
}

QString movement(const World3dScene &scene)
{
    const QString action = scene.actionSummary;
    if (matches(action, "walks|paces|steps (forward|into|toward)|enters|approaches"))
        return "Walk";
    if (matches(action, "on the phone|mid-call|phone (to|against|at) (his|her) ear|answers the call"))
        return "Phone";
    if (matches(action, "shrug")) return "Shrug";
    if (matches(action, "accuses|angrily|argues|demands|points at")) return "Argue";
    if (matches(action, "ponders|considers|chin in")) return "Think";
    if (matches(action, "confidence|confident|assertive|arms crossed")) return "Confident";
    return scene.dialogueText.isEmpty() ? "Idle" : "Talk";
}
}

void prepareStage(World3dProductionState &state)
{
    auto &spec = state.world3dSceneSpec;
    QJsonObject cast = spec["cast"].toObject();
    QJsonObject sets = spec["sets"].toObject();
    QMap<QString, int> counts;
    for (const auto &actor : std::as_const(state.characters))
    {
        if (cast.contains(actor.id))
            counts[actor.gender] = qMax(counts[actor.gender], cast[actor.id].toInt() + 1);
    }
    for (const auto &actor : std::as_const(state.characters))
    {
        if (!cast.contains(actor.id))
            cast.insert(actor.id, counts[actor.gender]++);
    }
    for (const auto &location : state.locations)
    {
        if (!sets.contains(location.id))
            sets.insert(location.id, buildSet(location, spec));
    }
    // Assign floor marks once per location in appearance order. Reverse shots often
    // reverse characterIds, so the order of the current shot cannot define the axis.
    auto place = [&](const World3dScene &scene) {
        QJsonObject set = sets.value(scene.locationId).toObject();
        if (set.isEmpty())
            set = buildSet(World3dLocation{}, spec);
        QJsonObject marks = set["marks"].toObject();
        QStringList ids = scene.characterIds;
        if (!scene.speakerId.isEmpty()) ids << scene.speakerId;
        if (ids.isEmpty() && scene.hasPeople && !state.characters.isEmpty())
            ids << state.characters.first().id;
        for (const QString &id : ids)
        {
            if (marks.contains(id) || !cast.contains(id)) continue;
            const int n = marks.size();
            const double x = (n % 2 ? 1 : -1) * (.53 + .77 * (n / 2));
            marks.insert(id, QJsonArray{x, 0, n < 2 ? 0 : -.36});
        }
        set.insert("marks", marks);
        sets.insert(scene.locationId, set);
    };
    for (const auto &scene : std::as_const(state.scenes)) place(scene);
    for (const auto &variant : std::as_const(state.beginVariants))
        for (const auto &scene : variant.scenes) place(scene);
    // Resolve the timeline once. An isolated rerender must start in precisely the
    // state it would have inherited when playing the prior shots in sequence.
    QJsonObject blocking;
    auto sequence = [&](const QList<World3dScene> &scenes) {
        QMap<QString, QJsonObject> positions;
        QSet<QString> unlocked;
        QMap<QString, QString> phoneHolder;
        for (const auto &scene : scenes)
        {
            const QString location = scene.locationId;
            if (!positions.contains(location))
                positions[location] = sets.value(location).toObject()["marks"].toObject();
            auto &marks = positions[location];
            QJsonObject cues;
            if (unlocked.contains(location)) cues.insert("unlocked", true);
            if (matches(scene.actionSummary, "unlocks|deadbolt.*(turn|rotat|retract)"))
                unlocked.insert(location);
            const auto who = scene.speakerId.isEmpty() ? scene.characterIds.value(0) : scene.speakerId;
            const auto motion = movement(scene);
            if (motion == "Phone" && !who.isEmpty()) phoneHolder.insert(location, who);
            if (matches(scene.actionSummary, "hangs up|ends (the |her |his )?call|"
                        "(puts|sets|places|leaves|lays).*phone|phone.*(counter|desk|table)"))
                phoneHolder.remove(location);
            if (phoneHolder.contains(location)) cues.insert("phoneHolder", phoneHolder.value(location));
            if (motion == "Walk")
            {
                auto start = marks.value(who).toArray();
                if (start.size() == 3)
                {
                    auto end = start;
                    if (matches(scene.actionSummary, "enters|steps into"))
                    {
                        start = QJsonArray{sets.value(location).toObject()["doorX"], 0, -2.35};
                    }
                    else
                    {
                        end[0] = start[0].toDouble() * .76;
                        end[2] = start[2].toDouble() > .25 ? 0. : .49;
                    }
                    marks.insert(who, end);
                    cues.insert("from", start);
                }
            }
            if (marks != sets.value(location).toObject()["marks"].toObject()) cues.insert("marks", marks);
            if (!cues.isEmpty()) blocking.insert(scene.sceneId, cues);
        }
    };
    sequence(state.scenes);
    for (int v = 1; v < state.beginVariants.size(); ++v) sequence(state.beginVariants[v].scenes);
    spec.insert("blocking", blocking);
    spec.insert("cast", cast);
    spec.insert("sets", sets);
}

QJsonObject stageShot(const World3dProductionState &state, const World3dScene &scene)
{
    const auto &spec = state.world3dSceneSpec;
    auto set = spec["sets"].toObject()[scene.locationId].toObject();
    const auto cues = spec["blocking"].toObject()[scene.sceneId].toObject();
    if (cues.contains("marks")) set.insert("marks", cues["marks"]);
    if (cues.contains("unlocked")) set.insert("unlocked", true);
    if (cues.contains("phoneHolder")) set.insert("phoneHolder", cues["phoneHolder"]);
    const auto marks = set["marks"].toObject();
    const auto cast = spec["cast"].toObject();
    const QString camera = scene.cameraShot;
    const int index = qMax(0, scene.orderIndex);
    QStringList ids;
    if (scene.hasPeople)
    {
        if (marks.contains(scene.speakerId)) ids << scene.speakerId;
        for (const QString &id : scene.characterIds)
            if (marks.contains(id) && !ids.contains(id)) ids << id;
        if (ids.isEmpty() && !marks.isEmpty()) ids << marks.keys().first();
    }
    const QString focus = ids.value(0);
    const QString listener = marks.contains(scene.listenerId) && scene.listenerId != focus
        ? scene.listenerId : ids.value(1);
    const bool wide = matches(camera, "two.shot|wide|full shot|establishing|master shot");
    const bool shoulder = !wide && !listener.isEmpty() && matches(camera, "shoulder|\\bOTS\\b");
    if (shoulder && !ids.contains(listener)) ids << listener;
    QString size = "medium";
    if (wide) size = "wide";
    else if (matches(camera, "tight|extreme|\\bECU\\b")) size = "tight";
    else if (matches(camera, "close|portrait|\\bCU\\b")) size = "close";
    if (!wide && !shoulder && size != "medium" && !ids.isEmpty()) ids = {focus};
    const QString action = scene.actionSummary + ' ' + scene.visualDescription;
    QString detail = "document";
    if (matches(action, "door|deadbolt|lock turns|hallway")) detail = "lock";
    else if (matches(action, "phone|screen|message")) detail = "phone";
    else if (matches(action, "keyring|keys")) detail = "keys";
    double angle = .76 + (index % 4) * .11;
    if (matches(camera, "profile|side angle")) angle = .31;
    if (matches(camera, "three.quarter")) angle = .88;
    const bool locked = matches(camera, "static|locked") ||
        (camera.isEmpty() && matches(spec["cameraStyle"].toString(), "static|locked"));
    QJsonObject shot{{"focus", focus}, {"listener", listener}, {"size", size}, {"index", index},
                     {"angle", angle}, {"static", locked}, {"shoulder", shoulder}, {"detail", detail},
                     {"high", matches(camera, "high.angle|overhead")}, {"low", matches(camera, "low.angle")},
                     {"pull", matches(camera, "pull|backward")}, {"move", movement(scene)}};
    if (cues.contains("from")) shot.insert("from", cues["from"]);
    if (detail == "lock" && !scene.hasPeople && !matches(action, "turn|unlock|rotat|retract"))
        shot.insert("stillLock", true);
    QJsonArray actors;
    for (const QString &id : ids)
    {
        if (const auto *person = state.findCharacter(id))
        {
            auto actor = person->toJson();
            actor.insert("modelIndex", cast[id]);
            actor.insert("lookAt", id == focus ? listener : focus);
            actors.append(actor);
        }
    }
    return {{"set", set}, {"shot", shot}, {"characters", actors}};
}

QString renderRevision(const World3dProductionState &state, const World3dScene &scene)
{
    QJsonObject inputs = stageShot(state, scene);
    if (const auto *location = state.findLocation(scene.locationId))
        inputs.insert("location", location->toJson());
    inputs.insert("renderer", 2);
    inputs.insert("style", state.config.styleId);
    inputs.insert("subtitles", state.config.addSubtitles);
    inputs.insert("duration", scene.targetDurationSec);
    inputs.insert("line", scene.dialogueText);
    inputs.insert("action", scene.actionSummary);
    inputs.insert("mood", scene.mood);
    inputs.insert("camera", scene.cameraShot);
    inputs.insert("visual", scene.visualDescription);
    const auto bytes = QJsonDocument(inputs).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
}
