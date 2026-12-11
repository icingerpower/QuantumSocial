#ifndef STORYPLANNER_H
#define STORYPLANNER_H

#include "StorySchemas.h"

#include <QCoro/QCoroTask>
#include <QString>
#include <functional>

class AbstractCli;

namespace Storytelling
{

class StoryPlanner
{
public:
    using LogFn = std::function<void(const QString &)>;
    using ProgressFn = std::function<void(int current, int total, const QString &stageLabel)>;

    // Builds a clean, editable baseline shot plan for any template without requiring an LLM call.
    static void buildFallbackPlan(StoryProductionState &state);

    // Uses the AI CLI to write a grounded story script, Production Bible, and per-shot Google Flow
    // contracts (optionally via Competing Writers), then scores it with an independent Blind Story Jury
    // and runs 1 targeted revision pass if the score is below 75/100.
    static QCoro::Task<bool> planAndScoreStory(StoryProductionState &state,
                                               AbstractCli *plannerCli,
                                               const QString &workingDir,
                                               LogFn log = {},
                                               ProgressFn onProgress = {});
};

} // namespace Storytelling

#endif // STORYPLANNER_H
