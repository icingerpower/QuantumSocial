#include "DialogStoryGeneration.h"

#include "WidgetStoryStudio.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

DialogStoryGeneration::DialogStoryGeneration(const QString &projectDir,
                                             const QList<AbstractCli *> &availableClis,
                                             TableGenerationSettings *generationSettings,
                                             ResearchStore *researchStore,
                                             QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Pradize AI Story Video Studio (Human-in-the-Loop)"));
    resize(1280, 900);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    m_studio = new WidgetStoryStudio(availableClis, generationSettings, researchStore, this);
    m_studio->setProjectDir(projectDir);
    connect(m_studio, &WidgetStoryStudio::assembledVideoReady,
            this, &DialogStoryGeneration::assembledVideoReady);
    root->addWidget(m_studio, 1);

    auto *bottomRow = new QHBoxLayout;
    bottomRow->addStretch();
    auto *btnClose = new QPushButton(tr("Save && Close"), this);
    connect(btnClose, &QPushButton::clicked, this, [this]() {
        m_studio->saveManifestNow();
        m_studio->stopPlayback();
        accept();
    });
    bottomRow->addWidget(btnClose);
    root->addLayout(bottomRow);
}

void DialogStoryGeneration::loadState(const Storytelling::StoryProductionState &state)
{
    if (m_studio)
    {
        m_studio->loadState(state);
    }
}

Storytelling::StoryProductionState DialogStoryGeneration::currentState() const
{
    return m_studio ? m_studio->currentState() : Storytelling::StoryProductionState{};
}

void DialogStoryGeneration::openProductionPatchTab(const QString &existingVideoPath)
{
    if (m_studio)
    {
        m_studio->openProductionPatchTab(existingVideoPath);
    }
}
