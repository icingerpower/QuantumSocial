// Export actual production shots without opening the GUI or modifying a project.
#include "model/world3d/World3dStage.h"

#include <QFile>
#include <QJsonDocument>

int main(int argc, char **argv)
{
    QFile file;
    file.open(stdout, QIODevice::WriteOnly);
    if (argc == 2 && QByteArray(argv[1]) == "--prompt")
    {
        QFile input;
        input.open(stdin, QIODevice::ReadOnly);
        file.write(World3d::designPrompt(QJsonDocument::fromJson(input.readAll()).array()).toUtf8());
        return 0;
    }
    World3d::World3dProductionState state;
    if (argc < 2 || !World3d::World3dProductionState::loadFromFile(QString::fromLocal8Bit(argv[1]), &state)
        || state.scenes.isEmpty()) return 1;
    World3d::prepareStage(state);
    QJsonObject models;
    if (argc == 3)
    {
        QFile input(QString::fromLocal8Bit(argv[2]));
        if (!input.open(QIODevice::ReadOnly)) return 3;
        models = QJsonDocument::fromJson(input.readAll()).object();
    }
    for (const auto &scene : std::as_const(state.scenes))
    {
        auto brief = World3d::designBrief(state, scene);
        const auto id = brief["id"].toString();
        if (models.value("redesigned").toArray().contains(id)) brief["feedback"] = "Review";
        World3d::applyDesign(state, brief, models.value(id).toArray());
    }
    QJsonArray rows;
    for (const auto &scene : std::as_const(state.scenes))
    {
        const auto *location = state.findLocation(scene.locationId);
        if (!location) return 2;
        auto payload = World3d::stageShot(state, scene);
        payload["brief"] = World3d::designBrief(state, scene);
        payload["needsDesign"] = World3d::needsDesign(payload, scene);
        payload["location"] = location->toJson();
        payload["scene"] = scene.toJson();
        payload["styleId"] = state.config.styleId;
        rows.append(payload);
    }
    file.write(QJsonDocument(rows).toJson(QJsonDocument::Compact));
}
