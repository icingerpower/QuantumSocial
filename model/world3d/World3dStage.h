#pragma once

#include "World3dSchemas.h"

namespace World3d
{
void prepareStage(World3dProductionState &state);
QJsonObject stageShot(const World3dProductionState &state, const World3dScene &scene);
QString renderRevision(const World3dProductionState &state, const World3dScene &scene);
}
