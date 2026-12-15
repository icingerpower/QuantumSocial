#pragma once

#include "StorySchemas.h"
#include <QDir>

namespace Storytelling::Development
{
QDir productionDir(const QString &project, const StoryProductionState &state);
QString principles();
inline constexpr int minimumDramaSeconds = 300;
inline constexpr int dramaShotLimit = 30;
QString directing(bool longDrama = true);
double plannedSeconds(const StoryProductionState &state);
QString runtimeIssue(const StoryProductionState &state);
QString compact(const QJsonObject &obj);
bool writeObject(const QString &path, const QJsonObject &obj);
bool readScore(const QJsonObject &obj, ScriptScore &score);
bool passes(const ScriptScore &score);
QStringList validateArc(const QJsonObject &arc);
QStringList validatePart(const StoryProductionState &state, int part);
QList<UpgradeOverlayComposer::TextCue> timedSubtitles(const ShotContract &shot, const QString &caption,
                                                     double duration, double offset);
QStringList deliveryIssues(const StoryProductionState &state, int part);
int deliveryNumber(const QString &key);
QStringList saveIssues(const StoryProductionState &state, int part, const QString &path);
QString fingerprint(const StoryProductionState &state, int part);
QString deliveryKey(int part);
QJsonObject chapter(const StoryProductionState &state, int part);
QString feedback(const QString &workspace);
}
