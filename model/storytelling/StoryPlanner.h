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
    using ReviewStoryFn = std::function<bool(const QString &title, const QString &story)>;
    using ProgressFn = std::function<void(int current, int total, const QString &stageLabel)>;

    // Builds a clean, editable baseline shot plan for any template without requiring an LLM call.
    static void buildFallbackPlan(StoryProductionState &state);

    // Automatic production accepts only reviewed plans. Failed drafts remain in the
    // planning directory and never replace the active production.
    static QCoro::Task<bool> planAndScoreStory(StoryProductionState &state,
                                               AbstractCli *plannerCli,
                                               const QString &workingDir,
                                               LogFn log = {},
                                               ProgressFn onProgress = {},
                                               const QList<FeaturedProduct> &catalogCandidates = {},
                                               AbstractCli *critic = nullptr,
                                               std::function<bool()> cancelled = {},
                                               ReviewStoryFn reviewStory = {},
                                               QJsonObject approvedDraft = {},
                                               bool resumeUnfinished = false);

    static QJsonObject savedDramaDraft(const StoryProductionState &state, const QString &workingDir);

    // Helper: applies AI-returned selectedProductIds (or smart diverse fallback: 1 anchor brand + Pradize pieces)
    // from catalogCandidates into state.bible.featuredProducts.
    static void applyCatalogAutoSelection(StoryProductionState &state,
                                          const QList<FeaturedProduct> &catalogCandidates,
                                          const QStringList &preferredIds = {});
};

} // namespace Storytelling

#endif // STORYPLANNER_H
