#include "MainWindow.h"
#include "./ui_MainWindow.h"
#include "panes/PaneAccounts.h"
#include "panes/PaneGeneration.h"
#include "panes/PaneInspiration.h"
#include "panes/PaneProducts.h"
#include "panes/PanePublishing.h"
#include "panes/PaneResearch.h"
#include "panes/PaneVideoStoryTemplate.h"
#include "panes/PaneWorkflow.h"
#include "model/research/ProductVideoIndex.h"
#include "model/research/ResearchStore.h"
#include "model/storytemplates/VideoStoryTemplateStore.h"
#include "panes/PaneProperties.h"
#include "panes/PaneSettings.h"
#include "panes/PaneStatistics.h"

#include <QDir>
#include <QGuiApplication>
#include <QScreen>
#include <QStandardPaths>

#include "AbstractCli.h"
#include "AvailableCliTable.h"

#include "../../common/workingdirectory/WorkingDirectoryManager.h"

#include "model/CreatorSearchKeywords.h"
#include "model/FavoriteHooks.h"
#include "model/FavoriteVideoPrompts.h"
#include "model/PreferredHashtags.h"
#include "model/PromptLessons.h"
#include "model/SavedPrompts.h"
#include "model/TableAccounts.h"
#include "model/properties/TreeProperties.h"
#include "model/videogen/TableGenerationSettings.h"
#include "model/videos/StatisticsScheduler.h"
#include "model/videos/TableVideos.h"

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_availableCliTable(new AvailableCliTable(this))
{
    ui->setupUi(this);

    const QDir workingDir{WorkingDirectoryManager::instance()->workingDir().absolutePath()};
    ProductVideoIndex::syncWorkingDirectory(workingDir.absolutePath());
    m_accounts = new TableAccounts(workingDir.absolutePath(), this);
    m_videos = new TableVideos(workingDir.absolutePath(), this);
    m_properties = new TreeProperties(workingDir.absoluteFilePath(
        QStringLiteral("properties.json")), this);
    m_archive = new TreeProperties(workingDir.absoluteFilePath(
        QStringLiteral("properties_archive.json")), this);

    // The trees' statistics columns are computed from the video snapshots;
    // the videos table resolves value names through both trees (a video may
    // reference values that were archived since).
    m_properties->setVideosModel(m_videos);
    m_archive->setVideosModel(m_videos);
    m_videos->setValueNameResolver([this](const QUuid &valueId) {
        if (const auto *node = m_properties->nodeFromId(valueId))
        {
            return node->name;
        }
        if (const auto *node = m_archive->nodeFromId(valueId))
        {
            return node->name;
        }
        return QString{};
    });

    m_scheduler = new StatisticsScheduler(m_videos, this);
    m_generationSettings = new TableGenerationSettings(workingDir.absolutePath(), this);
    m_hashtags = new PreferredHashtags(workingDir.absolutePath(), this);
    m_promptLessons = new PromptLessons(workingDir.absolutePath());
    m_favoriteHooks = new FavoriteHooks(workingDir.absolutePath(), this);
    m_favoriteVideoPrompts = new FavoriteVideoPrompts(workingDir.absolutePath(), this);
    m_creatorSearchKeywords = new CreatorSearchKeywords(workingDir.absolutePath(), this);
    m_savedPrompts = new SavedPrompts(workingDir.absolutePath());
    m_storyTemplateStore = new StoryTemplates::VideoStoryTemplateStore(workingDir.absolutePath(), this);

    auto collectInstalledClis = []() {
        QList<AbstractCli *> out;
        for (AbstractCli *cli : AbstractCli::ALL_CLIS())
        {
            if (cli && cli->isInstalled())
            {
                out.append(cli);
            }
        }
        return out;
    };
    m_availableClis = collectInstalledClis();

    auto *paneAccounts = new PaneAccounts(m_accounts, this);
    ui->tabWidget->addTab(paneAccounts, tr("Accounts"));
    auto *researchStore = new ResearchStore(workingDir.absolutePath(), this);
    researchStore->autoInferWorkspaceScopeFromProfilesIfUnset();
    auto *paneProducts = new PaneProducts(researchStore, this);
    ui->tabWidget->addTab(paneProducts, tr("Products"));
    auto *research = new PaneResearch(m_accounts, researchStore, m_availableClis, this);
    ui->tabWidget->addTab(research, tr("Research"));
    ui->tabWidget->addTab(new PaneInspiration(m_hashtags, m_favoriteHooks,
                                              m_favoriteVideoPrompts,
                                              m_availableCliTable, this,
                                              m_creatorSearchKeywords),
                          tr("Inspiration"));
    auto *paneVideoStoryTemplate = new PaneVideoStoryTemplate(m_storyTemplateStore, m_availableClis, this);
    ui->tabWidget->addTab(paneVideoStoryTemplate, tr("Video story template"));
    auto *paneGeneration = new PaneGeneration(m_properties, m_archive, m_videos,
                                              m_generationSettings, m_hashtags,
                                              m_promptLessons, m_favoriteHooks,
                                              m_favoriteVideoPrompts, m_savedPrompts, this,
                                              m_creatorSearchKeywords, researchStore);
    paneGeneration->setStoryTemplateStore(m_storyTemplateStore);
    paneGeneration->setAvailableClis(m_availableClis);
    ui->tabWidget->addTab(paneGeneration, tr("Generation"));
    auto *panePublishing = new PanePublishing(m_accounts, paneGeneration->projectsModel(),
                                              m_videos, m_availableClis, this,
                                              m_hashtags, m_favoriteHooks);
    ui->tabWidget->addTab(panePublishing, tr("Publishing"));

    auto *paneWorkflow = new PaneWorkflow(m_accounts, researchStore, research,
                                          paneGeneration, panePublishing, m_videos,
                                          m_availableClis, m_favoriteHooks, this, m_hashtags);
    ui->tabWidget->insertTab(0, paneWorkflow, tr("Workflow"));
    ui->tabWidget->setCurrentIndex(0);

    // Keep all panes live-synced whenever AvailableCliTable discovers dynamic
    // models asynchronously (e.g. `agy models` or refreshed Codex models).
    auto syncDynamicClis = [this, collectInstalledClis, research, paneVideoStoryTemplate, paneGeneration, panePublishing, paneWorkflow]() {
        const QList<AbstractCli *> updated = collectInstalledClis();
        if (updated == m_availableClis)
        {
            return;
        }
        m_availableClis = updated;
        research->setAvailableClis(m_availableClis);
        paneVideoStoryTemplate->setAvailableClis(m_availableClis);
        paneGeneration->setAvailableClis(m_availableClis);
        panePublishing->setAvailableClis(m_availableClis);
        paneWorkflow->setAvailableClis(m_availableClis);
    };
    connect(m_availableCliTable, &QAbstractItemModel::rowsInserted, this, syncDynamicClis);
    connect(m_availableCliTable, &QAbstractItemModel::rowsRemoved, this, syncDynamicClis);
    connect(m_availableCliTable, &QAbstractItemModel::modelReset, this, syncDynamicClis);

    connect(paneWorkflow, &PaneWorkflow::openResearchTabRequested, this,
            [this, research]() { ui->tabWidget->setCurrentWidget(research); });
    connect(paneWorkflow, &PaneWorkflow::openAccountsTabRequested, this,
            [this, paneAccounts]() { ui->tabWidget->setCurrentWidget(paneAccounts); });
    connect(paneGeneration, &PaneGeneration::autoPublishRequested, this,
            [this, panePublishing]() {
        ui->tabWidget->setCurrentWidget(panePublishing);
        panePublishing->openAutoPublishDialog();
    });
    connect(research, &PaneResearch::createProjectRequested, this,
            [this, paneGeneration](const QJsonObject &context, const QString &image) {
        if (paneGeneration->createResearchProject(context, image)) ui->tabWidget->setCurrentWidget(paneGeneration);
    });
    connect(paneVideoStoryTemplate, &PaneVideoStoryTemplate::createWorld3dFromTemplateRequested, this,
            [this, paneGeneration](const QString &templateId) {
        if (paneGeneration->createWorld3dProjectFromStoryTemplate(templateId))
        {
            ui->tabWidget->setCurrentWidget(paneGeneration);
        }
    });
    connect(research, &PaneResearch::autoBatchRequested, this,
            [this, paneGeneration](const QJsonObject &batchSpec) {
        ui->tabWidget->setCurrentWidget(paneGeneration);
        paneGeneration->startAutoBatch(batchSpec);
    });
    ui->tabWidget->addTab(new PaneProperties(m_properties, m_archive, m_videos, m_accounts, this, researchStore),
                          tr("Properties"));
    ui->tabWidget->addTab(new PaneStatistics(m_videos, m_scheduler, m_accounts,
                                             paneGeneration->projectsModel(), this,
                                             m_hashtags, m_favoriteHooks, researchStore),
                          tr("Statistics"));
    ui->tabWidget->addTab(new PaneSettings(m_generationSettings, m_availableCliTable,
                                          this, researchStore),
                          tr("Settings"));

    const auto updateWindowTitle = [this, workingDir, researchStore]() {
        const QString brand = researchStore ? researchStore->workspaceBrand() : QString{};
        const QString dirName = workingDir.dirName();
        if (!brand.isEmpty() && !dirName.isEmpty())
        {
            setWindowTitle(QStringLiteral("QuantumSocial — %1 [%2]").arg(dirName, brand));
        }
        else if (!brand.isEmpty())
        {
            setWindowTitle(QStringLiteral("QuantumSocial [%1]").arg(brand));
        }
        else if (!dirName.isEmpty())
        {
            setWindowTitle(QStringLiteral("QuantumSocial — %1").arg(dirName));
        }
        else
        {
            setWindowTitle(QStringLiteral("QuantumSocial"));
        }
    };
    updateWindowTitle();
    connect(researchStore, &ResearchStore::changed, this,
            [updateWindowTitle, paneGeneration, paneWorkflow]() {
        updateWindowTitle();
        paneGeneration->refreshCatalogProducts();
        paneWorkflow->refreshStep1Products();
    });

    paneWorkflow->scheduleStartupStatisticsCheck();

    // Ensure MainWindow starts cleanly inside the user's screen bounds (never clipped horizontally/vertically).
    if (const QScreen *screen = QGuiApplication::primaryScreen())
    {
        const QRect avail = screen->availableGeometry();
        const int targetW = qMin(qMax(1280, avail.width() - 60), avail.width());
        const int targetH = qMin(qMax(800, avail.height() - 60), avail.height());
        resize(targetW, targetH);
    }
}

MainWindow::~MainWindow()
{
    delete ui;
    delete m_promptLessons;
    delete m_savedPrompts;
}
