#pragma once

#include "World3dSchemas.h"

namespace World3d
{
void prepareStage(World3dProductionState &state);
QJsonObject designBrief(const World3dProductionState &state, const World3dScene &scene);
bool needsDesign(const QJsonObject &staging, const World3dScene &scene);
QString designPrompt(const QJsonArray &briefs);
bool applyDesign(World3dProductionState &state, const QJsonObject &brief, const QJsonArray &shapes);
QJsonObject stageShot(const World3dProductionState &state, const World3dScene &scene);
QString renderRevision(const World3dProductionState &state, const World3dScene &scene);
}
