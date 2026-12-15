#pragma once

#include <QCoro/QCoroTask>
#include <QDir>
#include <QJsonArray>

namespace Storytelling
{
// Creates a local, disposable preview and annotates the board with measured reading times.
QCoro::Task<QString> renderRoughCut(QDir folder, int part, QJsonArray &rows, QString language,
                                   const bool &cancelled);
}
