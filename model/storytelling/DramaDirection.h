#pragma once

#include "StorySchemas.h"

namespace Storytelling::Direction
{
bool enabled(const StoryProductionState &state);
QString rules();
QString visualRisk(QString staging, bool controlledArrival = false);
void simplifyLocations(QJsonObject &treatment);
double speechSeconds(const QString &line);
bool lite(const QString &model);
void budget(ShotContract &shot, const QString &model = {});
QStringList issues(const ShotContract &shot);
QString performanceIssue(const ShotContract &shot, const QJsonObject &performance, double cut);
}
